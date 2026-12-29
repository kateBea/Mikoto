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
#include <glm/matrix.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <Core/Profiler.hh>

#include <Scene/Camera.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/SceneRenderer.hh>
#include <Renderer/CompatibilityRenderer/CompatibilityPassResources.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityEnvironmentModule.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityGeometryModule.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityShadowModule.hh>

namespace mikoto::renderer {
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
}// namespace mikoto::renderer
