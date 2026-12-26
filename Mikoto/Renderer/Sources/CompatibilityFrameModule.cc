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
#include <glm/matrix.hpp>

#include <Core/Profiler.hh>

#include <Scene/Camera.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Renderer/CompatibilityRenderer/Passes/CompatibilityAtmosphereModule.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityFrameModule.hh>

namespace mikoto::renderer {
    auto CompatibilityFrameModule::Prepare( const scene::World *scene, const scene::Camera *camera, const core::float4 &environment,
        const CompatibilityAtmosphereModule &atmosphere, const CompatibilityShadowMatrices &shadowMatrices, core::u32 shadowLight, const ProbeVolumeShape &probes ) -> void {
        MKT_BEGIN_PROFILER();

        mConstants = CompatibilityFrameConstants{
            .mEnvironment = environment,
            .mShadowViewProjections = shadowMatrices,
            .mProbes = probes,
        };

        if ( atmosphere.IsEnabled() ) {
            mConstants.mSun = atmosphere.GetSun();
            mConstants.mSunRadiance = core::float4{ atmosphere.GetSunRadiance(), 0.0f };
        }

        if ( camera ) {
            mConstants.mViewProjection = camera->GetViewProjection();

            // An infinite panorama follows camera rotation without following translation.
            const core::float4x4 skyView{ core::float3x3{ camera->GetViewMatrix() } };
            mConstants.mInverseSkyViewProjection = glm::inverse( camera->GetProjection() * skyView );
            mConstants.mCameraPosition = core::float4{ camera->GetPosition(), 1.0f };
        }

        if ( scene ) {
            GatherLights( *scene, atmosphere );
        }

        mConstants.mLighting.y = shadowLight;
    }

    auto CompatibilityFrameModule::GatherLights( const scene::World &scene, const CompatibilityAtmosphereModule &atmosphere ) -> void {
        auto &count{ mConstants.mLighting.x };

        for ( const auto &[entity, tag, transform, component]:
            scene.GetRegistry().view<scene::TagComponent, scene::TransformComponent, scene::LightComponent>().each() ) {
            if ( !tag.IsActive() ) {
                continue;
            }

            const auto &world{ transform.GetWorldTransform() };
            CompatibilityLight light{ .mPositionType = core::float4{ core::float3{ world[3] }, 0.0f } };

            switch ( component.GetActiveType() ) {
                case LightType::eDirectional: {
                    const auto &source{ component.Get<DirectionalLight>() };
                    light.mPositionType.w = core::as<core::f32>( CompatibilityLightType::eDirectional );
                    light.mDirectionRadius = core::float4{ source.GetWorldDirection( world ), 0.0f };
                    // Color × intensity in shader units ( GetShaderIntensity, LightUnits.hh ).
                    light.mRadiance = core::float4{ source.GetColor() * GetShaderIntensity( source ), 0.0f };

                    // The sun's light crosses the air first, which reddens and dims it when it stands low.
                    if ( atmosphere.GetSunLight() == tag.GetGuid() ) {
                        light.mRadiance *= core::float4{ atmosphere.GetSunTransmittance(), 1.0f };
                    }
                    break;
                }
                case LightType::ePoint: {
                    const auto &source{ component.Get<PointLight>() };
                    light.mPositionType.w = core::as<core::f32>( CompatibilityLightType::ePoint );
                    light.mDirectionRadius.w = source.GetRadius();
                    light.mRadiance = core::float4{ source.GetColor() * GetShaderIntensity( source ), 0.0f };
                    break;
                }
                case LightType::eSpot: {
                    const auto &source{ component.Get<SpotLight>() };
                    light.mPositionType.w = core::as<core::f32>( CompatibilityLightType::eSpot );
                    light.mDirectionRadius = core::float4{ source.GetWorldDirection( world ), source.GetRadius() };
                    light.mRadiance = core::float4{ source.GetColor() * GetShaderIntensity( source ), 0.0f };
                    light.mSpot = core::float4{ source.GetCutOff(), source.GetOuterCutOff(), 0.0f, 0.0f };
                    break;
                }
                default:
                    continue;
            }

            mConstants.mLights[count++] = light;

            if ( count == kCompatibilityMaxLights ) {
                break;
            }
        }
    }
}// namespace mikoto::renderer
