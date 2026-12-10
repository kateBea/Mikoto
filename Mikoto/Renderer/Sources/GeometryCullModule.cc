//    Copyright 2026 ケイト
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include <cmath>
#include <utility>

#include <EASTL/algorithm.h>
#include <EASTL/bit.h>
#include <EASTL/sort.h>
#include <EASTL/unique_ptr.h>

#include <glm/glm.hpp>
#include <glm/gtx/compatibility.hpp>

#include <Animation/AnimationSystem.hh>
#include <Animation/Utility.hh>

#include <Core/Blackboard.hh>
#include <Core/Core.hh>
#include <Core/CVar.hh>
#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/Timer.hh>
#include <Core/Types.hh>
#include <Memory/MemoryProfiler.hh>

#include <Logging/Logger.hh>

#include <Material/SurfaceMaterial.hh>

#include <Math/Math.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryCullModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/SheenModule.hh>
#include <Renderer/Video/Video.hh>

#include <Scene/Component.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;
    using namespace mikoto::asset;
    using namespace mikoto::scene;
    using namespace mikoto::material;

    // Independent implementation of the discrete near/far Gaussian model described at:
    // https://bentobaux.github.io/posts/separable-subsurface-scattering-in-unity-6/
    //
    // Reference shader: Assets/Shaders/Library/SSS Util/ArtistFriendlyKernel.shader
    // https://github.com/bentoBAUX/Separable-Subsurface-Scattering-in-Unity-6
    // Underlying separable model: https://iryoku.com/separable-sss/

    /** @brief Builds the reference's discrete Gaussian mixture on material edits. */
    MKT_NODISCARD static auto BuildSubsurfaceKernel( const material::SubsurfaceSettings &settings ) -> material::SubsurfaceKernel {
        SubsurfaceKernel result{};
        const core::i32 count{ eastl::clamp( settings.mSamples, 7, 65 ) | 1 };

        // Zero radius is exactly the identity filter, without numerical tails.
        if ( settings.mScatterScale <= 0 ) {
            result.mSamples[0] = core::float4{ 1, 1, 1, 0 };
            return result;
        }

        const core::f32 spread{ settings.mScatterScale * 2.0f };
        const auto nearSigma{ glm::max( settings.mNear * spread, core::float3{ 0.01f } ) };
        const auto farSigma{ glm::max( settings.mFar * spread, core::float3{ 0.01f } ) };
        const core::f32 blend{ glm::clamp( settings.mNearWeight, 0.0f, 1.0f ) };
        core::float3 total{};

        for ( core::i32 tap{}; tap < count; ++tap ) {
            // Center, -1, +1, -2, +2, ...; 65 taps match reference stepCount=32.
            const core::i32 offset{ tap == 0 ? 0 : ( tap % 2 ? -( tap + 1 ) / 2 : tap / 2 ) };
            auto &sample{ result.mSamples[tap] };
            sample.w = core::as<core::f32>( offset );

            for ( core::i32 channel{}; channel < 3; ++channel ) {
                const auto gaussian{ [&]( core::f32 sigma ) {
                    const core::f32 x{ sample.w / sigma };
                    return glm::exp( -0.5f * x * x ) / sigma;
                } };
                // The common 1/sqrt(2*pi) cancels during normalization.
                sample[channel] = blend * gaussian( nearSigma[channel] ) + ( 1.0f - blend ) * gaussian( farSigma[channel] );
                total[channel] += sample[channel];
            }
        }

        for ( core::i32 tap{}; tap < count; ++tap ) {
            for ( core::i32 channel{}; channel < 3; ++channel ) {
                result.mSamples[tap][channel] /= total[channel];
            }
        }

        return result;
    }

    /** @brief Beer-Lambert attenuation from the same near/far profile; no shadow-depth approximation. */
    MKT_NODISCARD static auto BuildSubsurfaceTransmission( const material::SubsurfaceSettings &settings ) -> core::float3 {
        // Artist-authored thickness, as in the reference's SSSSTransmission.hlsl.
        // This is independent of mesh dimensions; it is not inferred from shadow maps.
        const core::float3 distance{ glm::mix( settings.mFar, settings.mNear, settings.mNearWeight ) * settings.mScatterScale };
        core::float3 result{};

        for ( core::i32 channel{}; channel < 3; ++channel ) {
            result[channel] = glm::exp( -settings.mThickness / glm::max( distance[channel], 0.0001f ) );
        }

        return result * settings.mTranslucency * glm::clamp( settings.mScatterScale / 10.0f, 0.0f, 1.0f );
    }

    MKT_NODISCARD static auto GetAlignedGeometryOffset( core::usize bytes ) -> core::usize {
        // A power-of-two bit mask cannot align to 48. Keeping the arena start in
        // units of both float3 and float4 lets shadow draw commands encode a
        // position base as a vertexOffset, independently of instance metadata.
        return ( bytes + kGeometryAttributeAlignment - 1 ) / kGeometryAttributeAlignment * kGeometryAttributeAlignment;
    }

    auto GeometryAllocator::Get( core::u32 index ) const -> const MeshAllocation & {
        MKT_ASSERT( index <= mAllocations.size(), "Index out of bounds for allocations." );

        return mAllocations[index];
    }

    auto GeometryAllocator::GetOrAllocate( const MeshRenderDataHandle &mesh ) -> const MeshAllocation & {
        MKT_BEGIN_PROFILER();

        const auto found{ mAllocationIndices.find( mesh.GetPtr() ) };

        if ( found != mAllocationIndices.end() ) {
            return mAllocations[found->second];
        }

        const auto indices{ mesh->GetIndices() };
        const auto shadowIndices{ mesh->GetShadowIndices() };
        const auto attributes{ mesh->GetAttributes() };

        const auto attributeStart{ GetAlignedGeometryOffset( mAttributeBytes ) };
        constexpr core::usize meshletAlignment{ 16 };
        const auto meshletStart{ ( mMeshletBytes + meshletAlignment - 1 ) & ~( meshletAlignment - 1 ) };
        const auto meshletData{ mesh->GetMeshletData() };
        constexpr core::usize attributeCapacity{ core::usize{ kVertexBufferSizeMB } * 1024 * 1024 };
        constexpr core::usize indexCapacity{ core::usize{ kIndexBufferSizeMB } * 1024 * 1024 / sizeof( core::u32 ) };

        if ( ( mFreeSlots.empty() && mAllocations.size() >= kMaxUniqueModels ) || attributeStart > attributeCapacity || attributes.size() > attributeCapacity - attributeStart ||
             indices.size() + shadowIndices.size() > indexCapacity - mIndexCount ||
             meshletStart > attributeCapacity || meshletData.size() > attributeCapacity - meshletStart ) {
            MKT_THROW_RUNTIME_ERROR( "Scene geometry arena capacity exceeded. Increase the geometry buffer budgets." );
        }

        MeshAllocation allocation{};
        allocation.mMeshlets = mesh->GetMeshletStreams();
        allocation.mOrderedMeshlets = mesh->GetOrderedMeshletStreams();
        allocation.mMeshletOffset = core::as<core::u32>( meshletStart );
        allocation.mFirstIndex = core::as<core::u32>( mIndexCount );
        allocation.mIndexCount = core::as<core::u32>( indices.size() );
        allocation.mShadowFirstIndex = allocation.mFirstIndex + allocation.mIndexCount;
        allocation.mAllocationIndex = mFreeSlots.empty() ? core::as<core::u32>( mAllocations.size() ) : mFreeSlots.back();

        const core::usize streamCount{ mesh->IsSkinned() ? kMeshStreamCount : core::as<core::usize>( MeshStream::Joints0 ) };

        for ( core::usize stream{}; stream < streamCount; ++stream ) {
            allocation.mStreamOffsets[stream] = core::as<core::u32>( attributeStart + mesh->GetOffsets()[stream] );
        }

        if ( mFreeSlots.empty() ) {
            mSources.push_back( mesh );
            mUploadedRevisions.push_back( ~core::u64{} );
            mAllocations.push_back( allocation );
            mLastSeen.push_back( 0 );
        }
        else {
            mFreeSlots.pop_back();
            mSources[allocation.mAllocationIndex] = mesh;
            mUploadedRevisions[allocation.mAllocationIndex] = ~core::u64{};
            mAllocations[allocation.mAllocationIndex] = allocation;
            mRepack = true;
        }

        mAllocationIndices.emplace( mesh.GetPtr(), allocation.mAllocationIndex );
        mAttributeBytes = attributeStart + attributes.size();
        mMeshletBytes = meshletStart + meshletData.size();
        mIndexCount += indices.size() + shadowIndices.size();
        return mAllocations[allocation.mAllocationIndex];
    }

    auto GeometryAllocator::Clear() -> void {
        mAllocationIndices.clear();
        mAllocations.clear();
        mSources.clear();
        mUploadedRevisions.clear();
        mLastSeen.clear();
        mFreeSlots.clear();
        mRepack = true;
        mUploadedCount = 0;
        mAttributeBytes = 0;
        mMeshletBytes = 0;
        mIndexCount = 0;
    }

    auto GeometryAllocator::Touch( core::u32 index, core::u64 frame ) -> void {
        mLastSeen[index] = frame;
    }

    auto GeometryAllocator::CollectUnused( core::u64 frame ) -> void {
        // Avoid reallocating arenas as an object briefly leaves a view. This
        // sweep releases CPU sources too; cache eviction can then drop models.
        if ( frame % 120 != 0 ) {
            return;
        }

        for ( core::u32 index{}; index < mSources.size(); ++index ) {
            if ( mSources[index] && frame - mLastSeen[index] >= 120 ) {
                mAllocationIndices.erase( mSources[index].GetPtr() );

                mSources[index].Reset();
                mAllocations[index] = {};
                mFreeSlots.push_back( index );

                mRepack = true;
            }
        }
    }

    auto GeometryAllocator::Prepare( FGResourcePreparationContext &ctx, core::Blackboard &blackboard ) -> bool {
        MKT_BEGIN_PROFILER();

        if ( mUploadedCount == mAllocations.size() && !mRepack ) {
            return false;
        }

        const auto &info{ blackboard.Get<GeometryCullModuleInfo>() };
        const auto repack{ [&] {
            mAttributeBytes = 0;
            mMeshletBytes = 0;
            mIndexCount = 0;

            for ( core::usize index{}; index < mSources.size(); ++index ) {
                if ( !mSources[index] ) {
                    continue;
                }

                const auto &source{ mSources[index] };
                mAttributeBytes = GetAlignedGeometryOffset( mAttributeBytes );

                auto &allocation{ mAllocations[index] };
                allocation.mFirstIndex = core::as<core::u32>( mIndexCount );
                constexpr core::usize meshletAlignment{ 16 };
                mMeshletBytes = ( mMeshletBytes + meshletAlignment - 1 ) & ~( meshletAlignment - 1 );
                allocation.mMeshletOffset = core::as<core::u32>( mMeshletBytes );
                mMeshletBytes += source->GetMeshletData().size();
                const core::usize streams{ source->IsSkinned() ? kMeshStreamCount : core::as<core::usize>( MeshStream::Joints0 ) };

                for ( core::usize stream{}; stream < streams; ++stream ) {
                    allocation.mStreamOffsets[stream] = core::as<core::u32>( mAttributeBytes + source->GetOffsets()[stream] );
                }

                mAttributeBytes += source->GetAttributes().size();
                allocation.mShadowFirstIndex = allocation.mFirstIndex + allocation.mIndexCount;
                mIndexCount += source->GetIndices().size() + source->GetShadowIndices().size();
            }

            mUploadedCount = 0;
        } };

        if ( mRepack ) {
            repack();
            ctx.ReplaceBufferStorage( info.mAttributeBuffer, mAttributeBytes );
            ctx.ReplaceBufferStorage( info.mIndexBuffer, mIndexCount * sizeof( core::u32 ) );

            if ( info.mMeshletBuffer.mHandle ) {
                ctx.ReplaceBufferStorage( info.mMeshletBuffer, mMeshletBytes );
            }
        }

        const bool attributesMoved{ ctx.EnsureBufferCapacity( info.mAttributeBuffer, mAttributeBytes ) };
        const bool indicesMoved{ ctx.EnsureBufferCapacity( info.mIndexBuffer, mIndexCount * sizeof( core::u32 ) ) };
        const bool meshletsMoved{ info.mMeshletBuffer.mHandle && ctx.EnsureBufferCapacity( info.mMeshletBuffer, mMeshletBytes ) };

        // Fresh allocations are filled from the retained mesh sources in the
        // following upload pass. No prefix copy or transition is hidden here.
        if ( attributesMoved || indicesMoved || meshletsMoved ) {
            repack();
        }

        // Offsets stay relative to the arena: replacing its storage must not turn
        // every instance into a stale device pointer. Uploads follow in their own
        // graph pass, and draw metadata is refreshed before the upload is recorded.
        mRepack = false;
        return true;
    }

    auto GeometryAllocator::PrepareMeshlets( FGResourcePreparationContext &context, const GeometryCullModuleInfo &info ) -> void {
        if ( !info.mMeshletBuffer.mHandle ) {
            return;
        }

        context.EnsureBufferCapacity( info.mMeshletBuffer, mMeshletBytes );
        const auto address{ context.GetDeviceBufferAddress( info.mMeshletBuffer ) };
        if ( address != mMeshletAddress ) {
            mMeshletAddress = address;
            mUploadMeshlets = true;
        }
    }

    auto GeometryAllocator::IsMeshletUploadRequired() const -> bool {
        return mUploadMeshlets;
    }

    auto GeometryAllocator::Flush( CommandContext &ctx, core::Blackboard &blackboard ) -> void {
        MKT_BEGIN_PROFILER();

        const auto &info{ blackboard.Get<GeometryCullModuleInfo>() };

        // Deformable instances reuse their ranges. The existing upload pass declares these transfer writes.
        for ( core::usize index{}; index < mUploadedCount; ++index ) {
            const auto &source{ mSources[index] };

            if ( !source || mUploadedRevisions[index] == source->GetRevision() ) {
                continue;
            }

            const auto attributes{ source->GetAttributes() };
            const auto positionStream{ core::as<core::usize>( MeshStream::Position ) };
            const auto offset{ mAllocations[index].mStreamOffsets[positionStream] - source->GetOffsets()[positionStream] };

            ctx.Copy( info.mAttributeBuffer, offset, attributes.data(), attributes.size() );
            if ( info.mMeshletBuffer.mHandle ) {
                // Topology is unchanged, but CPU-deformed bounds must follow the
                // same position revision before either meshlet culling stage reads it.
                const auto meshlets{ source->GetMeshletData() };
                if ( !meshlets.empty() ) {
                    ctx.Copy( info.mMeshletBuffer, mAllocations[index].mMeshletOffset, meshlets.data(), meshlets.size() );
                }
            }

            mUploadedRevisions[index] = source->GetRevision();
        }

        for ( core::usize index{ mUploadedCount }; index < mAllocations.size(); ++index ) {
            const auto &source{ mSources[index] };

            if ( !source ) {
                continue;
            }

            const auto attributes{ source->GetAttributes() };
            const auto indices{ source->GetIndices() };
            const auto &allocation{ mAllocations[index] };

            // Mesh starts include alignment padding. Upload the source at its
            // allocation's byte offset rather than assuming payloads are adjacent.
            const auto positionStream{ core::as<core::usize>( MeshStream::Position ) };
            const auto attributeOffset{ allocation.mStreamOffsets[positionStream] - source->GetOffsets()[positionStream] };

            ctx.Copy( info.mAttributeBuffer, attributeOffset, attributes.data(), attributes.size() );
            ctx.Copy( info.mIndexBuffer, core::usize{ allocation.mFirstIndex } * sizeof( core::u32 ), indices.data(), indices.size() * sizeof( core::u32 ) );
            const auto shadowIndices{ source->GetShadowIndices() };
            if ( !shadowIndices.empty() ) {
                ctx.Copy( info.mIndexBuffer, core::usize{ allocation.mShadowFirstIndex } * sizeof( core::u32 ),
                    shadowIndices.data(), shadowIndices.size() * sizeof( core::u32 ) );
            }

            if ( info.mMeshletBuffer.mHandle ) {
                const auto meshlets{ source->GetMeshletData() };
                if ( !meshlets.empty() ) {
                    ctx.Copy( info.mMeshletBuffer, allocation.mMeshletOffset, meshlets.data(), meshlets.size() );
                }
            }

            mUploadedRevisions[index] = source->GetRevision();
        }

        if ( info.mMeshletBuffer.mHandle && mUploadMeshlets ) {
            for ( core::usize index{}; index < mSources.size(); ++index ) {
                if ( !mSources[index] ) {
                    continue;
                }
                const auto meshlets{ mSources[index]->GetMeshletData() };
                if ( !meshlets.empty() ) {
                    ctx.Copy( info.mMeshletBuffer, mAllocations[index].mMeshletOffset, meshlets.data(), meshlets.size() );
                }
            }
            mUploadMeshlets = false;
        }
        mUploadedCount = mAllocations.size();
    }

    auto SceneGeometryCache::InvalidateMembership( entt::entity entity ) -> void {
        BumpRevision();
        const auto index{ entt::to_entity( entity ) };
        if ( index < mEntries.size() && mEntries[index].mEntity == entity ) {
            // Release mesh/model pins immediately. Keep the derived revision
            // monotonic across removal/re-addition: a surviving view may still
            // have uploaded the old entry with the same revision value.
            const auto revision{ mEntries[index].mRevision };
            mEntries[index] = { .mRevision = revision };
        }
    }

    auto SceneGeometryCache::Resolve( entt::entity entity ) -> Entry & {
        const auto index{ entt::to_entity( entity ) };

        if ( index >= mEntries.size() ) {
            mEntries.resize( core::usize{ index } + 1 );
        }

        auto &entry{ mEntries[index] };

        if ( entry.mEntity != entity ) {
            const auto revision{ entry.mRevision };
            entry = { .mEntity = entity, .mRevision = revision };
        }

        return entry;
    }

    static auto GetGeometryBufferDescription( eastl::string_view name, core::usize bytes,
        rhi::Format format = rhi::Format::eUnknown, rhi::BufferUsageFlags extraUsage = {} ) -> rhi::BufferCreateDescription {
        return rhi::BufferCreateDescription{}
            .SetName( name )
            .SetByteSize( bytes )
            .SetFormat( format )
            .SetBufferUsage( rhi::BufferUsageFlagsBits::Structured |
                rhi::BufferUsageFlagsBits::CopySource | rhi::BufferUsageFlagsBits::CopyDest | extraUsage )
            .SetHeapType( rhi::HeapType::eDeviceLocal )
            .SetCpuAccessType( rhi::AccessType::eRead );
    }

    WorldGeometryData::WorldGeometryData() {
        // Persistent allocation policy belongs to the world. Graph registration
        // only imports these owners; native buffers appear on first execution.
        constexpr core::usize initialArenaBytes{ 1024 * 1024 };
        constexpr core::usize initialRecordBytes{ 65'536 };
        mAttributes->mDescription = GetGeometryBufferDescription( "GeometryAttributeArena", initialArenaBytes );
        mIndices->mDescription = GetGeometryBufferDescription( "GeometryIndexArena", initialArenaBytes,
            rhi::Format::eR32_UINT, rhi::BufferUsageFlagsBits::Index );
        mMeshlets->mDescription = GetGeometryBufferDescription( "GeometryMeshletArena", initialRecordBytes );
        mInstances->mDescription = GetGeometryBufferDescription( "GeometryInstances", initialRecordBytes );
        mDrawGeometry->mDescription = GetGeometryBufferDescription( "SceneDrawGeometry", initialRecordBytes );
        mPalettes->mDescription = GetGeometryBufferDescription( "GeometryPalettes", initialRecordBytes );
        mDeformation->mDescription = GetGeometryBufferDescription( "GeometrySkinningCache", initialRecordBytes );
    }

    GeometryCullModule::GeometryCullModule() {
        constexpr core::usize initialRecordBytes{ 65'536 };
        mPrivateDrawGeometry->mDescription = GetGeometryBufferDescription( "ViewDrawGeometry", initialRecordBytes );
    }

    GeometryCullModule::~GeometryCullModule() = default;

    auto GeometryCullModule::ResetGeometryData() -> void {
        mActiveDrawGeometry.reset();
        mMaterialBindings.clear();
        mCaptureMaterials.clear();
        mMaterialsList.clear();
        mMaterialUpload.Clear();
        mSubsurfaceUpload.Clear();
        mSubsurfaceKernels.clear();
        mDrawInstances.clear();
        mDrawInstanceUpload.Clear();
        mDrawRecordsDirty = true;
        mInstanceDrawIndices.clear();
        mSeenMembershipRevision = ~core::u64{};
        mSeenContentRevision = ~core::u64{};
        mSeenBoundsRevision = ~core::u64{};
        mIndirectCmds.clear();
        mDrawBounds.clear();
        mDirtyDrawBounds.clear();
        mQueuedBounds.clear();
        mFirstChangedDraw = 0;
        mTransparentDraws.clear();
        mOpaqueDrawCount = 0;
        mCommandsDirty = true;
        mOcclusionHistoryReady = false;
        mHadCullingDebugCamera = false;
    }

    auto GeometryCullModule::SetFoliageWindEnabled( bool enabled ) -> void {
        // Keep color, depth, picking and shadow geometry on the same wind setting.
        if ( mFoliageWindEnabled != enabled ) {
            mFoliageWindEnabled = enabled;
            mDrawRecordsDirty = true;
        }
    }

    auto GeometryCullModule::SetScene( const scene::World *scene ) -> void {
        auto state{ scene ? scene->GetRenderState() :
                            mWorldState && !mScene ? mWorldState : core::Ref<WorldRenderState>::New() };
        if ( mWorldState != state ) {
            ResetGeometryData();
            mWorldState = eastl::move( state );
            mShared = mWorldState ? &mWorldState->GetGeometry() : nullptr;
        }
        mScene = scene;
    }

    auto GeometryCullModule::GetDrawGeometryStorage() -> eastl::shared_ptr<FGSharedBufferStorage> {
        mUsingSharedDrawRecords = !mCullingDebugCamera && mFoliageWindEnabled;
        const auto &storage{ mUsingSharedDrawRecords ? mShared->mDrawGeometry : mPrivateDrawGeometry };
        if ( mActiveDrawGeometry != storage ) {
            mDrawRecordsDirty = true;
            mActiveDrawGeometry = storage;
        }
        return storage;
    }

    auto GeometryCullModule::SetCamera( const scene::Camera *camera ) -> void {
        MKT_BEGIN_PROFILER_NAMED();
        mCamera = camera;
    }

    auto GeometryCullModule::SetCullingDebugCamera( const scene::Camera *camera ) -> void {
        mCullingDebugCamera = camera;
    }

    auto GeometryCullModule::SetFrustumCullingEnabled( bool enabled ) -> void {
        mFrustumCullingEnabled = enabled;
    }

    auto GeometryCullModule::GetShadowCasterRevision() const -> core::u64 {
        return mShadowCasterRevision + ( mShared ? mShared->mContentRevision : 0 );
    }

    auto GeometryCullModule::SetMeshesVisible( bool visible ) -> void {
        mShadowCasterRevision += mMeshesVisible != visible ? 1 : 0;
        mMeshesVisible = visible;
    }

    auto GeometryCullModule::GetInstanceUploadStatistics() const -> const SceneUploadStatistics & {
        static const SceneUploadStatistics empty{};
        return mShared ? mShared->mInstanceUpload.GetStatistics() : empty;
    }

    auto GeometryCullModule::GetMaterialUploadStatistics() const -> const SceneUploadStatistics & {
        return mMaterialUpload.GetStatistics();
    }

    auto GeometryCullModule::GetSharedMaterialCount() const -> core::usize {
        return mShared ? mShared->mMaterialSlots.size() : 0;
    }

    auto GeometryCullModule::RegisterGeometryFilterPass( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        mSheenModule.RegisterPasses( graph );
        mSheenAlbedo = graph.GetData<SheenModuleInfo>().mAlbedo;

        // Create the resources
        auto &geometryFilterInfo{ graph.GetOrCreate<GeometryCullModuleInfo>() };

        // Keep meshlet storage optional and under the same allocation/retirement
        // policy as vertex/index data. Register it before pass setup runs.
        const auto *device{ RenderSystem::Get()->GetGpuDevice() };
        const auto *registry{ core::CVarRegistry::GetPtr() };
        geometryFilterInfo.mUseMeshShaders = device->IsFeatureRequested( rhi::GpuFeatureSupportFlagsBits::MeshShaders ) &&
            device->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::MeshShaders ) &&
            ( !registry || registry->GetValue<bool>( "mesh_shader_geometry", true ) );
        geometryFilterInfo.mUseShadowTaskShaders = geometryFilterInfo.mUseMeshShaders &&
            device->IsFeatureRequested( rhi::GpuFeatureSupportFlagsBits::TaskShaders ) &&
            device->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::TaskShaders );
        if ( registry ) {
            const auto mode{ registry->GetValue<eastl::string>( "meshlet_culling", eastl::string{ "compute" } ) };
            if ( mode == "off" ) {
                geometryFilterInfo.mMeshCullingMode = MeshletCullingMode::eDisabled;
            }
            else if ( mode == "task" && device->IsFeatureRequested( rhi::GpuFeatureSupportFlagsBits::TaskShaders ) &&
                device->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::TaskShaders ) ) {
                geometryFilterInfo.mMeshCullingMode = MeshletCullingMode::eTask;
            }
        }
        if ( mMeshletViewEnabled || geometryFilterInfo.mUseMeshShaders ) {
            geometryFilterInfo.mMeshletBuffer = graph.ImportBuffer(
                "GeometryMeshletArena",
                [this] {
                    return mShared->mMeshlets;
                } );
        }

        auto indirectCommandsDesc{ FGBufferDescription{}
            .SetName( "GeometryUnculledCommands_Buffer" )
            .SetUsage( renderer::rhi::BufferUsageFlagsBits::Structured |
                           renderer::rhi::BufferUsageFlagsBits::IndirectDraw |
                           renderer::rhi::BufferUsageFlagsBits::CopySource |
                           renderer::rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( 65536 )
            .SetHeapType( renderer::rhi::HeapType::eDeviceLocal ) };
        geometryFilterInfo.mUnculledIndirectBuffer = graph.Create( indirectCommandsDesc );

        geometryFilterInfo.mDrawBoundsBuffer = graph.Create( FGBufferDescription{}
            .SetName( "GeometryDrawBounds" )
            .SetUsage( renderer::rhi::BufferUsageFlagsBits::Structured |
                           renderer::rhi::BufferUsageFlagsBits::CopySource |
                           renderer::rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( 65536 ) );

        auto samplerDes{ FGSamplerDescription{}
            .SetName( "BasicSampler_Sampler01" )
            .SetFilter( rhi::SamplerFilter::eNearest )
            .SetWrap( renderer::rhi::SamplerWrapMode::eRepeat )
            .SetBorderColor( renderer::rhi::kColorWhite ) };
        geometryFilterInfo.mBasicSampler = graph.Create( samplerDes );

        // All material coverage tests must sample alpha with the same filter.
        // Nearest depth with linear shading can turn a translucent edge into
        // an opaque occluder. Retain the basic sampler for debug presentation.
        geometryFilterInfo.mMaterialSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Geometry_MaterialSampler" )
            .SetMipLevels( 32.0f )
            .SetMaxAnisotropy( 8.0f )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( renderer::rhi::SamplerWrapMode::eRepeat )
            .SetBorderColor( renderer::rhi::kColorWhite ) );


        // One index arena and an attribute arena containing separate contiguous
        // streams per mesh. Static meshes omit the four skinning streams.
        // Start small for empty scenes. Preparation grows the arenas as needed;
        // the following upload pass restores mesh data after a replacement.
        geometryFilterInfo.mAttributeBuffer = graph.ImportBuffer(
            "GeometryAttributeArena",
            [this] {
                return mShared->mAttributes;
            } );
        // One world-owned index arena serves all mesh passes. Growing it
        // preserves mesh-local indices and the allocation's global firstIndex.
        geometryFilterInfo.mIndexBuffer = graph.ImportBuffer(
            "GeometryIndexArena",
            [this] {
                return mShared->mIndices;
            } );

        ResetGeometryData();

        auto materialsDesc{ FGBufferDescription{}
            .SetName( "GeometryMaterials_Buffer01" )
            .SetUsage( renderer::rhi::BufferUsageFlagsBits::Structured |
                           renderer::rhi::BufferUsageFlagsBits::CopySource |
                           renderer::rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( 65536 )
            .SetHeapType( renderer::rhi::HeapType::eDeviceLocal ) };
        geometryFilterInfo.mMaterialsBuffer = graph.Create( materialsDesc );

        geometryFilterInfo.mSubsurfaceKernels = graph.Create( FGBufferDescription{}
            .SetName( "SubsurfaceKernels" )
            .SetUsage( renderer::rhi::BufferUsageFlagsBits::Structured |
                           renderer::rhi::BufferUsageFlagsBits::CopySource |
                           renderer::rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( sizeof( material::SubsurfaceKernel ) ) );

        geometryFilterInfo.mInstanceBuffer = graph.ImportBuffer(
            "GeometryInstances",
            [this] {
                return mShared->mInstances;
            } );

        geometryFilterInfo.mGeometryBuffer = graph.ImportBuffer(
            "SceneDrawGeometry",
            [this] {
                return GetDrawGeometryStorage();
            } );

        geometryFilterInfo.mDrawInstanceBuffer = graph.Create( FGBufferDescription{}
            .SetName( "SceneDrawInstances" )
            .SetUsage( renderer::rhi::BufferUsageFlagsBits::Structured |
                           renderer::rhi::BufferUsageFlagsBits::CopySource |
                           renderer::rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( 65536 ) );

        const auto scratch = [&]( const char *name, core::usize size ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetUsage( renderer::rhi::BufferUsageFlagsBits::Structured |
                                renderer::rhi::BufferUsageFlagsBits::CopySource |
                                renderer::rhi::BufferUsageFlagsBits::CopyDest )
                .SetSizeBytes( size ) );
        };

        mSubsurfaceScratch = scratch( "SubsurfaceKernelPayload", sizeof( material::SubsurfaceKernel ) + 4 );
        mInstanceScratch = scratch( "InstanceScatterPayload", SparseBufferUpload<MeshGeometryInfo>::kScratchBytes );
        mMaterialScratch = scratch( "MaterialScatterPayload", SparseBufferUpload<MeshMaterialInfo>::kScratchBytes );
        mDrawInstanceScratch = scratch( "DrawInstanceScatterPayload", SparseBufferUpload<DrawInstance>::kScratchBytes );

        geometryFilterInfo.mSkinningBuffer = graph.ImportBuffer(
            "GeometryPalettes",
            [this] {
                return mShared->mPalettes;
            } );

        // This CPU preparation pass publishes new storage without recording GPU
        // work. The upload pass then transitions the actual replacement buffers.
        const auto declareWrites{ [this]( FGNodeBuilder &builder, GeometryCullModuleInfo &data ) -> void {
            builder.UseResource( data.mAttributeBuffer, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
            builder.UseResource( data.mIndexBuffer, FGPipelineStage::eCopy, FGResourceAccess::eWrite );

            if ( data.mMeshletBuffer.mHandle ) {
                builder.UseResource( data.mMeshletBuffer, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
            }

            for ( auto handle: { data.mInstanceBuffer, data.mDrawInstanceBuffer, mInstanceScratch, mMaterialScratch, mDrawInstanceScratch, mSubsurfaceScratch } ) {
                builder.UseResource( handle, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
            }

            builder.UseResource( data.mSubsurfaceKernels, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
            builder.UseResource( data.mMaterialsBuffer, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
            builder.UseResource( data.mSkinningBuffer, FGPipelineStage::eCopy, FGResourceAccess::eWrite );

            builder.UseResource( data.mUnculledIndirectBuffer, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
            builder.UseResource( data.mDrawBoundsBuffer, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
        } };

        graph.RegisterPass<GeometryCullModuleInfo>(
            "GeometryPrepareView",
            FGPassType::eTransfer,
            [declareWrites]( FGNodeBuilder &builder, GeometryCullModuleInfo &data ) {
                declareWrites( builder, data );
                builder.UseResource( data.mGeometryBuffer, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
            },
            [this]( CommandContext &ctx, core::Blackboard &b ) {
                InitGeometryData( ctx, b );
                const auto &info{ b.Get<GeometryCullModuleInfo>() };
                const auto grow{ [&]( FGBufferHandle handle, const auto &values, auto &upload ) {
                    if ( ctx.EnsureBufferCapacity( handle, values.size() * sizeof( values[0] ) ) ) {
                        for ( core::u32 slot{}; slot < values.size(); ++slot ) {
                            upload.MarkDirty( slot );
                        }
                    }
                } };

                grow( info.mInstanceBuffer, mShared->mGeometryList, mShared->mInstanceUpload );
                grow( info.mMaterialsBuffer, mMaterialsList, mMaterialUpload );
                grow( info.mDrawInstanceBuffer, mDrawInstances, mDrawInstanceUpload );

                if ( ctx.EnsureBufferCapacity( info.mGeometryBuffer, mDrawInstances.size() * sizeof( MeshGeometryInfo ) ) ) {
                    // A replacement allocation has no valid prepared record contents.
                    mDrawRecordsDirty = true;
                }
                grow( info.mSubsurfaceKernels, mSubsurfaceKernels, mSubsurfaceUpload );

                ctx.EnsureBufferCapacity(
                    mSubsurfaceScratch,
                    eastl::max<core::usize>( 1, eastl::min<core::usize>( mSubsurfaceKernels.size(), 65536 ) ) *
                        ( sizeof( material::SubsurfaceKernel ) + 4 ) );
            } );

        graph.RegisterPass<GeometryCullModuleInfo>(
            "GeometryFilter", FGPassType::eTransfer, declareWrites,
            [this]( CommandContext &ctx, core::Blackboard &b ) {
                const auto &info{ b.Get<GeometryCullModuleInfo>() };

                mShared->mGeometryAllocator.Flush( ctx, b );
                if ( mUploadShared ) {
                    UploadSkinningData( ctx, b );
                    mShared->mInstanceUpload.Stage( ctx, info.mInstanceBuffer, mInstanceScratch,
                        { mShared->mGeometryList.data(), mShared->mGeometryList.size() } );
                    mShared->mStagedRevision = mShared->mPreparationRevision;
                }
                UploadIndirectDraw( ctx, b );

                mSubsurfaceUpload.Stage( ctx, info.mSubsurfaceKernels, mSubsurfaceScratch, { mSubsurfaceKernels.data(), mSubsurfaceKernels.size() } );
                mMaterialUpload.Stage( ctx, info.mMaterialsBuffer, mMaterialScratch, { mMaterialsList.data(), mMaterialsList.size() } );
                mGraphPayload.Upload( ctx, info.mMaterialsBuffer, mMaterialsList.size() * sizeof( MeshMaterialInfo ) );
                mDrawInstanceUpload.Stage( ctx, info.mDrawInstanceBuffer, mDrawInstanceScratch, { mDrawInstances.data(), mDrawInstances.size() } );

                // Sparse uploads already detect changes, including cache-address
                // relocation and draw debug flags. Bone-palette/vertex updates alone
                // do not invalidate records that still refer to the same allocations.
                mDrawRecordsDirty |= mShared->mInstanceUpload.GetStatistics().mChangedRecords != 0 ||
                                     mDrawInstanceUpload.GetStatistics().mChangedRecords != 0;
            } );
        graph.SetFrameResourceSetup( "GeometryPrepareView",
            []( FGNodeBuilder &builder, core::Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<GeometryCullModuleInfo>() };
                for ( const auto handle: { info.mAttributeBuffer, info.mIndexBuffer, info.mInstanceBuffer,
                         info.mSkinningBuffer, info.mGeometryBuffer } ) {
                    builder.UseResource( handle, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                }
                if ( info.mMeshletBuffer.mHandle ) {
                    builder.UseResource( info.mMeshletBuffer, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                }
            } );
        graph.SetFrameResourceSetup( "GeometryFilter",
            [this]( FGNodeBuilder &builder, core::Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<GeometryCullModuleInfo>() };
                const auto access{ IsSceneUploadRequired() ? FGResourceAccess::eWrite : FGResourceAccess::eRead };
                for ( const auto handle: { info.mAttributeBuffer, info.mIndexBuffer, info.mInstanceBuffer, info.mSkinningBuffer } ) {
                    builder.UseResource( handle, FGPipelineStage::eCopy, access );
                }
                if ( info.mMeshletBuffer.mHandle ) {
                    builder.UseResource( info.mMeshletBuffer, FGPipelineStage::eCopy,
                        mShared->mGeometryAllocator.IsMeshletUploadRequired() ? FGResourceAccess::eWrite : access );
                }
            } );
    }

    auto GeometryCullModule::RegisterSceneUploadPass( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "SceneScatterUpload" )
            .SetPipelineType( renderer::rhi::PipelineType::eCompute )
            .PushShader( "SceneScatterUpload_Comp.slang", FGStageType::eCompute ) ) };

        graph.RegisterPass(
            "SceneScatterUpload",
            FGPassType::eCompute,
            [this]( FGNodeBuilder &builder, core::Blackboard &b ) {
                const auto &info{ b.Get<GeometryCullModuleInfo>() };

                for ( auto handle: { info.mInstanceBuffer, info.mMaterialsBuffer, info.mDrawInstanceBuffer, info.mSubsurfaceKernels } ) {
                    builder.UseResource( handle, FGPipelineStage::eComputeShader, FGResourceAccess::eWrite );
                }

                for ( auto handle: { mInstanceScratch, mMaterialScratch, mDrawInstanceScratch, mSubsurfaceScratch } ) {
                    builder.UseResource( handle, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                }
            },
            [this, pipeline]( CommandContext &ctx, core::Blackboard &b ) {
                const auto &info{ b.Get<GeometryCullModuleInfo>() };

                if ( mUploadShared && mShared->mStagedRevision == mShared->mPreparationRevision ) {
                    mShared->mInstanceUpload.Scatter( ctx, info.mInstanceBuffer, mInstanceScratch, pipeline );
                    mShared->mUploadedRevision = mShared->mPreparationRevision;
                }
                mMaterialUpload.Scatter( ctx, info.mMaterialsBuffer, mMaterialScratch, pipeline );
                mSubsurfaceUpload.Scatter( ctx, info.mSubsurfaceKernels, mSubsurfaceScratch, pipeline );
                mDrawInstanceUpload.Scatter( ctx, info.mDrawInstanceBuffer, mDrawInstanceScratch, pipeline );
            } );

        const auto recordsPipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "GeometryPrepareDrawRecords_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "GeometryPrepareDrawRecords_Comp.slang", FGStageType::eCompute ) ) };

        // Resolve stable slots once per draw instance. Vertex shaders then load
        // one direct record instead of chasing view -> draw map -> instance data.
        // This targets the producer dependency chain identified by Nsight:
        // https://docs.nvidia.com/nsight-graphics/UserGuide/shader-profiler.html#instruction-mix
        graph.RegisterPass<GeometryCullModuleInfo>(
            "GeometryPrepareDrawRecords",
            FGPassType::eCompute,
            []( FGNodeBuilder &builder, GeometryCullModuleInfo &data ) {
                builder.UseResource( data.mInstanceBuffer, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                builder.UseResource( data.mDrawInstanceBuffer, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                builder.UseResource( data.mGeometryBuffer, FGPipelineStage::eComputeShader, FGResourceAccess::eWrite );
            },
            [this, recordsPipeline]( CommandContext &ctx, core::Blackboard &b ) {
                if ( mShared->mUploadedRevision != mShared->mPreparationRevision ) {
                    return;
                }
                const auto &data{ b.Get<GeometryCullModuleInfo>() };
                const auto address{ ctx.GetDeviceBufferAddress( data.mGeometryBuffer ) };
                // Camera sorting changes indirect command order, not the packed
                // slot map. Ordinary views share the direct-load records too; debug
                // flags and a disabled wind preview use lazy private storage.
                if ( mUsingSharedDrawRecords && mShared->mPreparedDrawContent == mShared->mContentRevision &&
                     mShared->mPreparedDrawMembership == mShared->mMembershipRevision &&
                     mShared->mPreparedDrawAddress == address &&
                     mShared->mPreparedDrawCount == mDrawInstances.size() ) {
                    mDrawRecordsDirty = false;
                    return;
                }
                mDrawRecordsDirty |= mUsingSharedDrawRecords;
                if ( !mDrawRecordsDirty ) {
                    return;
                }

                const auto count{ core::as<core::u32>( mDrawInstances.size() ) };

                if ( count != 0 ) {
                    struct Parameters {
                        core::u64 mInstances{};
                        core::u64 mDrawInstances{};
                        core::u64 mOutput{};
                        core::u32 mCount{};
                        core::u32 mFoliageWindEnabled{};
                    } parameters{
                        .mInstances = ctx.GetDeviceBufferAddress( data.mInstanceBuffer ),
                        .mDrawInstances = ctx.GetDeviceBufferAddress( data.mDrawInstanceBuffer ),
                        .mOutput = ctx.GetDeviceBufferAddress( data.mGeometryBuffer ),
                        .mCount = count,
                        .mFoliageWindEnabled = mFoliageWindEnabled ? 1u : 0u,
                    };

                    // Mirrored by kDrawRecordGroupSize in the compute entry point.
                    constexpr core::u32 groupSize{ 64 };
                    ctx.BindPipeline( recordsPipeline );
                    ctx.PushConstants( parameters );
                    ctx.Dispatch( ( count + groupSize - 1 ) / groupSize, 1, 1 );
                }

                // The graph orders scatter -> gather -> every raster consumer,
                // including earlier frames still reading the persistent output.
                mDrawRecordsDirty = false;
                if ( mUsingSharedDrawRecords ) {
                    mShared->mPreparedDrawContent = mShared->mContentRevision;
                    mShared->mPreparedDrawMembership = mShared->mMembershipRevision;
                    mShared->mPreparedDrawAddress = address;
                    mShared->mPreparedDrawCount = mDrawInstances.size();
                }
            } );
        graph.SetFrameResourceSetup( "SceneScatterUpload",
            [this]( FGNodeBuilder &builder, core::Blackboard &blackboard ) {
                builder.UseResource( blackboard.Get<GeometryCullModuleInfo>().mInstanceBuffer,
                    FGPipelineStage::eComputeShader, IsSceneUploadRequired() ? FGResourceAccess::eWrite : FGResourceAccess::eRead );
            } );
        graph.SetFrameResourceSetup( "GeometryPrepareDrawRecords",
            [this, &graph]( FGNodeBuilder &builder, core::Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<GeometryCullModuleInfo>() };
                const bool current{ mUsingSharedDrawRecords && !IsSceneUploadRequired() &&
                    mShared->mPreparedDrawContent == mShared->mContentRevision &&
                    mShared->mPreparedDrawMembership == mShared->mMembershipRevision &&
                    mShared->mPreparedDrawAddress == graph.GetBuffer( info.mGeometryBuffer )->GetShaderDeviceAddress() };
                builder.UseResource( info.mGeometryBuffer, FGPipelineStage::eComputeShader,
                    current ? FGResourceAccess::eRead : FGResourceAccess::eWrite );
            } );
    }

    auto GeometryCullModule::RegisterSkinningPass( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<GeometryCullModuleInfo>() };
        info.mSkinningCacheBuffer = graph.ImportBuffer(
            "GeometrySkinningCache",
            [this] {
                return mShared->mDeformation;
            } );

        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "GeometrySkinning_Pipeline" )
            .SetPipelineType( renderer::rhi::PipelineType::eCompute )
            .PushShader( "GeometrySkinning_Comp.slang", FGStageType::eCompute ) ) };

        graph.RegisterPass<GeometryCullModuleInfo>(
            "GeometrySkinning",
            FGPassType::eCompute,
            []( FGNodeBuilder &builder, GeometryCullModuleInfo &data ) {
                builder.UseResource( data.mAttributeBuffer, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                builder.UseResource( data.mSkinningBuffer, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                builder.UseResource( data.mMaterialsBuffer, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                builder.UseResource( data.mSkinningCacheBuffer, FGPipelineStage::eComputeShader, FGResourceAccess::eWrite );
            },
            [this, pipeline]( CommandContext &ctx, core::Blackboard &blackboard ) {
                if ( !mSkinShared || mShared->mUploadedRevision != mShared->mPreparationRevision ) {
                    return;
                }
                mShared->mSkinnedRevision = mShared->mPreparationRevision;
                if ( mShared->mSkinningJobs.empty() ) {
                    return;
                }

                const auto &data{ blackboard.Get<GeometryCullModuleInfo>() };
                struct Parameters {
                    core::u64 mSourcePositions{};
                    core::u64 mSourceNormals{};
                    core::u64 mJoints0{};
                    core::u64 mWeights0{};
                    core::u64 mJoints1{};
                    core::u64 mWeights1{};
                    core::u64 mPalette{};
                    core::u64 mPositions{};
                    core::u64 mNormals{};
                    core::u32 mVertexCount{};
                    core::u32 mHasPalette{};
                    core::u64 mUV0{};
                    core::u64 mUV1{};
                    core::u64 mMaterials{};
                    core::u32 mMaterialIndex{};
                    core::u32 mSampler{};
                };

                const auto palettes{ ctx.GetDeviceBufferAddress( data.mSkinningBuffer ) };

                ctx.BindPipeline( pipeline );

                for ( const auto &job: mShared->mSkinningJobs ) {
                    // Resolve mesh metadata once on the CPU, rather than
                    // chasing the allocation table for every GPU vertex.
                    const auto &streams{ mShared->mGeometryAllocator.Get( job.mGeometryIndex ).mStreamOffsets };
                    const auto base{ ctx.GetDeviceBufferAddress( data.mAttributeBuffer ) };
                    const auto streamAddress{ [&]( MeshStream stream ) -> rhi::DeviceAddress {
                        const auto index{ core::as<core::usize>( stream ) };
                        const auto offset{ streams[index] };
                        if ( index >= core::as<core::usize>( MeshStream::Joints0 ) && offset == 0 ) {
                            return 0;
                        }
                        return base + offset;
                    } };
                    const Parameters parameters{
                        .mSourcePositions = streamAddress( MeshStream::Position ),
                        .mSourceNormals = streamAddress( MeshStream::Normal ),
                        .mJoints0 = streamAddress( MeshStream::Joints0 ),
                        .mWeights0 = streamAddress( MeshStream::Weights0 ),
                        .mJoints1 = streamAddress( MeshStream::Joints1 ),
                        .mWeights1 = streamAddress( MeshStream::Weights1 ),
                        .mPalette = job.mPaletteIndex != 0xffffffffu ? palettes + core::usize{ job.mPaletteIndex } * MKT_SIZEOF( SkinningPalette ) : 0,
                        .mPositions = job.mPositions,
                        .mNormals = job.mNormals,
                        .mVertexCount = job.mVertexCount,
                        .mHasPalette = job.mPaletteIndex != 0xffffffffu ? 1u : 0u,
                        .mUV0 = streamAddress( MeshStream::UV0 ),
                        .mUV1 = streamAddress( MeshStream::UV1 ),
                        .mMaterials = ctx.GetDeviceBufferAddress( data.mMaterialsBuffer ),
                        .mMaterialIndex = job.mMaterialIndex,
                        .mSampler = ctx.PushSampler( data.mMaterialSampler )
                    };

                    ctx.PushConstants( parameters );

                    ctx.Dispatch( ( job.mVertexCount + 127 ) / 128, 1, 1 );
                }
            } );
        graph.SetFrameResourceSetup( "GeometrySkinning",
            [this]( FGNodeBuilder &builder, core::Blackboard &blackboard ) {
                builder.UseResource( blackboard.Get<GeometryCullModuleInfo>().mSkinningCacheBuffer,
                    FGPipelineStage::eComputeShader, IsSkinningRequired() ? FGResourceAccess::eWrite : FGResourceAccess::eRead );
            } );
    }

    auto GeometryCullModule::RetireSkinningSlots() -> void {
        for ( auto it{ mShared->mSkinningSlots.begin() }; it != mShared->mSkinningSlots.end(); ) {
            const auto slot{ it->second };

            if ( mShared->mSkinningStates[slot].mLastSeen != mShared->mPreparationRevision ) {
                mShared->mSkinningStates[slot] = {};
                mShared->mFreeSkinningSlots.push_back( slot );
                it = mShared->mSkinningSlots.erase( it );
            }
            else {
                ++it;
            }
        }
    }

    auto GeometryCullModule::ResolveSkinningPalette( core::u64 animatorID, const asset::MeshNode &mesh, core::RefConst<asset::Model> model ) -> core::i32 {
        const auto *animator{ animation::AnimationSystem::Get()->GetAnimator( animatorID ) };
        const auto &binding{ mesh.GetSkinBinding() };

        if ( !animator || binding.mJoints.empty() || animator->GetJointModelMatrices( binding.mRigIndex ).empty() ) {
            return -1;
        }

        const auto key{ std::make_pair( animatorID, &mesh ) };
        // Existing palettes and new bindings share a single hash-table lookup.
        auto [found, inserted]{ mShared->mSkinningSlots.try_emplace( key, kInvalidSlot ) };

        if ( inserted ) {
            if ( mShared->mFreeSkinningSlots.empty() && mShared->mSkinningStates.size() >= kMaxRenderableEntities ) {
                mShared->mSkinningSlots.erase( found );
                MKT_THROW_RUNTIME_ERROR( "Skinning palette count exceeded the scene renderable capacity." );
            }

            core::u32 slot{};

            if ( !mShared->mFreeSkinningSlots.empty() ) {
                slot = mShared->mFreeSkinningSlots.back();
                mShared->mFreeSkinningSlots.pop_back();
            }
            else {
                slot = static_cast<core::u32>( mShared->mSkinningStates.size() );
                mShared->mSkinningStates.emplace_back();
                mShared->mSkinningInfo.emplace_back();
            }

            mShared->mSkinningStates[slot].mModel = model;
            found->second = slot;
        }

        const auto slot{ found->second };
        auto &state{ mShared->mSkinningStates[slot] };
        const auto revision{ animator->GetPoseRevision( binding.mRigIndex ) };

        if ( !state.mValid || state.mRevision != revision ) {
            ++mShared->mContentRevision;
            const auto &pose{ animator->GetJointModelMatrices( binding.mRigIndex ) };
            auto &palette{ mShared->mSkinningInfo[slot].mBoneTransforms };
            state.mValid = animation::BuildSkinningPalette( binding, { pose.data(), pose.size() }, { palette.data(), palette.size() } );
            state.mRevision = revision;

            if ( state.mValid ) {
                mShared->mDirtySkinningSlots.push_back( slot );
            }
        }

        state.mLastSeen = mShared->mPreparationRevision;
        return state.mValid ? static_cast<core::i32>( slot + 1 ) : -1;
    }

    auto GeometryCullModule::CacheSkinning( MeshGeometryInfo &geometry, const MeshRenderData &mesh, core::u32 geometryIndex ) -> void {
        geometry.mSkinnedPositions = 0;
        geometry.mSkinnedNormals = 0;

        const auto *surface{ mShared->mMaterialStates[geometry.mMaterialIndex].mSurface };
        const bool displaced{ surface && surface->GetHeightMapping().mMode == material::HeightMappingMode::eDisplacement &&
                              !surface->GetTexturePath( material::MapType::eHeight ).IsEmpty() && surface->IsTextureUsed( material::MapType::eHeight ) };
        const bool skinned{ geometry.mSkinningMatricesID > 0 && mesh.IsSkinned() };
        if ( !skinned && !displaced ) {
            return;
        }
        const core::u32 palette{ skinned ? core::as<core::u32>( geometry.mSkinningMatricesID - 1 ) : 0xffffffffu };
        const auto key{ std::make_pair( geometryIndex, ( core::u64{ palette } << 32 ) | ( displaced ? geometry.mMaterialIndex + 1u : 0u ) ) };
        auto found{ mShared->mSkinningJobIndices.find( key ) };

        if ( found == mShared->mSkinningJobIndices.end() ) {
            const core::usize streamBytes{ core::usize{ mesh.GetVertexCount() } * sizeof( core::float4 ) };
            constexpr core::usize capacity{ core::usize{ kSkinningCacheSizeMB } * 1024 * 1024 };

            if ( streamBytes > ( capacity - mShared->mSkinningCacheBytes ) / 2 ) {
                if ( displaced ) {
                    MKT_THROW_RUNTIME_ERROR( "Displaced geometry exceeds the shared deformation cache capacity." );
                }
                if ( !mShared->mWarnedSkinningCacheCapacity ) {
                    MKT_CORE_LOGGER_WARN( "Compute skinning cache capacity reached ({} MiB). Remaining meshes use vertex skinning.", kSkinningCacheSizeMB );
                    mShared->mWarnedSkinningCacheCapacity = true;
                }

                return;
            }

            const auto jobIndex{ core::as<core::u32>( mShared->mSkinningJobs.size() ) };
            mShared->mSkinningJobs.push_back( {
                .mGeometryIndex = geometryIndex,
                .mPaletteIndex = palette,
                .mMaterialIndex = geometry.mMaterialIndex,
                .mVertexCount = mesh.GetVertexCount(),
                .mPositions = mShared->mSkinningCacheAddress + mShared->mSkinningCacheBytes,
                .mNormals = mShared->mSkinningCacheAddress + mShared->mSkinningCacheBytes + streamBytes } );

            mShared->mSkinningCacheBytes += streamBytes * 2;
            found = mShared->mSkinningJobIndices.emplace( key, jobIndex ).first;
        }

        const auto &job{ mShared->mSkinningJobs[found->second] };
        geometry.mSkinnedPositions = job.mPositions;
        geometry.mSkinnedNormals = job.mNormals;
    }

    auto GeometryCullModule::PrepareSkinningData( FGResourcePreparationContext &context, core::Blackboard &b ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        const auto cacheAddress{ mShared->mSkinningCacheAddress };

        RetireSkinningSlots();
        const auto &info{ b.Get<GeometryCullModuleInfo>() };

        if ( context.EnsureBufferCapacity( info.mSkinningBuffer, mShared->mSkinningInfo.size() * MKT_SIZEOF( SkinningPalette ) ) ) {
            mShared->mDirtySkinningSlots.clear();

            for ( core::u32 slot{}; slot < mShared->mSkinningInfo.size(); ++slot ) {
                mShared->mDirtySkinningSlots.push_back( slot );
            }
        }

        if ( context.EnsureBufferCapacity( info.mSkinningCacheBuffer, mShared->mSkinningCacheBytes ) ) {
            const auto address{ context.GetDeviceBufferAddress( info.mSkinningCacheBuffer ) };

            for ( auto &job: mShared->mSkinningJobs ) {
                job.mPositions = address + ( job.mPositions - mShared->mSkinningCacheAddress );
                job.mNormals = address + ( job.mNormals - mShared->mSkinningCacheAddress );
            }

            mShared->mSkinningCacheAddress = address;
        }

        const auto address{ mShared->mSkinningCacheAddress };

        if ( address != cacheAddress ) {
            for ( core::u32 slot{}; slot < mShared->mInstanceStates.size(); ++slot ) {
                auto &geometry{ mShared->mGeometryList[slot] };

                if ( mShared->mInstanceStates[slot].mLastSeen == mShared->mPreparationRevision && geometry.mSkinnedPositions ) {
                    geometry.mSkinnedPositions = address + ( geometry.mSkinnedPositions - cacheAddress );
                    geometry.mSkinnedNormals = address + ( geometry.mSkinnedNormals - cacheAddress );
                    mShared->mInstanceUpload.MarkDirty( slot );
                    ++mShared->mContentRevision;
                }
            }
        }
    }

    auto GeometryCullModule::UploadSkinningData( CommandContext &context, core::Blackboard &b ) -> void {
        MKT_BEGIN_PROFILER();

        const auto &info{ b.Get<GeometryCullModuleInfo>() };
        eastl::sort( mShared->mDirtySkinningSlots.begin(), mShared->mDirtySkinningSlots.end() );

        // Transfer only changed contiguous ranges into the graph's persistent
        // buffer. Its write/read history orders slot reuse after earlier GPU readers;
        // CPU retirement never overwrites host memory still consumed by the GPU.
        for ( core::usize first{}; first < mShared->mDirtySkinningSlots.size(); ) {
            const auto slot{ mShared->mDirtySkinningSlots[first] };
            core::usize count{ 1 };

            while ( first + count < mShared->mDirtySkinningSlots.size() && mShared->mDirtySkinningSlots[first + count] == slot + count ) {
                ++count;
            }

            context.Copy( info.mSkinningBuffer, core::usize{ slot } * sizeof( SkinningPalette ),
                mShared->mSkinningInfo.data() + slot, count * sizeof( SkinningPalette ) );
            first += count;
        }

        mShared->mDirtySkinningSlots.clear();
    }

    static auto GetGeometryGroupCountOffset( core::usize drawCount ) -> core::usize {
        const core::usize bytes{ drawCount * sizeof( DrawIndexedIndirectCommand ) };
        return ( bytes + kGeometryGroupCountAlignment - 1 ) & ~( kGeometryGroupCountAlignment - 1 );
    }

    auto GeometryCullModule::SetOcclusionCullingEnabled( bool enabled ) -> void {
        if ( mOcclusionCullingEnabled != enabled ) {
            mOcclusionCullingEnabled = enabled;
            mOcclusionHistoryReady = false;
            mCommandsDirty = true;
        }
    }

    auto GeometryCullModule::RegisterFrustumCullPass( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        auto &info{ graph.GetOrCreate<GeometryCullModuleInfo>() };
        auto indirectCommandsDesc{ FGBufferDescription{}
            .SetName( "GeometryIndirectCommands_Buffer" )
            .SetUsage( renderer::rhi::BufferUsageFlagsBits::Structured |
                           renderer::rhi::BufferUsageFlagsBits::IndirectDraw |
                           renderer::rhi::BufferUsageFlagsBits::CopySource |
                           renderer::rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( 65536 )
            .SetHeapType( renderer::rhi::HeapType::eDeviceLocal ) };
        info.mIndirectBuffer = graph.Create( indirectCommandsDesc );

        // Capability discovery reports hardware support even when the device request
        // disables the feature. Match enablement before producing GPU-counted draws.
        const auto *device{ RenderSystem::Get()->GetGpuDevice() };
        mUseIndirectCount = device->IsFeatureRequested( rhi::GpuFeatureSupportFlagsBits::DrawIndirectCount ) &&
                            device->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::DrawIndirectCount );

        if ( mUseIndirectCount ) {
            auto compactDescription{ indirectCommandsDesc };
            compactDescription.SetName( "GeometryVisibleCommands" );
            info.mCompactedIndirectBuffer = graph.Create( compactDescription );
            info.mIndirectCountBuffer = graph.Create( FGBufferDescription{}
                .SetName( "GeometryVisibleCounts" )
                .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::IndirectDraw )
                .SetSizeBytes( kGeometryDrawCountEntries * sizeof( core::u32 ) ) );
            info.mDrawGroupOffsets = graph.Create( FGBufferDescription{}
                .SetName( "GeometryDrawGroupOffsets" )
                .SetUsage( rhi::BufferUsageFlagsBits::Structured )
                .SetSizeBytes( 65536 ) );
        }

        if ( mOcclusionCullingEnabled ) {
            indirectCommandsDesc.SetName( "GeometryFrustumCommands" );
            info.mFrustumIndirectBuffer = graph.Create( indirectCommandsDesc );

            indirectCommandsDesc.SetName( "GeometryOcclusionSeedCommands" );
            info.mOcclusionSeedIndirectBuffer = graph.Create( indirectCommandsDesc );

            indirectCommandsDesc.SetName( "GeometryOcclusionRecoveryCommands" );
            info.mOcclusionRecoveryIndirectBuffer = graph.Create( indirectCommandsDesc );

            info.mOcclusionVisibilityBuffer = graph.Create( FGBufferDescription{}
                .SetName( "GeometryOcclusionVisibility" )
                .SetUsage( rhi::BufferUsageFlagsBits::Structured )
                .SetSizeBytes( 65536 ) );
        }

        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "GeometryFrustumCull_Pipeline" )
            .SetPipelineType( renderer::rhi::PipelineType::eCompute )
            .PushShader( "GeometryFrustumCull_Comp.slang", FGStageType::eCompute ) ) };

        graph.RegisterPass<GeometryCullModuleInfo>(
            "GeometryFrustumCull",
            FGPassType::eCompute,
            []( FGNodeBuilder &builder, GeometryCullModuleInfo &data ) {
                builder.UseResource( data.mUnculledIndirectBuffer, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                builder.UseResource( data.mDrawBoundsBuffer, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );

                const auto output{ data.mFrustumIndirectBuffer.mHandle ? data.mFrustumIndirectBuffer : data.mIndirectBuffer };

                builder.UseResource( output, FGPipelineStage::eComputeShader, FGResourceAccess::eWrite );
            },

            [this, pipeline]( CommandContext &ctx, core::Blackboard &blackboard ) {
                const auto drawCount{ core::as<core::u32>( mIndirectCmds.size() ) };

                if ( !mCamera || drawCount == 0 ) {
                    return;
                }

                const auto &data{ blackboard.Get<GeometryCullModuleInfo>() };
                const auto rows{ glm::transpose( mCamera->GetViewProjection() ) };
                struct Parameters {
                    eastl::array<core::float4, 6> mPlanes{};
                    core::u64 mSource{};
                    core::u64 mBounds{};
                    core::u64 mOutput{};
                    core::u32 mCount{};

                    // Low bits hold the opaque boundary; high bits select culling
                    // and count generation without growing the existing push range.
                    core::u32 mOptions{};
                } parameters{
                    .mPlanes = {
                        rows[3] + rows[0],
                        rows[3] - rows[0],
                        rows[3] + rows[1],
                        rows[3] - rows[1],
                        rows[2], rows[3] - rows[2]
                    },
                    .mSource = ctx.GetDeviceBufferAddress( data.mUnculledIndirectBuffer ),
                    .mBounds = ctx.GetDeviceBufferAddress( data.mDrawBoundsBuffer ),
                    .mOutput = ctx.GetDeviceBufferAddress( mOcclusionCullingEnabled ? data.mFrustumIndirectBuffer : data.mIndirectBuffer ),
                    .mCount = drawCount,
                    .mOptions = mOpaqueDrawCount | ( mFrustumCullingEnabled ? kGeometryCullEnabledBit : 0u ) |
                        ( mUseIndirectCount && !mOcclusionCullingEnabled ? kGeometryIndirectCountBit : 0u )
                };

                ctx.BindPipeline( pipeline );
                ctx.PushConstants( parameters );
                ctx.Dispatch( ( drawCount + kGeometryCullGroupSize - 1 ) / kGeometryCullGroupSize, 1, 1 );
            } );
        if ( mOcclusionCullingEnabled ) {
            const auto seedPipeline{ graph.Create( FGPipelineDescription{}
                .SetName( "GeometryOcclusionSeed_Pipeline" )
                .SetPipelineType( rhi::PipelineType::eCompute )
                .PushShader( "GeometryOcclusionSeed_Comp.slang", FGStageType::eCompute ) ) };
            graph.RegisterPass<GeometryCullModuleInfo>(
                "GeometryOcclusionSeed",
                FGPassType::eCompute,
                []( FGNodeBuilder &builder, GeometryCullModuleInfo &data ) {
                    builder.UseResource( data.mFrustumIndirectBuffer, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                    builder.UseResource( data.mOcclusionVisibilityBuffer, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                    builder.UseResource( data.mOcclusionSeedIndirectBuffer, FGPipelineStage::eComputeShader, FGResourceAccess::eWrite );
                },
                [this, seedPipeline]( CommandContext &ctx, core::Blackboard &b ) {
                    const auto count{ core::as<core::u32>( mIndirectCmds.size() ) };
                    if ( !mCamera || count == 0 ) {
                        return;
                    }

                    const auto &data{ b.Get<GeometryCullModuleInfo>() };
                    struct Parameters {
                        core::u64 mSource{};
                        core::u64 mHistory{};
                        core::u64 mOutput{};
                        core::u32 mCount{};
                        core::u32 mOpaqueCount{};
                        core::u32 mHistoryReady{};
                    } parameters{
                        .mSource = ctx.GetDeviceBufferAddress( data.mFrustumIndirectBuffer ),
                        .mHistory = ctx.GetDeviceBufferAddress( data.mOcclusionVisibilityBuffer ),
                        .mOutput = ctx.GetDeviceBufferAddress( data.mOcclusionSeedIndirectBuffer ),
                        .mCount = count,
                        .mOpaqueCount = mOpaqueDrawCount,
                        .mHistoryReady = mOcclusionHistoryReady && !mCullingDebugCamera ? 1u : 0u,
                    };
                    ctx.BindPipeline( seedPipeline );
                    ctx.PushConstants( parameters );
                    ctx.Dispatch( ( count + kGeometryCullGroupSize - 1 ) / kGeometryCullGroupSize, 1, 1 );
                } );
        }
        else {
            RegisterDrawCompactionPasses( graph );
        }
    }

    auto GeometryCullModule::RegisterDrawCompactionPasses( FrameGraph &graph ) -> void {
        if ( !mUseIndirectCount ) {
            return;
        }

        const auto prefixPipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "GeometryDrawPrefix_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "GeometryDrawPrefix_Comp.slang", FGStageType::eCompute ) ) };

        const auto compactPipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "GeometryDrawCompact_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "GeometryDrawCompact_Comp.slang", FGStageType::eCompute ) ) };

        // A prefix over small per-workgroup counts gives stable global offsets.
        // Atomic append alone would shuffle transparent draws between groups.
        graph.RegisterPass<GeometryCullModuleInfo>(
            "GeometryDrawPrefix",
            FGPassType::eCompute,
            []( FGNodeBuilder &builder, GeometryCullModuleInfo &data ) {
                builder.UseResource( data.mIndirectBuffer, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                builder.UseResource( data.mDrawGroupOffsets, FGPipelineStage::eComputeShader, FGResourceAccess::eWrite );
                builder.UseResource( data.mIndirectCountBuffer, FGPipelineStage::eComputeShader, FGResourceAccess::eWrite );
            },
            [this, prefixPipeline]( CommandContext &ctx, core::Blackboard &b ) {
                const auto &data{ b.Get<GeometryCullModuleInfo>() };
                struct Parameters {
                    core::u64 mCommands{};
                    core::u64 mOffsets{};
                    core::u64 mCounts{};
                    core::u32 mCount{};
                } parameters{
                    .mCommands = ctx.GetDeviceBufferAddress( data.mIndirectBuffer ),
                    .mOffsets = ctx.GetDeviceBufferAddress( data.mDrawGroupOffsets ),
                    .mCounts = ctx.GetDeviceBufferAddress( data.mIndirectCountBuffer ),
                    .mCount = mCamera ? core::as<core::u32>( mIndirectCmds.size() ) : 0u,
                };
                ctx.BindPipeline( prefixPipeline );
                ctx.PushConstants( parameters );

                // Run even for an empty scene so counts never retain old draws.
                ctx.Dispatch( 1, 1, 1 );
            } );

        graph.RegisterPass<GeometryCullModuleInfo>(
            "GeometryDrawCompact",
            FGPassType::eCompute,
            []( FGNodeBuilder &builder, GeometryCullModuleInfo &data ) {
                builder.UseResource( data.mIndirectBuffer, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                builder.UseResource( data.mDrawGroupOffsets, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                builder.UseResource( data.mIndirectCountBuffer, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                builder.UseResource( data.mCompactedIndirectBuffer, FGPipelineStage::eComputeShader, FGResourceAccess::eWrite );
            },
            [this, compactPipeline]( CommandContext &ctx, core::Blackboard &b ) {
                const auto count{ core::as<core::u32>( mIndirectCmds.size() ) };

                if ( !mCamera || count == 0 ) {
                    return;
                }

                const auto &data{ b.Get<GeometryCullModuleInfo>() };
                struct Parameters {
                    core::u64 mCommands{};
                    core::u64 mOffsets{};
                    core::u64 mCounts{};
                    core::u64 mOutput{};
                    core::u32 mCount{};
                    core::u32 mOpaqueCount{};
                } parameters{
                    .mCommands = ctx.GetDeviceBufferAddress( data.mIndirectBuffer ),
                    .mOffsets = ctx.GetDeviceBufferAddress( data.mDrawGroupOffsets ),
                    .mCounts = ctx.GetDeviceBufferAddress( data.mIndirectCountBuffer ),
                    .mOutput = ctx.GetDeviceBufferAddress( data.mCompactedIndirectBuffer ),
                    .mCount = count,
                    .mOpaqueCount = mOpaqueDrawCount,
                };
                ctx.BindPipeline( compactPipeline );
                ctx.PushConstants( parameters );
                ctx.Dispatch( ( count + kGeometryCullGroupSize - 1 ) / kGeometryCullGroupSize, 1, 1 );
            } );
    }

    auto GeometryCullModule::RegisterOcclusionCullPass( FrameGraph &graph, rhi::RenderResolution resolution ) -> void {
        if ( !mOcclusionCullingEnabled ) {
            return;
        }

        auto &info{ graph.GetOrCreate<GeometryCullModuleInfo>() };
        const auto dimensions{ rhi::InferDimensions( resolution ) };
        const core::uint2 size{ dimensions.first, dimensions.second };

        // Two-phase culling: predict an occluder set, build CURRENT depth, retest
        // candidates and recover newly visible depth before shading. Prior visibility
        // only predicts seed draws; it never decides this frame's final visibility.
        // This trades the reference's previous-depth first test/reject list for a small
        // persistent visibility buffer and one current-depth test of every candidate.
        // https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/raster_twopass_culling.md
        // https://www.advances.realtimerendering.com/s2015/aaltonenhaar_siggraph2015_combined_final_footer_220dpi.pdf#page=50
        // Test seeds too: otherwise the cold-start 'draw everything' prediction could
        // never discard an object that subsequently becomes hidden.
        struct OcclusionFrame {
            core::float4x4 mViewProjection{ 1.0f };
            core::uint2 mDimensions{};
            core::u32 mLevelCount{};
            core::u32 mEnabled{};
            eastl::array<core::u32, kGeometryHiZMaxLevels> mLevels{};
        };

        info.mOcclusionFrameBuffer = graph.Create( FGBufferDescription{}
            .SetName( "GeometryOcclusionFrame" )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( sizeof( OcclusionFrame ) ) );

        const auto buildPipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "GeometryHiZBuild_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "GeometryHiZBuild_Comp.slang", FGStageType::eCompute ) ) };
        auto sourceSize{ size };
        auto levelSize{ size };
        for ( core::u32 level{}; level < kGeometryHiZMaxLevels; ++level ) {
            // Separate graph textures make every reduction dependency explicit and
            // avoid pretending a whole-texture UAV is an individual mip view.
            info.mHiZLevels[level] = graph.Create( FGTextureDescription{}
                .SetName( string::Format( "GeometryHiZ_Level{}", level ) )
                .SetWidth( levelSize.x )
                .SetHeight( levelSize.y )
                .SetFormat( rhi::Format::eR32_FLOAT )
                .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess ) );
            const auto sourceTexture{ level == 0 ? graph.GetOrCreate<PrepassModuleInfo>().mPrepassDepthTarget : info.mHiZLevels[level - 1] };
            const auto targetTexture{ info.mHiZLevels[level] };
            graph.RegisterPass(
                string::Format( "GeometryHiZ_Build{}", level ),
                FGPassType::eCompute,
                [sourceTexture, targetTexture]( FGNodeBuilder &builder, core::Blackboard & ) {
                    builder.UseResource( sourceTexture, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                    builder.UseResource( targetTexture, FGPipelineStage::eComputeShader, FGResourceAccess::eWrite );
                },
                [buildPipeline, sourceTexture, targetTexture, sourceSize, levelSize, level]( CommandContext &ctx, core::Blackboard & ) {
                    struct Parameters {
                        core::u32 mSource{};
                        core::u32 mTarget{};
                        core::uint2 mSourceSize{};
                        core::uint2 mTargetSize{};
                        core::u32 mCopy{};
                    } parameters{
                        .mSource = ctx.PushSRV( sourceTexture ),
                        .mTarget = ctx.PushUAV( targetTexture ),
                        .mSourceSize = sourceSize,
                        .mTargetSize = levelSize,
                        .mCopy = level == 0 ? 1u : 0u,
                    };
                    ctx.BindPipeline( buildPipeline );
                    ctx.PushConstants( parameters );
                    ctx.Dispatch( ( levelSize.x + kGeometryHiZBuildGroupSize - 1 ) / kGeometryHiZBuildGroupSize,
                        ( levelSize.y + kGeometryHiZBuildGroupSize - 1 ) / kGeometryHiZBuildGroupSize, 1 );
                } );
            info.mHiZLevelCount = level + 1;

            if ( levelSize.x == 1 && levelSize.y == 1 ) {
                break;
            }

            sourceSize = levelSize;
            levelSize = ( levelSize + 1u ) / 2u;
        }

        graph.RegisterPass<GeometryCullModuleInfo>(
            "GeometryOcclusionFrame_Upload",
            FGPassType::eTransfer,
            []( FGNodeBuilder &builder, GeometryCullModuleInfo &data ) {
                builder.UseResource( data.mOcclusionFrameBuffer, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
            },
            [this, size]( CommandContext &ctx, core::Blackboard &b ) {
                const auto &data{ b.Get<GeometryCullModuleInfo>() };
                OcclusionFrame frame{
                    .mViewProjection = mCamera ? mCamera->GetViewProjection() : core::float4x4{ 1.0f },
                    .mDimensions = size,
                    .mLevelCount = data.mHiZLevelCount,

                    // A debug culling camera can differ from the depth camera.
                    // Bypass occlusion rather than testing mismatched projections.
                    .mEnabled = mCamera && !mCullingDebugCamera ? 1u : 0u,
                };

                for ( core::u32 level{}; level < data.mHiZLevelCount; ++level ) {
                    frame.mLevels[level] = ctx.PushSRV( data.mHiZLevels[level] );
                }

                ctx.Copy( data.mOcclusionFrameBuffer, 0, &frame, sizeof( frame ) );
            } );

        const auto cullPipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "GeometryOcclusionCull_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "GeometryOcclusionCull_Comp.slang", FGStageType::eCompute ) ) };

        graph.RegisterPass<GeometryCullModuleInfo>(
            "GeometryOcclusionCull",
            FGPassType::eCompute,
            []( FGNodeBuilder &builder, GeometryCullModuleInfo &data ) {
                builder.UseResource( data.mOcclusionFrameBuffer, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                builder.UseResource( data.mFrustumIndirectBuffer, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                builder.UseResource( data.mOcclusionSeedIndirectBuffer, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                builder.UseResource( data.mDrawBoundsBuffer, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );

                for ( core::u32 level{}; level < data.mHiZLevelCount; ++level ) {
                    builder.UseResource( data.mHiZLevels[level], FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                }

                builder.UseResource( data.mIndirectBuffer, FGPipelineStage::eComputeShader, FGResourceAccess::eWrite );
                builder.UseResource( data.mOcclusionRecoveryIndirectBuffer, FGPipelineStage::eComputeShader, FGResourceAccess::eWrite );
                builder.UseResource( data.mOcclusionVisibilityBuffer, FGPipelineStage::eComputeShader, FGResourceAccess::eWrite );
            },
            [this, cullPipeline]( CommandContext &ctx, core::Blackboard &b ) {
                const auto count{ core::as<core::u32>( mIndirectCmds.size() ) };
                if ( !mCamera || count == 0 ) {
                    mOcclusionHistoryReady = false;
                    return;
                }

                const auto &data{ b.Get<GeometryCullModuleInfo>() };
                struct Parameters {
                    core::u64 mFrame{};
                    core::u64 mSource{};
                    core::u64 mSeeds{};
                    core::u64 mBounds{};
                    core::u64 mOutput{};
                    core::u64 mRecovery{};
                    core::u64 mHistory{};
                    core::u32 mCount{};
                    core::u32 mOpaqueCount{};
                    core::u32 mCountEnabled{};
                } parameters{
                    .mFrame = ctx.GetDeviceBufferAddress( data.mOcclusionFrameBuffer ),
                    .mSource = ctx.GetDeviceBufferAddress( data.mFrustumIndirectBuffer ),
                    .mSeeds = ctx.GetDeviceBufferAddress( data.mOcclusionSeedIndirectBuffer ),
                    .mBounds = ctx.GetDeviceBufferAddress( data.mDrawBoundsBuffer ),
                    .mOutput = ctx.GetDeviceBufferAddress( data.mIndirectBuffer ),
                    .mRecovery = ctx.GetDeviceBufferAddress( data.mOcclusionRecoveryIndirectBuffer ),
                    .mHistory = ctx.GetDeviceBufferAddress( data.mOcclusionVisibilityBuffer ),
                    .mCount = count,
                    .mOpaqueCount = mOpaqueDrawCount,
                    .mCountEnabled = mUseIndirectCount ? 1u : 0u,
                };

                ctx.BindPipeline( cullPipeline );
                ctx.PushConstants( parameters );
                ctx.Dispatch( ( count + kGeometryCullGroupSize - 1 ) / kGeometryCullGroupSize, 1, 1 );

                // Callbacks record in graph order. Seed has already consumed the old
                // flags; queue order preserves this GPU-written history for next frame.
                mOcclusionHistoryReady = true;
            } );

        auto &meshGeometry{ graph.GetOrCreate<GeometryCullModuleInfo>() };
        if ( meshGeometry.mUseMeshShaders ) {
            RegisterGeometryMeshDraws( graph, "GeometryMesh_Recovery", *this,
                meshGeometry.mRecoveryMeshDraws, meshGeometry.mOcclusionRecoveryIndirectBuffer,
                []( core::Blackboard &blackboard ) -> GeometryMeshDrawStream & {
                    return blackboard.Get<GeometryCullModuleInfo>().mRecoveryMeshDraws;
                },
                [this]() {
                    return GetMeshDrawCommands();
                } );
        }

        graph.RegisterPass(
            "GeometryOcclusionRecoverDepth",
            FGPassType::eGraphics,
            []( FGNodeBuilder &builder, core::Blackboard &b ) {
                const auto &depth{ b.Get<PrepassModuleInfo>() };
                const auto &camera{ b.Get<CameraModuleInfo>() };
                const auto &geometry{ b.Get<GeometryCullModuleInfo>() };

                builder.UseResource( depth.mPrepassDepthTarget, FGPipelineStage::eDepthTarget, FGResourceAccess::eWrite );
                builder.UseResource( depth.mDepthPrepassColorTarget, FGPipelineStage::eRenderTarget, FGResourceAccess::eWrite );
                builder.UseResource( camera.mCameraData, geometry.mUseMeshShaders ? FGPipelineStage::eMeshShader : FGPipelineStage::eVertexShader, FGResourceAccess::eRead );
                builder.UseResource( geometry.mGeometryBuffer, geometry.mUseMeshShaders ? FGPipelineStage::eMeshShader : FGPipelineStage::eVertexShader, FGResourceAccess::eRead );
                builder.UseResource( geometry.mSkinningBuffer, geometry.mUseMeshShaders ? FGPipelineStage::eMeshShader : FGPipelineStage::eVertexShader, FGResourceAccess::eRead );
                builder.UseResource( geometry.mSkinningCacheBuffer, geometry.mUseMeshShaders ? FGPipelineStage::eMeshShader : FGPipelineStage::eVertexShader, FGResourceAccess::eRead );
                builder.UseResource( geometry.mAttributeBuffer, geometry.mUseMeshShaders ? FGPipelineStage::eMeshShader : FGPipelineStage::eVertexShader, FGResourceAccess::eRead );
                builder.UseResource( geometry.mMaterialsBuffer, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                builder.UseResource( geometry.mIndexBuffer, FGPipelineStage::eIndexBuffer, FGResourceAccess::eRead );
                if ( geometry.mUseMeshShaders ) {
                    UseGeometryMeshDraws( builder, geometry, geometry.mRecoveryMeshDraws, geometry.mOcclusionRecoveryIndirectBuffer );
                }
                builder.UseResource( geometry.mOcclusionRecoveryIndirectBuffer, FGPipelineStage::eIndirectArgument, FGResourceAccess::eRead );
            },
            [this, size]( CommandContext &ctx, core::Blackboard &b ) {
                const auto &depth{ b.Get<PrepassModuleInfo>() };
                const auto &camera{ b.Get<CameraModuleInfo>() };
                const auto &geometry{ b.Get<GeometryCullModuleInfo>() };

                // Reuse the depth shader, including alpha/sidedness, skinning and
                // wind, so the occlusion test and final depth agree on coverage.
                struct Parameters {
                    core::u64 mGeometry{};
                    core::u64 mSkinning{};
                    core::u64 mAttributes{};
                    core::u64 mCamera{};
                    core::u64 mMaterials{};
                    core::u32 mSampler{};
                } parameters{
                    .mGeometry = ctx.GetDeviceBufferAddress( geometry.mGeometryBuffer ),
                    .mSkinning = ctx.GetDeviceBufferAddress( geometry.mSkinningBuffer ),
                    .mAttributes = ctx.GetDeviceBufferAddress( geometry.mAttributeBuffer ),
                    .mCamera = ctx.GetDeviceBufferAddress( camera.mCameraData ),
                    .mMaterials = ctx.GetDeviceBufferAddress( geometry.mMaterialsBuffer ),
                    .mSampler = ctx.PushSampler( geometry.mMaterialSampler ),
                };

                ctx.PushConstants( parameters );
                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ core::as<core::i32>( size.x ), core::as<core::i32>( size.y ) } )
                    .AddDepthTarget( depth.mPrepassDepthTarget, rhi::LoadOp::eLoad )
                    .AddRenderTarget( depth.mDepthPrepassColorTarget, rhi::kColorBlack, rhi::LoadOp::eLoad ) );

                ctx.SetViewportState( rhi::ViewportState{}
                    .AddViewportAndScissorRect( rhi::Viewport{ core::as<core::f32>( size.x ), core::as<core::f32>( size.y ) } ) );

                ctx.BindPipeline( depth.mDepthPrepassPipeline );

                // Recovery retains the original command/instance IDs and must not
                // use the final compacted stream that follows current-frame visibility.
                if ( geometry.mUseMeshShaders ) {
                    const auto &stream{ geometry.mRecoveryMeshDraws };
                    const auto records{ ctx.GetDeviceBufferAddress( stream.mBuffer ) };
                    auto boundPipeline{ depth.mDepthPrepassPipeline };
                    for ( core::u32 record{}; record < stream.mRecords.size(); ++record ) {
                        const auto &draw{ stream.mRecords[record] };
                        const auto selectedPipeline{ ( draw.mFlags & kGeometryMeshOrderedBit ) != 0 || draw.mCullingMode != core::as<core::u32>( MeshletCullingMode::eTask ) ?
                            depth.mOrderedDepthPrepassPipeline : depth.mDepthPrepassPipeline };
                        if ( selectedPipeline.mHandle != boundPipeline.mHandle ) {
                            ctx.BindPipeline( selectedPipeline );
                            boundPipeline = selectedPipeline;
                        }
                        const auto offset{ record * sizeof( GeometryMeshDrawRecord ) };
                        parameters.mGeometry = records + offset;
                        ctx.PushConstants( parameters );
                        ctx.DispatchMeshIndirect( stream.mBuffer, core::as<core::u32>( offset ) );
                    }
                }
                else {
                    ctx.DrawIndexedIndirect( DrawIndexedIndirectState{}
                        .SetIndexBuffer( geometry.mIndexBuffer )
                        .SetBuffer( geometry.mOcclusionRecoveryIndirectBuffer )
                        .SetDrawCount( geometry.mDrawCount ) );
                }

                ctx.EndRender();
            } );

        // Consumers read the final visibility union. Stable compaction preserves
        // transparent back-to-front order and the original firstInstance values.
        RegisterDrawCompactionPasses( graph );
    }

    auto GeometryCullModule::FindInstance( entt::entity entity ) const -> core::u32 {
        const auto index{ entt::to_entity( entity ) };

        if ( index < mShared->mInstanceSlots.size() ) {
            const auto slot{ mShared->mInstanceSlots[index] };

            if ( slot != kInvalidSlot && mShared->mInstanceStates[slot].mEntity == entity ) {
                return slot;
            }
        }

        return kInvalidSlot;
    }

    auto GeometryCullModule::ResolveInstance( entt::entity entity ) -> core::u32 {
        if ( const auto slot{ FindInstance( entity ) }; slot != kInvalidSlot ) {
            mShared->mInstanceStates[slot].mLastSeen = mShared->mPreparationRevision;
            return slot;
        }

        // entt::to_entity(entity) extracts the entity index, removing its
        // generation/version bits. Despite its name, it returns an integer.
        // For example, after entity index 42, generation 1 is destroyed, EnTT may create index 42, generation 2.
        // The tradeoff is memory as this lookup array grows to the highest encountered entity index, rather than
        // just the number of renderable entities.
        const auto index{ entt::to_entity( entity ) };

        if ( index >= mShared->mInstanceSlots.size() ) {
            mShared->mInstanceSlots.resize( core::usize{ index } + 1, kInvalidSlot );
        }

        core::u32 slot{ mShared->mInstanceSlots[index] };

        // A recycled entity index can reuse its old GPU slot immediately. Reset
        // every cached association, even if its new generation uses the same mesh.
        if ( slot == kInvalidSlot ) {
            if ( !mShared->mFreeInstances.empty() ) {
                slot = mShared->mFreeInstances.back();
                mShared->mFreeInstances.pop_back();
            }
            else {
                slot = core::as<core::u32>( mShared->mInstanceStates.size() );

                if ( slot >= kMaxRenderableEntities ) {
                    MKT_THROW_RUNTIME_ERROR( "Persistent instance table capacity exceeded." );
                }

                mShared->mInstanceStates.emplace_back();
                mShared->mGeometryList.emplace_back();
            }
        }

        mShared->mInstanceStates[slot] = { .mEntity = entity, .mLastSeen = mShared->mPreparationRevision };
        mShared->mGeometryList[slot] = {};
        mShared->mInstanceSlots[index] = slot;
        return slot;
    }

    auto GeometryCullModule::UpdateStreamOffsets( core::u32 slot ) -> void {
        // The CPU retains mesh identity for allocation/reuse; vertex shaders need
        // only base + byte offset + vertex stride. This removes the dependent
        // instance -> allocation table -> attribute read from every geometry pass.
        // Order matches MeshStream and MeshRenderData's packed upload streams.
        static constexpr eastl::array<core::u32 MeshGeometryInfo::*, kMeshStreamCount> members{
            &MeshGeometryInfo::mPositionOffset,
            &MeshGeometryInfo::mNormalOffset,
            &MeshGeometryInfo::mColorOffset,
            &MeshGeometryInfo::mUv0Offset,
            &MeshGeometryInfo::mUv1Offset,
            &MeshGeometryInfo::mJoints0Offset,
            &MeshGeometryInfo::mWeights0Offset,
            &MeshGeometryInfo::mJoints1Offset,
            &MeshGeometryInfo::mWeights1Offset
        };

        bool changed{};
        auto &geometry{ mShared->mGeometryList[slot] };
        const auto &offsets{ mShared->mGeometryAllocator.Get( mShared->mInstanceStates[slot].mGeometryIndex ).mStreamOffsets };

        for ( core::usize stream{}; stream < kMeshStreamCount; ++stream ) {
            auto &offset{ geometry.*members[stream] };
            changed |= offset != offsets[stream];
            offset = offsets[stream];
        }

        if ( changed ) {
            mShared->mInstanceUpload.MarkDirty( slot );
            ++mShared->mContentRevision;
        }
    }

    auto GeometryCullModule::ResolveMesh( core::u32 instanceSlot, const MeshRenderDataHandle &mesh ) -> void {
        auto &instance{ mShared->mInstanceStates[instanceSlot] };

        if ( instance.mMesh == mesh.GetPtr() ) {
            mShared->mGeometryAllocator.Touch( instance.mGeometryIndex, mShared->mPreparationRevision );
            return;
        }

        const auto &allocation{ mShared->mGeometryAllocator.GetOrAllocate( mesh ) };
        const core::u32 index{ allocation.mAllocationIndex };
        mShared->mGeometryAllocator.Touch( index, mShared->mPreparationRevision );

        if ( index >= mShared->mMeshBatchInfos.size() ) {
            mShared->mMeshBatchInfos.resize( core::usize{ index } + 1 );
        }

        auto &batch{ mShared->mMeshBatchInfos[index] };
        batch.mGeometryIndex = index;
        instance.mMesh = mesh.GetPtr();
        instance.mGeometryIndex = index;
        instance.mUploaded = false;
        mShared->mMembershipDirty = true;
    }

    auto GeometryCullModule::ResolveMaterial( const material::MaterialHandle &source, core::u32 cachedSlot ) -> core::u32 {
        if ( cachedSlot < mShared->mMaterialStates.size() && mShared->mMaterialStates[cachedSlot].mSource == source ) {
            if ( mShared->mMaterialStates[cachedSlot].mLastSeen != mShared->mPreparationRevision ) {
                UpdateMaterialClassification( cachedSlot );
            }

            mShared->mMaterialStates[cachedSlot].mLastSeen = mShared->mPreparationRevision;
            return cachedSlot;
        }

        // Hash only a new or reassigned material. Shared materials still resolve
        // to one slot, and its owning handle prevents pointer identity reuse.
        auto found{ mShared->mMaterialSlots.find( source.GetPtr() ) };
        core::u32 slot{};

        if ( found == mShared->mMaterialSlots.end() ) {
            if ( !mShared->mFreeMaterials.empty() ) {
                slot = mShared->mFreeMaterials.back();
                mShared->mFreeMaterials.pop_back();
            }
            else {
                slot = core::as<core::u32>( mShared->mMaterialStates.size() );

                if ( slot >= kMaxRenderableEntities ) {
                    MKT_THROW_RUNTIME_ERROR( "Persistent material table capacity exceeded." );
                }

                mShared->mMaterialStates.emplace_back();
            }

            mShared->mMaterialStates[slot] = { .mSource = source, .mLastSeen = mShared->mPreparationRevision };
            mShared->mMaterialSlots.emplace( source.GetPtr(), slot );
        }
        else {
            slot = found->second;
        }

        if ( !mShared->mMaterialStates[slot].mClassificationValid || mShared->mMaterialStates[slot].mLastSeen != mShared->mPreparationRevision ) {
            UpdateMaterialClassification( slot );
        }

        mShared->mMaterialStates[slot].mLastSeen = mShared->mPreparationRevision;
        return slot;
    }

    auto GeometryCullModule::UpdateMaterialClassification( core::u32 slot ) -> void {
        auto &state{ mShared->mMaterialStates[slot] };
        const auto *source{ core::checked_cast<const material::SurfaceMaterial *>( state.mSource.GetPtr() ) };
        const auto revision{ source->GetRevision() };

        if ( !state.mClassificationValid || state.mClassificationRevision != revision ) {
            state.mSurface = source;
            state.mUsesFoliageWind = source->GetFoliageWind().mEnabled;
            state.mUsesDisplacement = source->GetHeightMapping().mMode == material::HeightMappingMode::eDisplacement;
            state.mAlphaMode = core::as<core::u32>( source->GetAlphaMask() );
            state.mFaceFlags = source->IsDoubleSided() ? 1u : 0u;

            // Bits 0/1 are sidedness/mirroring; 2/3 are culling diagnostics.
            // Match MaterialGraphCoverageAttributesBit in Material_Helpers.slang.
            constexpr core::u32 graphCoverageAttributesBit{ 1u << 4 };
            for ( const auto& instruction: source->GetGraph()->GetProgram().mInstructions ) {
                if ( instruction.mOperation.y != core::as<core::u32>( material::MaterialGraphOutput::eOpacity ) ) {
                    continue;
                }
                const auto operation{ core::as<material::MaterialGraphOperation>( instruction.mOperation.x ) };
                if ( operation == material::MaterialGraphOperation::eWorldNormal || operation == material::MaterialGraphOperation::eVertexColor ||
                     operation == material::MaterialGraphOperation::eTangent || operation == material::MaterialGraphOperation::eNormalMap ) {
                    state.mFaceFlags |= graphCoverageAttributesBit;
                    break;
                }
            }
            state.mClassificationRevision = revision;
            state.mClassificationValid = true;
        }
    }

    auto GeometryCullModule::PrepareCaptureMaterials() -> void {
        for ( auto &[slot, state]: mCaptureMaterials ) {
            state.mActive = false;
        }

        if ( !mScene ) {
            return;
        }

        const auto &registry{ mScene->GetRegistry() };
        for ( const auto [entity, capture, authored]: registry.view<scene::TextureRenderComponent, scene::MaterialComponent>().each() ) {
            const auto canonical{ capture.GetMaterial() };
            if ( !canonical || capture.GetViewMaterial() ) {
                continue;
            }

            const auto found{ mShared->mMaterialSlots.find( canonical.GetPtr() ) };
            if ( found == mShared->mMaterialSlots.end() ) {
                continue;
            }

            const auto *video{ registry.try_get<scene::VideoComponent>( entity ) };
            const auto videoData{ video ? video->GetRenderData() : VideoRenderDataHandle{} };
            const auto videoMaterial{ videoData ? videoData->GetMaterial() : material::MaterialHandle{} };
            const auto source{ videoMaterial ? videoMaterial : authored.GetMaterialReference() };
            auto &state{ mCaptureMaterials[found->second] };

            if ( state.mMaterial.mSource != source ) {
                state.mMaterial = { .mSource = source };
            }

            state.mActive = true;
        }
    }

    auto GeometryCullModule::GetViewMaterialState( core::u32 slot ) -> WorldGeometryData::MaterialSlot & {
        // Self-capture must not sample its own output. Substitute only this
        // view's material-table row; shared extraction never sees the fallback.
        const auto capture{ mCaptureMaterials.find( slot ) };
        return capture != mCaptureMaterials.end() && capture->second.mActive ? capture->second.mMaterial : mShared->mMaterialStates[slot];
    }

    auto GeometryCullModule::UpdateMaterials( CommandContext &ctx, core::Blackboard& blackboard ) -> void {
        PrepareCaptureMaterials();

        mHasStylizedContours = false;
        mMaterialsList.resize( mShared->mMaterialStates.size() );
        mMaterialBindings.resize( mShared->mMaterialStates.size() );

        const auto& info{ blackboard.Get<GeometryCullModuleInfo>() };
        
        mGraphPayload.Begin();
        mGraphBindings.assign( mShared->mMaterialStates.size(), material::MaterialGraphBinding{} );
        
        for ( core::u32 slot{}; slot < mShared->mMaterialStates.size(); ++slot ) {
            const auto& state{ GetViewMaterialState( slot ) };
            if ( state.mSource && mShared->mMaterialStates[slot].mLastSeen == mShared->mPreparationRevision ) {
                mGraphBindings[slot] = mGraphPayload.Append( ctx, state.mSource->GetGraph()->GetProgram() );

                // Native setters remain authoritative for unconnected surface inputs.
                mGraphBindings[slot].mConstantMask &= mGraphBindings[slot].mConnectedMask;
            }
        }

        const auto previousAddress{ ctx.GetDeviceBufferAddress( info.mMaterialsBuffer ) };
        const auto programAddress{ mGraphPayload.Prepare( ctx, info.mMaterialsBuffer, mMaterialsList.size() * sizeof( MeshMaterialInfo ) ) };
        const bool replacedStorage{ previousAddress != ctx.GetDeviceBufferAddress( info.mMaterialsBuffer ) };
        for ( core::u32 slot{}; slot < mGraphBindings.size(); ++slot ) {
            if ( mGraphBindings[slot].mProgram ) {
                mGraphBindings[slot].mProgram += programAddress - 1;
            }

            if ( replacedStorage ) {
                mMaterialUpload.MarkDirty( slot );
            }
        }

        if ( mGraphPayload.HasChanges() ) {
            // A newly resident graph texture can change masked coverage even
            // while its instruction buffer and material object retain identity.
            ++mShadowCasterRevision;
        }

        // World extraction marks active slots. Share parameter packing/residency;
        // resolve only descriptor-bearing records separately for this graph.
        for ( core::u32 slot{}; slot < mShared->mMaterialStates.size(); ++slot ) {
            auto &sharedState{ mShared->mMaterialStates[slot] };

            if ( !sharedState.mSource || sharedState.mLastSeen != mShared->mPreparationRevision ) {
                mMaterialBindings[slot].mSource = {};
                mCaptureMaterials.erase( slot );
                continue;
            }

            auto &state{ GetViewMaterialState( slot ) };
            auto *pSurfaceMaterial{ core::checked_cast<material::SurfaceMaterial *>( state.mSource.GetPtr() ) };
            if ( state.mResidencyRevision != mShared->mPreparationRevision ) {
                pSurfaceMaterial->UpdateTextureResidency();
                state.mResidencyRevision = mShared->mPreparationRevision;
            }
            auto &binding{ mMaterialBindings[slot] };
            if ( !state.mParametersReady || state.mRevision != pSurfaceMaterial->GetRevision() ) {
                state.mHasContours = false;
                MeshMaterialInfo material{};

                // Factors
                material.mBaseColorFactor = pSurfaceMaterial->GetBaseColorFactor();
                material.mColorGradient = pSurfaceMaterial->GetColorGradient();
                material.mEmissiveFactor = core::float4{ pSurfaceMaterial->GetEmissiveFactor(), 1.0f };
                material.mDiffuseFactor = pSurfaceMaterial->GetDiffuseFactor();
                material.mSpecularFactor = pSurfaceMaterial->GetSpecularFactor();

                // Specular is RGB. Reuse its spare component for glossiness so the
                // raster path receives the imported factor without changing the layout.
                material.mSpecularFactor.w = pSurfaceMaterial->GetGlossinessFactor();
                material.mWorkflow = core::as<core::i32>( pSurfaceMaterial->GetWorkflow() );
                material.mMetallicFactor = pSurfaceMaterial->GetMetallicFactor();

                if ( pSurfaceMaterial->GetShadingModel() == material::ShadingModel::eConductor ) {
                    // Raster preview keeps its RGB metal BRDF; path tracing uses complex IOR directly.
                    material.mBaseColorFactor *= core::float4{ pSurfaceMaterial->GetConductorReflectance(), 1 };
                    material.mMetallicFactor = 1;
                    material.mWorkflow = core::as<core::i32>( material::Workflow::eMetallicRoughness );
                }

                material.mRoughnessFactor = pSurfaceMaterial->GetRoughnessFactor();
                material.mEmissiveStrength = pSurfaceMaterial->GetEmissiveStrength();
                material.mAlphaMask = core::as<core::f32>( pSurfaceMaterial->GetAlphaMask() );
                material.mAlphaMaskCutoff = pSurfaceMaterial->GetAlphaMaskCutoff();

                // UV Sets
                material.mBaseColorTextureSet = pSurfaceMaterial->GetBaseColorTextureSet();
                material.mMetallicRoughnessTextureSet = pSurfaceMaterial->GetMetallicRoughnessTextureSet();
                material.mSpecularGlossinessSet = pSurfaceMaterial->GetSpecularGlossinessSet();
                material.mNormalTextureSet = pSurfaceMaterial->GetNormalTextureSet();
                material.mClearCoatNormalTextureSet = pSurfaceMaterial->GetClearCoatNormalTextureSet();
                material.mClearCoatNormalScale = pSurfaceMaterial->GetClearCoatNormalScale();
                material.mNormalScale = pSurfaceMaterial->GetNormalScale();
                material.mUvTransform = pSurfaceMaterial->GetUvTransform();

                for ( core::usize map{}; map < core::as<core::usize>( material::MapType::eCount ); ++map ) {
                    const auto rows{ pSurfaceMaterial->GetTextureTransformRows( core::as<material::MapType>( map ) ) };
                    material.mTextureTransforms[map * 2] = rows[0];
                    material.mTextureTransforms[map * 2 + 1] = rows[1];
                }

                const auto &height{ pSurfaceMaterial->GetHeightMapping() };
                material.mHeightMapping = { height.mScale, height.mMidlevel, core::as<float>( height.mMode ), core::as<float>( height.mSteps ) };
                material.mHeightIndex = kInvalidTextureID;
                material.mHeightUVSet = height.mUVSet;

                const auto &checker{ pSurfaceMaterial->GetCheckerboard() };
                material.mCheckerboardColorA = { checker.mColorA, checker.mEnabled ? 1.0f : 0.0f };
                material.mCheckerboardColorB = { checker.mColorB, checker.mCellSize };
                material.mCheckerboardOffset = { checker.mOffset, 0.0f };

                const auto &iridescence{ pSurfaceMaterial->GetIridescence() };
                material.mIridescence = { iridescence.mFactor, iridescence.mIOR, iridescence.mThicknessMinimum, iridescence.mThicknessMaximum };
                material.mIridescenceTextureInfo = { kInvalidTextureID, kInvalidTextureID, iridescence.mFactorTextureSet, iridescence.mThicknessTextureSet };

                const auto &sheen{ pSurfaceMaterial->GetSheen() };
                material.mSheenColorRoughness = { sheen.mColorFactor, sheen.mRoughnessFactor };
                material.mSheenTextureInfo = { kInvalidTextureID, kInvalidTextureID, sheen.mColorTextureSet, sheen.mRoughnessTextureSet };
                material.mSheenOptions.x = sheen.mUseSimplerVisibilityTerm;

                const auto &customSpecular{ pSurfaceMaterial->GetSpecular() };
                material.mSpecularColorStrength = { customSpecular.mColorFactor, customSpecular.mFactor };
                material.mSpecularTextureInfo = { kInvalidTextureID, kInvalidTextureID, customSpecular.mFactorTextureSet, customSpecular.mColorTextureSet };
                material.mSpecularOptions.x = customSpecular.mEnabled;
                material.mSheenOptions.w = 0;
                material.mClearCoatNormalIndex = kInvalidTextureID;
                material.mOcclusionTextureSet = pSurfaceMaterial->GetOcclusionTextureSet();
                material.mEmissiveTextureSet = pSurfaceMaterial->GetEmissiveTextureSet();

                // Texture
                material.mAlbedoIndex = kInvalidTextureID;
                material.mDiffuseIndex = kInvalidTextureID;
                material.mNormalIndex = kInvalidTextureID;
                material.mEmissiveIndex = kInvalidTextureID;
                material.mAoIndex = kInvalidTextureID;
                material.mMetallicIndex = kInvalidTextureID;
                material.mRoughnessIndex = kInvalidTextureID;
                material.mMetallicRoughnessIndex = kInvalidTextureID;
                material.mSpecularGlossinessIndex = kInvalidTextureID;

                material.mIsBloomy = pSurfaceMaterial->IsBloomy();
                const auto &subsurface{ pSurfaceMaterial->GetSubsurface() };
                material.mSubsurfaceColorOpacity = { subsurface.mColor, subsurface.mOpacity };
                material.mSubsurface = {
                    subsurface.mScatterScale, subsurface.mStrength,
                    core::as<core::f32>( pSurfaceMaterial->GetShadingModel() ),
                    core::as<core::f32>( pSurfaceMaterial->GetSurfaceShading().mCellBands )
                };

                const auto &shading{ pSurfaceMaterial->GetSurfaceShading() };
                material.mSurfaceShading = {
                    shading.mCoatWeight,
                    shading.mCoatRoughness,
                    shading.mToonThreshold,
                    shading.mToonSoftness
                };

                if ( pSurfaceMaterial->GetShadingModel() == material::ShadingModel::eDielectric ) {
                    const auto &dielectric{ pSurfaceMaterial->GetDielectric() };
                    material.mSurfaceShading = {
                        dielectric.mIndexOfRefraction,
                        dielectric.mTransmission,
                        dielectric.mThickness,
                        dielectric.mAttenuationDistance
                    };
                    material.mSubsurfaceColorOpacity = { dielectric.mAttenuationColor, 1.0f };
                }

                if ( pSurfaceMaterial->GetShadingModel() == material::ShadingModel::eSubsurfaceScattering ) {
                    material.mSurfaceShading = {
                        subsurface.mTranslucency,
                        subsurface.mDepthRejection,
                        core::as<core::f32>( subsurface.mSamples ),
                        subsurface.mThickness
                    };
                    material.mSubsurfaceTransmission = { BuildSubsurfaceTransmission( subsurface ), 0.0f };
                }

                if ( pSurfaceMaterial->GetShadingModel() == material::ShadingModel::eToonShading ||
                     pSurfaceMaterial->GetShadingModel() == material::ShadingModel::eCellShading ) 
                {
                    // SSS and stylized models are mutually exclusive; reuse this model-specific lane.
                    material.mSubsurfaceColorOpacity = { shading.mContourColor, shading.mContourWidth };
                    state.mHasContours = shading.mContourWidth > 0 && pSurfaceMaterial->GetAlphaMask() == material::AlphaMode::eOpaque;
                }

                state.mParameters = material;
                state.mRevision = pSurfaceMaterial->GetRevision();
                state.mParametersReady = true;
            }

            auto material{ state.mParameters };
            material.mGraph = mGraphBindings[slot];
            mHasStylizedContours |= state.mHasContours;

            const auto textureIndex{ [&]( material::MapType type ) -> core::i32 {
                return pSurfaceMaterial->IsTextureUsed( type ) ?
                    PushTextureID( ctx, pSurfaceMaterial->GetTexture( type ) ) : kInvalidTextureID;
            } };

            // Texture indices
            material.mHeightIndex = textureIndex( material::MapType::eHeight );
            material.mClearCoatNormalIndex = textureIndex( material::MapType::eClearCoatNormal );
            material.mAlbedoIndex = textureIndex( material::MapType::eBaseColor );
            material.mDiffuseIndex = textureIndex( material::MapType::eDiffuse );
            material.mNormalIndex = textureIndex( material::MapType::eNormal );
            material.mEmissiveIndex = textureIndex( material::MapType::eEmissive );
            material.mAoIndex = textureIndex( material::MapType::eAmbientOcclusion );
            material.mMetallicIndex = textureIndex( material::MapType::eMetallic );
            material.mRoughnessIndex = textureIndex( material::MapType::eRoughness );
            material.mMetallicRoughnessIndex = textureIndex( material::MapType::eMetallicRoughness );
            material.mSpecularGlossinessIndex = textureIndex( material::MapType::eSpecularGlossiness );
            material.mIridescenceTextureInfo.x = textureIndex( material::MapType::eIridescence );
            material.mIridescenceTextureInfo.y = textureIndex( material::MapType::eIridescenceThickness );
            material.mSheenTextureInfo.x = textureIndex( material::MapType::eSheenColor );
            material.mSheenTextureInfo.y = textureIndex( material::MapType::eSheenRoughness );
            material.mSpecularTextureInfo.x = textureIndex( material::MapType::eSpecularStrength );
            material.mSpecularTextureInfo.y = textureIndex( material::MapType::eSpecularColor );
            material.mSheenOptions.w = ctx.PushSRV( mSheenAlbedo );

            // A resumed pass may receive new descriptors even though the material
            // itself is unchanged. Declare dependencies every execution, and only
            // skip the GPU upload when both content and resolved indices match.
            const auto &previous{ mMaterialsList[slot] };

            if ( binding.mSource == state.mSource && binding.mRevision == pSurfaceMaterial->GetRevision() &&
                 std::memcmp( &material.mGraph, &previous.mGraph, sizeof( material.mGraph ) ) == 0 &&
                 material.mAlbedoIndex == previous.mAlbedoIndex &&
                 material.mDiffuseIndex == previous.mDiffuseIndex &&
                 material.mNormalIndex == previous.mNormalIndex &&
                 material.mClearCoatNormalIndex == previous.mClearCoatNormalIndex &&
                 material.mEmissiveIndex == previous.mEmissiveIndex &&
                 material.mAoIndex == previous.mAoIndex &&
                 material.mMetallicIndex == previous.mMetallicIndex &&
                 material.mRoughnessIndex == previous.mRoughnessIndex &&
                 material.mMetallicRoughnessIndex == previous.mMetallicRoughnessIndex &&
                 material.mSpecularGlossinessIndex == previous.mSpecularGlossinessIndex &&
                 material.mIridescenceTextureInfo == previous.mIridescenceTextureInfo &&
                 material.mSheenTextureInfo == previous.mSheenTextureInfo &&
                 material.mSpecularTextureInfo == previous.mSpecularTextureInfo &&
                 material.mHeightIndex == previous.mHeightIndex &&
                 material.mSheenOptions.w == previous.mSheenOptions.w ) {
                continue;
            }

            ++mShadowCasterRevision;
            binding.mSource = state.mSource;
            binding.mRevision = pSurfaceMaterial->GetRevision();
            mMaterialsList[slot] = material;

            mMaterialUpload.MarkDirty( slot );

            if ( pSurfaceMaterial->GetShadingModel() == material::ShadingModel::eSubsurfaceScattering ) {
                mSubsurfaceKernels.resize( eastl::max( mSubsurfaceKernels.size(), core::as<core::usize>( slot ) + 1 ) );
                mSubsurfaceKernels[slot] = BuildSubsurfaceKernel( pSurfaceMaterial->GetSubsurface() );

                mSubsurfaceUpload.MarkDirty( slot );
            }
        }
    }

    auto GeometryCullModule::RetireUnusedSlots() -> void {
        // Slots are only referenced through the current view's draw indirection.
        // Reuse records an ordered GPU write, never a host overwrite of memory
        // still being read. Frame-graph history orders it after prior consumers.
        for ( core::u32 slot{}; slot < mShared->mInstanceStates.size(); ++slot ) {
            auto &instance{ mShared->mInstanceStates[slot] };

            if ( instance.mEntity != entt::null && instance.mLastSeen != mShared->mPreparationRevision ) {
                mShared->mInstanceSlots[entt::to_entity( instance.mEntity )] = kInvalidSlot;
                instance = {};
                mShared->mFreeInstances.push_back( slot );
            }
        }

        for ( auto it{ mShared->mMaterialSlots.begin() }; it != mShared->mMaterialSlots.end(); ) {
            if ( mShared->mMaterialStates[it->second].mLastSeen != mShared->mPreparationRevision ) {
                mShared->mMaterialStates[it->second].mSource = {};
                mShared->mFreeMaterials.push_back( it->second );
                it = mShared->mMaterialSlots.erase( it );
            }
            else {
                ++it;
            }
        }
    }

    auto GeometryCullModule::IsInstanceUpdateRequired( core::u32 slot, const SceneGeometryCache::Entry &derived,
        core::u32 objectID, bool highlighted, core::i32 skinningPalette ) const -> bool {
        const auto &instance{ mShared->mInstanceStates[slot] };
        const auto &geometry{ mShared->mGeometryList[slot] };
        const auto &material{ mShared->mMaterialStates[instance.mMaterialSlot] };
        // Revisions are per view: another view may already have refreshed the
        // shared world-space entry. Its update must not hide this view's upload.
        // Deformation jobs are rebuilt every frame, even for an unchanged pose.
        return !instance.mUploaded || instance.mDerivedRevision != derived.mRevision ||
               instance.mMaterialRevision != material.mClassificationRevision ||
               instance.mSettingsRevision != mWorldState->GetRevision() ||
               geometry.mMaterialIndex != instance.mMaterialSlot || geometry.mObjectID != objectID ||
               geometry.mIsHighlighted != ( highlighted ? MKT_SHADER_TRUE : MKT_SHADER_FALSE ) ||
               geometry.mSkinningMatricesID != skinningPalette || skinningPalette > 0 ||
               material.mUsesDisplacement || ( mFoliageWindEnabled && material.mUsesFoliageWind );
    }

    auto GeometryCullModule::UpdateInstance( core::u32 slot, const SceneGeometryCache::Entry &derived,
        core::u32 objectID, bool highlighted, core::i32 skinningPalette ) -> void {
        auto &instance{ mShared->mInstanceStates[slot] };
        auto &geometry{ mShared->mGeometryList[slot] };
        const auto &material{ mShared->mMaterialStates[instance.mMaterialSlot] };
        const core::u32 faceFlags{ material.mFaceFlags | derived.mMirrored };
        const core::u32 highlight{ highlighted ? MKT_SHADER_TRUE : MKT_SHADER_FALSE };

        core::float4 foliageMotion{};
        core::float4 foliageShape{};
        core::float4 foliageWind{};
        const auto *surfaceMaterial{ material.mSurface };

        if ( surfaceMaterial && surfaceMaterial->GetFoliageWind().mEnabled && !instance.mMesh->IsSkinned() ) {
            const auto &settings{ surfaceMaterial->GetFoliageWind() };
            foliageMotion = { glm::clamp( settings.mHeight, .01f, 100.0f ), glm::clamp( settings.mTrunkBend, 0.0f, .25f ),
                glm::clamp( settings.mBranchMotion, 0.0f, 2.0f ), glm::clamp( settings.mLeafFlutter, 0.0f, .5f ) };
            foliageShape = { settings.mRootHeight, glm::clamp( settings.mFrequency, 0.0f, 10.0f ), 0.0f, 0.0f };
            const auto root{ core::float3{ derived.mTransform * core::float4{ 0, settings.mRootHeight, 0, 1 } } };
            const auto &field{ mShared->mFoliageWindField };
            foliageWind = { scene::SampleWind( field, root ), field.mTime };
        }

        const bool foliageSettingsChanged{ geometry.mFoliageMotion != foliageMotion || geometry.mFoliageShape != foliageShape };
        const bool foliageChanged{ foliageSettingsChanged || geometry.mFoliageWind != foliageWind };
        if ( foliageChanged ) {
            ++mShared->mContentRevision;
        }
        const bool transformChanged{ !instance.mUploaded || instance.mDerivedRevision != derived.mRevision };
        const bool materialChanged{ geometry.mMaterialIndex != instance.mMaterialSlot ||
                                    instance.mMaterialRevision != material.mClassificationRevision };
        const bool drawChanged{ !instance.mUploaded || geometry.mObjectID != objectID || geometry.mAlphaMode != material.mAlphaMode };
        const bool instanceChanged{ transformChanged || drawChanged || geometry.mMaterialIndex != instance.mMaterialSlot ||
                                    geometry.mFaceFlags != faceFlags || geometry.mIsHighlighted != highlight ||
                                    geometry.mSkinningMatricesID != skinningPalette };

        // Job coalescing caches alpha/deformation classification. Ordinary
        // transforms and animated wind phase leave that layout compatible.
        if ( drawChanged || materialChanged || foliageSettingsChanged ) {
            ++mShared->mDrawRevision;
        }

        if ( transformChanged ) {
            ++mShared->mContentRevision;
            geometry.mTransform = derived.mTransform;
            instance.mDerivedRevision = derived.mRevision;
        }

        if ( transformChanged || drawChanged || materialChanged || foliageSettingsChanged ) {
            // Recompute the base bounds when material deformation changes, so
            // removing displacement restores conservative culling eligibility.
            auto &bounds{ instance.mBounds };
            bounds.mCenter = derived.mCenter;
            bounds.mExtent = derived.mExtent;
            // Cull against the full motion envelope, including shadow views.
            const float worldScale{ glm::max( glm::length( core::float3{ derived.mTransform[0] } ),
                glm::max( glm::length( core::float3{ derived.mTransform[1] } ), glm::length( core::float3{ derived.mTransform[2] } ) ) ) };
            const float motionExtent{ ( foliageMotion.x * foliageMotion.y * 2.0f + foliageMotion.z * 2.0f + foliageMotion.w * 2.0f ) * worldScale };
            bounds.mExtent += core::float3{ motionExtent };
            // Bind-pose bounds do not safely contain arbitrary animation or IK.
            bounds.mCullable = !instance.mMesh->IsSkinned() &&
                               geometry.mTransform[0].w == 0.0f && geometry.mTransform[1].w == 0.0f &&
                               geometry.mTransform[2].w == 0.0f && geometry.mTransform[3].w == 1.0f;

            for ( core::u32 axis{}; axis < 3; ++axis ) {
                bounds.mCullable &= bounds.mExtent[axis] >= 0.0f;
            }

            mShared->mMeshBatchInfos[instance.mGeometryIndex].mBoundsDirty = true;
            mShared->mChangedBounds.push_back( slot );
        }

        geometry.mObjectID = objectID;
        geometry.mIsHighlighted = highlight;
        geometry.mMaterialIndex = instance.mMaterialSlot;
        geometry.mAlphaMode = material.mAlphaMode;
        geometry.mFaceFlags = faceFlags;
        geometry.mFoliageMotion = foliageMotion;
        geometry.mFoliageShape = foliageShape;
        geometry.mFoliageWind = foliageWind;
        geometry.mSkinningMatricesID = skinningPalette;

        // Palette assignments and compute-cache offsets can change independently
        // of the world transform. Animation still schedules deformation each frame.
        const auto previousPositions{ geometry.mSkinnedPositions };
        const auto previousNormals{ geometry.mSkinnedNormals };
        CacheSkinning( geometry, *instance.mMesh, instance.mGeometryIndex );
        const auto *heightMaterial{ material.mSurface };
        if ( heightMaterial && heightMaterial->GetHeightMapping().mMode == material::HeightMappingMode::eDisplacement ) {
            instance.mBounds.mCullable = false;
            mShared->mMeshBatchInfos[instance.mGeometryIndex].mBoundsDirty = true;
        }

        if ( instanceChanged || foliageChanged || previousPositions != geometry.mSkinnedPositions || previousNormals != geometry.mSkinnedNormals ) {
            mShared->mInstanceUpload.MarkDirty( slot );
            ++mShared->mContentRevision;
            instance.mUploaded = true;
        }

        if ( drawChanged ) {
            UpdateStreamOffsets( slot );
        }
        instance.mMaterialRevision = material.mClassificationRevision;
        instance.mSettingsRevision = mWorldState->GetRevision();
        mShared->mMembershipDirty |= drawChanged;
    }

    auto GeometryCullModule::QueueInstanceChange( entt::entity entity ) -> void {
        const auto index{ entt::to_entity( entity ) };
        if ( index >= mShared->mQueuedEntities.size() ) {
            mShared->mQueuedEntities.resize( core::usize{ index } + 1, entt::null );
        }
        if ( mShared->mQueuedEntities[index] != entity ) {
            mShared->mQueuedEntities[index] = entity;
            mShared->mChangedInstances.push_back( entity );
        }
    }

    auto GeometryCullModule::ProcessInstance( entt::entity entity, bool rebuildMembership ) -> void {
        auto &registry{ mScene->GetRegistry() };
        if ( !registry.valid( entity ) || !registry.all_of<scene::TagComponent, scene::TransformComponent,
                scene::MaterialComponent, scene::MeshComponent>( entity ) ) {
            return;
        }
        auto [tagComponent, transformComponent, materialComponent, meshComponent]{
            registry.get<scene::TagComponent, scene::TransformComponent, scene::MaterialComponent, scene::MeshComponent>( entity ) };
        if ( !tagComponent.IsActive() || !meshComponent.HasMesh() || !materialComponent.HasMaterial() ) {
            return;
        }
        const asset::MeshNode *pMeshNode{ meshComponent.GetMesh() };

        const auto *deformed{ registry.try_get<scene::DeformedMeshComponent>( entity ) };
        const auto &renderData{ deformed && deformed->mMesh ? deformed->mMesh : pMeshNode->GetRenderData() };

        if ( !renderData ) {
            MKT_THROW_RUNTIME_ERROR( "Mesh is missing packed render attributes. Create it through MeshFactory." );
        }

        const auto instanceSlot{ ResolveInstance( entity ) };
        mShared->mRefreshMembership |= mShared->mInstanceStates[instanceSlot].mMesh != renderData.GetPtr();
        ResolveMesh( instanceSlot, renderData );
        auto &instance{ mShared->mInstanceStates[instanceSlot] };
        auto &meshBatchDrawInfo{ mShared->mMeshBatchInfos[instance.mGeometryIndex] };
        if ( rebuildMembership ) {
            const auto batchIndex{ meshBatchDrawInfo.mInstanceCount };

            if ( batchIndex == meshBatchDrawInfo.mSlots.size() ) {
                meshBatchDrawInfo.mSlots.push_back( instanceSlot );
                mShared->mMembershipDirty = true;
            }
            else if ( meshBatchDrawInfo.mSlots[batchIndex] != instanceSlot ) {
                meshBatchDrawInfo.mSlots[batchIndex] = instanceSlot;
                mShared->mMembershipDirty = true;
            }
        }

        core::i32 skinningPalette{ -1 };

        if ( const auto *sm{ registry.try_get<scene::SkinnedMeshRenderer>( entity ) }; sm ) {
            skinningPalette = ResolveSkinningPalette( sm->GetAnimatorID(), *pMeshNode, meshComponent.GetModel() );
        }

        auto &derived{ mShared->mSharedCache->Resolve( entity ) };
        const bool posed{ skinningPalette > 0 };

        if ( derived.mRevision == 0 || derived.mWorldRevision != transformComponent.GetWorldRevision() ||
             derived.mMesh != renderData || derived.mMeshRevision != renderData->GetRevision() || derived.mNode != pMeshNode || derived.mPosed != posed ) {
            ++derived.mRevision;
            derived.mWorldRevision = transformComponent.GetWorldRevision();
            derived.mMesh = renderData;
            derived.mMeshRevision = renderData->GetRevision();
            derived.mModel = meshComponent.GetModel();
            derived.mNode = pMeshNode;
            derived.mPosed = posed;
            const core::float4x4 bindPose{ posed ? core::float4x4{ 1.0f } : pMeshNode->GetSkinBinding().mBindPoseTransform };
            derived.mTransform = transformComponent.GetWorldTransform() * bindPose;
            derived.mMirrored = glm::determinant( glm::mat3{ derived.mTransform } ) < 0.0f ? 2u : 0u;
            derived.mCenter = core::float3{ derived.mTransform * core::float4{ renderData->GetSortCenter(), 1.0f } };
            const auto extent{ renderData->GetBoundsExtent() };
            derived.mExtent = glm::abs( core::float3{ derived.mTransform[0] } ) * extent.x +
                              glm::abs( core::float3{ derived.mTransform[1] } ) * extent.y + glm::abs( core::float3{ derived.mTransform[2] } ) * extent.z;
        }

        // Dynamic presentations override authored bindings. Plain instances
        // borrow their shared material; reference-counting it per cube adds
        // CPU work without changing resource ownership.
        const auto *videoComponent{ registry.try_get<scene::VideoComponent>( entity ) };
        const auto videoData{ videoComponent ? videoComponent->GetRenderData() : VideoRenderDataHandle{} };
        const auto videoMaterial{ videoData ? videoData->GetMaterial() : material::MaterialHandle{} };
        const auto *capture{ registry.try_get<scene::TextureRenderComponent>( entity ) };
        const auto capturedMaterial{ capture ? capture->GetMaterial() : material::MaterialHandle{} };
        const auto &renderMaterial{ capturedMaterial ? capturedMaterial : videoMaterial ? videoMaterial
                                                                                       : materialComponent.GetMaterialReference() };
        const auto materialSlot{ ResolveMaterial( renderMaterial, instance.mMaterialSlot ) };
        mShared->mRefreshMembership |= instance.mMaterialSlot != materialSlot;
        instance.mMaterialSlot = materialSlot;
        const auto *highlight{ registry.try_get<HighlightComponent>( entity ) };
        const bool highlighted{ highlight && highlight->IsHighlighted() };

        // Only queued edits and dynamic geometry reach this point. Camera
        // movement leaves static instance records and their GPU storage intact.
        const auto objectID{ tagComponent.GetGuid() };
        if ( IsInstanceUpdateRequired( instanceSlot, derived, objectID, highlighted, skinningPalette ) ) {
            UpdateInstance( instanceSlot, derived, objectID, highlighted, skinningPalette );
        }

        if ( rebuildMembership ) {
            meshBatchDrawInfo.mInstanceCount += 1;
            const auto &material{ mShared->mMaterialStates[instance.mMaterialSlot] };
            if ( deformed || registry.all_of<scene::SkinnedMeshRenderer>( entity ) || videoComponent || capture ||
                 material.mUsesDisplacement || ( mFoliageWindEnabled && material.mUsesFoliageWind ) ) {
                // These jobs own transient offsets or time-varying input. Keep
                // their small active set running while static records sleep.
                mShared->mDynamicInstances.push_back( entity );
            }
        }
    }

    auto GeometryCullModule::RebuildInstanceMembership() -> void {
        MKT_PROFILE_NAMED( "GeometryMembershipRebuild" );
        auto &registry{ mScene->GetRegistry() };
        const auto renderables{ registry.view<scene::TagComponent, scene::TransformComponent, scene::MaterialComponent, scene::MeshComponent>() };
        mShared->mDynamicInstances.clear();
        for ( auto &material: mShared->mMaterialStates ) {
            material.mLastSeen = 0;
        }

        // Reclaim removed/reassigned records before allocation when the table
        // is full. Replacing an entity must not require a spare GPU slot.
        if ( mShared->mInstanceStates.size() >= kMaxRenderableEntities || mShared->mMaterialStates.size() >= kMaxRenderableEntities ) {
            core::usize retained{};

            for ( const auto &[entity, tag, transform, material, mesh]: renderables.each() ) {
                if ( !tag.IsActive() || !mesh.HasMesh() || !material.HasMaterial() ) {
                    continue;
                }

                if ( retained++ >= kMaxRenderableEntities ) {
                    break;
                }

                if ( const auto slot{ FindInstance( entity ) }; slot != kInvalidSlot ) {
                    mShared->mInstanceStates[slot].mLastSeen = mShared->mPreparationRevision;
                }

                const auto *videoComponent{ registry.try_get<scene::VideoComponent>( entity ) };
                const auto videoData{ videoComponent ? videoComponent->GetRenderData() : VideoRenderDataHandle{} };
                const auto videoMaterial{ videoData ? videoData->GetMaterial() : material::MaterialHandle{} };
                const auto *capture{ registry.try_get<scene::TextureRenderComponent>( entity ) };
                const auto capturedMaterial{ capture ? capture->GetMaterial() : material::MaterialHandle{} };
                const auto renderMaterial{ capturedMaterial ? capturedMaterial : videoMaterial ? videoMaterial
                                                                                               : material.GetMaterialReference() };

                if ( const auto found{ mShared->mMaterialSlots.find( renderMaterial.GetPtr() ) }; found != mShared->mMaterialSlots.end() ) {
                    if ( mShared->mMaterialStates[found->second].mLastSeen != mShared->mPreparationRevision ) {
                        UpdateMaterialClassification( found->second );
                    }

                    mShared->mMaterialStates[found->second].mLastSeen = mShared->mPreparationRevision;
                }
            }

            RetireUnusedSlots();
        }

        core::usize acceptedInstances{};

        for ( auto &batch: mShared->mMeshBatchInfos ) {
            batch.mInstanceCount = 0;
        }

        for ( const auto &[entity,
                  tagComponent,
                  transformComponent,
                  materialComponent,
                  meshComponent]: renderables.each() ) {
            if ( !meshComponent.HasMesh() ) {
                const auto index{ entt::to_entity( entity ) };
                if ( index < mShared->mSharedCache->mEntries.size() && mShared->mSharedCache->mEntries[index].mEntity == entity ) {
                    // Residency can release a mesh without removing its component.
                    // Drop the corresponding shared CPU pin once, not in a full-cache sweep.
                    mShared->mSharedCache->InvalidateMembership( entity );
                }
                continue;
            }
            if ( !tagComponent.IsActive() || !materialComponent.HasMaterial() ) {
                continue;
            }

            if ( acceptedInstances >= kMaxRenderableEntities ) {
                MKT_CORE_LOGGER_WARN( "Renderable entity capacity exceeded; remaining instances are skipped." );
                break;
            }

            ++acceptedInstances;

            ProcessInstance( entity, true );
        }

        for ( auto &batch: mShared->mMeshBatchInfos ) {
            if ( batch.mSlots.size() != batch.mInstanceCount ) {
                batch.mSlots.resize( batch.mInstanceCount );
                mShared->mMembershipDirty = true;
            }
        }

        RetireUnusedSlots();
        mShared->mRefreshMembership = false;
    }

    auto GeometryCullModule::IsSceneUploadRequired() const -> bool {
        return mShared->mUploadedRevision != mShared->mPreparationRevision;
    }

    auto GeometryCullModule::IsSkinningRequired() const -> bool {
        return mShared->mSkinnedRevision != mShared->mPreparationRevision;
    }

    auto GeometryCullModule::PrepareWorld( FGResourcePreparationContext &context, core::Blackboard &blackboard ) -> void {
        const auto worldRevision{ mScene ? mScene->GetRevision() : 0 };
        const auto changesRevision{ mScene ? mScene->GetGeometryChanges()->GetRevision() : 0 };
        bool changed{ mShared->mPreparedWorldRevision != worldRevision ||
            mShared->mChangesRevision != changesRevision ||
            mShared->mPreparedSettingsRevision != mWorldState->GetRevision() };
        // A material or mesh can be edited between two preparations without a
        // simulation update. Check unique sources, never every static instance.
        for ( const auto &[source, slot]: mShared->mMaterialSlots ) {
            const auto &material{ mShared->mMaterialStates[slot] };
            if ( material.mSurface ) {
                changed |= material.mClassificationRevision != material.mSurface->GetRevision();
            }
        }
        for ( const auto &batch: mShared->mMeshBatchInfos ) {
            if ( !batch.mSlots.empty() ) {
                changed |= batch.mMeshRevision != mShared->mInstanceStates[batch.mSlots.front()].mMesh->GetRevision();
            }
        }
        for ( const auto &[binding, slot]: mShared->mSkinningSlots ) {
            const auto *animator{ animation::AnimationSystem::Get()->GetAnimator( binding.first ) };
            if ( animator ) {
                changed |= mShared->mSkinningStates[slot].mRevision != animator->GetPoseRevision( binding.second->GetSkinBinding().mRigIndex );
            }
        }
        if ( changed ) {
            mShared->mChangedBounds.clear();
            PrepareSceneGeometry( context, blackboard );
            mShared->mPreparedWorldRevision = worldRevision;
        }
        // A mesh-shader view can request the optional arena after a raster view.
        mShared->mGeometryAllocator.PrepareMeshlets( context, blackboard.Get<GeometryCullModuleInfo>() );
    }

    auto GeometryCullModule::InitGeometryData( CommandContext &ctx, core::Blackboard &b ) -> void {
        auto &info{ b.Get<GeometryCullModuleInfo>() };
        // World extraction and allocation sizing have already run in PrepareWorld.
        // Each view resolves descriptors and builds its own camera-dependent draws.
        mUploadShared = mShared->mUploadedRevision != mShared->mPreparationRevision;
        mSkinShared = mShared->mSkinnedRevision != mShared->mPreparationRevision;
        mCommandsDirty |= mSeenMembershipRevision != mShared->mMembershipRevision;
        mDrawRecordsDirty |= mSeenContentRevision != mShared->mContentRevision;
        if ( mSeenBoundsRevision != mShared->mPreparationRevision && mSeenBoundsRevision + 1 != mShared->mPreparationRevision ) {
            mCommandsDirty = true;
        }
        UpdateMaterials( ctx, b );
        if ( !mCamera || !mScene ) {
            mIndirectCmds.clear();
            mDrawInstances.clear();
            mOpaqueDrawCount = 0;
            mCommandsDirty = true;
            mDrawRecordsDirty = true;
            info.mDrawCount = 0;
            info.mOpaqueDrawCount = 0;
            return;
        }
        PrepareIndirectDraw( ctx, b );
        mSeenMembershipRevision = mShared->mMembershipRevision;
        mSeenContentRevision = mShared->mContentRevision;
        mSeenBoundsRevision = mShared->mPreparationRevision;
        info.mDrawCount = mMeshesVisible ? core::as<core::u32>( mIndirectCmds.size() ) : 0u;
        info.mOpaqueDrawCount = mMeshesVisible ? mOpaqueDrawCount : 0u;
    }

    auto GeometryCullModule::PrepareSceneGeometry( FGResourcePreparationContext &ctx, core::Blackboard &b ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        mShared->mFoliageWindField = mScene ? mScene->GetWindField() : scene::WindField{};
        ++mShared->mPreparationRevision;
        mShared->mSkinningJobs.clear();
        mShared->mSkinningJobIndices.clear();
        mShared->mSkinningCacheBytes = 0;
        mShared->mSkinningCacheAddress = ctx.GetDeviceBufferAddress( b.Get<GeometryCullModuleInfo>().mSkinningCacheBuffer );

        if ( mScene ) {
            const auto skinnedView{ mScene->GetRegistry().view<scene::SkinnedMeshRenderer, scene::MeshComponent, scene::TagComponent, scene::MaterialComponent, scene::TransformComponent>() };
            const auto availableSkinningSlots{ mShared->mFreeSkinningSlots.size() + kMaxRenderableEntities - mShared->mSkinningStates.size() };

            if ( !mShared->mSkinningSlots.empty() && skinnedView.size_hint() > availableSkinningSlots ) {
                // Normally the main traversal marks palettes and retirement follows it.
                // Only near capacity, reclaim departed bindings first so replacements
                // can reuse slots without evicting live meshes we have not visited yet.
                // size_hint is an upper bound, so it cannot underestimate new demand.
                for ( const auto &[entity, skinned, mesh, tag, material, transform]:
                    skinnedView.each() ) {
                    if ( tag.IsActive() && mesh.HasMesh() && material.HasMaterial() && animation::AnimationSystem::Get()->GetAnimator( skinned.GetAnimatorID() ) ) {
                        const auto found{ mShared->mSkinningSlots.find( std::make_pair( skinned.GetAnimatorID(), mesh.GetMesh() ) ) };

                        if ( found != mShared->mSkinningSlots.end() ) {
                            mShared->mSkinningStates[found->second].mLastSeen = mShared->mPreparationRevision;
                        }
                    }
                }

                RetireSkinningSlots();
            }
        }

        if ( !mScene ) {
            mIndirectCmds.clear();
            mTransparentDraws.clear();
            mOpaqueDrawCount = 0;
            mShared->mMembershipDirty = true;
            return;
        }

        const auto &changes{ mScene->GetGeometryChanges() };
        bool reset{};
        const auto pending{ changes->GetChangesSince( mShared->mChangesRevision, reset ) };
        mShared->mRefreshMembership |= reset || mShared->mPreparedSettingsRevision != mWorldState->GetRevision();
        for ( const auto &change: pending ) {
            mShared->mRefreshMembership |= change.mMembership;
            QueueInstanceChange( change.mEntity );
        }
        mShared->mChangesRevision = changes->GetRevision();
        mShared->mPreparedSettingsRevision = mWorldState->GetRevision();

        for ( const auto &[source, slot]: mShared->mMaterialSlots ) {
            const auto &material{ mShared->mMaterialStates[slot] };
            const auto alpha{ material.mAlphaMode };
            const auto faces{ material.mFaceFlags };
            const bool wind{ material.mUsesFoliageWind };
            const bool displacement{ material.mUsesDisplacement };
            UpdateMaterialClassification( slot );
            // Reclassify membership only when geometry behavior changes.
            // Ordinary roughness/color/texture edits update the shared material
            // buffer without waking all instances bound to that source.
            mShared->mRefreshMembership |= alpha != material.mAlphaMode || faces != material.mFaceFlags ||
                                 wind != material.mUsesFoliageWind || displacement != material.mUsesDisplacement;
        }
        for ( auto &batch: mShared->mMeshBatchInfos ) {
            if ( !batch.mSlots.empty() ) {
                const auto *mesh{ mShared->mInstanceStates[batch.mSlots.front()].mMesh };
                if ( batch.mMeshRevision != mesh->GetRevision() ) {
                    // Mutable vertex streams affect this mesh's instances only.
                    // Other static batches keep sleeping beside cloth/soft bodies.
                    for ( const auto slot: batch.mSlots ) {
                        QueueInstanceChange( mShared->mInstanceStates[slot].mEntity );
                    }
                    batch.mMeshRevision = mesh->GetRevision();
                }
                // Residency belongs to the active batch, not to how many of
                // its instances happened to receive a changed GPU record today.
                mShared->mGeometryAllocator.Touch( batch.mGeometryIndex, mShared->mPreparationRevision );
            }
        }

        if ( !mShared->mRefreshMembership ) {
            MKT_PROFILE_NAMED( "GeometryChangedInstances" );
            for ( const auto entity: mShared->mDynamicInstances ) {
                QueueInstanceChange( entity );
            }
            for ( const auto &[source, slot]: mShared->mMaterialSlots ) {
                mShared->mMaterialStates[slot].mLastSeen = mShared->mPreparationRevision;
            }
            for ( const auto entity: mShared->mChangedInstances ) {
                ProcessInstance( entity, false );
            }
        }
        if ( mShared->mRefreshMembership ) {
            // Initial population and structural/layout edits still enumerate
            // the scene. The steady static/camera-only path has no instance walk.
            RebuildInstanceMembership();
            for ( auto &batch: mShared->mMeshBatchInfos ) {
                if ( !batch.mSlots.empty() ) {
                    batch.mMeshRevision = mShared->mInstanceStates[batch.mSlots.front()].mMesh->GetRevision();
                }
            }
        }
        for ( const auto entity: mShared->mChangedInstances ) {
            mShared->mQueuedEntities[entt::to_entity( entity )] = entt::null;
        }
        mShared->mChangedInstances.clear();

        // Discover all meshes before recording the upload. Flushing inside Get()
        // repeatedly overwrote the same buffer range within this pass, where the
        // graph's pass-boundary barriers cannot order those transfer writes.
        mShared->mGeometryAllocator.CollectUnused( mShared->mPreparationRevision );
        if ( mShared->mGeometryAllocator.Prepare( ctx, b ) ) {
            // Repacking can move live mesh ranges even without membership changes.
            // Refresh embedded offsets and firstIndex together, before either is
            // uploaded; otherwise shaders/indirect draws could address retired data.
            for ( core::u32 slot{}; slot < mShared->mInstanceStates.size(); ++slot ) {
                if ( mShared->mInstanceStates[slot].mEntity != entt::null ) {
                    UpdateStreamOffsets( slot );
                }
            }
            mShared->mMembershipDirty = true;
        }
        PrepareSkinningData( ctx, b );
        if ( mShared->mMembershipDirty ) {
            ++mShared->mMembershipRevision;
            mShared->mMembershipDirty = false;
        }
    }

    auto GeometryCullModule::BuildDrawCommands() -> void {
        ++mMeshDrawRevision;
        ++mShadowCasterRevision;
        // History indexes opaque commands. Membership/alpha/order changes invalidate
        // that identity, while ordinary transforms and camera motion do not.
        mOcclusionHistoryReady = false;
        core::u32 packed{};
        mIndirectCmds.clear();
        mTransparentDraws.clear();

        for ( const auto &batch: mShared->mMeshBatchInfos ) {
            if ( batch.mSlots.empty() ) {
                continue;
            }

            const auto &allocation{ mShared->mGeometryAllocator.Get( batch.mGeometryIndex ) };
            bool continuing{};

            for ( const auto slot: batch.mSlots ) {
                DrawIndexedIndirectCommand command{};
                command.mIndexCount = allocation.mIndexCount;
                command.mFirstIndex = allocation.mFirstIndex;
                // Attribute/cache addresses are already mesh-local, so adding
                // an arena vertex base here would address the wrong vertex.
                command.mVertexOffset = 0;
                command.mInstanceCount = 1;
                command.mFirstInstance = packed;

                if ( packed == mDrawInstances.size() ) {
                    mDrawInstances.push_back( { slot, 0 } );
                    mDrawInstanceUpload.MarkDirty( packed );
                }
                else if ( mDrawInstances[packed].mSlot != slot ) {
                    mDrawInstances[packed] = { slot, 0 };
                    mDrawInstanceUpload.MarkDirty( packed );
                }

                ++packed;

                if ( mShared->mGeometryList[slot].mAlphaMode == core::as<core::u32>( material::AlphaMode::eBlend ) ) {
                    mTransparentDraws.push_back( { 0, command } );
                    continuing = false;
                }
                else if ( continuing && !mOcclusionCullingEnabled ) {
                    ++mIndirectCmds.back().mInstanceCount;
                }
                else {
                    // Never merge across a transparent gap or a mesh boundary.
                    // Hi-Z additionally needs one instance per command: a merged
                    // batch's union bounds would retain every instance for one visible sliver.
                    mIndirectCmds.push_back( command );
                    continuing = true;
                }
            }
        }

        mOpaqueDrawCount = core::as<core::u32>( mIndirectCmds.size() );
        mDrawInstances.resize( packed );

        for ( const auto &draw: mTransparentDraws ) {
            mIndirectCmds.push_back( draw.mCommand );
        }
    }

    auto GeometryCullModule::SortTransparentDraws( bool force ) -> core::u32 {
        const auto &view{ mCamera->GetViewMatrix() };
        bool changed{ force };

        for ( auto &draw: mTransparentDraws ) {
            const auto instance{ draw.mCommand.mFirstInstance };
            const auto center{ view * core::float4{ GetInstanceBounds( instance ).mCenter, 1.0f } };
            const core::f32 depth{ center.z != 0.0f ? -center.z : 0.0f };
            const auto bits{ eastl::bit_cast<core::u32>( depth ) };
            const auto ascending{ bits ^ ( ( bits & 0x80000000u ) ? 0xFFFFFFFFu : 0x80000000u ) };
            const auto objectID{ mShared->mGeometryList[mDrawInstances[instance].mSlot].mObjectID };
            const auto key{ ( core::u64{ ascending ^ 0xFFFFFFFFu } << 32 ) | objectID };
            changed |= draw.mKey != key;
            draw.mKey = key;
        }

        auto firstChanged{ core::as<core::u32>( mIndirectCmds.size() ) };

        if ( !changed ) {
            return firstChanged;
        }

        eastl::sort( mTransparentDraws.begin(), mTransparentDraws.end(), []( const TransparentDraw &left, const TransparentDraw &right ) {
            return left.mKey != right.mKey ? left.mKey < right.mKey
                                           : left.mCommand.mFirstInstance < right.mCommand.mFirstInstance;
        } );

        for ( core::u32 index{}; index < mTransparentDraws.size(); ++index ) {
            const auto draw{ mOpaqueDrawCount + index };
            const auto &command{ mTransparentDraws[index].mCommand };

            if ( mIndirectCmds[draw].mFirstInstance != command.mFirstInstance ) {
                firstChanged = eastl::min( firstChanged, draw );
                mIndirectCmds[draw] = command;
            }
        }

        return firstChanged;
    }

    auto GeometryCullModule::GetInstanceBounds( core::u32 drawInstance ) const -> const InstanceBounds & {
        return mShared->mInstanceStates[mDrawInstances[drawInstance].mSlot].mBounds;
    }

    auto GeometryCullModule::UpdateDrawBounds( CommandContext &context, FGBufferHandle buffer, core::u32 firstReordered ) -> void {
        // Camera culling tests one union per draw; shadows use the instance bounds.
        mDirtyDrawBounds.clear();
        mDrawBounds.resize( mIndirectCmds.size() );
        mInstanceDrawIndices.resize( mShared->mInstanceStates.size(), kInvalidSlot );
        mQueuedBounds.resize( mIndirectCmds.size(), 0 );

        if ( mDrawBounds.empty() ) {
            return;
        }

        if ( context.EnsureBufferCapacity( buffer, mDrawBounds.size() * sizeof( DrawBounds ) ) ) {
            firstReordered = 0;
        }

        const auto update = [&]( core::u32 draw ) {
            const auto &command{ mIndirectCmds[draw] };

            for ( core::u32 index{}; index < command.mInstanceCount; ++index ) {
                mInstanceDrawIndices[mDrawInstances[command.mFirstInstance + index].mSlot] = core::as<core::u32>( draw );
            }
            const auto &first{ GetInstanceBounds( command.mFirstInstance ) };
            auto minimum{ first.mCenter - first.mExtent };
            auto maximum{ first.mCenter + first.mExtent };
            bool cullable{ first.mCullable };

            for ( core::u32 index{ 1 }; index < command.mInstanceCount; ++index ) {
                const auto &bounds{ GetInstanceBounds( command.mFirstInstance + index ) };
                minimum = glm::min( minimum, bounds.mCenter - bounds.mExtent );
                maximum = glm::max( maximum, bounds.mCenter + bounds.mExtent );
                cullable &= bounds.mCullable;
            }

            mDrawBounds[draw] = { core::float4{ ( minimum + maximum ) * 0.5f, 0.0f },
                core::float4{ ( maximum - minimum ) * 0.5f, cullable ? 1.0f : 0.0f } };
            mDirtyDrawBounds.push_back( draw );
        };

        if ( firstReordered < mIndirectCmds.size() ) {
            // Membership/order changes rebuild command correspondence as well.
            for ( core::u32 draw{}; draw < mIndirectCmds.size(); ++draw ) {
                update( draw );
            }
        }
        else {
            // Most Hi-Z commands contain one instance. A moved cube then updates
            // one bounds record instead of revisiting its entire shared-mesh batch.
            // Merged commands still recompute their union when a member moves.
            for ( const auto slot: mShared->mChangedBounds ) {
                const auto draw{ mInstanceDrawIndices[slot] };
                if ( draw < mIndirectCmds.size() && !mQueuedBounds[draw] ) {
                    mQueuedBounds[draw] = 1;
                    update( draw );
                }
            }
            for ( const auto draw: mDirtyDrawBounds ) {
                mQueuedBounds[draw] = 0;
            }
            eastl::sort( mDirtyDrawBounds.begin(), mDirtyDrawBounds.end() );
        }
    }

    auto GeometryCullModule::UpdateDrawDebugFlags() -> void {
        const auto rows{ glm::transpose( mCullingDebugCamera ? mCullingDebugCamera->GetViewProjection() : core::float4x4{ 1.0f } ) };
        const eastl::array<core::float4, 6> planes{
            rows[3] + rows[0], rows[3] - rows[0], rows[3] + rows[1],
            rows[3] - rows[1], rows[2], rows[3] - rows[2]
        };

        for ( core::usize draw{}; draw < mIndirectCmds.size(); ++draw ) {
            const auto &command{ mIndirectCmds[draw] };
            core::u32 flags{};

            if ( mCullingDebugCamera ) {
                const core::float3 center{ mDrawBounds[draw].mCenter };
                const core::float3 extent{ mDrawBounds[draw].mExtent };
                bool cullable{ mDrawBounds[draw].mExtent.w > 0.0f };
                core::u32 classification{ cullable ? 1u : 3u };

                if ( cullable ) {
                    for ( const auto &plane: planes ) {
                        const core::float3 normal{ plane };
                        const float distance{ glm::dot( normal, center ) + plane.w };
                        const float radius{ glm::dot( glm::abs( normal ), extent ) };
                        const float tolerance{ 1e-5f * ( glm::dot( glm::abs( normal ), glm::abs( center ) ) + glm::abs( plane.w ) + radius + 1.0f ) };

                        if ( distance + radius < -tolerance ) {
                            classification = 2;
                            break;
                        }
                    }
                }

                flags = classification << 2;
            }

            for ( core::u32 index{}; index < command.mInstanceCount; ++index ) {
                const auto packed{ command.mFirstInstance + index };
                auto &instance{ mDrawInstances[packed] };

                if ( instance.mDebugFlags != flags ) {
                    instance.mDebugFlags = flags;
                    mDrawInstanceUpload.MarkDirty( packed );
                }
            }
        }
    }

    auto GeometryCullModule::PrepareIndirectDraw( CommandContext &context, core::Blackboard &b ) -> void {
        MKT_BEGIN_PROFILER_NAMED();
        const bool rebuild{ mCommandsDirty };
        const bool updateDebug{ rebuild || mCullingDebugCamera || mHadCullingDebugCamera };

        if ( rebuild ) {
            BuildDrawCommands();
        }

        const auto reordered{ SortTransparentDraws( rebuild ) };
        if ( !rebuild && reordered < mIndirectCmds.size() ) {
            ++mMeshDrawRevision;
        }
        const auto firstChanged{ rebuild ? 0u : reordered };
        auto &info{ b.Get<GeometryCullModuleInfo>() };
        mFirstChangedDraw = firstChanged;

        if ( firstChanged < mIndirectCmds.size() ) {
            const auto count{ core::as<core::u32>( mIndirectCmds.size() ) };
            const auto bytes{ mIndirectCmds.size() * sizeof( DrawIndexedIndirectCommand ) };
            const core::u32 groups{ ( count + kGeometryCullGroupSize - 1 ) / kGeometryCullGroupSize };
            // Fixed records occupy the prefix. Count-enabled culling appends one
            // uint2 (visible/opaque totals) per group at an aligned scratch tail.
            const auto culledBytes{ mUseIndirectCount ? GetGeometryGroupCountOffset( count ) + groups * sizeof( core::uint2 ) : bytes };
            context.EnsureBufferCapacity( info.mIndirectBuffer, culledBytes );

            if ( mOcclusionCullingEnabled ) {
                context.EnsureBufferCapacity( info.mFrustumIndirectBuffer, bytes );
                context.EnsureBufferCapacity( info.mOcclusionSeedIndirectBuffer, bytes );
                context.EnsureBufferCapacity( info.mOcclusionRecoveryIndirectBuffer, bytes );
                if ( context.EnsureBufferCapacity( info.mOcclusionVisibilityBuffer, count * sizeof( core::u32 ) ) ) {
                    mOcclusionHistoryReady = false;
                }
            }

            if ( mUseIndirectCount ) {
                // All/Opaque share the compacted prefix. A second transparent-only
                // range has a CPU-known start, despite the GPU-owned opaque count.
                const auto transparentCount{ count - mOpaqueDrawCount };
                context.EnsureBufferCapacity( info.mCompactedIndirectBuffer,
                    ( count + transparentCount ) * sizeof( DrawIndexedIndirectCommand ) );
                context.EnsureBufferCapacity( info.mDrawGroupOffsets, groups * sizeof( core::u32 ) );
            }

            if ( context.EnsureBufferCapacity( info.mUnculledIndirectBuffer, bytes ) ) {
                mFirstChangedDraw = 0;
            }
        }

        UpdateDrawBounds( context, info.mDrawBoundsBuffer, firstChanged );

        if ( updateDebug ) {
            UpdateDrawDebugFlags();
        }

        for ( auto &batch: mShared->mMeshBatchInfos ) {
            batch.mBoundsDirty = false;
        }

        mHadCullingDebugCamera = mCullingDebugCamera != nullptr;
        mCommandsDirty = false;
    }

    auto GeometryCullModule::UploadIndirectDraw( CommandContext &context, core::Blackboard &b ) -> void {
        const auto &info{ b.Get<GeometryCullModuleInfo>() };

        if ( mFirstChangedDraw < mIndirectCmds.size() ) {
            context.Copy( info.mUnculledIndirectBuffer, core::usize{ mFirstChangedDraw } * sizeof( DrawIndexedIndirectCommand ),
                mIndirectCmds.data() + mFirstChangedDraw, ( mIndirectCmds.size() - mFirstChangedDraw ) * sizeof( DrawIndexedIndirectCommand ) );
        }

        const auto target{ info.mDrawBoundsBuffer };

        for ( core::usize i{}; i < mDirtyDrawBounds.size(); ) {
            const auto first{ mDirtyDrawBounds[i] };
            core::usize count{ 1 };

            while ( i + count < mDirtyDrawBounds.size() && mDirtyDrawBounds[i + count] == first + count ) {
                ++count;
            }

            context.Copy( target, core::usize{ first } * sizeof( DrawBounds ), mDrawBounds.data() + first, count * sizeof( DrawBounds ) );
            i += count;
        }

        mDirtyDrawBounds.clear();
    }

    auto GeometryCullModule::AppendViewDraws( const core::float4x4 &viewProjection,
        eastl::vector<DrawIndexedIndirectCommand> &commands, core::usize capacity,
        core::u32 &testedInstances, core::u32 &culledInstances,
        eastl::vector<GeometryShadowDrawPath> *paths, const GeometryViewDrawOptions &options ) const -> bool {
        MKT_BEGIN_PROFILER();
        const core::usize first{ commands.size() };
        testedInstances = 0;
        culledInstances = 0;
        if ( !mMeshesVisible ) {
            return true;
        }
        const auto rows{ glm::transpose( viewProjection ) };
        // Vulkan/D3D clip depth is [0,w]. The seventh plane optionally clips
        // captures below water, using the same conservative world-space bounds.
        const eastl::array<core::float4, 7> planes{
            rows[3] + rows[0], rows[3] - rows[0], rows[3] + rows[1],
            rows[3] - rows[1], rows[2], rows[3] - rows[2], options.mClipPlane,
        };
        for ( const auto &source: mIndirectCmds ) {
            bool continuing{};
            auto previousPath{ GeometryShadowDrawPath::eGeneral };
            for ( core::u32 offset{}; offset < source.mInstanceCount; ++offset ) {
                const auto instance{ source.mFirstInstance + offset };
                const auto slot{ mDrawInstances[instance].mSlot };
                const auto &geometry{ mShared->mGeometryList[slot] };
                auto path{ GeometryShadowDrawPath::eGeneral };
                if ( paths && geometry.mAlphaMode == core::as<core::u32>( material::AlphaMode::eOpaque ) ) {
                    if ( geometry.mSkinnedPositions != 0 ) {
                        path = GeometryShadowDrawPath::eCached;
                    }
                    else if ( geometry.mSkinningMatricesID <= 0 && geometry.mHasArmature == 0 &&
                        geometry.mFoliageMotion.y == 0 && geometry.mFoliageMotion.z == 0 && geometry.mFoliageMotion.w == 0 ) {
                        path = GeometryShadowDrawPath::eStatic;
                    }
                }
                if ( options.mPositionOnly && path == GeometryShadowDrawPath::eGeneral ) {
                    continuing = false;
                    continue;
                }
                const auto &bounds{ GetInstanceBounds( instance ) };
                ++testedInstances;
                bool visible{ true };
                if ( bounds.mCullable ) {
                    for ( const auto &plane: planes ) {
                        const core::float3 normal{ plane };
                        const core::f32 distance{ glm::dot( normal, bounds.mCenter ) + plane.w };
                        const core::f32 radius{ glm::dot( glm::abs( normal ), bounds.mExtent ) };
                        const core::f32 tolerance{ 1e-5f * ( glm::dot( glm::abs( normal ), glm::abs( bounds.mCenter ) ) +
                            glm::abs( plane.w ) + radius + 1.0f ) };
                        if ( distance + radius < -tolerance ) {
                            visible = false;
                            break;
                        }
                    }
                }
                if ( !visible ) {
                    ++culledInstances;
                    continuing = false;
                    continue;
                }
                auto command{ source };
                command.mFirstInstance = instance;
                command.mInstanceCount = 1;
                command.mVertexOffset = 0;
                if ( path == GeometryShadowDrawPath::eCached ) {
                    command.mVertexOffset = core::as<core::i32>( ( geometry.mSkinnedPositions - mShared->mSkinningCacheAddress ) / kGeometryCachedPositionStride );
                }
                else if ( path == GeometryShadowDrawPath::eStatic ) {
                    command.mVertexOffset = core::as<core::i32>( geometry.mPositionOffset / kGeometryStaticPositionStride );
                    const auto *mesh{ mShared->mInstanceStates[slot].mMesh };
                    if ( bounds.mCullable && options.mShadowResolution != 0 && !mesh->GetShadowLods().empty() ) {
                        const auto level{ mesh->GetShadowLod( viewProjection * geometry.mTransform,
                            options.mShadowResolution, options.mShadowError ) };
                        const auto &lod{ mesh->GetShadowLods()[level] };
                        const auto &allocation{ mShared->mGeometryAllocator.Get( mShared->mInstanceStates[slot].mGeometryIndex ) };
                        command.mFirstIndex = allocation.mShadowFirstIndex + lod.mFirstIndex;
                        command.mIndexCount = lod.mIndexCount;
                    }
                }
                // Preserve stable instance IDs and pose-specific base vertices.
                // Only merge adjacent instances choosing the same index range/LOD.
                if ( continuing && path == previousPath && commands.back().mVertexOffset == command.mVertexOffset &&
                    commands.back().mFirstIndex == command.mFirstIndex && commands.back().mIndexCount == command.mIndexCount ) {
                    ++commands.back().mInstanceCount;
                    continue;
                }
                if ( commands.size() >= capacity ) {
                    commands.resize( first );
                    if ( paths ) {
                        paths->resize( first );
                    }
                    testedInstances = 0;
                    culledInstances = 0;
                    return false;
                }
                commands.push_back( command );
                if ( paths ) {
                    paths->push_back( path );
                }
                previousPath = path;
                continuing = true;
            }
        }
        return true;
    }

    auto GeometryCullModule::AppendHighlightedDraws( eastl::vector<DrawIndexedIndirectCommand> &commands ) const -> void {
        MKT_BEGIN_PROFILER();

        if ( !mMeshesVisible ) {
            return;
        }

        for ( const auto &source: mIndirectCmds ) {
            bool continuing{};

            for ( core::u32 offset{}; offset < source.mInstanceCount; ++offset ) {
                const auto instance{ source.mFirstInstance + offset };
                const auto slot{ mDrawInstances[instance].mSlot };

                if ( !mShared->mGeometryList[slot].mIsHighlighted ) {
                    continuing = false;
                    continue;
                }

                if ( continuing ) {
                    ++commands.back().mInstanceCount;
                }
                else {
                    auto command{ source };
                    command.mFirstInstance = instance;
                    command.mInstanceCount = 1;
                    commands.push_back( command );
                    continuing = true;
                }
            }
        }
    }

    auto GeometryCullModule::GetShadowCasterBatchCount() const -> core::u32 {
        MKT_BEGIN_PROFILER();
        return core::as<core::u32>( mIndirectCmds.size() );
    }

    auto GeometryCullModule::PushTextureID( CommandContext &ctx, renderer::rhi::TextureHandle handle ) -> core::i32 {
        MKT_BEGIN_PROFILER();

        if ( handle.IsEmpty() ) {
            return kInvalidTextureID;
        }

        const auto texture{ ctx.ImportSampledTexture( eastl::move( handle ) ) };
        return core::as<core::i32>( ctx.UseImportedTexture( texture ) );
    }

    auto GeometryCullModule::SetMeshletViewEnabled( bool enabled ) -> void {
        mMeshletViewEnabled = enabled;
    }

    auto GeometryCullModule::GetMeshletCullFrame( CommandContext &context, const GeometryCullModuleInfo &info, bool allowHiZ ) const -> GeometryMeshCullFrame {
        const auto rows{ glm::transpose( mCamera ? mCamera->GetViewProjection() : core::float4x4{ 1.0f } ) };
        return GeometryMeshCullFrame{
            .mPlanes = { rows[3] + rows[0], rows[3] - rows[0], rows[3] + rows[1], rows[3] - rows[1], rows[2], rows[3] - rows[2] },
            .mOcclusionFrame = allowHiZ && info.mOcclusionFrameBuffer.mHandle ? context.GetDeviceBufferAddress( info.mOcclusionFrameBuffer ) : 0,
            .mFrustumEnabled = mCamera && mFrustumCullingEnabled ? 1u : 0u,
        };
    }

    auto GeometryCullModule::GetMeshDrawRevision() const -> core::u64 {
        return mMeshDrawRevision + ( mShared ? mShared->mDrawRevision : 0 );
    }

    auto GeometryCullModule::GetMeshDrawCommands() const -> std::span<const DrawIndexedIndirectCommand> {
        return mMeshesVisible ? std::span<const DrawIndexedIndirectCommand>{ mIndirectCmds.data(), mIndirectCmds.size() } : std::span<const DrawIndexedIndirectCommand>{};
    }

    auto GeometryCullModule::GetMeshAllocation( core::u32 firstInstance ) const -> const MeshAllocation & {
        const auto slot{ mDrawInstances[firstInstance].mSlot };
        return mShared->mGeometryAllocator.Get( mShared->mInstanceStates[slot].mGeometryIndex );
    }

    auto GeometryCullModule::IsMeshDrawCullable( core::u32 firstInstance ) const -> bool {
        const auto slot{ mDrawInstances[firstInstance].mSlot };
        const auto &mesh{ mShared->mGeometryList[slot] };
        return mesh.mHasArmature == 0 && mesh.mSkinningMatricesID <= 0 && mesh.mSkinnedPositions == 0 &&
            !glm::any( glm::notEqual( core::float3{ mesh.mFoliageMotion.y, mesh.mFoliageMotion.z, mesh.mFoliageMotion.w }, core::float3{} ) );
    }

    auto GeometryCullModule::IsMeshDrawBlended( core::u32 firstInstance ) const -> bool {
        const auto slot{ mDrawInstances[firstInstance].mSlot };
        return mShared->mGeometryList[slot].mAlphaMode == core::as<core::u32>( material::AlphaMode::eBlend );
    }

    auto GeometryCullModule::GetMeshletDebugDraws() const -> eastl::vector<MeshletDebugDraw> {
        eastl::vector<MeshletDebugDraw> draws{};

        if ( !mMeshesVisible ) {
            return draws;
        }

        draws.reserve( mIndirectCmds.size() );

        for ( core::u32 index{}; index < mIndirectCmds.size(); ++index ) {
            const auto &command{ mIndirectCmds[index] };
            const auto slot{ mDrawInstances[command.mFirstInstance].mSlot };
            const auto &state{ mShared->mInstanceStates[slot] };
            const auto &allocation{ mShared->mGeometryAllocator.Get( state.mGeometryIndex ) };

            if ( allocation.mMeshlets.mCount == 0 ) {
                continue;
            }

            draws.push_back( MeshletDebugDraw{
                .mDrawIndex = index,
                .mFirstInstance = command.mFirstInstance,
                .mInstanceCount = command.mInstanceCount,
                .mMeshletOffset = allocation.mMeshletOffset,
                .mColorSeed = allocation.mAllocationIndex,
                .mMeshlets = allocation.mMeshlets,
            } );
        }

        return draws;
    }

    auto GeometryCullModule::HasStylizedContours() const -> bool {
        return mHasStylizedContours;
    }

}// namespace mikoto::renderer
