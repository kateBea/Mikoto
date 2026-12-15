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

#include <Application/StarterWorld.hh>

#include <Animation/AnimationWorld.hh>
#include <Assets/AssetRegistryService.hh>
#include <Core/Exception.hh>
#include <Material/SurfaceMaterial.hh>
#include <Scene/Component.hh>

namespace mikoto::editor {

    // The character's C# behaviour class ( Resources/Script-Examples/ThirdPersonPlayer.cs ).
    static constexpr const char *kCharacterClass{ "ThirdPersonPlayer" };

    // The starter camera's look, shared by the scene camera and the launcher preview.
    static constexpr core::f32 kStarterGamma{ 2.2f };
    static constexpr core::f32 kStarterExposure{ 0.85f };

    auto GetStarterCloudMaterial( const filesystem::Path &destination ) -> material::VolumeMaterialHandle {
        auto cloudMaterial{ material::VolumeMaterialHandle::New( "Procedural cumulus sky" ) };

        if ( !destination.IsEmpty() && destination.Exists() ) {
            cloudMaterial->Deserialize( destination );
        }
        else {
            cloudMaterial->Deserialize( filesystem::Path{ "Resources/Clouds/Procedural_Cumulus.mktmtl" } );
            if ( !destination.IsEmpty() ) {
                cloudMaterial->Serialize( destination );
            }
        }

        // Older generated materials used the entity GUID as their seed.
        // Give this preset a repeatable pattern while preserving other edits.
        if ( cloudMaterial->GetSettings().mCloudSeed == 0 ) {
            auto settings{ cloudMaterial->GetSettings() };
            settings.mCloudSeed = 21;
            cloudMaterial->SetSettings( settings );
        }

        return cloudMaterial;
    }

    auto PopulateStarterWorld( scene::World &world, const StarterWorldResources &resources ) -> void {
        const auto cube{ resources.mCube };

        if ( !cube || cube->GetMeshNodeCount() != 1 ) {
            MKT_THROW_RUNTIME_ERROR( "The starter scene requires the built-in cube prefab." );
        }

        const auto &vertices{ cube->GetMeshNode( 0 ).GetCollisionVertices() };

        if ( vertices.empty() ) {
            MKT_THROW_RUNTIME_ERROR( "The cube prefab has no collider geometry." );
        }

        core::float3 minimum{ vertices.front() };
        core::float3 maximum{ vertices.front() };

        for ( const auto &vertex: vertices ) {
            minimum = glm::min( minimum, vertex );
            maximum = glm::max( maximum, vertex );
        }

        const core::float3 size{ maximum - minimum };
        const core::float3 center{ ( minimum + maximum ) * 0.5f };

        if ( !glm::all( glm::greaterThan( size, core::float3{ 0.0001f } ) ) ) {
            MKT_THROW_RUNTIME_ERROR( "The cube prefab has invalid bounds." );
        }

        auto *scene{ &world };
        const auto makeBox = [&]( core::cstr name, const core::float3 &position, const core::float3 &dimensions,
                                 const core::float4 &color, scene::RigidBodyComponent::BodyType type ) {
            scene::Actor *entity{ scene->CreateActor( scene::ActorCreateInfo{ .mName = name, .mModel = cube } ) };
            const core::float3 scale{ dimensions / size };

            auto &transform{ entity->GetComponent<scene::TransformComponent>() };

            // Normalize the imported prefab to world-space dimensions and
            // keep its mesh-space collider offset aligned with the visual.
            transform.SetTransform( core::float4x4{ 1.0f } );
            transform.SetUniformSale( false );
            transform.SetScale( scale );

            // Lift the starter ground and boxes 10 cm above the editor grid at Y = 0.
            transform.SetTranslation( position + core::float3{ 0.0f, 0.1f, 0.0f } - center * scale );

            auto &collider{ entity->AddComponent<scene::BoxColliderComponent>() };
            collider.SetHalfExtents( size * 0.5f );
            collider.SetOffset( center );

            auto &body{ entity->AddComponent<scene::RigidBodyComponent>() };
            body.SetBodyType( type );
            body.SetMass( 1.0f );
            body.SetUseGravity( type == scene::RigidBodyComponent::BodyType::eDynamic );
            body.SetFriction( 0.65f );
            body.SetRestitution( 0.1f );

            // The prefab importer shares materials; each starter object needs
            // its own tint and checkerboard settings.
            auto material{ core::Ref<material::SurfaceMaterial>::New(
                *entity->GetComponent<scene::MaterialComponent>().GetMaterial().As<material::SurfaceMaterial>().GetPtr() ) };
            entity->GetComponent<scene::MaterialComponent>().SetMaterial( material );
            material->RemoveTexture( material::MapType::eBaseColor );
            material->SetBaseColorFactor( color );
            material->SetMetallicFactor( 0.0f );
            material->SetRoughnessFactor( 0.75f );
            material->SetAlphaMask( material::AlphaMode::eOpaque );
            return entity;
        };

        auto *ground{ makeBox( "Checkerboard ground (Static)", { 0.0f, -0.5f, 0.0f }, { 32.0f, 1.0f, 28.0f },
            { 1.0f, 1.0f, 1.0f, 1.0f }, scene::RigidBodyComponent::BodyType::eStatic ) };
        auto checkerboard{ material::CheckerboardSettings{} };
        checkerboard.mEnabled = true;
        checkerboard.mCellSize = 1.0f;
        ground->GetComponent<scene::MaterialComponent>().GetMaterial().As<material::SurfaceMaterial>()->SetCheckerboard( checkerboard );

        const core::float4 wallColor{ 0.075f, 0.11f, 0.16f, 1.0f };
        makeBox( "Back wall / controls", { 0.0f, 1.5f, -13.7f }, { 32.0f, 3.0f, 0.6f }, wallColor, scene::RigidBodyComponent::BodyType::eStatic );
        makeBox( "Left wall", { -15.7f, 1.5f, 0.0f }, { 0.6f, 3.0f, 28.0f }, wallColor, scene::RigidBodyComponent::BodyType::eStatic );
        makeBox( "Right wall", { 15.7f, 1.5f, 0.0f }, { 0.6f, 3.0f, 28.0f }, wallColor, scene::RigidBodyComponent::BodyType::eStatic );
        makeBox( "Front low wall", { 0.0f, 0.45f, 13.7f }, { 32.0f, 0.9f, 0.6f }, wallColor, scene::RigidBodyComponent::BodyType::eStatic );

        const auto fallingCube{ [&]( core::cstr name, const core::float3 &position, const core::float4 &color ) {
            auto *box{ makeBox( name, position, core::float3{ 1.6f }, color, scene::RigidBodyComponent::BodyType::eDynamic ) };
            if ( !resources.mCubeController.IsEmpty() ) {
                ( void )box->AddComponent<scene::BehaviourComponent>().Add( { .mLanguage = scripting::ScriptLanguage::eLua, .mSource = resources.mCubeController } );
            }
        } };
        fallingCube( "Blue cube (IJKL / U / R)", { -5.0f, 3.0f, -1.0f }, { 0.12f, 0.4f, 0.9f, 1.0f } );
        fallingCube( "Amber falling cube", { -2.0f, 5.0f, -1.0f }, { 0.95f, 0.45f, 0.12f, 1.0f } );
        fallingCube( "Green falling cube", { 1.0f, 7.0f, -1.0f }, { 0.2f, 0.75f, 0.35f, 1.0f } );
        fallingCube( "Red falling cube", { 4.0f, 9.0f, -1.0f }, { 0.85f, 0.08f, 0.07f, 1.0f } );

        // Use the same animated Xbot, capsule, and visual normalization as
        // Animation_Playground. The capsule owner must retain unit scale.
        auto *player{ scene->CreateActor( "Player" ) };
        player->GetComponent<scene::TransformComponent>().SetTranslation( { 0.0f, 0.15f, 6.0f } );
        player->GetComponent<scene::TransformComponent>().SetRotation( { 0.0f, 180.0f, 0.0f } );

        auto &character{ player->AddComponent<scene::CharacterControllerComponent>() };
        character.SetRadius( 0.26f );
        character.SetHalfHeight( 0.62f );
        character.SetMaxSlopeAngle( 0.85f );
        character.SetMaxStepHeight( 0.3f );
        character.SetMaxStrength( 120.0f );

        const auto model{ asset::AssetRegistryService::Get()->LoadNow<asset::Model>(
            filesystem::Path{ "Resources/Demo Projects/Animation_Playground/Assets/Models/PlayerXbot.gltf" } ).Get() };
        if ( !model || !model->IsSkinned() ) {
            MKT_THROW_RUNTIME_ERROR( "The starter scene requires the Animation_Playground character." );
        }

        auto *visual{ scene->CreateActor( scene::ActorCreateInfo{ .mRoot = player, .mName = "Player visual", .mModel = model } ) };
        const core::float4x4 meshTransform{
            core::float4{ 0.0099487075f, 0.0f, 0.0f, 0.0f },
            core::float4{ 0.0f, 0.0099487075f, 2.209056826e-18f, 0.0f },
            core::float4{ 0.0f, -2.209056826e-18f, 0.0099487075f, 0.0f },
            core::float4{ -2.665541311e-08f, 0.00321455934f, -0.01652417146f, 1.0f }
        };

        for ( const auto childID: visual->GetComponent<scene::RelationComponent>().GetChildren() ) {
            if ( auto *child{ scene->FindByID( childID ) } ) {
                child->GetComponent<scene::TransformComponent>().SetTransform( meshTransform );
            }
        }

        if ( auto *animator{ scene->GetAnimation().Find( visual->GetComponent<scene::AnimatorComponent>().GetAnimatorID() ) } ) {
            animator->PlayAnimation( "Idle" );
        }

        if ( !resources.mCharacterProject.IsEmpty() ) {
            ( void )player->AddComponent<scene::BehaviourComponent>().Add(
                { .mLanguage = scripting::ScriptLanguage::eCSharp, .mSource = resources.mCharacterProject, .mClassName = kCharacterClass } );
        }

        auto *controls{ scene->CreateActor( "Wall instructions" ) };
        auto &text{ controls->AddComponent<scene::TextComponent>(
            "WASD: character | Shift: run | Space: jump\nIJKL: move all cubes | U: toss cubes\nRMB: orbit | Wheel: zoom | F: foot IK\nR: reset character and cubes", 0.44f, 0.0f, true ) };
        text.SetFont( asset::AssetRegistryService::Get()->LoadNow<asset::Font>( filesystem::Path{ "Resources/Fonts/Inter/static/Inter-Regular.ttf" } ).GetResource() );
        text.SetAlignment( scene::TextAlignment::eCenter );
        text.SetLineSpacing( 1.3f );
        text.SetColor( 1.0f, 0.95f, 0.82f, 1.0f );
        text.SetOutlineWidth( 0.025f );
        controls->GetComponent<scene::TransformComponent>().SetTranslation( { 0.0f, 2.7f, -13.34f } );

        auto *cameraEntity{ scene->CreateActor( "Orbit camera" ) };
        auto &camera{ cameraEntity->AddComponent<scene::CameraComponent>() };
        camera.SetMainCamera( true );
        camera.SetClearFlags( scene::CameraClearFlags::eSkybox );
        camera.SetClearColor( renderer::rhi::Color{ 0.16f, 0.19f, 0.24f, 1.0f } );
        camera.SetGamma( kStarterGamma );
        camera.SetExposure( kStarterExposure );
        camera.GetCamera().SetClipPlanes( 0.1f, 60000.0f );
        cameraEntity->GetComponent<scene::TransformComponent>().SetTransform(
            glm::inverse( glm::lookAt( core::float3{ 10.0f, 8.0f, 14.0f }, core::float3{ 0.0f, 1.0f, 0.0f }, core::float3{ 0.0f, 1.0f, 0.0f } ) ) );

        auto *sun{ scene->CreateActor( "Sun" ) };
        auto &light{ sun->AddComponent<scene::LightComponent>( renderer::LightType::eDirectional ).Get<renderer::DirectionalLight>() };
        light.SetDirection( core::float3{ -0.65f, -0.44f, -0.62f } );
        light.SetColor( core::float3{ 1.0f, 0.95f, 0.85f } );
        light.SetIntensity( 3.0f );
        light.SetIsShadowCaster( true );

        auto atmosphere{ scene->GetAtmosphereSettings() };
        atmosphere.mSunElevation = 26.0f;
        atmosphere.mSunAzimuth = 135.0f;

        // This is a multiplier on the directional light's intensity.
        // A neutral value avoids amplifying the starter sun twice.
        atmosphere.mSunIlluminance = 1.0f;
        atmosphere.mAerialDistance = 80.0f;
        atmosphere.mUseDirectionalLight = true;
        scene->SetAtmosphereSettings( atmosphere );
        scene->SetEnvironmentLightingSource( scene::EnvironmentLightingSource::eAtmosphere );

        auto *skyEntity{ scene->CreateActor( "Sky light - atmosphere IBL" ) };
        auto &sky{ skyEntity->AddComponent<scene::SkyLightComponent>() };
        sky.SetSource( scene::SkyLightSource::eAtmosphere );
        sky.SetIntensity( 0.5f );
        sky.SetOcclusionEnabled( true );

        const auto cloudMaterial{ resources.mCloudMaterial };

        auto *cloudEntity{ scene->CreateActor( "High cumulus sky" ) };
        auto &clouds{ cloudEntity->AddComponent<scene::CloudComponent>() };
        clouds.SetShape( scene::CloudShape::eSkyLayer );
        clouds.SetMaterial( cloudMaterial );
        clouds.SetBottomAltitude( 1400.0f );
        clouds.SetLayerThickness( 1600.0f );

        // Match the procedural preview's 4 x 1.6 x 4 km authoring domain.
        clouds.SetHorizonRadius( 2000.0f );
        clouds.SetWindDirection( core::float2{ 1.0f, 0.2f } );
        clouds.SetWindSpeed( 18.0f );
    }

    auto SetStarterWorldCamera( scene::SceneCamera &camera ) -> void {
        camera.SetClipPlanes( .1f, 60000.0f );
        camera.LookAt( { 10.0f, 8.0f, 14.0f }, { 0.0f, 1.0f, 0.0f } );
    }

    StarterWorldPreview::~StarterWorldPreview() {
        if ( mRenderer ) {
            mRenderer->Shutdown();
        }
    }

    auto StarterWorldPreview::GetImage( renderer::rhi::IGpuDevice *device, asset::ModelHandle cube ) -> renderer::rhi::TextureHandle {
        constexpr core::u32 kPreviewWidth{ 640 };
        constexpr core::u32 kPreviewHeight{ 360 };
        if ( !mRenderer ) {
            // No scripts, project directories or runtime ticks are created while
            // browsing. The exact starter geometry/material builder is shared.
            mWorld = scene::WorldHandle::New( "New project preview" );
            PopulateStarterWorld( *mWorld, StarterWorldResources{
                .mCube = eastl::move( cube ),
                .mCloudMaterial = GetStarterCloudMaterial(),
            } );
            mWorld->Update( 0.0f );
            for ( const auto [entity, component]: mWorld->GetRegistry().view<scene::AnimatorComponent>().each() ) {
                if ( auto *animator{ mWorld->GetAnimation().Find( component.GetAnimatorID() ) } ) {
                    animator->EvaluatePose();
                    animator->SetSuspended( true );
                }
            }
            mCamera.SetViewportSize( kPreviewWidth, kPreviewHeight );
            SetStarterWorldCamera( mCamera );
            auto previewRenderer{ renderer::ISceneRenderer::Create()
                .SetName( "Starter world preview" )
                .SetDevice( device )
                .SetRenderResolution( renderer::rhi::RenderResolution::e720P )
                .Build() };
            previewRenderer->Initialize();
            mCamera.SetLook( scene::CameraLook{
                .mGamma = kStarterGamma,
                .mExposure = kStarterExposure,
                .mClearFlags = scene::CameraClearFlags::eSkybox,
            } );
            mRenderer = eastl::move( previewRenderer );
        }
        // Geometry stays static. Only renderer preparation repeats while shared
        // uploads and atmosphere resources become ready; simulation is not ticked.
        mRenderer->PrepareView( { .mWorld = mWorld.GetPtr(), .mCamera = &mCamera } );
        mRenderer->Render();
        return mRenderer->GetFinalImage();
    }
}
