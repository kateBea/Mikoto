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

#include <mutex>

#include <glm/matrix.hpp>

#include <EASTL/algorithm.h>
#include <EASTL/string.h>

#include <Core/Profiler.hh>

#include <FrameGraph/CommandContext.hh>
#include <FrameGraph/FrameGraph.hh>

#include <Graphics/Compatibility/CompatibilityFrameModule.hh>
#include <Graphics/Compatibility/CompatibilityModules.hh>

#include <Scene/Camera.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

namespace mikoto::graphics {

    // =================================================
    // What a module is
    // =================================================

    struct RegisteredCompatibilityFeature {
        eastl::string mName{};
        CompatibilityFeatureFactory mFactory{};
    };

    struct CompatibilityFeatures {
        std::mutex mMutex{};
        eastl::vector<RegisteredCompatibilityFeature> mFeatures{};
    };

    // Function-local: registration can run before main's static objects exist.
    static auto GetFeatures() -> CompatibilityFeatures & {
        static CompatibilityFeatures features{};
        return features;
    }

    auto CompatibilityFeatureRegistry::Unregister( const eastl::string_view name ) -> void {
        auto &[mutex, features]{ GetFeatures() };
        const std::lock_guard lock{ mutex };
        eastl::erase_if( features, [name]( const RegisteredCompatibilityFeature &feature ) { return feature.mName == name; } );
    }

    auto CompatibilityFeatureRegistry::Register( const eastl::string_view name, CompatibilityFeatureFactory factory ) -> void {
        Unregister( name );

        auto &[mutex, features]{ GetFeatures() };
        const std::lock_guard lock{ mutex };
        features.push_back( { .mName = eastl::string{ name }, .mFactory = eastl::move( factory ) } );
    }

    auto CompatibilityFeatureRegistry::Create() -> eastl::vector<eastl::unique_ptr<ICompatibilityFeature>> {
        auto &[mutex, registered]{ GetFeatures() };
        const std::lock_guard lock{ mutex };
        eastl::vector<eastl::unique_ptr<ICompatibilityFeature>> features{};
        features.reserve( registered.size() );

        for ( const auto &feature: registered ) {
            features.push_back( feature.mFactory() );
        }

        return features;
    }

    // =================================================
    // What passes share
    // =================================================

    auto CreateCompatibilityFullscreenPipeline( FrameGraph &graph, eastl::string_view name,
        eastl::string_view fragmentShader, rhi::Format output, bool extraSource ) -> FGPipelineHandle {
        auto description{ FGPipelineDescription{}
            .SetName( name )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .AddColorFormat( output )
            .PushShader( "../compatibility/slang/CompatibilityFullscreen_Vert.slang", FGStageType::eVertex )
            .PushShader( fragmentShader, FGStageType::ePixel )
            .SetBindingVisibility( rhi::ShaderFlagsBits::Pixel )
            .AddBinding( rhi::BindingLayoutItem::ConstantBuffer( kFullscreenParameterSlot ) )
            .AddBinding( rhi::BindingLayoutItem::TextureSRV( kFullscreenSourceSlot ) )
            .AddBinding( rhi::BindingLayoutItem::Sampler( kFullscreenSamplerSlot ) ) };

        if ( extraSource ) {
            description.AddBinding( rhi::BindingLayoutItem::TextureSRV( kFullscreenExtraSourceSlot ) );
        }

        return graph.Create( description );
    }

    static auto OpenTarget( RasterContext &context, const FGTextureHandle color, const FGTextureHandle depth, const rhi::Extent2D size,
        const rhi::Color &clear, const rhi::LoadOp load ) -> void {
        auto description{ RenderBeginDescription{}
            .SetRenderArea( rhi::Rect{ core::as<core::i32>( size.mWidth ), core::as<core::i32>( size.mHeight ) } )
            .AddRenderTarget( color, clear, load ) };

        if ( depth.mHandle ) {
            description.AddDepthTarget( depth, load );
        }

        context.BeginRender( description );
        context.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect(
            rhi::Viewport{ core::as<core::f32>( size.mWidth ), core::as<core::f32>( size.mHeight ) } ) );
    }

    auto BeginCompatibilityTarget( RasterContext &context, FGTextureHandle color, FGTextureHandle depth,
        rhi::Extent2D size, const rhi::Color &clear ) -> void {
        OpenTarget( context, color, depth, size, clear, rhi::LoadOp::eClear );
    }

    auto ContinueCompatibilityTarget( RasterContext &context, FGTextureHandle color, FGTextureHandle depth, rhi::Extent2D size ) -> void {
        OpenTarget( context, color, depth, size, {}, rhi::LoadOp::eLoad );
    }

    auto MakeCompatibilityCanvasDraw( const CompatibilityTargets &targets, const FixedCanvasPart &part,
        const FixedCanvasPipelines &pipelines ) -> FixedCanvasDraw {
        return FixedCanvasDraw{
            .mPart = part,
            .mPipelines = pipelines,
            .mTargetSize = { targets.mSize.mWidth, targets.mSize.mHeight },
            .mSampler = targets.mClampSampler,
            .mFallback = targets.mFallback,
        };
    }

    auto SetPassEnabled( FrameGraph &graph, const eastl::string_view pass, const bool isEnabled ) -> void {
        isEnabled ? graph.EnablePass( pass ) : graph.DisablePass( pass );
    }

    // =================================================
    // The frame
    // =================================================

    // Flat boxes hold no fog.
    static constexpr core::f32 kSmallestVolume{ 1e-12f };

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
            GatherFogs( *scene );
        }

        mConstants.mLighting.y = shadowLight;
    }

    MKT_NODISCARD static auto GetFogShape( const scene::FogShape shape ) -> CompatibilityFogShape {
        switch ( shape ) {
            case scene::FogShape::eBox:
                return CompatibilityFogShape::eBox;
            case scene::FogShape::eSphere:
                return CompatibilityFogShape::eSphere;
            default:
                return CompatibilityFogShape::eEverywhere;
        }
    }

    // The same coefficients as the forward renderer's ( VolumeModule ). Noise and grids are left out: their fog is even.
    auto CompatibilityFrameModule::GatherFogs( const scene::World &scene ) -> void {
        auto &count{ mConstants.mLighting.z };

        for ( const auto &[entity, tag, transform, fog]:
            scene.GetRegistry().view<scene::TagComponent, scene::TransformComponent, scene::FogComponent>().each() ) {
            if ( !tag.IsActive() || !fog.GetMaterial() ) {
                continue;
            }

            const auto &settings{ fog.GetMaterial()->GetSettings() };
            const auto &world{ transform.GetWorldTransform() };
            const auto shape{ GetFogShape( fog.GetShape() ) };
            const auto density{ settings.mDensity * fog.GetDensityMultiplier() };
            const bool isLimited{ shape != CompatibilityFogShape::eEverywhere };
            const bool thinsOut{ settings.mDensityModel == material::VolumeDensityModel::eExponentialHeight };

            if ( density <= 0.0f || ( isLimited && glm::abs( glm::determinant( world ) ) < kSmallestVolume ) ) {
                continue;
            }

            mConstants.mFogs[count++] = CompatibilityFog{
                .mWorldToLocal = isLimited ? glm::inverse( world * glm::scale( core::float4x4{ 1.0f }, fog.GetDimensions() ) ) : core::float4x4{ 1.0f },
                .mExtinction = { ( settings.mAbsorption + settings.mScattering ) * density, core::as<core::f32>( shape ) },
                .mScattering = { settings.mScattering * density, settings.mAnisotropy },
                .mHeight = { thinsOut ? settings.mHeightFalloff : 0.0f, world[3].y, fog.GetHorizonRadius(), 0.0f },
            };

            if ( count == kCompatibilityMaxFogs ) {
                break;
            }
        }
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

}// namespace mikoto::graphics
