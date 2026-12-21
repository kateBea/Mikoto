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

    // The starter cameras' look, shared by the scene camera, the editor camera and the launcher
    // preview. Exposure is a multiplier over the metered one: 1.0 is +1.3 EV over the default 0.4
    // ( CompensationToExposure ), bright enough for a white ground in afternoon light.
    static constexpr core::f32 kStarterGamma{ 2.2f };
    static constexpr core::f32 kStarterExposure{ 1.0f };

    // A clear afternoon sun, in lux ( LightUnits.hh ), and the atmosphere's image light over it.
    static constexpr core::f32 kStarterSunIlluminance{ 50000.0f };
    static constexpr core::float3 kStarterSunDirection{ -0.65f, -0.44f, -0.62f };
    static constexpr core::float3 kStarterSunColor{ 1.0f, 0.95f, 0.85f };
    static constexpr core::f32 kStarterSunElevation{ 26.0f };// degrees, matching the direction above
    static constexpr core::f32 kStarterSunAzimuth{ 135.0f };
    static constexpr core::f32 kStarterAerialDistance{ 80.0f };
    static constexpr core::f32 kStarterSkyIntensity{ 1.0f };
    static constexpr core::f32 kStarterFarPlane{ 60000.0f };
    static constexpr core::f32 kStarterNearPlane{ 0.1f };

    // The objects stand on a floor 10 cm above the editor grid at Y = 0.
    static constexpr core::float3 kStarterFloorLift{ 0.0f, 0.1f, 0.0f };

    // The overview each template opens on.
    struct StarterView {
        core::float3 mEye{};
        core::float3 mTarget{};
    };

    static constexpr StarterView kPlaygroundView{ { 10.0f, 8.0f, 14.0f }, { 0.0f, 1.0f, 0.0f } };
    static constexpr StarterView kSunlitCubeView{ { 4.5f, 3.0f, 6.0f }, { 0.0f, 0.6f, 0.0f } };

    static auto GetStarterView( const StarterTemplate type ) -> StarterView {
        return type == StarterTemplate::eSunlitCube ? kSunlitCubeView : kPlaygroundView;
    }

    static auto GetStarterLook() -> scene::CameraLook {
        return scene::CameraLook{
            .mGamma = kStarterGamma,
            .mExposure = kStarterExposure,
            .mClearFlags = scene::CameraClearFlags::eSkybox,
        };
    }

    auto GetStarterTemplateText( const StarterTemplate type ) -> StarterTemplateText {
        if ( type == StarterTemplate::eSunlitCube ) {
            return { "project_setup_template_sunlit_cube", "project_setup_template_sunlit_cube_description", nullptr };
        }

        return { "project_setup_template_playground", "project_setup_starter_description", "project_setup_starter_contents" };
    }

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

    // The cube prefab's bounds, which every starter box is scaled from.
    struct StarterCube {
        asset::ModelHandle mModel{};
        core::float3 mSize{};
        core::float3 mCenter{};
    };

    static auto GetStarterCube( const asset::ModelHandle &cube ) -> StarterCube {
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

        if ( !glm::all( glm::greaterThan( size, core::float3{ 0.0001f } ) ) ) {
            MKT_THROW_RUNTIME_ERROR( "The cube prefab has invalid bounds." );
        }

        return { cube, size, ( minimum + maximum ) * 0.5f };
    }

    struct StarterBox {
        core::cstr mName{};
        core::float3 mPosition{};  // centre, above the floor lift
        core::float3 mDimensions{};// metres
        core::float4 mColor{};
        core::f32 mRoughness{};
        scene::RigidBodyComponent::BodyType mBody{ scene::RigidBodyComponent::BodyType::eStatic };
    };

    // A box of the cube prefab, scaled to its dimensions, with a box collider, a rigid body and its own
    // OpenPBR material ( the prefab's is shared ).
    static auto MakeStarterBox( scene::World &world, const StarterCube &cube, const StarterBox &box ) -> scene::Actor * {
        static constexpr core::f32 kStarterMass{ 1.0f };
        static constexpr core::f32 kStarterFriction{ 0.65f };
        static constexpr core::f32 kStarterRestitution{ 0.1f };

        scene::Actor *entity{ world.CreateActor( scene::ActorCreateInfo{ .mName = box.mName, .mModel = cube.mModel } ) };
        const core::float3 scale{ box.mDimensions / cube.mSize };

        // Normalize the imported prefab to world-space dimensions and keep its mesh-space collider
        // offset aligned with the visual.
        auto &transform{ entity->GetComponent<scene::TransformComponent>() };
        transform.SetTransform( core::float4x4{ 1.0f } );
        transform.SetUniformSale( false );
        transform.SetScale( scale );
        transform.SetTranslation( box.mPosition + kStarterFloorLift - cube.mCenter * scale );

        auto &collider{ entity->AddComponent<scene::BoxColliderComponent>() };
        collider.SetHalfExtents( cube.mSize * 0.5f );
        collider.SetOffset( cube.mCenter );

        const bool dynamic{ box.mBody == scene::RigidBodyComponent::BodyType::eDynamic };
        auto &body{ entity->AddComponent<scene::RigidBodyComponent>() };
        body.SetBodyType( box.mBody );
        body.SetMass( kStarterMass );
        body.SetUseGravity( dynamic );
        body.SetFriction( kStarterFriction );
        body.SetRestitution( kStarterRestitution );

        auto material{ core::Ref<material::SurfaceMaterial>::New(
            *entity->GetComponent<scene::MaterialComponent>().GetMaterial().As<material::SurfaceMaterial>().GetPtr() ) };
        entity->GetComponent<scene::MaterialComponent>().SetMaterial( material );
        material->RemoveTexture( material::MapType::eBaseColor );
        auto parameters{ material->GetOpenPbr() };
        parameters.mBase.mColor = core::float3{ box.mColor };
        parameters.mBase.mMetalness = 0.0f;
        parameters.mSpecular.mRoughness = box.mRoughness;
        parameters.mGeometry.mOpacity = box.mColor.a;
        material->SetOpenPbr( parameters );
        material->SetAlphaMode( material::AlphaMode::eOpaque );
        return entity;
    }

    // The main camera at the template's overview, the sun, the atmosphere and its image light.
    static auto AddStarterSkyAndCamera( scene::World &world, const StarterTemplate type ) -> void {
        static constexpr bool kStarterSkyOcclusion{ true };

        const auto view{ GetStarterView( type ) };
        const auto look{ GetStarterLook() };

        auto *cameraEntity{ world.CreateActor( "Main camera" ) };
        auto &camera{ cameraEntity->AddComponent<scene::CameraComponent>() };
        camera.SetMainCamera( true );
        camera.SetClearFlags( look.mClearFlags );
        camera.SetClearColor( renderer::rhi::Color{ 0.16f, 0.19f, 0.24f, 1.0f } );
        camera.SetGamma( look.mGamma );
        camera.SetExposure( look.mExposure );
        camera.GetCamera().SetClipPlanes( kStarterNearPlane, kStarterFarPlane );
        cameraEntity->GetComponent<scene::TransformComponent>().SetTransform(
            glm::inverse( glm::lookAt( view.mEye, view.mTarget, core::float3{ 0.0f, 1.0f, 0.0f } ) ) );

        auto *sun{ world.CreateActor( "Sun" ) };
        auto &light{ sun->AddComponent<scene::LightComponent>( renderer::LightType::eDirectional ).Get<renderer::DirectionalLight>() };
        light.SetDirection( kStarterSunDirection );
        light.SetColor( kStarterSunColor );
        light.SetIntensity( kStarterSunIlluminance );
        light.SetIsShadowCaster( true );

        auto atmosphere{ world.GetAtmosphereSettings() };
        atmosphere.mSunElevation = kStarterSunElevation;
        atmosphere.mSunAzimuth = kStarterSunAzimuth;
        atmosphere.mAerialDistance = kStarterAerialDistance;
        atmosphere.mUseDirectionalLight = true;
        world.SetAtmosphereSettings( atmosphere );
        world.SetEnvironmentLightingSource( scene::EnvironmentLightingSource::eAtmosphere );

        auto *skyEntity{ world.CreateActor( "Sky light - atmosphere IBL" ) };
        auto &sky{ skyEntity->AddComponent<scene::SkyLightComponent>() };
        sky.SetSource( scene::SkyLightSource::eAtmosphere );
        sky.SetIntensity( kStarterSkyIntensity );
        sky.SetOcclusionEnabled( kStarterSkyOcclusion );
    }

    // The checkerboard arena: walls, four scripted physics cubes, the animated character, the
    // controls on the back wall, the sun, the atmosphere and a cumulus layer.
    static auto PopulatePlayground( scene::World &world, const StarterWorldResources &resources ) -> void {
        using BodyType = scene::RigidBodyComponent::BodyType;
        static constexpr core::f32 kPlaygroundRoughness{ 0.75f };
        static constexpr core::float4 kPlaygroundWallColor{ 0.42f, 0.5f, 0.6f, 1.0f };// light slate
        static constexpr core::f32 kPlaygroundCubeSize{ 1.6f };

        const auto cube{ GetStarterCube( resources.mCube ) };
        auto *scene{ &world };

        auto *ground{ MakeStarterBox( world, cube, { "Checkerboard ground (Static)", { 0.0f, -0.5f, 0.0f }, { 32.0f, 1.0f, 28.0f },
            { 1.0f, 1.0f, 1.0f, 1.0f }, kPlaygroundRoughness } ) };
        auto checkerboard{ material::CheckerboardSettings{} };
        checkerboard.mEnabled = true;
        checkerboard.mCellSize = 1.0f;
        ground->GetComponent<scene::MaterialComponent>().GetMaterial().As<material::SurfaceMaterial>()->SetCheckerboard( checkerboard );

        MakeStarterBox( world, cube, { "Back wall / controls", { 0.0f, 1.5f, -13.7f }, { 32.0f, 3.0f, 0.6f }, kPlaygroundWallColor, kPlaygroundRoughness } );
        MakeStarterBox( world, cube, { "Left wall", { -15.7f, 1.5f, 0.0f }, { 0.6f, 3.0f, 28.0f }, kPlaygroundWallColor, kPlaygroundRoughness } );
        MakeStarterBox( world, cube, { "Right wall", { 15.7f, 1.5f, 0.0f }, { 0.6f, 3.0f, 28.0f }, kPlaygroundWallColor, kPlaygroundRoughness } );
        MakeStarterBox( world, cube, { "Front low wall", { 0.0f, 0.45f, 13.7f }, { 32.0f, 0.9f, 0.6f }, kPlaygroundWallColor, kPlaygroundRoughness } );

        const auto fallingCube{ [&]( core::cstr name, const core::float3 &position, const core::float4 &color ) {
            auto *box{ MakeStarterBox( world, cube, { name, position, core::float3{ kPlaygroundCubeSize }, color, kPlaygroundRoughness, BodyType::eDynamic } ) };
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

        AddStarterSkyAndCamera( world, StarterTemplate::ePlayground );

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

    // One cube on a ground under the sun and the atmosphere: nothing else to delete before starting.
    static auto PopulateSunlitCube( scene::World &world, const StarterWorldResources &resources ) -> void {
        static constexpr core::float4 kSunlitGroundColor{ 0.62f, 0.62f, 0.6f, 1.0f };
        static constexpr core::float4 kSunlitCubeColor{ 0.85f, 0.85f, 0.85f, 1.0f };
        static constexpr core::f32 kSunlitGroundRoughness{ 0.85f };
        static constexpr core::f32 kSunlitCubeRoughness{ 0.5f };
        static constexpr core::f32 kSunlitGroundSize{ 40.0f };
        static constexpr core::f32 kSunlitGroundThickness{ 0.2f };
        static constexpr core::f32 kSunlitCubeSize{ 1.0f };

        const auto cube{ GetStarterCube( resources.mCube ) };
        MakeStarterBox( world, cube, { "Ground", { 0.0f, -kSunlitGroundThickness * 0.5f, 0.0f },
            { kSunlitGroundSize, kSunlitGroundThickness, kSunlitGroundSize }, kSunlitGroundColor, kSunlitGroundRoughness } );
        MakeStarterBox( world, cube, { "Cube", { 0.0f, kSunlitCubeSize * 0.5f, 0.0f }, core::float3{ kSunlitCubeSize }, kSunlitCubeColor, kSunlitCubeRoughness } );
        AddStarterSkyAndCamera( world, StarterTemplate::eSunlitCube );
    }

    auto PopulateStarterWorld( scene::World &world, const StarterWorldResources &resources ) -> void {
        if ( resources.mTemplate == StarterTemplate::eSunlitCube ) {
            PopulateSunlitCube( world, resources );
        }
        else {
            PopulatePlayground( world, resources );
        }
    }

    auto SetStarterWorldCamera( scene::SceneCamera &camera, const StarterTemplate type ) -> void {
        const auto view{ GetStarterView( type ) };
        camera.SetClipPlanes( kStarterNearPlane, kStarterFarPlane );
        camera.LookAt( view.mEye, view.mTarget );
        camera.SetLook( GetStarterLook() );
    }

    StarterWorldPreview::~StarterWorldPreview() {
        if ( mRenderer ) {
            mRenderer->Shutdown();
        }
    }

    auto StarterWorldPreview::GetImage( renderer::rhi::IGpuDevice *device, asset::ModelHandle cube, const StarterTemplate type ) -> renderer::rhi::TextureHandle {
        constexpr core::u32 kPreviewWidth{ 640 };
        constexpr core::u32 kPreviewHeight{ 360 };
        if ( !mRenderer ) {
            // No scripts, project directories or runtime ticks are created while
            // browsing. The exact starter geometry/material builder is shared.
            mWorld = scene::WorldHandle::New( "New project preview" );
            PopulateStarterWorld( *mWorld, StarterWorldResources{
                .mTemplate = type,
                .mCube = eastl::move( cube ),
                .mCloudMaterial = type == StarterTemplate::ePlayground ? GetStarterCloudMaterial() : material::VolumeMaterialHandle{},
            } );
            mWorld->Update( 0.0f );
            for ( const auto [entity, component]: mWorld->GetRegistry().view<scene::AnimatorComponent>().each() ) {
                if ( auto *animator{ mWorld->GetAnimation().Find( component.GetAnimatorID() ) } ) {
                    animator->EvaluatePose();
                    animator->SetSuspended( true );
                }
            }
            mCamera.SetViewportSize( kPreviewWidth, kPreviewHeight );
            SetStarterWorldCamera( mCamera, type );
            auto previewRenderer{ renderer::ISceneRenderer::Create()
                .SetName( "Starter world preview" )
                .SetDevice( device )
                .SetRenderResolution( renderer::rhi::RenderResolution::e720P )
                .Build() };
            previewRenderer->Initialize();
            mRenderer = eastl::move( previewRenderer );
        }
        // Geometry stays static. Only renderer preparation repeats while shared
        // uploads and atmosphere resources become ready; simulation is not ticked.
        mRenderer->PrepareView( { .mWorld = mWorld.GetPtr(), .mCamera = &mCamera } );
        mRenderer->Render();
        return mRenderer->GetFinalImage();
    }
}
