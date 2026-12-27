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

#include <Application/ParticleMaterialPreview.hh>

#include <Particles/ParticleEffect.hh>

#include <Particles/ParticleEmitterPreset.hh>

#include <Core/Exception.hh>

#include <Material/SkyboxMaterial.hh>
#include <Material/SurfaceMaterial.hh>

#include <Scene/Component.hh>

#include <Application/RendererTools.hh>

namespace mikoto::editor {

    ParticleMaterialPreview::ParticleMaterialPreview( renderer::rhi::IGpuDevice *device, const asset::ModelHandle &ground ) {
        mScene = eastl::make_unique<scene::World>( "Particle Material Preview" );

        auto *simulator{ mScene->CreateActor( "Preview emitter" ) };
        mSimulator = simulator->Get();
        simulator->AddComponent<particles::ParticleSimulatorComponent>();
        simulator->GetComponent<scene::TransformComponent>().SetTranslation( { 0, renderer::kPreviewStageElevation, 0 } );

        if ( ground ) {
            auto *entity{ mScene->CreateActor( scene::ActorCreateInfo{ .mName = "Preview ground", .mModel = ground } ) };
            mGround = entity->Get();
            if ( ground->GetMeshNodeCount() != 1 || ground->GetMeshNode( 0 ).GetCollisionVertices().empty() ) {
                MKT_THROW_RUNTIME_ERROR( "Particle material preview requires the cube prefab." );
            }
            const auto &vertices{ ground->GetMeshNode( 0 ).GetCollisionVertices() };
            core::float3 minimum{ vertices.front() }, maximum{ vertices.front() };
            for ( const auto &vertex: vertices ) {
                minimum = glm::min( minimum, vertex );
                maximum = glm::max( maximum, vertex );
            }
            const core::float3 size{ maximum - minimum };
            if ( glm::any( glm::lessThanEqual( size, core::float3{ .0001f } ) ) ) {
                MKT_THROW_RUNTIME_ERROR( "Particle material preview ground has invalid bounds." );
            }
            // Normalize the imported cube and recenter it, as the particle editor does.
            // The receiving surface stays 1 cm below the raised emitter, above the grid.
            entity->GetComponent<scene::TransformComponent>().SetTransform(
                glm::translate( core::float4x4{ 1 }, core::float3{ 0, renderer::kPreviewStageElevation - .06f, 0 } ) *
                glm::scale( core::float4x4{ 1 }, core::float3{ 10, .1f, 10 } / size ) *
                glm::translate( core::float4x4{ 1 }, -( minimum + maximum ) * .5f ) );

            auto surface{ material::SurfaceMaterialHandle::New( "Particle preview ground" ) };
            auto parameters{ surface->GetOpenPbr() };
            parameters.mBase.mColor = { 0.16f, 0.18f, 0.22f };
            parameters.mSpecular.mRoughness = 0.85f;
            surface->SetOpenPbr( parameters );
            entity->GetComponent<scene::MaterialComponent>().SetMaterial( surface );
        }

        auto *light{ mScene->CreateActor( "Preview key light" ) };
        mLight = light->Get();
        light->AddComponent<scene::LightComponent>();

        auto *environmentActor{ mScene->CreateActor( "Preview environment" ) };
        auto &sky{ environmentActor->AddComponent<scene::SkyLightComponent>() };
        sky.SetSource( scene::SkyLightSource::ePicture );
        sky.SetOcclusionEnabled( false );
        mSkyboxActor = environmentActor->Get();

        mPostProcess = core::Ref<material::PostProcessMaterial>::New( "Particle preview bloom" );
        mScene->CreateActor( "Preview post process" )->AddComponent<scene::PostProcessMaterialComponent>( mPostProcess );
        mScene->Update( 0.0f );

        mCamera.SetViewportSize( 1280, 720 );

        mRenderer = renderer::ISceneRenderer::Create()
                        .SetName( "Particle Material Preview" )
                        .SetDevice( device )
                        .SetRenderResolution( renderer::rhi::RenderResolution::e720P )
                        .Build();

        EditRendererSettings( *mRenderer, []( renderer::SceneRenderSettings &settings ) {
            settings.mAmbientOcclusion.mMethod = renderer::AmbientOcclusionMethod::eNone;
            settings.mView.mInfiniteGrid = true;
        } );

        mRenderer->Initialize();
    }

    ParticleMaterialPreview::~ParticleMaterialPreview() {
        if ( mRenderer ) {
            mRenderer->Shutdown();
        }
    }

    auto ParticleMaterialPreview::Render(
        const particles::ParticleMaterialHandle &material,
        const renderer::ThumbnailPreviewSettings &settings,
        const asset::AssetHandle<asset::Texture> &environment,
        core::f32 timeStep,
        core::u32 width,
        core::u32 height ) -> renderer::rhi::TextureHandle {
        auto &simulator{ mScene->GetRegistry().get<particles::ParticleSimulatorComponent>( mSimulator ) };
        const auto emitterWorld{ glm::translate( core::float4x4{ 1 }, core::float3{ 0, renderer::kPreviewStageElevation, 0 } ) };

        if ( mMaterial != material ) {
            particles::ParticleEmitterPreset preset{};

            preset.mEmissionRate = 45;
            preset.mLifetime = 1.6f;

            preset.mSpeed = 1.3f;
            preset.mAcceleration = { 0, 0.1f, 0 };
            preset.mDrag = 0.25f;

            preset.mStartColor = { 1, 1, 1, 1 };
            preset.mEndColor = { 1, 1, 1, 1 };
            preset.mStartSize = 0.22f;
            preset.mEndSize = 0.35f;

            auto description{ preset.ToDescription() };
            description.mMaterial = material;
            simulator.SetEmitter( 0, particles::ParticleEmitterHandle::New( eastl::move( description ) ) );
            mMaterial = material;

            // Populate the first preview immediately. Later edits keep its playback clock.
            for ( core::u32 step{}; step < 60; ++step ) {
                simulator.Update( 1.0f / 60.0f, emitterWorld, 1 );
            }
        }

        if ( mEnvironment != settings.mEnvironment ) {
            mEnvironment = settings.mEnvironment;

            if ( mEnvironment ) {
                mSkybox = core::Ref<material::SkyboxMaterial>::New(
                    material::SkyboxMaterialDescription{}.SetEquirectangular( environment ) );
                mScene->GetRegistry().get<scene::SkyLightComponent>( mSkyboxActor ).SetPicture( mSkybox );
            }
        }

        if ( mSkybox ) {
            mSkybox->SetAmbientScale( settings.mEnvironmentIntensity );
        }

        mPostProcess->SetBloomSettings( settings.mBloom );
        auto look{ kDefaultViewLook };
        look.mSkyboxBlur = settings.mBackgroundBlur;
        look.mClearFlags = scene::CameraClearFlags::eBlurredSkybox;
        mCamera.SetLook( look );
        mCamera.SetExposureSettings( scene::MakePreviewExposure( settings.mExposure ) );

        EditRendererSettings( *mRenderer, [&settings]( renderer::SceneRenderSettings &rendererSettings ) {
            rendererSettings.mView.mInfiniteGrid = settings.mInfiniteGrid;
        } );

        if ( mGround != entt::null ) {
            mScene->GetRegistry().get<scene::TagComponent>( mGround ).SetActive( settings.mGround );
        }

        auto &light{ mScene->GetRegistry().get<scene::LightComponent>( mLight ) };
        const auto yaw{ glm::radians( settings.mLightYaw ) };
        const auto elevation{ glm::radians( settings.mLightElevation ) };

        light.SetActiveType( renderer::LightType::eDirectional );

        auto &directional{ light.Get<renderer::DirectionalLight>() };
        directional.SetDirection(
            glm::sin( yaw ) * glm::cos( elevation ),
            -glm::sin( elevation ),
            glm::cos( yaw ) * glm::cos( elevation ) );
        // The preview's light is in shader units ( ThumbnailPasses.hh ); lights take lux.
        directional.SetIntensity( settings.mLightIntensity / renderer::kPhotometricScale );
        directional.SetIsShadowCaster( settings.mShadows );

        mCamera.SetViewportSize( width, height );

        const auto cameraYaw{ glm::radians( settings.mYaw ) };
        const auto pitch{ glm::radians( settings.mPitch ) };
        const core::float3 target{ 0, renderer::kPreviewStageElevation + 1.0f, 0 };
        const core::float3 cameraOffset{
            glm::sin( cameraYaw ) * glm::cos( pitch ),
            glm::sin( pitch ),
            glm::cos( cameraYaw ) * glm::cos( pitch )
        };

        mCamera.LookAt( target + settings.mDistance * cameraOffset, target );

        simulator.Update( glm::clamp( timeStep, 0.0f, 0.1f ), emitterWorld, 1 );
        mRenderer->PrepareView( { .mWorld = mScene.get(), .mCamera = &mCamera } );
        mRenderer->Render();

        return mRenderer->GetFinalImage();
    }

}// namespace mikoto::editor
