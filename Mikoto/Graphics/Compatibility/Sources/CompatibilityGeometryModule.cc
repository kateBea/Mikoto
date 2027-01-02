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

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/matrix.hpp>

#include <EASTL/array.h>
#include <EASTL/hash_set.h>
#include <EASTL/optional.h>
#include <EASTL/sort.h>

#include <Animation/AnimationWorld.hh>
#include <Animation/Utility.hh>

#include <Assets/AssetModel.hh>
#include <Assets/Importer.hh>

#include <Core/Profiler.hh>

#include <FrameGraph/CommandContext.hh>
#include <FrameGraph/FrameGraph.hh>

#include <Graphics/Compatibility/CompatibilityFrameModule.hh>
#include <Graphics/Compatibility/CompatibilityGeometryModule.hh>
#include <Graphics/Compatibility/CompatibilityModules.hh>
#include <Graphics/Core/MeshRenderData.hh>
#include <Graphics/Core/RenderSystem.hh>
#include <Graphics/Core/SceneRenderer.hh>
#include <Graphics/Modules/Geometry/HairWorld.hh>
#include <Graphics/Modules/Overlays/OutlineSet.hh>

#include <Material/SurfaceMaterial.hh>

#include <Rhi/GpuDevice.hh>
#include <Rhi/Utility.hh>

#include <Scene/Camera.hh>
#include <Scene/Component.hh>
#include <Scene/Components/GroomComponent.hh>
#include <Scene/World.hh>

namespace mikoto::graphics {

    // =================================================
    // Meshes
    // =================================================

    static constexpr core::usize kAttributeAlignment{ 16 };
    static constexpr core::usize kInitialAttributeBytes{ 1u << 20 };
    static constexpr core::usize kInitialIndexBytes{ 1u << 18 };

    // A mesh unused for this many frames is dropped; the arena repacks once dead space
    // outweighs the live data and exceeds kRepackThreshold bytes.
    static constexpr core::u64 kEvictionFrames{ 240 };
    static constexpr core::usize kRepackThreshold{ 1u << 22 };

    MKT_NODISCARD static constexpr auto AlignUp( core::usize value, core::usize alignment ) -> core::usize {
        return ( value + alignment - 1 ) & ~( alignment - 1 );
    }

    auto CompatibilityMeshArena::Register( FrameGraph &graph, CompatibilityTargets & ) -> void {
        // Graph buffers start empty: every mesh is uploaded again.
        mEntries.clear();
        mPending.clear();
        mAttributeEnd = mIndexEnd = mLiveAttributeBytes = mLiveIndices = 0;

        mAttributes = graph.Create( FGBufferDescription{}
            .SetName( "Compatibility.MeshAttributes" )
            .SetUsage( rhi::BufferUsageFlagsBits::Vertex | rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( kInitialAttributeBytes ) );
        mIndices = graph.Create( FGBufferDescription{}
            .SetName( "Compatibility.MeshIndices" )
            .SetUsage( rhi::BufferUsageFlagsBits::Index | rhi::BufferUsageFlagsBits::CopyDest )
            .SetFormat( rhi::Format::eR32_UINT )
            .SetSizeBytes( kInitialIndexBytes ) );

        graph.AddTask( FGTask::Transfer( kUploadPass, kPassGroup )
            .CopyDestination( mAttributes )
            .CopyDestination( mIndices )
            .Executes( [this]( TransferContext &context ) {
                Upload( context );
            } ) );
    }

    auto CompatibilityMeshArena::Acquire( const MeshRenderDataHandle &mesh ) -> void {
        auto &entry{ mEntries[mesh.GetPtr()] };

        if ( !entry.mSource ) {
            entry.mSource = mesh;
        }

        entry.mLastFrame = mFrame;
    }

    auto CompatibilityMeshArena::Place( Entry &entry ) -> void {
        const auto &mesh{ *entry.mSource };
        const auto bytes{ AlignUp( mesh.GetAttributes().size(), kAttributeAlignment ) };
        const auto indices{ core::as<core::u32>( mesh.GetIndices().size() ) };
        const auto lodIndices{ core::as<core::u32>( mesh.GetLodIndices().size() ) };

        entry.mRange = CompatibilityMeshRange{
            .mAttributeOffset = mAttributeEnd,
            .mFirstIndex = core::as<core::u32>( mIndexEnd ),
            .mIndexCount = indices,
            .mFirstLodIndex = core::as<core::u32>( mIndexEnd ) + indices,
            .mLodIndexCount = lodIndices,
        };
        entry.mPlaced = true;
        entry.mUploaded = false;

        mAttributeEnd += bytes;
        mIndexEnd += indices + lodIndices;
        mLiveAttributeBytes += bytes;
        mLiveIndices += indices + lodIndices;
    }

    auto CompatibilityMeshArena::Repack() -> void {
        mAttributeEnd = mIndexEnd = mLiveAttributeBytes = mLiveIndices = 0;

        for ( auto &[mesh, entry]: mEntries ) {
            Place( entry );
        }
    }

    auto CompatibilityMeshArena::Prepare( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        bool removed{};

        for ( auto entry{ mEntries.begin() }; entry != mEntries.end(); ) {
            if ( mFrame - entry->second.mLastFrame > kEvictionFrames ) {
                if ( entry->second.mPlaced ) {
                    mLiveAttributeBytes -= AlignUp( entry->second.mSource->GetAttributes().size(), kAttributeAlignment );
                    mLiveIndices -= entry->second.mRange.mIndexCount + entry->second.mRange.mLodIndexCount;
                }

                entry = mEntries.erase( entry );
                removed = true;
            }
            else {
                ++entry;
            }
        }

        const auto dead{ mAttributeEnd - mLiveAttributeBytes };

        if ( removed && dead > mLiveAttributeBytes && dead > kRepackThreshold ) {
            Repack();
        }

        for ( auto &[mesh, entry]: mEntries ) {
            if ( !entry.mPlaced ) {
                Place( entry );
            }
        }

        // Grown storage starts empty ( GrowBuffer copies nothing ): upload everything again.
        bool grown{};
        graph.PrepareResources( [&]( FGResourcePreparationContext &context, core::Blackboard & ) {
            grown |= context.EnsureBufferCapacity( mAttributes, eastl::max<core::usize>( mAttributeEnd, kAttributeAlignment ) );
            grown |= context.EnsureBufferCapacity( mIndices, eastl::max<core::usize>( mIndexEnd, 1 ) * sizeof( core::u32 ) );
        } );

        mPending.clear();

        for ( auto &[mesh, entry]: mEntries ) {
            // Cloth and soft bodies rewrite their streams in place and bump the revision.
            if ( grown || !entry.mUploaded || entry.mUploadedRevision != mesh->GetRevision() ) {
                mPending.push_back( mesh );
                entry.mUploaded = true;
                entry.mUploadedRevision = mesh->GetRevision();
            }
        }

        if ( mPending.empty() ) {
            graph.DisablePass( kUploadPass );
        }
        else {
            graph.EnablePass( kUploadPass );
        }

        ++mFrame;
    }

    auto CompatibilityMeshArena::Find( const MeshRenderData *mesh ) const -> const CompatibilityMeshRange * {
        const auto entry{ mEntries.find( mesh ) };
        return entry != mEntries.end() && entry->second.mPlaced ? &entry->second.mRange : nullptr;
    }

    auto CompatibilityMeshArena::Upload( TransferContext &context ) -> void {
        for ( const auto *mesh: mPending ) {
            const auto &range{ mEntries.at( mesh ).mRange };
            const auto attributes{ mesh->GetAttributes() };
            const auto indices{ mesh->GetIndices() };

            context.Upload( mAttributes, range.mAttributeOffset, attributes.data(), attributes.size() );
            context.Upload( mIndices, core::usize{ range.mFirstIndex } * sizeof( core::u32 ), indices.data(), indices.size_bytes() );

            if ( const auto lodIndices{ mesh->GetLodIndices() }; !lodIndices.empty() ) {
                context.Upload( mIndices, core::usize{ range.mFirstLodIndex } * sizeof( core::u32 ), lodIndices.data(), lodIndices.size_bytes() );
            }
        }
    }

    auto CompatibilityMeshArena::BindIndices( RasterContext &context ) const -> void {
        context.BindIndexBuffer( mIndices );
    }

    auto CompatibilityMeshArena::BindStreams( RasterContext &context, const MeshRenderData &mesh, const CompatibilityMeshRange &range, bool skinned ) const -> void {
        const auto &offsets{ mesh.GetOffsets() };
        const auto streamCount{ skinned ? kSkinnedStreamCount : kStreamCount };

        for ( core::u32 stream{}; stream < streamCount; ++stream ) {
            context.BindVertexBuffer( mAttributes, kStreamStrides[stream], stream, range.mAttributeOffset + offsets[stream] );
        }
    }

    // =================================================
    // Shadows
    // =================================================

    static constexpr core::u32 kLowResolution{ 512 };
    static constexpr core::u32 kMediumResolution{ 1024 };
    static constexpr core::u32 kHighResolution{ 2048 };
    static constexpr core::u32 kUltraResolution{ 3072 };

    // Above this |cos| the sun is too close to the world up axis to build a view from it.
    static constexpr core::f32 kParallelUpThreshold{ 0.99f };
    static constexpr core::float3 kWorldUp{ 0.0f, 1.0f, 0.0f };
    static constexpr core::float3 kAlternateUp{ 0.0f, 0.0f, 1.0f };

    // The map's tiles; matches kShadowTilesPerSide in CompatibilityPBR_Frag.slang.
    static constexpr core::u32 kTilesPerSide{ 2 };
    static_assert( kTilesPerSide * kTilesPerSide == kCompatibilityShadowCascades );

    // How far the splits lean from evenly spaced to logarithmic.
    static constexpr core::f32 kSplitLogarithmicWeight{ 0.8f };
    static constexpr core::f32 kMinimumSplitDepth{ 0.1f };

    // The part of the camera's view one cascade covers, as view-space depths.
    struct ShadowSlice {
        core::f32 mNear{};
        core::f32 mFar{};
    };

    // The practical split scheme: a weighted mean of even and logarithmic splits,
    //
    //   z_i = w n ( f / n )^( i / m ) + ( 1 - w )( n + ( i / m )( f - n ) )
    //
    // Zhang et al., "Parallel-Split Shadow Maps for Large-Scale Virtual Environments", 2006.
    MKT_NODISCARD static auto GetSplitDepth( core::f32 nearDepth, core::f32 farDepth, core::usize index ) -> core::f32 {
        const core::f32 part{ core::as<core::f32>( index ) / core::as<core::f32>( kCompatibilityShadowCascades ) };
        const core::f32 logarithmic{ nearDepth * std::pow( farDepth / nearDepth, part ) };
        const core::f32 even{ glm::mix( nearDepth, farDepth, part ) };
        return glm::mix( even, logarithmic, kSplitLogarithmicWeight );
    }

    struct SliceSphere {
        core::f32 mDepth{};// Of its center along the view.
        core::f32 mRadius{};
    };

    // The smallest sphere around a slice centered on the view axis. Its size does not change as the camera
    // turns, so the map's texels stay put. With k^2 the squared slope of the frustum's corners, the center lies
    // at ( n + f )( 1 + k^2 ) / 2 or, for wide slices, on the far plane.
    MKT_NODISCARD static auto GetSliceSphere( const scene::Camera &camera, const ShadowSlice &slice ) -> SliceSphere {
        const auto &projection{ camera.GetProjection() };
        const core::float2 halfExtent{ 1.0f / glm::abs( projection[0][0] ), 1.0f / glm::abs( projection[1][1] ) };
        const core::f32 cornerSquared{ glm::dot( halfExtent, halfExtent ) };
        const core::f32 middle{ ( slice.mNear + slice.mFar ) * 0.5f };

        if ( camera.IsOrthographic() ) {
            const core::f32 halfLength{ ( slice.mFar - slice.mNear ) * 0.5f };
            return { .mDepth = middle, .mRadius = std::sqrt( halfLength * halfLength + cornerSquared ) };
        }

        const core::f32 depth{ glm::min( middle * ( 1.0f + cornerSquared ), slice.mFar ) };
        const core::f32 toFar{ slice.mFar - depth };
        return { .mDepth = depth, .mRadius = std::sqrt( toFar * toFar + slice.mFar * slice.mFar * cornerSquared ) };
    }

    // One cascade: an orthographic view around the slice, snapped to its texels so it does not shimmer, that
    // reaches casterDistance toward the light for what casts into it.
    // https://learn.microsoft.com/en-us/windows/win32/dxtecharts/common-techniques-to-improve-shadow-depth-maps
    MKT_NODISCARD static auto ComputeShadowMatrix( const scene::Camera &camera, const core::float3 &direction, const ShadowSlice &slice,
        core::f32 casterDistance, core::u32 resolution ) -> core::float4x4 {
        const auto up{ glm::abs( glm::dot( direction, kWorldUp ) ) > kParallelUpThreshold ? kAlternateUp : kWorldUp };
        const auto lightView{ glm::lookAtRH( core::float3{}, direction, up ) };
        const auto cameraTransform{ glm::inverse( camera.GetViewMatrix() ) };
        const auto forward{ -core::float3{ cameraTransform[2] } };
        const auto sphere{ GetSliceSphere( camera, slice ) };
        const core::f32 radius{ sphere.mRadius };
        const auto center{ lightView * core::float4{ camera.GetPosition() + forward * sphere.mDepth, 1.0f } };
        const core::f32 texel{ 2.0f * radius / core::as<core::f32>( resolution ) };
        const core::float2 snapped{ glm::round( core::float2{ center } / texel ) * texel };

        return glm::orthoRH_ZO( snapped.x - radius, snapped.x + radius, snapped.y - radius, snapped.y + radius,
                   -center.z - radius - casterDistance, -center.z + radius ) * lightView;
    }

    MKT_NODISCARD static auto GetTileViewport( core::usize cascade, core::u32 resolution ) -> rhi::Viewport {
        const auto column{ core::as<core::f32>( ( cascade % kTilesPerSide ) * resolution ) };
        const auto row{ core::as<core::f32>( ( cascade / kTilesPerSide ) * resolution ) };
        const auto size{ core::as<core::f32>( resolution ) };
        return rhi::Viewport{ column, column + size, row, row + size, 0.0f, 1.0f };
    }

    auto CompatibilityShadowModule::GetResolution( ShadowMapQuality quality ) -> core::u32 {
        switch ( quality ) {
            case ShadowMapQuality::eLow:
                return kLowResolution;
            case ShadowMapQuality::eHigh:
                return kHighResolution;
            case ShadowMapQuality::eUltra:
                return kUltraResolution;
            default:
                return kMediumResolution;
        }
    }

    auto CompatibilityShadowModule::Register( FrameGraph &graph, CompatibilityTargets &targets, const CompatibilityGeometryModule &geometry,
        const CompatibilityEnvironmentModule &environment ) -> void {
        const auto size{ targets.mShadowResolution * kTilesPerSide };

        targets.mShadowMap = graph.Create( FGTextureDescription{}
            .SetName( "Compatibility.ShadowMap" )
            .SetWidth( size )
            .SetHeight( size )
            .SetFormat( kCompatibilityShadowFormat )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource ) );
        targets.mShadowDepth = graph.Create( FGTextureDescription{}
            .SetName( "Compatibility.ShadowDepth" )
            .SetWidth( size )
            .SetHeight( size )
            .SetFormat( kCompatibilityDepthFormat )
            .SetUsage( rhi::TextureUsageFlagsBits::DepthTarget ) );

        auto task{ FGTask::Raster( kPass, kPassGroup ) };
        CompatibilityEnvironmentModule::DeclareReads( task, targets );
        geometry.DeclareMeshReads( task );

        graph.AddTask( task
            .DepthAttachment( targets.mShadowDepth )
            .ColorAttachment( targets.mShadowMap )
            .Executes( [this, &targets, &geometry, &environment]( RasterContext &context ) {
                const auto resolution{ targets.mShadowResolution };
                const rhi::Extent2D extent{ .mWidth = resolution * kTilesPerSide, .mHeight = resolution * kTilesPerSide };
                BeginCompatibilityTarget( context, targets.mShadowMap, targets.mShadowDepth, extent, rhi::kColorWhite );// Farthest depth.

                for ( core::usize cascade{}; cascade < kCompatibilityShadowCascades; ++cascade ) {
                    context.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( GetTileViewport( cascade, resolution ) ) );
                    geometry.DrawShadows( context, targets, environment, CompatibilityFrameConstants{
                        .mViewProjection = mMatrices[cascade],
                    } );
                }

                context.EndRender();
            } ) );
    }

    auto CompatibilityShadowModule::Prepare( const scene::World &scene, const scene::Camera &camera, core::usize casters,
        const SceneRenderSettings &settings, core::u32 resolution ) -> bool {
        MKT_BEGIN_PROFILER();

        Clear();

        if ( !casters ) {
            return false;
        }

        core::float3 direction{};
        core::u32 index{};

        // The sun casts the one shadow when it can ( World::FindSunLight ), else the first directional caster.
        const auto sun{ scene.FindSunLight() };
        bool sunPicked{};

        // The same active-light order and limit as the frame constants.
        for ( const auto &[entity, tag, transform, component]:
            scene.GetRegistry().view<scene::TagComponent, scene::TransformComponent, scene::LightComponent>().each() ) {
            const auto type{ component.GetActiveType() };

            if ( !tag.IsActive() || ( type != LightType::eDirectional && type != LightType::ePoint && type != LightType::eSpot ) ) {
                continue;
            }

            ++mDiagnostics.mActiveLights[core::as<core::usize>( type )];
            ++index;

            if ( !sunPicked && type == LightType::eDirectional && component.Get<DirectionalLight>().IsShadowCaster() ) {
                const bool isSun{ sun && tag.GetGuid() == sun->mGuid };

                if ( !mLightIndex || isSun ) {
                    direction = component.Get<DirectionalLight>().GetWorldDirection( transform.GetWorldTransform() );
                    mLightIndex = index;
                    sunPicked = isSun;
                }
            }

            if ( index == kCompatibilityMaxLights ) {
                break;
            }
        }

        if ( !mLightIndex || glm::dot( direction, direction ) <= 0.0f ) {
            mLightIndex = 0;
            return false;
        }

        const core::f32 nearDepth{ glm::max( camera.GetNearPlane(), kMinimumSplitDepth ) };
        const core::f32 farDepth{ glm::max( glm::min( camera.GetFarPlane(), settings.mShadowDistance ), nearDepth + kMinimumSplitDepth ) };

        for ( core::usize cascade{}; cascade < kCompatibilityShadowCascades; ++cascade ) {
            const ShadowSlice slice{
                .mNear = GetSplitDepth( nearDepth, farDepth, cascade ),
                .mFar = GetSplitDepth( nearDepth, farDepth, cascade + 1 ),
            };
            mMatrices[cascade] = ComputeShadowMatrix( camera, glm::normalize( direction ), slice, settings.mShadowDistance, resolution );
        }

        mDiagnostics.mMappedLights[core::as<core::usize>( LightType::eDirectional )] = 1;
        mDiagnostics.mSubmittedMaps = 1;
        mDiagnostics.mCasterBatches = core::as<core::u32>( casters );
        mDiagnostics.mSubmittedBatches = mDiagnostics.mCasterBatches;

        return true;
    }

    auto CompatibilityShadowModule::Clear() -> void {
        mMatrices = {};
        mLightIndex = 0;
        mDiagnostics = {};
    }

    // =================================================
    // Geometry
    // =================================================

    // Match CompatibilitySurface.slang and CompatibilityPBR_Frag.slang.
    static constexpr core::u32 kDrawSlot{ 1 };
    static constexpr core::u32 kMaterialSamplerSlot{ 2 };
    static constexpr core::u32 kJointSlot{ 4 };// CompatibilityPBR_Vert.slang
    static constexpr core::u32 kShadowMapSlot{ 16 };
    static constexpr core::u32 kFirstMaterialTextureSlot{ 19 };

    static constexpr core::u32 kDoubleSided{ 1u };
    static constexpr core::u32 kMirrored{ 2u };
    static constexpr core::u32 kBaseColorSRGB{ 1u };
    static constexpr core::u32 kEmissiveSRGB{ 2u };
    static constexpr core::u32 kRoughnessInRed{ 4u };
    static constexpr core::u32 kHardPixels{ 8u };

    // Normal-incidence reflectance of a dielectric of index n: F0 = ( ( n - 1 ) / ( n + 1 ) )^2; OpenPBR's
    // default specular_ior 1.5 gives 0.04, for draws without a material.
    static constexpr core::f32 kDefaultDielectricF0{ 0.04f };

    MKT_NODISCARD static auto GetDielectricF0( const core::f32 ior ) -> core::f32 {
        const auto ratio{ ( ior - 1.0f ) / ( ior + 1.0f ) };
        return ratio * ratio;
    }

    static constexpr eastl::array kMaterialMaps{
        material::MapType::eBaseColor, material::MapType::eMetalnessRoughness, material::MapType::eNormal,
        material::MapType::eOcclusion, material::MapType::eEmission,
    };

    struct VertexAttribute {
        const char *mSemantic{};
        core::u32 mLocation{};
        rhi::Format mFormat{};
    };

    // Hair as cards.
    static constexpr core::f32 kHairCutoff{ 0.35f };
    static constexpr core::f32 kHairRoughness{ 0.5f };

    // Selects the skinned variant of CompatibilityPBR_Vert.slang.
    static constexpr eastl::string_view kSkinnedMacro{ "MKT_COMPATIBILITY_SKINNED" };

    static constexpr core::cstr kVertexShader{ "../compatibility/slang/CompatibilityPBR_Vert.slang" };
    static constexpr core::cstr kSurfaceShader{ "../compatibility/slang/CompatibilityPBR_Frag.slang" };
    static constexpr core::cstr kSelectionShader{ "../compatibility/slang/CompatibilitySelection_Frag.slang" };
    static constexpr core::cstr kShadowShader{ "../compatibility/slang/CompatibilityShadow_Frag.slang" };

    // CompatibilityPBR_Vert.slang inputs, fed from the MeshRenderData streams; the skinned variant reads
    // those from Joints0 on.
    static constexpr eastl::array<eastl::pair<MeshStream, VertexAttribute>, CompatibilityMeshArena::kSkinnedStreamCount> kVertexAttributes{ {
        { MeshStream::Position, { "POSITION", 0, rhi::Format::eRGB32_FLOAT } },
        { MeshStream::Normal, { "NORMAL", 1, rhi::Format::eRGB32_FLOAT } },
        { MeshStream::Color, { "COLOR", 3, rhi::Format::eRGBA32_FLOAT } },
        { MeshStream::UV0, { "TEXCOORD", 2, rhi::Format::eRG32_FLOAT } },
        { MeshStream::UV1, { "TEXCOORD", 4, rhi::Format::eRG32_FLOAT } },
        { MeshStream::Joints0, { "JOINTS", 5, rhi::Format::eRGBA32_UINT } },
        { MeshStream::Weights0, { "WEIGHTS", 6, rhi::Format::eRGBA32_FLOAT } },
        { MeshStream::Joints1, { "JOINTS", 7, rhi::Format::eRGBA32_UINT } },
        { MeshStream::Weights1, { "WEIGHTS", 8, rhi::Format::eRGBA32_FLOAT } },
    } };

    /** The draw constant buffer ( CompatibilitySurface.slang, slot kDrawSlot ). */
    struct alignas( 16 ) CompatibilityDrawConstants {
        core::float4x4 mWorld{ 1.0f };
        core::float4x4 mNormalMatrix{ 1.0f };
        core::float4 mBaseColor{ 1.0f };
        core::float4 mEmission{};// Emissive radiance, occlusion strength in W.
        core::float4 mSurface{ 0.0f, 1.0f, 0.0f, 0.0f };// base_metalness, specular_roughness, normal scale, mask cut-off.
        core::uint4 mObject{};// ID, highlighted, alpha mode, blend pass.
        core::float4 mUVTransform{ 1.0f, 1.0f, 0.0f, 0.0f };
        core::uint4 mUVSets{};// Base colour, metalness-roughness, normal and occlusion maps.
        core::uint4 mMaterial{};// Emission UV set, side flags, material::SurfaceModel, how the textures are read.
        core::float4 mCheckerboardColorA{};// RGB tint, CheckerboardSettings::GetKind in W.
        core::float4 mCheckerboardColorB{};// RGB tint, world-space cell size in W.
        core::float4 mCheckerboardOffset{};// line width in W
        core::float4 mLayers{ kDefaultDielectricF0, kDefaultDielectricF0, 0.0f, 0.0f };// dielectric F0, coat F0, coat_weight, coat_roughness.
        core::float4 mAnimeTint{ 1.0f };// of the shade, the edge in W
        core::float4 mAnime{};// softness, own light, brightness, material::AnimePart
    };

    MKT_NODISCARD static auto IsSRGB( const rhi::TextureHandle &texture ) -> bool {
        return texture && rhi::GetFormatInfo( texture->GetFormat() ).mIsSRGB;
    }

    // What the ID pass writes beside the actor: bit 0 selected, bits 1 to 15 the outline group and
    // bits 16 to 31 its style. Matches CompatibilityOutline_Frag.slang.
    MKT_NODISCARD static auto PackCompatibilityOutline( bool selected, const OutlineSet::Item *item ) -> core::u32 {
        constexpr core::u32 kGroupShift{ 1 };
        constexpr core::u32 kStyleShift{ 16 };
        const auto style{ item ? glm::min( item->mStyle, kMaxCompatibilityOutlineStyles - 1 ) : 0u };
        return ( selected ? 1u : 0u ) | ( item ? item->mGroup << kGroupShift | style << kStyleShift : 0u );
    }

    MKT_NODISCARD static auto MakeDrawConstants( const material::SurfaceMaterial *surface, const core::float4x4 &world,
        const core::float4x4 &normalMatrix, core::u32 id, core::u32 outline, bool blendPass ) -> CompatibilityDrawConstants {
        CompatibilityDrawConstants constants{
            .mWorld = world,
            .mNormalMatrix = normalMatrix,
            .mObject = { id, outline, 0u, blendPass ? 1u : 0u },
            .mMaterial = { 0u, glm::determinant( core::float3x3{ world } ) < 0.0f ? kMirrored : 0u, 0u, 0u },
        };

        if ( !surface ) {
            return constants;
        }

        const auto &checker{ surface->GetCheckerboard() };
        const auto &parameters{ surface->GetOpenPbr() };
        const auto uvSet{ [&]( material::MapType type ) { return core::as<core::u32>( surface->GetUvSet( type ) ); } };
        constants.mBaseColor = { parameters.mBase.mColor * parameters.mBase.mWeight, parameters.mGeometry.mOpacity };
        constants.mObject.z = core::as<core::u32>( surface->GetAlphaMode() );
        constants.mEmission = core::float4{ material::GetOpenPbrEmissionRadiance( parameters ), surface->GetOcclusionStrength() };
        constants.mUVTransform = surface->GetUvTransform();
        constants.mCheckerboardColorA = { checker.mColorA, checker.GetKind() };
        constants.mCheckerboardColorB = { checker.mColorB, checker.mCellSize };
        constants.mCheckerboardOffset = { checker.mOffset, checker.mLineWidth };
        constants.mUVSets = {
            uvSet( material::MapType::eBaseColor ),
            uvSet( material::MapType::eMetalnessRoughness ),
            uvSet( material::MapType::eNormal ),
            uvSet( material::MapType::eOcclusion ),
        };
        constants.mMaterial.x = uvSet( material::MapType::eEmission );
        constants.mMaterial.y |= surface->IsDoubleSided() ? kDoubleSided : 0u;
        constants.mMaterial.z = core::as<core::u32>( surface->GetModel() );
        constants.mMaterial.w |= IsSRGB( surface->GetTexture( material::MapType::eBaseColor ) ) ? kBaseColorSRGB : 0u;
        constants.mMaterial.w |= IsSRGB( surface->GetTexture( material::MapType::eEmission ) ) ? kEmissiveSRGB : 0u;
        constants.mMaterial.w |= ( GetTextureChannelBits( *surface ) & kMaterialRoughnessInRedBit ) != 0 ? kRoughnessInRed : 0u;
        constants.mMaterial.w |= surface->HasHardPixels() ? kHardPixels : 0u;
        // specular_weight scales the dielectric's F0 ( OpenPBR's modulated reflectance ).
        constants.mLayers = { GetDielectricF0( parameters.mSpecular.mIor ) * parameters.mSpecular.mWeight, GetDielectricF0( parameters.mCoat.mIor ),
            parameters.mCoat.mWeight, parameters.mCoat.mRoughness };
        const auto &anime{ surface->GetAnime() };
        constants.mAnimeTint = { anime.mShadowTints.front(), anime.mEdge };
        constants.mAnime = { anime.mSoftness, anime.mOwnLight, anime.mBrightness, core::as<core::f32>( anime.mPart ) };
        constants.mSurface = {
            parameters.mBase.mMetalness,
            parameters.mSpecular.mRoughness,
            surface->GetTexture( material::MapType::eNormal ) ? surface->GetNormalScale() : 0.0f,
            surface->GetAlphaMode() == material::AlphaMode::eMask ? surface->GetAlphaCutoff() : 0.0f,
        };

        return constants;
    }

    // Whether a view sees the mesh's bounds. A light's maps also need what stands before their near plane, so there
    // depth is left to the pass.
    MKT_NODISCARD static auto IsInView( const MeshRenderData &mesh, const core::float4x4 &world, const core::float4x4 &viewProjection, const bool testsDepth ) -> bool {
        // Inward planes in the mesh's own space: left, right, bottom, top, near, far.
        const auto rows{ glm::transpose( viewProjection * world ) };
        const eastl::array planes{ rows[3] + rows[0], rows[3] - rows[0], rows[3] + rows[1], rows[3] - rows[1], rows[2], rows[3] - rows[2] };

        return eastl::all_of( planes.begin(), testsDepth ? planes.end() : planes.begin() + 4, [&mesh]( const core::float4 &plane ) {
            const auto distance{ glm::dot( core::float3{ plane }, mesh.GetSortCenter() ) + plane.w };
            const auto reach{ glm::dot( glm::abs( core::float3{ plane } ), mesh.GetBoundsExtent() ) };
            return distance + reach >= 0.0f;
        } );
    }

    // The coarsest level whose error stays under the limit, or whose height on the screen, where one was set by hand.
    MKT_NODISCARD static auto SelectLevel( const MeshRenderData &mesh, const core::float4x4 &world, const scene::Camera &camera,
        const core::f32 maximumError, const core::uint2 size ) -> core::u32 {
        const auto lods{ mesh.GetLods() };

        if ( maximumError <= 0.0f || lods.size() < 2 ) {
            return 0;
        }

        const auto scale{ glm::max( glm::length( core::float3{ world[0] } ), glm::max( glm::length( core::float3{ world[1] } ), glm::length( core::float3{ world[2] } ) ) ) };
        const auto radius{ glm::length( mesh.GetBoundsExtent() ) * scale };
        const auto &projection{ camera.GetProjection() };
        const bool hasPerspective{ projection[3][3] == 0.0f };
        const auto center{ camera.GetViewMatrix() * world * core::float4{ mesh.GetSortCenter(), 1.0f } };
        const auto distance{ hasPerspective ? glm::length( core::float3{ center } ) - radius : 1.0f };

        if ( distance <= 0.0f ) {
            return 0;
        }

        const auto pixels{ glm::abs( projection[1][1] ) * 0.5f * static_cast<core::f32>( size.y ) / distance };
        const auto height{ radius * glm::abs( projection[1][1] ) / distance };
        core::u32 level{};

        while ( level + 1 < lods.size() ) {
            const auto &next{ lods[level + 1] };

            if ( next.mScreenHeight > 0.0f ? height > next.mScreenHeight : next.mError * scale * pixels > maximumError ) {
                break;
            }

            ++level;
        }

        return level;
    }

    MKT_NODISCARD static auto MakeVertexStream( core::u32 slot ) -> rhi::VertexBindingDescription {
        return rhi::VertexBindingDescription{}
            .SetBinding( slot )
            .SetStride( CompatibilityMeshArena::kStreamStrides[slot] )
            .SetInputRate( rhi::InputRate::ePerVertex );
    }

    // One vertex stream per MeshRenderData stream, in the arena ( see CompatibilityMeshArena ).
    static auto AddVertexStreams( FGPipelineDescription &description, core::u32 first, core::u32 last ) -> void {
        for ( auto i{ first }; i < last; ++i ) {
            const auto &[stream, attribute]{ kVertexAttributes[i] };
            const auto slot{ static_cast<core::u32>( stream ) };

            description.AddVertexStream( MakeVertexStream( slot ) )
                .AddVertexAttribute( rhi::VertexAttributeDescription{}
                    .SetName( attribute.mSemantic )
                    .SetLocation( attribute.mLocation )
                    .SetBinding( slot )
                    .SetFormat( attribute.mFormat ) );
        }
    }

    auto CompatibilityGeometryModule::CreatePipelines( FrameGraph &graph, const FGPipelineDescription &description ) -> Pipelines {
        auto skinned{ description };
        AddVertexStreams( skinned, CompatibilityMeshArena::kStreamCount, CompatibilityMeshArena::kSkinnedStreamCount );
        skinned.SetName( description.mName + "Skinned" )
            .AddMacro( kSkinnedMacro )
            .AddBinding( rhi::BindingLayoutItem::ConstantBuffer( kJointSlot ) );

        return Pipelines{
            .mRigid = graph.Create( description ),
            .mSkinned = graph.Create( skinned ),
        };
    }

    auto CompatibilityGeometryModule::GetSkinnedStages() -> eastl::vector<ShaderStageRequest> {
        eastl::vector<ShaderStageRequest> stages{};

        for ( const auto *shader: { kVertexShader, kSurfaceShader, kSelectionShader, kShadowShader } ) {
            stages.push_back( {
                .mUri = shader,
                .mStage = shader == kVertexShader ? rhi::ShaderType::eVertex : rhi::ShaderType::ePixel,
                .mMacros = { { .mName = eastl::string{ kSkinnedMacro } } },
            } );
        }

        return stages;
    }

    auto CompatibilityGeometryModule::Register( FrameGraph &graph, const CompatibilityMeshArena &meshes ) -> void {
        MKT_BEGIN_PROFILER();

        mMeshes = &meshes;

        auto description{ FGPipelineDescription{}
            .SetName( "Compatibility.OpaquePipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( true )
            .SetBlendEnable( false )
            .AddColorFormat( kCompatibilitySceneFormat )
            .SetDepthFormat( kCompatibilityDepthFormat )
            .PushShader( kVertexShader, FGStageType::eVertex )
            .PushShader( kSurfaceShader, FGStageType::ePixel )
            .SetBindingVisibility( rhi::ShaderFlagsBits::Vertex | rhi::ShaderFlagsBits::Pixel )
            .AddBinding( rhi::BindingLayoutItem::ConstantBuffer( kCompatibilityFrameSlot ) )
            .AddBinding( rhi::BindingLayoutItem::ConstantBuffer( kDrawSlot ) )
            .AddBinding( rhi::BindingLayoutItem::Sampler( kMaterialSamplerSlot ) )
            .AddBinding( rhi::BindingLayoutItem::TextureSRV( kShadowMapSlot ) ) };

        AddVertexStreams( description, 0, CompatibilityMeshArena::kStreamCount );

        for ( core::u32 i{}; i < kMaterialMaps.size(); ++i ) {
            description.AddBinding( rhi::BindingLayoutItem::TextureSRV( kFirstMaterialTextureSlot + i ) );
        }

        CompatibilityEnvironmentModule::AddSourceBindings( description );
        CompatibilityEnvironmentModule::AddLightingBindings( description );
        mOpaquePipelines = CreatePipelines( graph, description );

        // glTF BLEND: source-over composition with opaque depth still tested.
        // https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#alpha-coverage
        auto blend{ description };
        mBlendPipelines = CreatePipelines( graph, blend
            .SetName( "Compatibility.BlendPipeline" )
            .SetBlendEnable( true )
            .SetDepthWrite( false ) );

        auto selection{ description };
        selection.mColorFormats.clear();
        selection.mShaders.erase( FGStageType::ePixel );
        mSelectionPipelines = CreatePipelines( graph, selection
            .SetName( "Compatibility.SelectionPipeline" )
            .AddColorFormat( kCompatibilitySelectionFormat )
            .PushShader( kSelectionShader, FGStageType::ePixel ) );

        auto shadow{ description };
        shadow.mColorFormats.clear();
        shadow.mShaders.erase( FGStageType::ePixel );
        mShadowPipelines = CreatePipelines( graph, shadow
            .SetName( "Compatibility.ShadowPipeline" )
            .AddColorFormat( kCompatibilityShadowFormat )
            .PushShader( kShadowShader, FGStageType::ePixel ) );
    }

    auto CompatibilityGeometryModule::DeclareMeshReads( FGTask &task ) const -> void {
        task.VertexBuffer( mMeshes->GetAttributes() ).IndexBuffer( mMeshes->GetIndices() );
    }

    auto CompatibilityGeometryModule::AddPalette( const animation::AnimationWorld &animations, core::u64 animator, const asset::MeshNode &node ) -> core::u32 {
        const auto *source{ animations.Find( animator ) };
        const auto &binding{ node.GetSkinBinding() };

        if ( !source || binding.mJoints.empty() || binding.mJoints.size() > kCompatibilityMaxJoints ) {
            return kNoPalette;
        }

        const auto &pose{ source->GetJointModelMatrices( binding.mRigIndex ) };
        eastl::vector<core::float4x4> joints( binding.mJoints.size() );

        if ( pose.empty() || !animation::BuildSkinningPalette( binding, { pose.data(), pose.size() }, { joints.data(), joints.size() } ) ) {
            return kNoPalette;
        }

        auto &palette{ mPalettes.emplace_back() };

        for ( core::usize joint{}; joint < binding.mJoints.size(); ++joint ) {
            const auto rows{ glm::transpose( joints[joint] ) };

            for ( core::usize row{}; row < CompatibilityJointPalette::kRows; ++row ) {
                palette.mRows[joint * CompatibilityJointPalette::kRows + row] = rows[core::as<glm::length_t>( row )];
            }
        }

        return core::as<core::u32>( mPalettes.size() - 1 );
    }

    auto CompatibilityGeometryModule::GetMorphedMesh( const entt::registry &registry, const entt::entity entity, const MeshRenderDataHandle &mesh ) -> MeshRenderDataHandle {
        const auto *morph{ mesh->GetMorphTargets() ? registry.try_get<scene::MorphedMeshComponent>( entity ) : nullptr };
        const bool isMorphed{ morph && morph->mWeights.size() == mesh->GetMorphTargets()->GetCount() &&
                              eastl::any_of( morph->mWeights.begin(), morph->mWeights.end(), []( const core::f32 weight ) { return weight != 0.0f; } ) };

        if ( !isMorphed ) {
            return mesh;
        }

        auto &copy{ mMorphed[entity] };
        copy.mLastFrame = mFrame;

        if ( copy.mSource != mesh ) {
            copy = MorphedMesh{ .mSource = mesh, .mMesh = core::Ref<MeshRenderData>::New( *mesh ), .mLastFrame = mFrame };
        }

        if ( copy.mRevision != morph->mRevision ) {
            copy.mMesh->ShowMorphTargets( *mesh, { morph->mWeights.data(), morph->mWeights.size() } );
            copy.mRevision = morph->mRevision;
        }

        return copy.mMesh;
    }

    auto CompatibilityGeometryModule::SetLevelsOfDetail( const core::f32 maximumError, const core::uint2 size, const eastl::optional<core::u32> forced ) -> void {
        mLodError = maximumError;
        mLodSize = size;
        mForcedLevel = forced;
    }

    auto CompatibilityGeometryModule::Prepare( const scene::World &scene, const scene::Camera &camera, core::u32 tintedID,
        const OutlineSet &highlights, const OutlineSet &outlines, CompatibilityMeshArena &meshes ) -> void {
        MKT_BEGIN_PROFILER();

        Clear();

        const auto &view{ camera.GetViewMatrix() };
        const auto &registry{ scene.GetRegistry() };
        ++mFrame;

        for ( const auto &[entity, tag, transform, mesh]:
            registry.view<scene::TagComponent, scene::TransformComponent, scene::MeshComponent>().each() ) {
            const auto *node{ tag.IsActive() && !mesh.IsShadowOnly() && !mesh.IsReplaced() ? mesh.GetMesh() : nullptr };

            if ( !node ) {
                continue;
            }

            if ( !node->GetRenderData() ) {
                continue;
            }

            const auto renderData{ GetMorphedMesh( registry, entity, node->GetRenderData() ) };

            meshes.Acquire( renderData );

            const auto *component{ registry.try_get<scene::MaterialComponent>( entity ) };
            const auto *surface{ component ? dynamic_cast<const material::SurfaceMaterial *>( component->GetMaterialReference().GetPtr() ) : nullptr };
            // A posed skin's joints already hold its bind pose.
            const auto *skin{ renderData->IsSkinned() ? registry.try_get<scene::SkinnedMeshRenderer>( entity ) : nullptr };
            const auto palette{ skin ? AddPalette( scene.GetAnimation(), skin->GetAnimatorID(), *node ) : kNoPalette };
            const auto world{ palette == kNoPalette ? transform.GetWorldTransform() * node->GetSkinBinding().mBindPoseTransform
                                                    : transform.GetWorldTransform() };
            const auto id{ core::as<core::u32>( tag.GetGuid() ) };
            const auto outline{ PackCompatibilityOutline( highlights.Find( entity ) || ( tintedID && id == tintedID ), outlines.Find( entity ) ) };

            const auto *faded{ registry.try_get<scene::FadedComponent>( entity ) };

            mHasOutlines |= outline != 0;

            Draw draw{
                .mMesh = renderData,
                .mSurface = surface,
                .mWorld = world,
                .mNormalMatrix = glm::transpose( glm::inverse( world ) ),
                .mID = tag.IsPickable() ? id : 0u,
                .mOutline = outline,
                .mPalette = palette,
                .mLevel = mForcedLevel ? eastl::min( *mForcedLevel, static_cast<core::u32>( eastl::max<core::usize>( renderData->GetLods().size(), 1 ) ) - 1 )
                                       : SelectLevel( *renderData, world, camera, mLodError, mLodSize ),
                .mFadeBits = faded ? GetGeometryFadeBits( faded->mAmount ) : 0u,
            };

            if ( surface && surface->GetAlphaMode() == material::AlphaMode::eBlend ) {
                const auto center{ renderData->GetSortCenter() };
                draw.mDepth = ( view * world * core::float4{ center, 1.0f } ).z;
                mTransparent.push_back( eastl::move( draw ) );
            }
            else {
                mOpaque.push_back( eastl::move( draw ) );
            }
        }

        PrepareHair( scene, tintedID, highlights, outlines, meshes );
        std::erase_if( mMorphed, [this]( const auto &mesh ) { return mesh.second.mLastFrame != mFrame; } );

        eastl::sort( mTransparent.begin(), mTransparent.end(), []( const Draw &first, const Draw &second ) {
            return first.mDepth == second.mDepth ? first.mID < second.mID : first.mDepth < second.mDepth;
        } );
    }

    static auto MakeHairMesh( const asset::GroomCards &cards ) -> MeshRenderDataHandle {
        core::float3 middle{ 0.0f };

        for ( const auto &point: cards.mPoints ) {
            middle += core::float3{ point } / static_cast<core::f32>( cards.mPoints.size() );
        }

        eastl::vector<asset::VertexDescription_Std430Alignment> vertices{};
        vertices.reserve( cards.mPoints.size() * 2 );

        for ( core::usize index{}; index < cards.mPoints.size(); ++index ) {
            const auto &card{ cards.mCards[index / cards.mPointsPerCard] };
            const auto &point{ cards.mPoints[index] };
            const auto along{ static_cast<core::f32>( index % cards.mPointsPerCard ) / static_cast<core::f32>( cards.mPointsPerCard - 1 ) };
            const auto outward{ core::float3{ point } - middle };

            for ( const auto side: { -1.0f, 1.0f } ) {
                vertices.push_back( {
                    .mPosition = core::float3{ point } + core::float3{ cards.mSides[index] } * ( side * point.w ),
                    .mNormals = glm::dot( outward, outward ) > 0.0f ? glm::normalize( outward ) : core::float3{ 0.0f, 1.0f, 0.0f },
                    .mUv0 = core::float2{ card.mPicture.x, card.mPicture.y } + core::float2{ card.mPicture.z, card.mPicture.w } * core::float2{ 0.5f + 0.5f * side, along },
                } );
            }
        }

        const auto indices{ cards.GetIndices() };
        return MeshRenderDataHandle::New( eastl::span<const asset::VertexDescription_Std430Alignment>{ vertices.data(), vertices.size() },
            eastl::span<const core::u32>{ indices.data(), indices.size() }, false, MeshKind::eCards );
    }

    static auto MakeHairSurface( const scene::GroomComponent &groom, const rhi::TextureHandle &picture ) -> material::SurfaceMaterialHandle {
        auto surface{ material::SurfaceMaterialHandle::New( "Hair cards" ) };
        surface->SetDoubleSided( true );
        surface->SetAlphaMode( material::AlphaMode::eMask );
        surface->SetAlphaCutoff( kHairCutoff );
        surface->SetTexture( material::MapType::eBaseColor, picture );

        // The square root of one pass through a fibre stands for the light that goes back and forth.
        auto parameters{ surface->GetOpenPbr() };
        parameters.mBase.mColor = glm::sqrt( ComputeHairOptics( groom.GetAppearance() ).mColor );
        parameters.mBase.mMetalness = 0.0f;
        parameters.mSpecular.mRoughness = kHairRoughness;
        surface->SetOpenPbr( parameters );
        return surface;
    }

    auto CompatibilityGeometryModule::PrepareHair( const scene::World &scene, const core::u32 tintedID, const OutlineSet &highlights,
        const OutlineSet &outlines, CompatibilityMeshArena &meshes ) -> void {
        auto previous{ eastl::move( mHair ) };
        mHair.clear();

        for ( const auto &[entity, tag, transform, groom, strands]:
            scene.GetRegistry().view<scene::TagComponent, scene::TransformComponent, scene::GroomComponent, scene::GroomStrands>().each() ) {
            if ( !tag.IsActive() || !strands.GetCards() ) {
                continue;
            }

            const core::u64 actor{ tag.GetGuid() };
            auto &hair{ mHair[actor] };

            if ( const auto found{ previous.find( actor ) }; found != previous.end() ) {
                hair = found->second;
            }

            if ( hair.mCards != strands.GetCards() || hair.mRevision != groom.GetRevision() ) {
                const bool isSameMesh{ hair.mCards == strands.GetCards() };
                hair.mMesh = isSameMesh ? hair.mMesh : MakeHairMesh( *strands.GetCards() );
                hair.mSurface = MakeHairSurface( groom, strands.GetCards()->GetTexture( *RenderSystem::Get()->GetGpuDevice() ) );
                hair.mCards = strands.GetCards();
                hair.mRevision = groom.GetRevision();
            }

            meshes.Acquire( hair.mMesh );

            const auto &world{ transform.GetWorldTransform() };
            const auto id{ core::as<core::u32>( actor ) };
            const auto outline{ PackCompatibilityOutline( highlights.Find( entity ) || ( tintedID && id == tintedID ), outlines.Find( entity ) ) };
            mHasOutlines |= outline != 0;
            mOpaque.push_back( Draw{
                .mMesh = hair.mMesh,
                .mSurface = hair.mSurface.GetPtr(),
                .mWorld = world,
                .mNormalMatrix = glm::transpose( glm::inverse( world ) ),
                .mID = tag.IsPickable() ? id : 0u,
                .mOutline = outline,
                .mPalette = kNoPalette,
            } );
        }
    }

    auto CompatibilityGeometryModule::Clear() -> void {
        mOpaque.clear();
        mTransparent.clear();
        mPalettes.clear();
        mHasOutlines = false;
    }

    auto CompatibilityGeometryModule::BeginPipeline( RasterContext &context, FGPipelineHandle pipeline, const PassInputs &pass ) const -> void {
        context.Bind( pipeline );
        mMeshes->BindIndices( context );
        context.BindConstants( kCompatibilityFrameSlot, *pass.mFrame );
        context.BindSampler( kMaterialSamplerSlot, pass.mTargets->mMaterialSampler );
        context.BindTexture( kShadowMapSlot, pass.mShadowMap );
        pass.mEnvironment->BindSources( context, *pass.mTargets );
        pass.mEnvironment->BindLighting( context, *pass.mTargets );
    }

    auto CompatibilityGeometryModule::DrawList( RasterContext &context, eastl::span<const Draw> draws, const PassInputs &pass ) const -> void {
        // The pipeline changes between rigid meshes and skins, material textures with the surface and
        // the draw constants every draw.
        eastl::optional<bool> boundSkinned{};
        const material::SurfaceMaterial *boundSurface{};
        bool texturesBound{};

        for ( const auto &draw: draws ) {
            const auto *range{ mMeshes->Find( draw.mMesh.GetPtr() ) };

            // A pose may leave its mesh's bounds, so skins are always drawn.
            if ( !range || ( !draw.IsSkinned() && !IsInView( *draw.mMesh, draw.mWorld, pass.mFrame->mViewProjection, !pass.mIsShadowView ) ) ) {
                continue;
            }

            if ( boundSkinned != draw.IsSkinned() ) {
                BeginPipeline( context, draw.IsSkinned() ? pass.mPipelines->mSkinned : pass.mPipelines->mRigid, pass );
                boundSkinned = draw.IsSkinned();
                texturesBound = false;
            }

            if ( !texturesBound || draw.mSurface != boundSurface ) {
                for ( core::u32 i{}; i < kMaterialMaps.size(); ++i ) {
                    const auto texture{ draw.mSurface ? draw.mSurface->GetTexture( kMaterialMaps[i] ) : rhi::TextureHandle{} };

                    if ( texture ) {
                        context.BindExternalTexture( kFirstMaterialTextureSlot + i, texture );
                    }
                    else {
                        context.BindTexture( kFirstMaterialTextureSlot + i, pass.mTargets->mFallback );
                    }
                }

                boundSurface = draw.mSurface;
                texturesBound = true;
            }

            if ( draw.IsSkinned() ) {
                context.BindConstants( kJointSlot, mPalettes[draw.mPalette] );
            }

            auto constants{ MakeDrawConstants( draw.mSurface, draw.mWorld, draw.mNormalMatrix, draw.mID, draw.mOutline, pass.mIsBlendPass ) };
            constants.mMaterial.y |= draw.mFadeBits;
            context.BindConstants( kDrawSlot, constants );
            mMeshes->BindStreams( context, *draw.mMesh, *range, draw.IsSkinned() );

            if ( draw.mLevel == 0 ) {
                context.DrawIndexed( range->mIndexCount, 1, range->mFirstIndex );
            }
            else {
                const auto &lod{ draw.mMesh->GetLods()[draw.mLevel] };
                context.DrawIndexed( lod.mIndexCount, 1, range->mFirstLodIndex + lod.mFirstIndex );
            }
        }
    }

    auto CompatibilityGeometryModule::DrawEverything( RasterContext &context, const PassInputs &pass ) const -> void {
        DrawList( context, mOpaque, pass );
        DrawList( context, mTransparent, pass );
    }

    auto CompatibilityGeometryModule::DrawScene( RasterContext &context, const CompatibilityTargets &targets,
        const CompatibilityEnvironmentModule &environment, const CompatibilityFrameConstants &frame, bool shadowed ) const -> void {
        PassInputs pass{
            .mPipelines = &mOpaquePipelines,
            .mTargets = &targets,
            .mEnvironment = &environment,
            .mFrame = &frame,
            .mShadowMap = shadowed ? targets.mShadowMap : targets.mFallback,
        };

        // Like the forward PBR pass, blended meshes first write depth where their texels
        // are opaque, then composite their remaining coverage back to front.
        DrawEverything( context, pass );

        pass.mPipelines = &mBlendPipelines;
        pass.mIsBlendPass = true;
        DrawList( context, mTransparent, pass );
    }

    auto CompatibilityGeometryModule::DrawSelection( RasterContext &context, const CompatibilityTargets &targets,
        const CompatibilityEnvironmentModule &environment, const CompatibilityFrameConstants &frame ) const -> void {
        DrawEverything( context, PassInputs{
            .mPipelines = &mSelectionPipelines,
            .mTargets = &targets,
            .mEnvironment = &environment,
            .mFrame = &frame,
            .mShadowMap = targets.mFallback,
        } );
    }

    auto CompatibilityGeometryModule::DrawShadows( RasterContext &context, const CompatibilityTargets &targets,
        const CompatibilityEnvironmentModule &environment, const CompatibilityFrameConstants &frame ) const -> void {
        DrawEverything( context, PassInputs{
            .mPipelines = &mShadowPipelines,
            .mTargets = &targets,
            .mEnvironment = &environment,
            .mFrame = &frame,
            .mShadowMap = targets.mFallback,
            .mIsShadowView = true,
        } );
    }

    // =================================================
    // Selection
    // =================================================

    // Matches CompatibilityOutline_Frag.slang.
    struct CompatibilityOutlineStyle {
        core::float4 mColor{};
        core::float4 mRadius{};// x: pixels, y: OutlineStyle::mFade
    };

    struct alignas( 16 ) CompatibilityOutlineParameters {
        CompatibilityOutlineStyle mSelection{};
        core::i32 mMaxSceneRadius{};
        core::uint3 mPadding{};
        CompatibilityOutlineStyle mStyles[kMaxCompatibilityOutlineStyles]{};
    };

    MKT_NODISCARD static auto MakeStyle( const OutlineStyle &style ) -> CompatibilityOutlineStyle {
        return { .mColor = style.mColor, .mRadius = { glm::round( style.mWidth ), style.mFade, 0.0f, 0.0f } };
    }

    MKT_NODISCARD static auto MapSelectionPixel( const ReadPixelViewportInfo &viewport, rhi::Extent2D size ) -> eastl::optional<core::uint2> {
        if ( viewport.mViewportWidth <= 0 || viewport.mViewportHeight <= 0 || !size.mWidth || !size.mHeight ) {
            return {};
        }

        const core::float2 uv{
            ( viewport.mX - viewport.mViewportX ) / viewport.mViewportWidth,
            ( viewport.mY - viewport.mViewportY ) / viewport.mViewportHeight,
        };

        if ( !( uv.x >= 0.0f && uv.x < 1.0f && uv.y >= 0.0f && uv.y < 1.0f ) ) {
            return {};
        }

        return glm::min( core::uint2{ uv * core::float2{ size.mWidth, size.mHeight } }, core::uint2{ size.mWidth - 1, size.mHeight - 1 } );
    }

    MKT_NODISCARD static auto GetExtent( const rhi::TextureHandle &image ) -> rhi::Extent2D {
        return image ? rhi::Extent2D{ .mWidth = image->GetWidth(), .mHeight = image->GetHeight() } : rhi::Extent2D{};
    }

    auto CompatibilitySelectionModule::Register( FrameGraph &graph, CompatibilityTargets &targets, FGTextureHandle display,
        const CompatibilityGeometryModule &geometry, const CompatibilityEnvironmentModule &environment,
        const CompatibilityFrameModule &frame ) -> void {
        MKT_BEGIN_PROFILER();

        mImage.Reset();

        const auto &size{ targets.mSize };
        targets.mSelection = graph.Create( FGTextureDescription{}
            .SetName( "Compatibility.SelectionIds" )
            .SetWidth( size.mWidth )
            .SetHeight( size.mHeight )
            .SetFormat( kCompatibilitySelectionFormat )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::CopySource ) );
        targets.mSelectionDepth = graph.Create( FGTextureDescription{}
            .SetName( "Compatibility.SelectionDepth" )
            .SetWidth( size.mWidth )
            .SetHeight( size.mHeight )
            .SetFormat( kCompatibilityDepthFormat )
            .SetUsage( rhi::TextureUsageFlagsBits::DepthTarget ) );
        targets.mOutline = graph.Create( FGTextureDescription{}
            .SetName( "Compatibility.Outline" )
            .SetWidth( size.mWidth )
            .SetHeight( size.mHeight )
            .SetFormat( kCompatibilityOutputFormat )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::CopySource ) );

        mOutlinePipeline = CreateCompatibilityFullscreenPipeline( graph, "Compatibility.OutlinePipeline",
            "../compatibility/slang/CompatibilityOutline_Frag.slang", kCompatibilityOutputFormat, true );

        auto ids{ FGTask::Raster( kSelectionPass, kPassGroup ) };
        CompatibilityEnvironmentModule::DeclareReads( ids, targets );
        geometry.DeclareMeshReads( ids );

        graph.AddTask( ids
            .DepthAttachment( targets.mSelectionDepth )
            .ColorAttachment( targets.mSelection )
            .Executes( [&targets, &geometry, &environment, &frame]( RasterContext &context ) {
                BeginCompatibilityTarget( context, targets.mSelection, targets.mSelectionDepth, targets.mSize );
                geometry.DrawSelection( context, targets, environment, frame.GetConstants() );
                context.EndRender();
            } ) );

        graph.AddTask( FGTask::Raster( kOutlinePass, kPassGroup )
            .Samples( display )
            .Samples( targets.mSelection )
            .ColorAttachment( targets.mOutline )
            .Executes( [this, &targets, display]( RasterContext &context ) {
                CompatibilityOutlineParameters parameters{
                    .mMaxSceneRadius = mSceneOutlines.IsEmpty() ? 0 : core::as<core::i32>( glm::round( mSceneOutlines.GetMaxWidth() ) ),
                };

                if ( !mHighlights.GetStyles().empty() ) {
                    parameters.mSelection = MakeStyle( mHighlights.GetStyles().front() );
                }

                const auto &styles{ mSceneOutlines.GetStyles() };

                for ( core::usize index{}; index < glm::min<core::usize>( styles.size(), kMaxCompatibilityOutlineStyles ); ++index ) {
                    parameters.mStyles[index] = MakeStyle( styles[index] );
                }

                BeginCompatibilityTarget( context, targets.mOutline, {}, targets.mSize );
                context.Bind( mOutlinePipeline );
                context.BindConstants( kFullscreenParameterSlot, parameters );
                context.BindTexture( kFullscreenSourceSlot, display );
                context.BindSampler( kFullscreenSamplerSlot, targets.mClampSampler );
                context.BindTexture( kFullscreenExtraSourceSlot, targets.mSelection );
                context.Draw( kFullscreenTriangleVertexCount );
                context.EndRender();
            } ) );
    }

    auto CompatibilitySelectionModule::SetImage( rhi::TextureHandle image ) -> void {
        mImage = eastl::move( image );
    }

    auto CompatibilitySelectionModule::Cancel() -> void {
        mPending.reset();
    }

    auto CompatibilitySelectionModule::Request( const ReadPixelViewportInfo &viewport, rhi::Extent2D size ) -> bool {
        if ( !mDevice || !mDevice->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::TextureRegionReadback ) ||
             !MapSelectionPixel( viewport, size ) ) {
            return false;
        }

        // Answered after the next frame draws the IDs.
        mPending = viewport;
        mImage.Reset();
        return true;
    }

    auto CompatibilitySelectionModule::GetPickResult() -> eastl::optional<core::u32> {
        if ( !mPending || !mImage ) {
            return {};
        }

        const auto location{ MapSelectionPixel( *mPending, GetExtent( mImage ) ) };
        mPending.reset();

        core::uint2 pixel{};

        if ( !location || !ReadRegion( *location, { .mWidth = 1, .mHeight = 1 }, { &pixel, 1 } ) ) {
            return core::u32{};
        }

        return pixel.x;
    }

    auto CompatibilitySelectionModule::ReadRectangle( const ReadPixelViewportInfo &first, const ReadPixelViewportInfo &last ) const -> eastl::vector<core::u32> {
        const auto extent{ GetExtent( mImage ) };
        const auto a{ MapSelectionPixel( first, extent ) };
        const auto b{ MapSelectionPixel( last, extent ) };

        if ( !a || !b ) {
            return {};
        }

        const auto origin{ glm::min( *a, *b ) };
        const auto end{ glm::max( *a, *b ) };
        const rhi::Extent2D size{ .mWidth = end.x - origin.x + 1, .mHeight = end.y - origin.y + 1 };
        eastl::vector<core::uint2> pixels( core::usize{ size.mWidth } * size.mHeight );

        if ( !ReadRegion( origin, size, pixels ) ) {
            return {};
        }

        eastl::hash_set<core::u32> seen{};
        eastl::vector<core::u32> ids{};

        for ( const auto &pixel: pixels ) {
            if ( pixel.x && seen.insert( pixel.x ).second ) {
                ids.push_back( pixel.x );
            }
        }

        return ids;
    }

    auto CompatibilitySelectionModule::ReadRegion( core::uint2 offset, rhi::Extent2D size, eastl::span<core::uint2> pixels ) const -> bool {
        MKT_BEGIN_PROFILER();

        // The graph has submitted the frame that drew these IDs.
        const rhi::Rect region{
            core::as<core::i32>( offset.x ), core::as<core::i32>( offset.x + size.mWidth ),
            core::as<core::i32>( offset.y ), core::as<core::i32>( offset.y + size.mHeight ),
        };

        return mDevice->ReadTextureRegion( mImage.GetPtr(), region,
            { reinterpret_cast<core::u8 *>( pixels.data() ), pixels.size() * sizeof( core::uint2 ) } );
    }

}// namespace mikoto::graphics
