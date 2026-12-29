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

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <Assets/AssetMaterial.hh>
#include <Assets/AssetRegistryService.hh>
#include <Core/Profiler.hh>

#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/DecalModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/Rhi/Utility.hh>

#include <Scene/Camera.hh>
#include <Scene/Components/CoreComponents.hh>
#include <Scene/Components/DecalComponent.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    // The smallest box edge and fade length, so no record maps through a singular matrix or divides by zero.
    static constexpr core::f32 kMinDecalSize{ 1e-3f };
    static constexpr core::f32 kMinFadeLength{ 1e-3f };

    // The buffers' sizes before the first upload grows them.
    static constexpr core::usize kInitialBvhBytes{ sizeof( DecalBvhNode ) };

    auto ReadDecals( FGTask &task, const FrameGraph &graph ) -> FGTask & {
        if ( const auto *decals{ graph.TryGetData<DecalModuleInfo>() } ) {
            task.Reads( decals->mFrame )
                .Reads( decals->mRecords )
                .Reads( decals->mLists )
                .Reads( decals->mIndices )
                .Reads( decals->mBvh )
                .Reads( decals->mDecalBuffer );
        }

        return task;
    }

    auto DecalModule::SetScene( const scene::World *scene ) -> void {
        mScene = scene;
    }

    auto DecalModule::SetCamera( const scene::Camera *camera ) -> void {
        mCamera = camera;
    }

    auto DecalModule::GetDecalCount() const -> core::u32 {
        return static_cast<core::u32>( mRecords.size() );
    }

    auto DecalModule::GetDiagnostics() const -> DecalDiagnostics {
        const auto &statistics{ mClusterLists.GetStatistics() };

        return DecalDiagnostics{
            .mDecals = GetDecalCount(),
            .mMostInCluster = statistics.mMostInCluster,
            .mValid = statistics.mCapacity > 0,
        };
    }

    static auto GetTextureKind( const scene::DecalTexture slot ) -> asset::TextureKind {
        switch ( slot ) {
            case scene::DecalTexture::eNormal:
                return asset::TextureKind::eNormal;
            case scene::DecalTexture::eOrm:
                return asset::TextureKind::ePacked;
            default:
                return asset::TextureKind::eColor;
        }
    }

    auto DecalModule::GetTexture( const filesystem::Path &path, const asset::TextureKind kind ) -> rhi::TextureHandle {
        if ( path.IsEmpty() ) {
            return {};
        }

        const auto key{ std::format( "{}|{}", path.GetPathTyped<std::string>(), static_cast<core::u32>( kind ) ) };
        auto found{ mTextures.find( key ) };

        if ( found == mTextures.end() ) {
            auto handle{ asset::AssetRegistryService::Get()->Load<asset::Texture>( asset::AssetRef<asset::Texture>{ path }, kind ) };
            found = mTextures.emplace( key, eastl::move( handle ) ).first;
        }

        const auto texture{ found->second ? found->second.GetIfReady() : core::Ref<asset::Texture>{} };
        return texture ? texture->GetResource() : rhi::TextureHandle{};
    }

    // The texture's bindless index, and whether its values need converting ( the record's flags ).
    struct DecalTextureBinding {
        core::u32 mIndex{ kDecalInvalidTexture };
        bool mUnormFormat{};
    };

    static auto BindTexture( TransferContext &ctx, const rhi::TextureHandle &texture ) -> DecalTextureBinding {
        if ( !texture || texture->GetDimension() != rhi::TextureDimension::eTexture2D ) {
            return {};
        }

        const auto &format{ rhi::GetFormatInfo( texture->GetFormat() ) };
        return {
            .mIndex = ctx.GetExternalSRV( texture ),
            .mUnormFormat = !format.mIsSRGB && format.mKind != rhi::FormatKind::Float,
        };
    }

    // The look's textures, in scene::DecalTexture order.
    using DecalTextureSet = eastl::array<rhi::TextureHandle, scene::kDecalTextureCount>;

    // One decal's record: the box ( box space to world, the size folded in ), its look and options.
    // @p seconds is how long its flipbook has played.
    static auto MakeRecord( TransferContext &ctx, const core::float4x4 &box, const scene::DecalComponent &decal,
        const scene::DecalSettings &look, const DecalTextureSet &textures, core::f32 opacity, core::f32 seconds ) -> DecalRecord {
        const auto inverse{ glm::inverse( box ) };

        DecalRecord record{};

        // Rows of the inverse: glm stores columns, so row i gathers element i of each column.
        for ( core::u32 row{}; row < 3; ++row ) {
            record.mWorldToDecal[row] = { inverse[0][row], inverse[1][row], inverse[2][row], inverse[3][row] };
            record.mHalfAxes[row] = core::float4{ core::float3{ box[row] } * 0.5f, 0.0f };
        }

        record.mCenter = core::float4{ core::float3{ box[3] }, 1.0f };
        record.mTint = core::float4{ core::float3{ decal.mTint }, decal.mTint.a * opacity };
        record.mUvTransform = { look.mTiling.x, look.mTiling.y, look.mOffset.x, look.mOffset.y };
        record.mFrameRect = scene::GetDecalFrameRect( look.mFrames, decal.mFrame, seconds );
        record.mFactors = { look.mAlbedoMix, look.mNormalStrength, look.mEmissionStrength, look.mRoughness };

        const auto start{ glm::radians( std::clamp( look.mAngleFadeStart, 0.0f, 180.0f ) ) };
        const auto end{ glm::radians( std::clamp( std::max( look.mAngleFadeEnd, look.mAngleFadeStart ), 0.0f, 180.0f ) ) };
        record.mFade = { look.mMetallic, std::cos( start ), std::cos( end ), std::clamp( look.mDepthFade, 0.0f, 1.0f ) };

        const bool fades{ decal.mFadeDistance > 0.0f };
        record.mDistanceFade = { decal.mFadeDistance, fades ? 1.0f / std::max( decal.mFadeLength, kMinFadeLength ) : 0.0f, 0.0f, 0.0f };

        record.mFlags = look.mChannels & scene::kDecalChannelAll;
        record.mFlags |= look.mAffectsTransparent ? kDecalAffectsTransparentBit : 0u;
        record.mFlags |= look.mFrames.mSource != scene::DecalFrameSource::eNone ? kDecalFrameBit : 0u;
        record.mLayers = decal.mLayers & scene::kDecalLayersAll;

        // Colour the hardware does not decode is decoded in the shader.
        const auto texture = [&]( scene::DecalTexture slot ) {
            return BindTexture( ctx, textures[static_cast<core::usize>( slot )] );
        };
        const auto baseColor{ texture( scene::DecalTexture::eBaseColor ) };
        const auto normal{ texture( scene::DecalTexture::eNormal ) };
        const auto orm{ texture( scene::DecalTexture::eOrm ) };
        const auto emission{ texture( scene::DecalTexture::eEmission ) };

        record.mTextures = { baseColor.mIndex, normal.mIndex, orm.mIndex, emission.mIndex };
        record.mFlags |= baseColor.mUnormFormat ? kDecalDecodeBaseColorBit : 0u;
        record.mFlags |= emission.mUnormFormat ? kDecalDecodeEmissionBit : 0u;

        return record;
    }

    auto DecalModule::HasDecals() const -> bool {
        return mScene && mScene->HasAny<scene::DecalComponent>();
    }

    // Meshes with a decal material draw through the DBuffer too; the geometry lists them before the graph runs.
    static auto HasMeshDecals( const FrameGraph &graph ) -> bool {
        const auto *draws{ graph.GetData<GeometrySceneInfo>().mDecalMeshDraws };
        return draws && !draws->empty();
    }

    auto DecalModule::Gather( TransferContext &ctx, FGSamplerHandle sampler ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        mGathered.clear();
        mRecords.clear();
        mMaterialRows.clear();
        mMaterialRowSources.clear();
        mMaterialDecals = 0;

        if ( !mScene ) {
            return;
        }

        const core::float3 eye{ mCamera ? mCamera->GetPosition() : core::float3{} };
        const auto samplerIndex{ ctx.GetSampler( sampler ) };
        core::u32 sequence{};

        const auto add = [&]( const core::float4x4 &box, const scene::DecalComponent &decal, const scene::DecalPlayback &playback, core::f32 opacity, core::f32 seconds ) {
            const auto &look{ playback.GetLook( decal ) };
            DecalTextureSet textures{};
            for ( core::usize slot{}; slot < scene::kDecalTextureCount; ++slot ) {
                const auto role{ static_cast<scene::DecalTexture>( slot ) };
                textures[slot] = GetTexture( look.GetTexture( role ), GetTextureKind( role ) );
            }

            auto record{ MakeRecord( ctx, box, decal, look, textures, opacity, seconds ) };
            record.mSampler = samplerIndex;

            // A material decal draws through the DBuffer with its material's row.
            if ( const auto &material{ look.mMaterial }; !material.IsEmpty() ) {
                if ( const auto row{ GetMaterialRow( material ) }; row != kDecalInvalidTexture ) {
                    record.mFlags |= kDecalMaterialBit;
                    record.mMaterial = row;
                }
            }

            mGathered.push_back( {
                .mRecord = record,
                .mOrder = decal.mSortOrder,
                .mDistance = glm::length( core::float3{ record.mCenter } - eye ),
                .mSequence = sequence++,
            } );
        };

        const auto &registry{ mScene->GetRegistry() };

        for ( const auto [entity, decal, playback, transform, tag]: registry.view<scene::DecalComponent, scene::DecalPlayback, scene::TransformComponent, scene::TagComponent>().each() ) {
            if ( !tag.IsActive() ) {
                continue;
            }

            const auto size{ glm::max( decal.mSize, core::float3{ kMinDecalSize } ) };
            add( transform.GetWorldTransform() * glm::scale( core::float4x4{ 1.0f }, size ), decal, playback, 1.0f, playback.mTime );
        }

        if ( const auto *pool{ scene::FindDecalPool( *mScene ) } ) {
            for ( const auto &pooled: pool->GetDecals() ) {
                add( pooled.mTransform, pooled.mDecal, pooled.mPlayback, scene::DecalPool::GetFade( pooled ), pooled.mAge );
            }
        }

        // Past the budget the nearest are kept; then the sort order decides stacking, and among equal
        // orders the scene's order.
        if ( mGathered.size() > kMaxDecals ) {
            eastl::nth_element( mGathered.begin(), mGathered.begin() + kMaxDecals, mGathered.end(),
                []( const Gathered &a, const Gathered &b ) { return a.mDistance < b.mDistance; } );
            mGathered.resize( kMaxDecals );
        }

        eastl::sort( mGathered.begin(), mGathered.end(), []( const Gathered &a, const Gathered &b ) {
            return a.mOrder != b.mOrder ? a.mOrder < b.mOrder : a.mSequence < b.mSequence;
        } );

        mRecords.reserve( mGathered.size() );

        for ( const auto &gathered: mGathered ) {
            mRecords.push_back( gathered.mRecord );
            mMaterialDecals += ( gathered.mRecord.mFlags & kDecalMaterialBit ) != 0 ? 1u : 0u;
        }
    }

    auto DecalModule::GetMaterialRow( const filesystem::Path &path ) -> core::u32 {
        const auto found{ eastl::find( mMaterialPaths.begin(), mMaterialPaths.end(), path ) };
        const auto index{ static_cast<core::usize>( found - mMaterialPaths.begin() ) };

        // Requested once per path through the asset registry, so the editor's edits show; until it
        // has loaded, or when the path names no surface material, the decal is skipped.
        if ( found == mMaterialPaths.end() ) {
            mMaterialPaths.push_back( path );
            mMaterialAssets.push_back( asset::AssetRegistryService::Get()->Load<asset::Material>( asset::AssetRef<asset::Material>{ path } ) );
            mMaterialSources.emplace_back();
        }

        auto &source{ mMaterialSources[index] };
        if ( !source ) {
            const auto loaded{ mMaterialAssets[index].GetResource() };
            const bool surface{ loaded && dynamic_cast<const material::SurfaceMaterial *>( loaded.GetPtr() ) };
            source = surface ? loaded.As<material::SurfaceMaterial>() : material::SurfaceMaterialHandle{};
        }

        if ( !source ) {
            return kDecalInvalidTexture;
        }

        // One row per material in use this frame, in the order first seen.
        for ( core::u32 row{}; row < mMaterialRows.size(); ++row ) {
            if ( mMaterialRowSources[row] == index ) {
                return row;
            }
        }

        mMaterialRowSources.push_back( static_cast<core::u32>( index ) );
        mMaterialRows.emplace_back();
        return static_cast<core::u32>( mMaterialRows.size() - 1 );
    }

    auto DecalModule::UploadMaterials( TransferContext &ctx, FGBufferHandle buffer ) -> core::u64 {
        mGraphPayload.Begin();

        // The rows: PackMaterialInfo and texture indices, and graph programs appended after them
        // ( GeometryModule::ResolveMaterials does the same for meshes ).
        for ( core::usize row{}; row < mMaterialRows.size(); ++row ) {
            auto &source{ *mMaterialSources[mMaterialRowSources[row]] };
            auto &info{ mMaterialRows[row] };
            info = PackMaterialInfo( source );
            source.RequestTextures();

            if ( !source.GetGraph()->GetProgram().mInstructions.empty() ) {
                info.mGraph = mGraphPayload.Append( ctx, source.GetGraph()->GetProgram() );
                info.mGraph.mConstantMask &= info.mGraph.mConnectedMask;
            }

            PackMaterialTextures( source, info, [&]( material::MapType type ) {
                const auto texture{ source.GetTexture( type ) };
                return texture ? static_cast<core::i32>( ctx.GetExternalSRV( texture ) ) : kInvalidTextureID;
            } );
            FinishMaterialInfo( info );
        }

        const auto rowBytes{ std::max<core::usize>( mMaterialRows.size(), 1 ) * sizeof( MeshMaterialInfo ) };
        const auto programs{ mGraphPayload.Prepare( ctx, buffer, rowBytes ) };

        for ( auto &info: mMaterialRows ) {
            if ( info.mGraph.mProgram ) {
                info.mGraph.mProgram += programs - 1;
            }
        }

        if ( !mMaterialRows.empty() ) {
            ctx.UploadArray( buffer, 0, mMaterialRows );
        }

        mGraphPayload.Upload( ctx, buffer, rowBytes );
        return ctx.GetAddress( buffer );
    }

    // A median-split BVH over the boxes' world bounds, for rays ( Decal_Helpers' ApplyDecalsAtPoint ).
    // Interior nodes hold their left child's index in mMin.w, the right child following it; leaves
    // hold their first record index slot in mMin.w and their count in mMax.w. Both are uint bits.
    auto DecalModule::BuildBvh() -> void {
        mNodes.clear();
        mIndices.clear();
        mBvhBytes.clear();

        // Material decals draw through the DBuffer only ( raster ); rays see the texture decals.
        const auto records{ static_cast<core::u32>( mRecords.size() ) };
        eastl::vector<core::float3> lower( records );
        eastl::vector<core::float3> upper( records );
        eastl::vector<core::float3> centers( records );

        for ( core::u32 index{}; index < records; ++index ) {
            const auto &record{ mRecords[index] };

            if ( ( record.mFlags & kDecalMaterialBit ) != 0 ) {
                continue;
            }

            const core::float3 extent{ glm::abs( core::float3{ record.mHalfAxes[0] } ) + glm::abs( core::float3{ record.mHalfAxes[1] } ) +
                                       glm::abs( core::float3{ record.mHalfAxes[2] } ) };
            centers[index] = core::float3{ record.mCenter };
            lower[index] = centers[index] - extent;
            upper[index] = centers[index] + extent;
            mIndices.push_back( index );
        }

        const auto count{ static_cast<core::u32>( mIndices.size() ) };
        if ( count == 0 ) {
            mIndices.clear();
            return;
        }

        struct Pending {
            core::u32 mNode{};
            core::u32 mFirst{};
            core::u32 mCount{};
        };

        eastl::vector<Pending> pending{ { .mNode = 0, .mFirst = 0, .mCount = count } };
        mNodes.emplace_back();

        while ( !pending.empty() ) {
            const auto work{ pending.back() };
            pending.pop_back();

            core::float3 boundsMin{ std::numeric_limits<core::f32>::max() };
            core::float3 boundsMax{ std::numeric_limits<core::f32>::lowest() };
            core::float3 centerMin{ std::numeric_limits<core::f32>::max() };
            core::float3 centerMax{ std::numeric_limits<core::f32>::lowest() };

            for ( core::u32 slot{ work.mFirst }; slot < work.mFirst + work.mCount; ++slot ) {
                const auto index{ mIndices[slot] };
                boundsMin = glm::min( boundsMin, lower[index] );
                boundsMax = glm::max( boundsMax, upper[index] );
                centerMin = glm::min( centerMin, centers[index] );
                centerMax = glm::max( centerMax, centers[index] );
            }

            auto &node{ mNodes[work.mNode] };
            node.mMin = core::float4{ boundsMin, 0.0f };
            node.mMax = core::float4{ boundsMax, 0.0f };

            if ( work.mCount <= kDecalBvhLeafSize ) {
                node.mMin.w = std::bit_cast<core::f32>( work.mFirst );
                node.mMax.w = std::bit_cast<core::f32>( work.mCount );
                continue;
            }

            // Split at the median along the centres' widest axis.
            const auto spread{ centerMax - centerMin };
            const core::u32 axis{ spread.x >= spread.y && spread.x >= spread.z ? 0u : spread.y >= spread.z ? 1u : 2u };
            const auto half{ work.mCount / 2 };
            const auto first{ mIndices.begin() + work.mFirst };

            eastl::nth_element( first, first + half, first + work.mCount,
                [&]( core::u32 a, core::u32 b ) { return centers[a][axis] < centers[b][axis]; } );

            const auto left{ static_cast<core::u32>( mNodes.size() ) };
            mNodes[work.mNode].mMin.w = std::bit_cast<core::f32>( left );
            mNodes[work.mNode].mMax.w = std::bit_cast<core::f32>( 0u );
            mNodes.emplace_back();
            mNodes.emplace_back();

            pending.push_back( { .mNode = left, .mFirst = work.mFirst, .mCount = half } );
            pending.push_back( { .mNode = left + 1, .mFirst = work.mFirst + half, .mCount = work.mCount - half } );
        }

        const auto nodeBytes{ mNodes.size() * sizeof( DecalBvhNode ) };
        const auto indexBytes{ mIndices.size() * sizeof( core::u32 ) };
        mBvhBytes.resize( nodeBytes + indexBytes );
        std::memcpy( mBvhBytes.data(), mNodes.data(), nodeBytes );
        std::memcpy( mBvhBytes.data() + nodeBytes, mIndices.data(), indexBytes );
    }

    auto DecalModule::RegisterResources( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        auto &info{ graph.GetOrCreate<DecalModuleInfo>() };

        const auto buffer = [&]( const char *name, core::usize bytes ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetSizeBytes( bytes )
                .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
                .SetHeapType( rhi::HeapType::eDeviceLocal ) );
        };

        info.mFrame = buffer( "Decal_Frame", sizeof( DecalFrame ) );
        info.mRecords = buffer( "Decal_Records", sizeof( DecalRecord ) );
        mClusterLists.CreateResources( graph, "Decal", kPassGroup );
        info.mLists = mClusterLists.GetLists();
        info.mIndices = mClusterLists.GetIndices();
        info.mBvh = buffer( "Decal_Bvh", kInitialBvhBytes );
        info.mMaterials = buffer( "Decal_Materials", sizeof( MeshMaterialInfo ) );
        info.mDecalBuffer = buffer( "Decal_DBuffer", kDecalBufferPlaneBytes[0] );
        info.mSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Decal_Sampler" )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetMipLevels( 32.0f )
            .SetWrap( rhi::SamplerWrapMode::eRepeat ) );

        auto upload{ FGTask::Transfer( "Decal_Upload", kPassGroup )
            .CopyDestination( info.mFrame )
            .CopyDestination( info.mRecords )
            .CopyDestination( info.mBvh )
            .CopyDestination( info.mMaterials )
            .CopyDestination( info.mDecalBuffer ) };
        mClusterLists.DeclareResize( upload );

        graph.AddTask( upload.Executes( [this]( TransferContext &ctx, core::Blackboard &b ) -> void {
                const auto &data{ b.Get<DecalModuleInfo>() };
                const auto *prepass{ b.TryGet<PrepassModuleInfo>() };
                const auto grid{ prepass ? prepass->mClusterGrid : core::uint4{} };

                Gather( ctx, data.mSampler );
                BuildBvh();

                const auto *scene{ b.TryGet<GeometrySceneInfo>() };
                mMeshDecals = scene && scene->mMeshesVisible && scene->mDecalMeshDraws ? static_cast<core::u32>( scene->mDecalMeshDraws->size() ) : 0u;

                if ( !mRecords.empty() ) {
                    ( void )ctx.EnsureBufferCapacity( data.mRecords, mRecords.size() * sizeof( DecalRecord ) );
                    ctx.UploadArray( data.mRecords, 0, mRecords );
                }

                if ( !mBvhBytes.empty() ) {
                    ( void )ctx.EnsureBufferCapacity( data.mBvh, mBvhBytes.size() );
                    ctx.UploadArray( data.mBvh, 0, mBvhBytes );
                }

                mClusterLists.Resize( ctx, grid.w );

                const auto materials{ UploadMaterials( ctx, data.mMaterials ) };

                // The DBuffer grows to the view the first time material or DBuffer mesh decals show.
                const auto pixels{ static_cast<core::usize>( mBufferWidth ) * mBufferHeight };
                core::usize planes{};
                for ( const auto bytes: kDecalBufferPlaneBytes ) {
                    planes += bytes;
                }

                const auto bufferDecals{ mMaterialDecals + mMeshDecals };
                const bool decalBuffer{ bufferDecals > 0 && pixels > 0 };
                if ( decalBuffer ) {
                    ( void )ctx.EnsureBufferCapacity( data.mDecalBuffer, pixels * planes );
                }

                const DecalFrame frame{
                    .mGrid = grid,
                    .mRecords = ctx.GetAddress( data.mRecords ),
                    .mLists = ctx.GetAddress( data.mLists ),
                    .mIndices = ctx.GetAddress( data.mIndices ),
                    .mBvh = mNodes.empty() ? 0 : ctx.GetAddress( data.mBvh ),
                    .mMaterials = materials,
                    .mDecalBuffer = decalBuffer ? ctx.GetAddress( data.mDecalBuffer ) : 0u,
                    .mCount = static_cast<core::u32>( mRecords.size() ),
                    .mCapacity = mClusterLists.GetCapacity(),
                    .mBvhNodes = static_cast<core::u32>( mNodes.size() ),
                    .mMaterialDecals = decalBuffer ? bufferDecals : 0u,
                    .mBufferWidth = mBufferWidth,
                    .mBufferHeight = mBufferHeight,
                    .mMeshDecals = decalBuffer ? mMeshDecals : 0u,
                };

                ctx.UploadValue( data.mFrame, 0, frame );
            } ) );
    }

    auto DecalModule::RegisterCulling( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();
        const auto &info{ graph.GetData<DecalModuleInfo>() };

        mClusterLists.RegisterBinning( graph, ClusterBinningDescription{
            .mShader = "DecalCulling_Comp.slang",
            .mIsSorted = true,
            .mReads = [records = info.mRecords]( FGTask &task ) { task.Reads( records ); },
            .mItems = info.mFrame,
            .mItemCount = [this] { return GetDecalCount(); },
            .mRunsWhen = [this] { return HasDecals(); },
        } );
    }

    auto DecalModule::RegisterDecalBuffer( FrameGraph &graph, rhi::RenderResolution resolution ) -> void {
        MKT_BEGIN_PROFILER();

        const auto dimensions{ rhi::GetRenderDimensions( resolution ) };
        mBufferWidth = dimensions.x;
        mBufferHeight = dimensions.y;

        auto &info{ graph.GetOrCreate<DecalModuleInfo>() };
        info.mDecalBufferPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Decal_DBuffer" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "DecalBuffer_Comp.slang", FGStageType::eCompute ) );

        info.mMeshDecalIds = graph.Create( FGTextureDescription{}
            .SetName( "Decal_MeshIds" )
            .SetWidth( static_cast<core::i32>( mBufferWidth ) )
            .SetHeight( static_cast<core::i32>( mBufferHeight ) )
            .SetDimensions( rhi::TextureDimension::eTexture2D )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource )
            .SetFormat( rhi::Format::eRG32_UINT ) );

        // Tested against the prepass depth without writing it: a mesh decal lies on the surface it
        // covers, pulled toward the eye ( kGeometryDecalMeshBit ), so only surfaces in front hide it.
        info.mMeshDecalPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Decal_MeshIds" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .SetDepthFormat( rhi::Format::eD32 )
            .AddColorFormat( rhi::Format::eRG32_UINT )
            .PushShader( "DecalMeshId_Vert.slang", FGStageType::eVertex )
            .PushShader( "DecalMeshId_Frag.slang", FGStageType::ePixel ) );

        const auto &decals{ graph.GetData<DecalModuleInfo>() };
        const auto &prepass{ graph.GetData<PrepassModuleInfo>() };
        const auto &camera{ graph.GetData<CameraModuleInfo>() };
        const auto &scene{ graph.GetData<GeometrySceneInfo>() };

        RegisterMeshDecalIds( graph );

        // Material decals over the prepass's surfaces: its depth, and the decal layers of what the
        // visibility buffer names. DBuffer mesh decals come back
        // from their IDs: the scene tables plus the triangle's indices.
        auto task{ FGTask::Compute( "Decal_DBuffer", kPassGroup ) };
        task.Writes( decals.mDecalBuffer )
            .Reads( decals.mFrame )
            .Reads( decals.mRecords )
            .Reads( decals.mLists )
            .Reads( decals.mIndices )
            .Reads( decals.mMaterials )
            .Reads( decals.mMeshDecalIds )
            .Reads( prepass.mPrepassDepthTarget )
            .Reads( prepass.mVisibilityTarget )
            .Reads( camera.mCameraData );

        UseGeometryScene( task, scene, FGPipelineStage::eComputeShader );
        task.Reads( scene.mIndexBuffer );

        graph.AddTask( task
            .RunsWhen( [this, &graph] { return HasDecals() || HasMeshDecals( graph ); } )
            .Executes( [this]( ComputeContext &ctx, core::Blackboard &b ) -> void {
                if ( mMaterialDecals + mMeshDecals == 0 || mBufferWidth == 0 || mBufferHeight == 0 ) {
                    return;
                }

                const auto &data{ b.Get<DecalModuleInfo>() };
                const auto &prepassData{ b.Get<PrepassModuleInfo>() };

                struct DecalBufferParams {
                    core::u64 mFrame{};
                    core::u64 mCamera{};
                    core::u64 mScene{};
                    core::u32 mDepth{};
                    core::u32 mVisibility{};
                    core::u32 mMeshDecalIds{};
                    core::u32 mSampler{};
                } params{
                    .mFrame = ctx.GetAddress( data.mFrame ),
                    .mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData ),
                    .mScene = ctx.GetAddress( b.Get<GeometrySceneInfo>().mSceneBuffer ),
                    .mDepth = ctx.GetSRV( prepassData.mPrepassDepthTarget ),
                    .mVisibility = ctx.GetSRV( prepassData.mVisibilityTarget ),
                    .mMeshDecalIds = ctx.GetSRV( data.mMeshDecalIds ),
                    .mSampler = ctx.GetSampler( data.mSampler ),
                };

                ctx.SetParameters( params );
                ctx.Bind( data.mDecalBufferPipeline );
                ctx.Dispatch( ( mBufferWidth + kDecalBufferGroupSize - 1 ) / kDecalBufferGroupSize,
                    ( mBufferHeight + kDecalBufferGroupSize - 1 ) / kDecalBufferGroupSize, 1 );
            } ) );
    }

    // The DBuffer mesh decals' IDs, one indexed draw each from the geometry arena ( mesh-local
    // indices ). Without any, the DBuffer pass skips the target ( DecalFrame::mMeshDecals ).
    auto DecalModule::RegisterMeshDecalIds( FrameGraph &graph ) -> void {
        const auto &decals{ graph.GetData<DecalModuleInfo>() };
        const auto &prepass{ graph.GetData<PrepassModuleInfo>() };
        const auto &camera{ graph.GetData<CameraModuleInfo>() };
        const auto &scene{ graph.GetData<GeometrySceneInfo>() };

        auto task{ FGTask::Raster( "Decal_MeshIds", kPassGroup ) };
        task.ColorAttachment( decals.mMeshDecalIds )
            .DepthAttachment( prepass.mPrepassDepthTarget, FGResourceAccess::eRead )
            .IndexBuffer( scene.mIndexBuffer )
            .Reads( FGPipelineStage::eVertexShader, camera.mCameraData );

        UseGeometryScene( task, scene, FGPipelineStage::eVertexShader );

        graph.AddTask( task.RunsWhen( [&graph] { return HasMeshDecals( graph ); } )
            .Executes( [this]( RasterContext &ctx, core::Blackboard &b ) -> void {
            if ( mMeshDecals == 0 || mBufferWidth == 0 || mBufferHeight == 0 ) {
                return;
            }

            const auto &data{ b.Get<DecalModuleInfo>() };
            const auto &sceneData{ b.Get<GeometrySceneInfo>() };

            // Matches DecalMeshIdParams in DecalMeshId_Vert.
            struct DecalMeshIdParams {
                core::u64 mScene{};
                core::u64 mCamera{};
                core::u32 mSlot{};
                core::u32 mPadding{};
            } params{
                .mScene = ctx.GetAddress( sceneData.mSceneBuffer ),
                .mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData ),
            };

            ctx.BeginRender( RenderBeginDescription{}
                .SetRenderArea( rhi::Rect{ static_cast<core::i32>( mBufferWidth ), static_cast<core::i32>( mBufferHeight ) } )
                .AddRenderTarget( data.mMeshDecalIds, rhi::Color{ 0, 0, 0, 0 } )
                .AddDepthTarget( b.Get<PrepassModuleInfo>().mPrepassDepthTarget, rhi::LoadOp::eLoad ) );

            ctx.SetViewport( rhi::ViewportState{}
                .AddViewportAndScissorRect( rhi::Viewport( static_cast<core::f32>( mBufferWidth ), static_cast<core::f32>( mBufferHeight ) ) ) );
            ctx.Bind( data.mMeshDecalPipeline );
            ctx.BindIndexBuffer( sceneData.mIndexBuffer );

            for ( const auto &draw: *sceneData.mDecalMeshDraws ) {
                params.mSlot = draw.mSlot;
                ctx.SetParameters( params );
                ctx.DrawIndexed( draw.mIndexCount, 1, draw.mFirstIndex );
            }

            ctx.EndRender();
        } ) );
    }
}// namespace mikoto::renderer
