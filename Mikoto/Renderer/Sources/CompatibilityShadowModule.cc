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

    // Above this |cos| the sun is too close to the world up axis to build a view from it.
    static constexpr core::f32 kParallelUpThreshold{ 0.99f };
    static constexpr core::float3 kWorldUp{ 0.0f, 1.0f, 0.0f };
    static constexpr core::float3 kAlternateUp{ 0.0f, 0.0f, 1.0f };

    MKT_NODISCARD static auto ComputeShadowMatrix( const scene::Camera &camera, const core::float3 &direction,
        core::f32 distance, core::u32 resolution ) -> core::float4x4 {
        // One camera-relative orthographic map, snapped to its texels so it does not shimmer.
        // https://learn.microsoft.com/en-us/windows/win32/dxtecharts/common-techniques-to-improve-shadow-depth-maps
        const auto up{ glm::abs( glm::dot( direction, kWorldUp ) ) > kParallelUpThreshold ? kAlternateUp : kWorldUp };
        const auto lightView{ glm::lookAtRH( core::float3{}, direction, up ) };
        const auto cameraTransform{ glm::inverse( camera.GetViewMatrix() ) };
        const auto forward{ -core::float3{ cameraTransform[2] } };
        const core::f32 radius{ distance * 0.5f };
        const auto center{ lightView * core::float4{ camera.GetPosition() + forward * radius, 1.0f } };
        const core::f32 texel{ distance / core::as<core::f32>( resolution ) };
        const core::float2 snapped{ glm::round( core::float2{ center } / texel ) * texel };

        return glm::orthoRH_ZO( snapped.x - radius, snapped.x + radius, snapped.y - radius, snapped.y + radius,
                   -center.z - distance, -center.z + distance ) * lightView;
    }

    auto CompatibilityShadowModule::GetResolution( ShadowMapQuality quality ) -> core::u32 {
        switch ( quality ) {
            case ShadowMapQuality::eLow:
                return kLowResolution;
            case ShadowMapQuality::eHigh:
                return kHighResolution;
            default:
                return kMediumResolution;
        }
    }

    auto CompatibilityShadowModule::Register( FrameGraph &graph, CompatibilityTargets &targets, const CompatibilityGeometryModule &geometry,
        const CompatibilityEnvironmentModule &environment ) -> void {
        const auto size{ targets.mShadowResolution };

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

        auto task{ FGTask::Raster( kPass ) };
        CompatibilityEnvironmentModule::DeclareReads( task, targets );
        geometry.DeclareMeshReads( task );

        graph.AddTask( task
            .DepthAttachment( targets.mShadowDepth )
            .ColorAttachment( targets.mShadowMap )
            .Executes( [this, &targets, &geometry, &environment]( RasterContext &context ) {
                const auto extent{ rhi::Extent2D{ .mWidth = targets.mShadowResolution, .mHeight = targets.mShadowResolution } };
                BeginCompatibilityTarget( context, targets.mShadowMap, targets.mShadowDepth, extent, rhi::kColorWhite );// Farthest depth.
                geometry.DrawShadows( context, targets, environment, mView );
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

        mView.mViewProjection = ComputeShadowMatrix( camera, glm::normalize( direction ), settings.mShadowDistance, resolution );
        mDiagnostics.mMappedLights[core::as<core::usize>( LightType::eDirectional )] = 1;
        mDiagnostics.mSubmittedMaps = 1;
        mDiagnostics.mCasterBatches = core::as<core::u32>( casters );
        mDiagnostics.mSubmittedBatches = mDiagnostics.mCasterBatches;

        return true;
    }

    auto CompatibilityShadowModule::Clear() -> void {
        mView = {};
        mLightIndex = 0;
        mDiagnostics = {};
    }
}// namespace mikoto::renderer
