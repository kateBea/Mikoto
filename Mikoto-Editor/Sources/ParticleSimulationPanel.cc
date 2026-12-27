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

#include <cfloat>
#include <cmath>

#include <EASTL/algorithm.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <Application/ParticleProperties.hh>
#include <Application/PreviewEnvironment.hh>

#include <Assets/AssetRegistryService.hh>

#include <Core/Exception.hh>
#include <Text/LocalizationService.hh>
#include <Core/String.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>

#include <Application/EditorState.hh>
#include <Application/PropertyWidgets.hh>
#include <Application/RendererTools.hh>

#include <Material/SkyboxMaterial.hh>

#include <Panels/ParticleSimulationPanel.hh>

#include <Renderer/Core/RenderContext.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/WorldRenderState.hh>
#include <Particles/ParticleEmitter.hh>
#include <Particles/ParticleGpu.hh>
#include <Renderer/Passes/ThumbnailPasses.hh>

namespace mikoto::editor {

    static constexpr core::f32 kPlaybackSpeedWidth{ 120.0f };
    using namespace core;
    using namespace scene;
    using namespace renderer;
    using namespace particles;
    using namespace renderer::rhi;
    using namespace filesystem;

    ParticleSimulationPanel::ParticleSimulationPanel( const ParticleSimulationPanelCreateInfo &info )
        : Panel{ "Particle Simulation", "Panel", info.mGroup, info.mIsToggleable },
          mEditorState{ info.mState } {
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MD_BLUR_ON, mPanelName );
        mPanelIsVisible = false;
        mEmitters.push_back( ParticleEmitterHandle::New() );
        SelectEmitter( 0 );
    }

    ParticleSimulationPanel::~ParticleSimulationPanel() {
        if ( mRenderer ) {
            mRenderer->Shutdown();
        }
    }

    auto ParticleSimulationPanel::InitializePreview() -> void {
        // The preview runs its own clocks independently of scene playback.
        mScene = eastl::make_unique<scene::World>( "Particle Preview" );
        auto *entity{ mScene->CreateActor( "Preview simulator" ) };
        mSimulator = entity->Get();
        entity->AddComponent<particles::ParticleSimulatorComponent>();
        entity->GetComponent<scene::TransformComponent>().SetTranslation( { 0, renderer::kPreviewStageElevation, 0 } );
        RefreshPreview();

        const auto cube{ mEditorState->GetPrefab( PrefabModelType::eCube ) };

        if ( !cube || cube->GetMeshNodeCount() != 1 || cube->GetMeshNode( 0 ).GetCollisionVertices().empty() ) {
            MKT_THROW_RUNTIME_ERROR( "Particle preview requires the cube prefab." );
        }

        const auto &vertices{ cube->GetMeshNode( 0 ).GetCollisionVertices() };
        core::float3 minimum{ vertices.front() };
        core::float3 maximum{ minimum };

        for ( const auto &vertex: vertices ) {
            minimum = glm::min( minimum, vertex );
            maximum = glm::max( maximum, vertex );
        }

        const core::float3 size{ maximum - minimum };

        if ( glm::any( glm::lessThanEqual( size, core::float3{ 0.0001f } ) ) ) {
            MKT_THROW_RUNTIME_ERROR( "Particle preview ground has invalid bounds." );
        }

        auto *ground{ mScene->CreateActor( scene::ActorCreateInfo{ .mName = "Preview ground", .mModel = cube } ) };
        mGround = ground->Get();
        // Raise the stage with its emitter; the infinite grid remains at Y=0.
        ground->GetComponent<scene::TransformComponent>().SetTransform(
            glm::translate( core::float4x4{ 1 }, core::float3{ 0, renderer::kPreviewStageElevation - 0.06f, 0 } ) *
            glm::scale( core::float4x4{ 1 }, core::float3{ 12, 0.1f, 12 } / size ) *
            glm::translate( core::float4x4{ 1 }, -( minimum + maximum ) * 0.5f ) );
        auto surface{ core::Ref<material::SurfaceMaterial>::New( "Particle preview ground" ) };
        auto parameters{ surface->GetOpenPbr() };
        parameters.mBase.mColor = { 0.25f, 0.27f, 0.3f };
        parameters.mSpecular.mRoughness = 0.85f;
        surface->SetOpenPbr( parameters );
        ground->GetComponent<scene::MaterialComponent>().SetMaterial( surface );
        mScene->Update( 0.0f );
        mCamera.SetViewportSize( 1280, 720 );
        auto renderer{ ISceneRenderer::Create()
                .SetName( "Particle Preview" )
                .SetDevice( renderer::RenderSystem::Get()->GetGpuDevice() )
                .SetRenderResolution( renderer::rhi::RenderResolution::e720P )
                .Build() };
        EditRendererSettings( *renderer, []( renderer::SceneRenderSettings &settings ) {
            settings.mAmbientOcclusion.mMethod = renderer::AmbientOcclusionMethod::eNone;
        } );
        entity->GetComponent<particles::ParticleSimulatorComponent>().SetSimulationMode( mMode );
        renderer->Initialize();
        mRenderer = eastl::move( renderer );
    }

    auto ParticleSimulationPanel::RefreshPreview() -> void {
        if ( mScene && mSimulator != entt::null ) {
            auto &simulator{ mScene->GetRegistry().get<particles::ParticleSimulatorComponent>( mSimulator ) };
            simulator.SetEffect( particles::ParticleEffectHandle::New( mEmitters, mParameters ) );
        }

        mElapsed = 0.0f;
    }

    auto ParticleSimulationPanel::SelectEmitter( core::usize index ) -> void {
        mSelectedEmitter = index;
        mGraph.Reset();
        mFocus.reset();
        mDescription = index < mEmitters.size() ? mEmitters[index]->GetDescription() : ParticleEmitterDescription::MakeDefault();
    }

    auto ParticleSimulationPanel::ReplaceEmitter( ParticleEmitterDescription description ) -> void {
        // Emitters are immutable: an edit makes a new one, and live particles carry on under it.
        auto emitter{ ParticleEmitterHandle::New( eastl::move( description ) ) };

        if ( mScene && mSimulator != entt::null ) {
            mScene->GetRegistry().get<particles::ParticleSimulatorComponent>( mSimulator ).SetEmitter( mSelectedEmitter, emitter );
        }

        mEmitters[mSelectedEmitter] = eastl::move( emitter );
        mDescription = mEmitters[mSelectedEmitter]->GetDescription();
        mUnsaved = true;
    }

    auto ParticleSimulationPanel::SetPreset( const ParticleEmitterPreset &preset ) -> void {
        if ( mSelectedEmitter >= mEmitters.size() ) {
            return;
        }

        // A preset replaces the stacks and keeps the emitter's material.
        auto description{ preset.ToDescription() };
        description.mMaterial = mEmitters[mSelectedEmitter]->GetMaterial();
        ReplaceEmitter( eastl::move( description ) );
    }

    auto ParticleSimulationPanel::EditEffect( const particles::ParticleEffectHandle &effect ) -> void {
        mEmitters.clear();
        mParameters.clear();
        if ( effect ) {
            mEmitters = effect->GetEmitters();
            mParameters = effect->GetParameters();
        }

        SelectEmitter( 0 );
        RefreshPreview();
        mPath = {};
        mError.clear();
        mUnsaved = false;
        SetVisible( true );
    }

    auto ParticleSimulationPanel::OpenAsset( const filesystem::Path &path ) -> void {
        try {
            const auto effect{ asset::AssetRegistryService::Get()->LoadNow<particles::ParticleEffect>( path ).Get() };
            if ( !effect ) {
                MKT_THROW_RUNTIME_ERROR( "Cannot load particle effect." );
            }

            EditEffect( effect );
            mPath = path;
        } catch ( const std::exception &error ) {
            mError = error.what();
            SetVisible( true );
        }
    }

    auto ParticleSimulationPanel::SaveAsset( bool saveAs ) -> void {
        // Save updates the opened asset; new effects and Save As choose a destination.
        auto path{ mPath };
        if ( saveAs || path.IsEmpty() ) {
            const eastl::string defaultName{ mPath.IsEmpty() ? "Effect.mktpart" : mPath.GetFilename() };
            path = SaveFileDialog( defaultName, { { MKT_LOC( "particle_effect_asset" ).c_str(), "mktpart" } } );
        }

        if ( !path.IsEmpty() ) {
            const auto effect{ particles::ParticleEffectHandle::New( mEmitters, mParameters ) };
            asset::AssetRegistryService::Get()->Save( *effect.GetPtr(), path );
            mPath = path;
            mUnsaved = false;
        }
    }

    auto ParticleSimulationPanel::DrawEmitterPicker() -> void {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( MKT_LOC( "particle_simulation_particle_emitter" ).c_str() );
        ImGui::SameLine();

        const auto label{ [&]( core::usize index ) {
            return string::Format( "{} {}", MKT_LOC( "particle_simulation_particle_emitter" ), index + 1 );
        } };

        ImGui::SetNextItemWidth( ImGui::GetFontSize() * 12.0f );
        const auto current{ mEmitters.empty() ? MKT_LOC( "particle_effect_no_emitters" ) : label( mSelectedEmitter ) };
        if ( ImGui::BeginCombo( "##ParticleEmitter", current.c_str() ) ) {
            for ( core::usize index{}; index < mEmitters.size(); ++index ) {
                ImGui::PushID( core::as<core::i32>( index ) );
                if ( ImGui::Selectable( label( index ).c_str(), index == mSelectedEmitter ) ) {
                    SelectEmitter( index );
                }
                ImGui::PopID();
            }

            ImGui::EndCombo();
        }

        ImGui::SameLine();
        if ( ImGui::Button( MKT_LOC( "particle_effect_add_emitter" ).c_str() ) ) {
            mEmitters.push_back( ParticleEmitterHandle::New() );
            SelectEmitter( mEmitters.size() - 1 );
            RefreshPreview();
            mUnsaved = true;
        }

        ImGui::SameLine();
        ImGui::BeginDisabled( mEmitters.empty() );
        if ( ImGui::Button( MKT_LOC( "particle_effect_remove_emitter" ).c_str() ) ) {
            mEmitters.erase( mEmitters.begin() + mSelectedEmitter );
            SelectEmitter( mEmitters.empty() ? 0 : eastl::min( mSelectedEmitter, mEmitters.size() - 1 ) );
            RefreshPreview();
            mUnsaved = true;
        }
        ImGui::EndDisabled();
    }

    auto ParticleSimulationPanel::DrawEmitterMaterial() -> void {
        auto material{ mEmitters[mSelectedEmitter]->GetMaterial() };

        if ( DrawParticleEmitterMaterial( material, mEditorState->mViewerMode ) ) {
            auto description{ mDescription };
            description.mMaterial = material;
            ReplaceEmitter( eastl::move( description ) );
        }
    }

    auto ParticleSimulationPanel::DrawToolbar() -> void {
        if ( ImGui::Button( imgui::widget::LocalizedLabel( "particle_simulation_load", "Load..." ).c_str() ) ) {
            const auto path{ OpenFileDialog( { { MKT_LOC( "particle_effect_asset" ).c_str(), "mktpart" } } ) };

            if ( !path.IsEmpty() ) {
                OpenAsset( path );
            }
        }

        ImGui::SameLine();

        ImGui::BeginDisabled( mEmitters.empty() );
        if ( ImGui::BeginCombo( "##Preset", MKT_LOC( "particle_simulation_presets" ).c_str() ) ) {
            for ( core::i32 preset{}; preset < 4; ++preset ) {
                const char *names[]{ MKT_LOC( "particle_simulation_default" ).c_str(), "Fountain", "Sparks", "Smoke" };

                if ( ImGui::Selectable( names[preset] ) ) {
                    particles::ParticleEmitterPreset settings{};

                    if ( preset == 1 ) {
                        settings.mSpeed = 5;
                        settings.mAcceleration = { 0, -9.8f, 0 };
                        settings.mLifetime = 1;
                        settings.mConeAngle = 15;
                        settings.mStartSize = 0.06f;
                        settings.mEndSize = 0.03f;
                        settings.mStartColor = { 0.6f, 0.8f, 1, 0.9f };
                        settings.mEndColor = { 0.3f, 0.6f, 1, 0 };
                    }
                    else if ( preset == 2 ) {
                        settings.mSpeed = 4;
                        settings.mAcceleration = { 0, -5, 0 };
                        settings.mLifetime = 0.7f;
                        settings.mConeAngle = 50;
                        settings.mStartSize = 0.035f;
                        settings.mEndSize = 0.01f;
                        settings.mStartColor = { 1, 0.8f, 0.15f, 1 };
                        settings.mEndColor = { 1, 0.15f, 0.01f, 0 };
                    }
                    else if ( preset == 3 ) {
                        settings.mSpeed = 0.6f;
                        settings.mAcceleration = { 0.15f, 0.3f, 0 };
                        settings.mEmissionRate = 25;
                        settings.mLifetime = 4;
                        settings.mDrag = 0.4f;
                        settings.mStartSize = 0.2f;
                        settings.mEndSize = 1.5f;
                        settings.mStartColor = { 0.3f, 0.3f, 0.32f, 0.25f };
                        settings.mEndColor = { 0.5f, 0.5f, 0.52f, 0 };
                    }

                    SetPreset( settings );
                }
            }

            ImGui::EndCombo();
        }

        ImGui::EndDisabled();
        ImGui::SameLine();

        if ( ImGui::Button( MKT_LOC( "editor_layer_save" ).c_str() ) ) {
            SaveAsset( false );
        }

        ImGui::SameLine();
        if ( ImGui::Button( imgui::widget::LocalizedLabel( "particle_simulation_save_as", "Save as..." ).c_str() ) ) {
            SaveAsset( true );
        }

        mEditorState->ValidateSelection();
        auto *selected{ mEditorState->mSelectedEntity };
        const bool hasSimulator{ selected && selected->HasComponent<particles::ParticleSimulatorComponent>() };
        ImGui::SameLine();
        ImGui::BeginDisabled( !hasSimulator );

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "particle_simulation_copy_selected", "Copy selected" ).c_str() ) ) {
            EditEffect( selected->GetComponent<particles::ParticleSimulatorComponent>().GetEffect() );
        }

        ImGui::SameLine();
        if ( ImGui::Button( imgui::widget::LocalizedLabel( "particle_simulation_apply_to_selected", "Apply to selected" ).c_str() ) ) {
            auto &simulator{ selected->GetComponent<particles::ParticleSimulatorComponent>() };
            if ( simulator.GetInstances().size() == mEmitters.size() && simulator.GetEffect() ) {
                for ( core::usize index{}; index < mEmitters.size(); ++index ) {
                    if ( simulator.GetEffect()->GetEmitters()[index] != mEmitters[index] ) {
                        simulator.SetEmitter( index, mEmitters[index] );
                    }
                }

                if ( simulator.GetEffect()->GetParameters() != mParameters ) {
                    simulator.SetUserParameters( mParameters );
                }
            }
            else {
                simulator.SetEffect( particles::ParticleEffectHandle::New( mEmitters, mParameters ) );
            }
        }

        ImGui::EndDisabled();
        ImGui::TextDisabled( "%s%s", mPath.IsEmpty() ? MKT_LOC( "particle_effect_unsaved" ).c_str() : mPath.GetC_Str(), mUnsaved ? " *" : "" );
    }

    auto ParticleSimulationPanel::DrawPreview( core::f32 timeStep ) -> void {
        auto &simulator{ mScene->GetRegistry().get<particles::ParticleSimulatorComponent>( mSimulator ) };
        const auto instances{ simulator.GetInstances() };
        const auto isPlaying{ []( const auto &instance ) {
            return instance.GetPlayback() == ParticlePlayback::ePlaying;
        } };
        const bool playing{ eastl::any_of( instances.begin(), instances.end(), isPlaying ) };

        if ( ImGui::Button( playing ? MKT_LOC( "particle_simulation_pause" ).c_str() : MKT_LOC( "particle_simulation_play" ).c_str() ) ) {
            for ( auto &instance: instances ) {
                if ( playing ) {
                    if ( isPlaying( instance ) ) {
                        instance.Pause();
                    }
                }
                else {
                    instance.Play();
                }
            }
        }

        ImGui::SameLine();
        if ( ImGui::Button( imgui::widget::LocalizedLabel( "particle_simulation_restart", "Restart" ).c_str() ) ) {
            for ( auto &instance: instances ) {
                instance.Restart();
            }
            mElapsed = 0;
        }

        ImGui::SameLine();
        if ( ImGui::Button( imgui::widget::LocalizedLabel( "particle_simulation_step", "Step" ).c_str() ) ) {
            mStep = true;
        }

        ImGui::SameLine();
        if ( ImGui::Button( imgui::widget::LocalizedLabel( "particle_simulation_stop", "Stop" ).c_str() ) ) {
            for ( auto &instance: instances ) {
                instance.Stop();
            }
            mElapsed = 0;
        }

        ImGui::SliderFloat( InlineLabel( imgui::widget::LocalizedLabel( "particle_simulation_playback_speed", "Playback speed" ), kPlaybackSpeedWidth ).c_str(), &mSpeed, 0.1f, 2.0f, "%.2fx" );
        const auto available{ ImGui::GetContentRegionAvail() };
        const core::f32 width{ available.x };
        const core::f32 height{ available.y };

        if ( width < 1 || height < 1 ) {
            return;
        }
        // Reserve input before rendering so orbit/zoom affect this frame, while
        // only the visible preview advances its clock (no catch-up after hiding).
        const ImVec2 origin{ ImGui::GetCursorScreenPos() };
        ImGui::InvisibleButton( "Orbit preview", { width, height } );
        // Projection uses the displayed aspect, not the fixed backing texture.
        // Presenting that frame across this rectangle restores the correct shape
        // without rebuilding GPU simulation targets whenever the splitter moves.
        mCamera.SetViewportSize( width, height );

        if ( ImGui::IsItemActive() && ImGui::IsMouseDragging( ImGuiMouseButton_Left ) ) {
            mYaw -= ImGui::GetIO().MouseDelta.x * 0.35f;
            mPitch = glm::clamp( mPitch + ImGui::GetIO().MouseDelta.y * 0.35f, -80.0f, 80.0f );
        }

        if ( ImGui::IsItemHovered() ) {
            mDistance = glm::clamp( mDistance - ImGui::GetIO().MouseWheel * 0.5f, 1.0f, 40.0f );
        }

        const core::f32 yaw{ glm::radians( mYaw ) };
        const core::f32 pitch{ glm::radians( mPitch ) };
        const core::float3 target{ 0, renderer::kPreviewStageElevation + mTargetHeight, 0 };
        mCamera.LookAt( target + mDistance * core::float3{ glm::sin( yaw ) * glm::cos( pitch ), glm::sin( pitch ), glm::cos( yaw ) * glm::cos( pitch ) }, target );
        simulator.SetSimulationMode( mMode );
        if ( mStep ) {
            for ( auto &instance: instances ) {
                instance.Play();
            }
        }

        const auto step{ mStep ? 1.0f / 60.0f : glm::clamp( timeStep, 0.0f, 0.1f ) * mSpeed };
        const auto emitterWorld{ glm::translate( core::float4x4{ 1.0f }, core::float3{ 0, renderer::kPreviewStageElevation, 0 } ) };

        if ( simulator.UsesMesh() && !simulator.GetMeshPose().IsValid() ) {
            simulator.SetMeshPose( MakePreviewMesh( emitterWorld ) );
        }

        simulator.Update( step, emitterWorld, 1 );
        if ( mStep || eastl::any_of( instances.begin(), instances.end(), isPlaying ) ) {
            mElapsed += step;
        }

        if ( mStep ) {
            for ( auto &instance: instances ) {
                if ( isPlaying( instance ) ) {
                    instance.Pause();
                }
            }
            mStep = false;
        }

        // The preview uses the convolved environment for its soft background;
        // ordinary skybox mipmaps only reduce image resolution.
        auto look{ kDefaultViewLook };
        look.mSkyboxBlur = mBlur;
        look.mClearFlags = scene::CameraClearFlags::eBlurredSkybox;
        mCamera.SetLook( look );
        mCamera.SetExposureSettings( scene::MakePreviewExposure( mExposure ) );

        EditRendererSettings( *mRenderer, [this]( renderer::SceneRenderSettings &settings ) {
            settings.mView.mInfiniteGrid = mShowGrid;
        } );

        mRenderer->PrepareView( { .mWorld = mScene.get(), .mCamera = &mCamera } );
        mRenderer->Render();

        if ( const auto output{ mRenderer->GetFinalImage() } ) {
            ImGui::GetWindowDrawList()->AddImage( imgui::ImGuiService::Get()->GetTextureID( output ), origin, { origin.x + width, origin.y + height } );
        }
    }

    auto ParticleSimulationPanel::MakePreviewMesh( const core::float4x4 &emitter ) const -> ParticleMeshPose {
        static constexpr core::f32 kPreviewMeshHeight{ 0.75f };

        const auto model{ mEditorState->GetPrefab( PrefabModelType::eSphere ) };

        if ( !model || model->GetMeshNodeCount() == 0 || model->GetMeshNode( 0 ).GetCollisionVertices().empty() ) {
            return {};
        }

        const auto &node{ model->GetMeshNode( 0 ) };
        const auto bounds{ node.GetTransformedBounds( core::float4x4{ 1.0f } ) };
        const auto extent{ bounds.mMaximum - bounds.mMinimum };
        const auto size{ glm::max( extent.x, glm::max( extent.y, extent.z ) ) };

        if ( size <= 0.0f ) {
            return {};
        }

        const auto placement{ glm::translate( emitter, core::float3{ 0.0f, kPreviewMeshHeight, 0.0f } ) * glm::scale( core::float4x4{ 1.0f }, core::float3{ 1.0f / size } ) *
                              glm::translate( core::float4x4{ 1.0f }, -( bounds.mMinimum + bounds.mMaximum ) * 0.5f ) };

        return ParticleMeshPose::Create( eastl::make_shared<const ParticleMeshTable>( model, node ), placement, emitter );
    }

    auto ParticleSimulationPanel::DrawUserParameters() -> void {
        if ( !ImGui::CollapsingHeader( imgui::widget::LocalizedLabel( "particle_user_parameters", "UserParameters" ).c_str() ) ) {
            return;
        }

        ImGui::TextWrapped( "%s", MKT_LOC( "particle_user_parameters_help" ).c_str() );

        auto &simulator{ mScene->GetRegistry().get<particles::ParticleSimulatorComponent>( mSimulator ) };
        eastl::optional<ParticleParameterRename> rename{};

        if ( !DrawParticleUserParameters( mParameters, rename ) ) {
            return;
        }

        // Links follow a new name in every emitter; removing a parameter drops them.
        if ( rename ) {
            for ( core::usize index{}; index < mEmitters.size(); ++index ) {
                auto description{ mEmitters[index]->GetDescription() };

                if ( RenameParticleLinks( description, *rename ) ) {
                    mEmitters[index] = ParticleEmitterHandle::New( eastl::move( description ) );
                    simulator.SetEmitter( index, mEmitters[index] );
                }
            }

            mDescription = mEmitters[mSelectedEmitter]->GetDescription();
        }

        simulator.SetUserParameters( mParameters );
        mUnsaved = true;
    }

    auto ParticleSimulationPanel::DrawSettings() -> void {
        if ( mEmitters.empty() ) {
            return;
        }

        DrawUserParameters();
        DrawEmitterMaterial();
        DrawDescription();

        if ( ImGui::CollapsingHeader( imgui::widget::LocalizedLabel( "particle_statistics", "Statistics" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
            DrawStatistics();
        }

        if ( ImGui::CollapsingHeader( imgui::widget::LocalizedLabel( "particle_simulation_preview_scene", "Preview scene" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
            if ( BeginParticleSettingsRows( "##PreviewSettings" ) ) {
                core::i32 mode{ mMode == particles::ParticleSimulationMode::eGpu ? 1 : 0 };

                if ( ImGui::Combo( ParticleControlRow( "particle_simulation_simulation" ).c_str(), &mode, MKT_LOC( "particle_simulation_cpu_gpu_compute_experimental" ).c_str() ) ) {
                    mMode = mode ? particles::ParticleSimulationMode::eGpu : particles::ParticleSimulationMode::eCpu;
                    mElapsed = 0;
                }

                imgui::widget::ToggleSwitch( ParticleControlRow( "particle_simulation_infinite_grid" ), mShowGrid );

                if ( imgui::widget::ToggleSwitch( ParticleControlRow( "particle_simulation_ground" ), mShowGround ) ) {
                    mScene->GetRegistry().get<scene::TagComponent>( mGround ).SetActive( mShowGround );
                }

                imgui::widget::CircleSlider( ParticleControlRow( "particle_simulation_background_blur" ), &mBlur, 0, 6, "%.2f LOD" );
                imgui::widget::CircleSlider( ParticleControlRow( "particle_simulation_exposure" ), &mExposure, 0.1f, 4, "%.3f" );

                imgui::widget::CircleSlider( ParticleControlRow( "particle_simulation_orbit_target_height" ), &mTargetHeight, 0, 10, "%.3f" );
                ImGui::EndTable();
            }

            ImGui::TextWrapped( MKT_LOC( "particle_simulation_billboard_discs_the_ground_is_a_visual_reference_not_a" ).c_str() );

            if ( ImGui::Button( imgui::widget::LocalizedLabel( "particle_simulation_reset_camera", "Reset camera" ).c_str() ) ) {
                mYaw = 35;
                mPitch = 18;
                mDistance = 8;
                mTargetHeight = 1.5f;
            }

            ImGui::TextDisabled( MKT_LOC( "particle_simulation_drag_to_orbit_scroll_to_zoom" ).c_str() );
        }
    }

    auto ParticleSimulationPanel::DrawStatistics() -> void {
        static constexpr core::i32 kColumns{ 6 };
        static constexpr eastl::string_view kViewPasses{ "ParticleSimulation_" };
        static constexpr eastl::string_view kWorldPasses{ "ParticleGpu_" };
        static constexpr core::cstr kHeaders[kColumns]{
            "particle_statistics_emitter", "particle_statistics_target", "particle_statistics_live",
            "particle_statistics_spawned", "particle_statistics_dropped", "particle_statistics_cpu_time"
        };

        ImGui::Text( MKT_LOC( "particle_simulation_preview_time_s" ).c_str(), mElapsed );

        const auto &simulator{ mScene->GetRegistry().get<particles::ParticleSimulatorComponent>( mSimulator ) };
        auto *worldState{ mScene->GetRenderState().GetPtr() };
        const auto *gpuWorld{ worldState ? worldState->FindExtension<particles::ParticleGpuWorld>() : nullptr };

        if ( ImGui::BeginTable( "##ParticleStatistics", kColumns, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp ) ) {
            for ( const auto header: kHeaders ) {
                ImGui::TableSetupColumn( MKT_LOC( header ).c_str() );
            }

            ImGui::TableHeadersRow();

            const auto instances{ simulator.GetInstances() };

            for ( core::usize index{}; index < instances.size(); ++index ) {
                const auto &instance{ instances[index] };
                const bool gpu{ instance.GetSimulationMode() == particles::ParticleSimulationMode::eGpu };

                // GPU counts are read back a frame or two late; CPU counts are exact.
                const auto statistics{ gpu && gpuWorld ? gpuWorld->GetStatistics( instance.GetID() ) : particles::ParticleGpuStatistics{} };
                const auto count{ [&]( core::u64 value, bool known ) {
                    return known ? string::Format( "{}", value ) : eastl::string{ "-" };
                } };

                const auto live{ gpu ? count( statistics.mLive, statistics.mValid ) : count( instance.GetParticles().size(), true ) };
                const auto dropped{ gpu ? count( statistics.mDropped, statistics.mValid ) : count( instance.GetDroppedParticles(), true ) };

                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::Text( "%zu%s", index + 1, index == mSelectedEmitter ? " *" : "" );
                ImGui::TableNextColumn();
                ImGui::TextUnformatted( gpu ? "GPU" : "CPU" );
                ImGui::TableNextColumn();
                ImGui::TextUnformatted( live.c_str() );
                ImGui::TableNextColumn();
                ImGui::Text( "%llu", static_cast<unsigned long long>( instance.GetSpawnedParticles() ) );
                ImGui::TableNextColumn();
                ImGui::TextUnformatted( dropped.c_str() );
                ImGui::TableNextColumn();
                ImGui::Text( "%.3f", instance.GetUpdateMilliseconds() );
            }

            ImGui::EndTable();
        }

        // GPU time covers the whole preview: GPU emitters share their kernels, so it is not per emitter.
        auto &profiler{ renderer::RenderSystem::Get()->GetContext()->GetGpuProfiler() };
        const auto &capture{ profiler.GetCapture() };
        profiler.Request( renderer::GpuDetail::ePasses );

        const auto sum{ [&capture]( const core::u32 view, const eastl::string_view prefix ) {
            core::f64 milliseconds{};

            for ( const auto &scope: capture.mScopes ) {
                if ( scope.mView == view && scope.mParent == renderer::GpuScope::kNoParent && scope.mName.starts_with( prefix ) ) {
                    milliseconds += scope.mMilliseconds;
                }
            }

            return milliseconds;
        } };

        const auto worldTime{ worldState ? sum( worldState->GetRenderGraph().GetGpuView(), kWorldPasses ) : 0.0 };
        const auto viewTime{ mRenderer ? sum( GetGraphInspection( *mRenderer ).GetGpuView(), kViewPasses ) : 0.0 };
        ImGui::Text( MKT_LOC( "particle_statistics_gpu_time" ).c_str(), worldTime, viewTime );
        ImGui::TextDisabled( "%s", MKT_LOC( "particle_statistics_note" ).c_str() );
    }

    // The emitter's properties and stacks, under the preview. A node selected in the graph opens here.
    auto ParticleSimulationPanel::DrawDescription() -> void {
        ImGui::SeparatorText( MKT_LOC( "particle_simulation_emitter_stack" ).c_str() );
        ImGui::TextDisabled( "%s", MKT_LOC( "particle_simulation_changes_restart_the_preview_apply_explicitly_to_update_a_scene" ).c_str() );

        auto description{ mDescription };
        const auto focus{ eastl::move( mFocus ) };
        mFocus.reset();

        if ( DrawParticleEmitterDescription( description, mParameters, focus ? &*focus : nullptr ) ) {
            ReplaceEmitter( eastl::move( description ) );
        }
    }

    // The same emitter as a node graph: edits there and in the stacks are one description.
    auto ParticleSimulationPanel::DrawGraph() -> void {
        auto description{ mDescription };
        bool changed{ mGraph.DrawToolbar( description ) };
        changed |= mGraph.Render( description, mEmitters[mSelectedEmitter].GetPtr() );

        if ( changed ) {
            description.Sanitize();
            ReplaceEmitter( eastl::move( description ) );
        }

        if ( auto selection{ mGraph.TakeSelection() } ) {
            mFocus = selection;
        }
    }

    auto ParticleSimulationPanel::OnRender( core::f32 timeStep ) -> void {
        if ( !mPanelIsVisible ) {
            return;
        }

        ImGui::SetNextWindowSize( { 1120, 740 }, ImGuiCond_FirstUseEver );

        if ( !imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible ) ) {
            ImGui::End();
            return;
        }

        mPanelIsFocused = ImGui::IsWindowFocused( ImGuiFocusedFlags_ChildWindows );
        mPanelIsHovered = ImGui::IsWindowHovered( ImGuiHoveredFlags_ChildWindows );

        const auto capture = [this]() -> eastl::optional<UndoState> { return UndoState{ .mPath = mPath, .mEmitters = mEmitters, .mParameters = mParameters }; };
        mUndoGesture.Begin( mEditorState->mUndo, capture );

        try {
            if ( !mRenderer && mError.empty() ) {
                const auto &prefab{ mEditorState->mPrefabs.at( PrefabModelType::eCube ) };

                if ( prefab.mRequest.GetState() == asset::AssetState::eFailed ) {
                    mError = prefab.mRequest.GetError();
                }
                else if ( mEditorState->GetPrefab( PrefabModelType::eCube ) ) {
                    InitializePreview();
                }
                else {
                    ImGui::TextDisabled( "Loading preview geometry..." );
                }
            }

            if ( mRenderer && mError.empty() ) {
                if ( !mEnvironment.IsRequested() ) {
                    mEnvironment.Request( PreviewEnvironment::DaylightPath() );
                }

                if ( mEnvironment.Poll( mEnvironmentTexture ) ) {
                    // The default material constructor selects six cube faces.
                    // Describe the panorama explicitly so validation accepts it
                    // and wakes projection, prefiltering and irradiance passes.
                    auto sky{ core::Ref<material::SkyboxMaterial>::New(
                        material::SkyboxMaterialDescription{}.SetEquirectangular( mEnvironmentTexture ) ) };
                    sky->SetAmbientScale( 1 );

                    // The preview world shows and is lit by this map.
                    auto skies{ mScene->GetRegistry().view<scene::SkyLightComponent>() };
                    auto &light{ skies.empty() ? mScene->CreateActor( "Preview environment" )->AddComponent<scene::SkyLightComponent>()
                                               : skies.get<scene::SkyLightComponent>( skies.front() ) };
                    light.SetSource( scene::SkyLightSource::ePicture );
                    light.SetPicture( sky );
                    light.SetOcclusionEnabled( false );
                }

                DrawToolbar();
                DrawEmitterPicker();

                if ( !mEnvironment.GetError().empty() ) {
                    ImGui::TextWrapped( "%s", mEnvironment.GetError().c_str() );

                    if ( ImGui::Button( imgui::widget::LocalizedLabel( "particle_simulation_retry_street_environment", "Retry street environment" ).c_str() ) ) {
                        mEnvironment.Request( PreviewEnvironment::DaylightPath() );
                    }
                }

                if ( ImGui::BeginTable( "Particle workspace stacked", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingStretchProp ) ) {
                    ImGui::TableSetupColumn( MKT_LOC( "particle_simulation_preview_and_details" ).c_str(), ImGuiTableColumnFlags_WidthStretch, 0.30f );
                    ImGui::TableSetupColumn( MKT_LOC( "particle_simulation_particle_graph" ).c_str(), ImGuiTableColumnFlags_WidthStretch, 0.70f );
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex( 0 );

                    if ( ImGui::BeginChild( "Preview and details", {}, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar ) ) {
                        // Match the material workspace: resize the preview vertically
                        // without taking scrolling space away from the properties.
                        const core::f32 height{ ImGui::GetContentRegionAvail().y };
                        const core::f32 maximum{ eastl::max( 80.0f, height - 120.0f ) };
                        const core::f32 minimum{ eastl::min( 180.0f, maximum ) };
                        mPreviewHeight = glm::clamp( mPreviewHeight, minimum, maximum );
                        ImGui::SetNextWindowSizeConstraints( { 0, minimum }, { FLT_MAX, maximum } );

                        if ( ImGui::BeginChild( "Live preview", { 0, mPreviewHeight }, ImGuiChildFlags_ResizeY | ImGuiChildFlags_Borders ) ) {
                            mPreviewHeight = ImGui::GetWindowHeight();

                            try {
                                DrawPreview( timeStep );
                            } catch ( const std::exception &error ) {
                                mError = error.what();
                            }
                        }

                        ImGui::EndChild();

                        if ( ImGui::BeginChild( "Emitter properties" ) ) {
                            ImGui::PushItemWidth( -150 );

                            try {
                                DrawSettings();
                            } catch ( const std::exception &error ) {
                                mError = error.what();
                            }

                            ImGui::PopItemWidth();
                        }

                        ImGui::EndChild();
                    }

                    ImGui::EndChild();
                    ImGui::TableSetColumnIndex( 1 );

                    if ( ImGui::BeginChild( "Emitter graph", {}, ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar ) && !mEmitters.empty() ) {
                        try {
                            DrawGraph();
                        } catch ( const std::exception &error ) {
                            mError = error.what();
                        }
                    }

                    ImGui::EndChild();
                    ImGui::EndTable();
                }
            }
        } catch ( const std::exception &error ) {
            mError = error.what();
        }

        if ( !mError.empty() ) {
            ImGui::TextWrapped( "%s", mError.c_str() );

            if ( ImGui::Button( imgui::widget::LocalizedLabel( "particle_simulation_dismiss_retry", "Dismiss / retry" ).c_str() ) ) {
                mError.clear();
            }
        }

        mUndoGesture.End( mEditorState->mUndo, capture, [this]( UndoState before, UndoState after ) {
            const UndoDocument document{ .mKind = UndoDocumentKind::eAsset, .mName = after.mPath.IsEmpty() ? eastl::string{ "Particle effect" } : eastl::string{ after.mPath.GetPath() } };
            const auto memory{ ( before.mEmitters.size() + after.mEmitters.size() ) * sizeof( ParticleEmitterDescription ) };

            mEditorState->mUndo.Push( *mEditorState, MKT_LOC( "undo_edit_particle_effect" ),
                eastl::make_unique<UndoSnapshotCommand<UndoState>>( document, eastl::move( before ), eastl::move( after ),
                    [this]( EditorState &, const UndoState &state ) { ApplyUndoState( state ); }, memory ) );
        } );

        ImGui::End();
    }

    auto ParticleSimulationPanel::ApplyUndoState( const UndoState &state ) -> void {
        // The panel holds one effect: another file's unsaved changes are never discarded.
        if ( state.mPath.GetPath() != mPath.GetPath() && mUnsaved ) {
            MKT_THROW_RUNTIME_ERROR( "The Particle editor has unsaved changes to another effect." );
        }

        mEmitters = state.mEmitters;
        mParameters = state.mParameters;
        mPath = state.mPath;
        SelectEmitter( mEmitters.empty() ? 0 : eastl::min( mSelectedEmitter, mEmitters.size() - 1 ) );
        RefreshPreview();
        mUnsaved = true;
        mPanelIsVisible = true;
    }
}// namespace mikoto::editor
