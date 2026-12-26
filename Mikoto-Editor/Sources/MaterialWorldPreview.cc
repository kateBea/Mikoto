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

#include <glm/gtc/matrix_transform.hpp>

#include <Application/MaterialWorldPreview.hh>
#include <Assets/AssetRegistryService.hh>
#include <Material/TerrainMaterial.hh>
#include <Material/TextMaterial.hh>
#include <Material/VolumeMaterial.hh>
#include <Scene/Component.hh>

#include <Application/RendererTools.hh>

namespace mikoto::editor {
    MaterialWorldPreview::MaterialWorldPreview( renderer::rhi::IGpuDevice* device ) {
        mWorld = eastl::make_unique<scene::World>( "Material preview" );
        auto* light{ mWorld->CreateActor( "Preview sun" ) };
        mLight = light->Get();
        light->AddComponent<scene::LightComponent>();
        mRenderer = renderer::ISceneRenderer::Create()
            .SetName( "Material domain preview" )
            .SetDevice( device )
            .SetRenderResolution( renderer::rhi::RenderResolution::e720P )
            .Build();
        EditRendererSettings( *mRenderer, []( renderer::SceneRenderSettings &settings ) {
            settings.mAmbientOcclusion.mMethod = renderer::AmbientOcclusionMethod::eNone;
        } );
        mRenderer->Initialize();
    }

    MaterialWorldPreview::~MaterialWorldPreview() {
        if ( mRenderer ) {
            mRenderer->Shutdown();
        }
    }

    auto MaterialWorldPreview::Render( material::MaterialHandle material,
        const renderer::ThumbnailPreviewSettings& settings, core::f32 timeStep,
        core::u32 width, core::u32 height ) -> renderer::rhi::TextureHandle {
        const bool text{ dynamic_cast<material::TextMaterial*>( material.GetPtr() ) != nullptr };
        if ( mMaterial != material ) {
            if ( mSubject != entt::null ) {
                mWorld->RemoveActor( mWorld->GetRegistry().get<scene::TagComponent>( mSubject ).GetGuid() );
            }
            auto* subject{ mWorld->CreateActor( "Preview subject" ) };
            mSubject = subject->Get();
            if ( text ) {
                auto& component{ subject->AddComponent<scene::TextComponent>( "Mikoto\nMaterial graph", .5f, 0.0f, true ) };
                component.SetAlignment( scene::TextAlignment::eCenter );
                component.SetMaterial( material.As<material::TextMaterial>() );
                mFont = asset::AssetRegistryService::Get()->Load<asset::Font>( asset::FontLoadDescription{
                    .mPath = filesystem::Path{ "Resources/Fonts/Inter/static/Inter-Regular.ttf" },
                    .mPriority = asset::LoadPriority::eBackground,
                } );
            }
            else if ( dynamic_cast<material::TerrainMaterial*>( material.GetPtr() ) ) {
                auto& component{ subject->AddComponent<scene::LandscapeComponent>() };
                component.SetComponentCount( 1, 1 );
                component.SetTerrainSection( 63 );
                component.SetVertexSpacing( .125f );
                component.SetOrigin( { -3.9375f, -3.9375f } );
                component.SetMaterial( material.As<material::TerrainMaterial>() );
            }
            else {
                auto& component{ subject->AddComponent<scene::FogComponent>() };
                component.SetShape( scene::FogShape::eSphere );
                component.SetDimensions( { 3, 3, 3 } );
                // A metre-scale preview needs enough optical depth to reveal
                // materials normally authored for much larger fog volumes.
                component.SetDensityMultiplier( 20.0f );
                component.SetMaterial( material.As<material::VolumeMaterial>() );
            }
            mMaterial = material;
        }
        if ( text ) {
            const auto font{ mFont.GetIfReady() };
            if ( !font ) {
                return {};
            }
            mWorld->GetRegistry().get<scene::TextComponent>( mSubject ).SetFont( font->GetResource() );
        }
        auto& light{ mWorld->GetRegistry().get<scene::LightComponent>( mLight ) };
        light.SetActiveType( renderer::LightType::eDirectional );
        auto& sun{ light.Get<renderer::DirectionalLight>() };
        const auto yaw{ glm::radians( settings.mLightYaw ) };
        const auto elevation{ glm::radians( settings.mLightElevation ) };
        sun.SetDirection( glm::sin( yaw ) * glm::cos( elevation ), -glm::sin( elevation ), glm::cos( yaw ) * glm::cos( elevation ) );
        // The preview's light is in shader units ( ThumbnailPasses.hh ); lights take lux.
        sun.SetIntensity( settings.mLightIntensity / renderer::kPhotometricScale );
        sun.SetIsShadowCaster( settings.mShadows );
        mCamera.SetViewportSize( width, height );
        const auto angle{ glm::radians( settings.mYaw ) };
        const auto pitch{ glm::radians( text ? 0.0f : settings.mPitch ) };
        const core::float3 offset{ glm::sin( angle ) * glm::cos( pitch ), glm::sin( pitch ), glm::cos( angle ) * glm::cos( pitch ) };
        mCamera.LookAt( settings.mDistance * ( text ? core::float3{ 0, 0, 1 } : offset ), {} );
        auto look{ kDefaultViewLook };
        look.mClearFlags = scene::CameraClearFlags::eClearColor;
        mCamera.SetLook( look );
        mCamera.SetExposureSettings( scene::MakePreviewExposure( settings.mExposure ) );
        mWorld->Update( 0.0f );
        mRenderer->PrepareView( { .mWorld = mWorld.get(), .mCamera = &mCamera } );
        mRenderer->Render();
        return mRenderer->GetFinalImage();
    }
}
