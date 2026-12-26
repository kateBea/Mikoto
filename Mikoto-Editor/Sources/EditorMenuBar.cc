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

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <filesystem>
#include <limits>
#include <memory>
#include <ranges>
#include <utility>

#include <imgui.h>
#include <imgui_internal.h>

#include <SDL3/SDL_filesystem.h>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/hash_map.h>
#include <EASTL/sort.h>
#include <EASTL/utility.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/compatibility.hpp>

#include <Theme/PopupStyle.hh>

#include <Animation/AnimationWorld.hh>

#include <Application/ProjectCreationDialog.hh>
#include <Application/StarterWorld.hh>

#include <Assets/AssetRegistryService.hh>
#include <Assets/ImageProcessing.hh>
#include <Assets/Utility.hh>

#include <Core/Core.hh>
#include <Core/CVar.hh>
#include <Core/DateTime.hh>
#include <Engine/Engine.hh>
#include <Core/Exception.hh>
#include <Text/LocalizationService.hh>
#include <Core/Profiler.hh>

#include <Filesystem/File.hh>
#include <Filesystem/FileService.hh>
#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>

#include <Logging/Logger.hh>

#include <Material/SkyboxMaterial.hh>
#include <Material/SurfaceMaterial.hh>
#include <Material/VolumeMaterial.hh>

#include <Math/Math.hh>

#include <Panels/AboutPanel.hh>
#include <Panels/AudioMixerPanel.hh>
#include <Panels/GamePreviewPanel.hh>
#include <Panels/HistoryPanel.hh>
#include <Panels/GpuProfilerPanel.hh>
#include <Panels/NetworkPanel.hh>
#include <Panels/PreferencesPanel.hh>
#include <Panels/RendererPanel.hh>
#include <Panels/ScriptGraphPanel.hh>
#include <Panels/StatsPanel.hh>
#include <Panels/ViewportPanel.hh>

#include <Physics/PhysicSystem.hh>
#include <Physics/PhysicsSceneBridge.hh>

#include <Platform/ActionManager.hh>
#include <Platform/CoreEvents.hh>
#include <Platform/InputSystem.hh>

#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Gui/CanvasInput.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Utility.hh>

#include <Scene/Component.hh>
#include <Threading/TaskService.hh>

#include <Scene/World.hh>
#include <Scene/SceneManager.hh>

#if defined( MIKOTO_EDITOR_TRACY_VIEWER )
#endif
#include <Application/RenderOutputViews.hh>
#include <Application/RendererTools.hh>
#include <Application/SceneUndo.hh>
#include <Layers/EditorLayer.hh>

#include <Panels/AnimationGraphPanel.hh>
#include <Panels/SequencerPanel.hh>
#include <Panels/ShaderPanel.hh>
#include <Panels/ClipSettingsPanel.hh>
#include <Panels/RigPanel.hh>
#include <Panels/AudioProfilerPanel.hh>
#include <Panels/CompilerStatusPanel.hh>
#include <Panels/ParticleSimulationPanel.hh>
#include <Panels/PassVisualizerPanel.hh>
#include <Panels/RuntimeConsolePanel.hh>
#include <Panels/SimulationSettingsPanel.hh>

#include <Layers/EditorWidgets.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using namespace mikoto::scene;
    using namespace mikoto::platform;
    using namespace mikoto::renderer;
    using namespace mikoto::renderer::rhi;

    auto EditorMenuBar::DrawMainMenuBar() -> void {
        MKT_BEGIN_PROFILER();

        imgui::ImGuiScopedStyleVar popupBorder{ ImGuiStyleVar_PopupBorderSize, 1.0f };
        imgui::ImGuiScopedStyleVar itemSpacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ 10.0f, 8.0f } };
        imgui::ImGuiScopedStyleVar windowPadding{ ImGuiStyleVar_WindowPadding, ImVec2{ 14.0f, 14.0f } };

        // Compact menus use the theme's selection accent. Keep these overrides
        // local so panel widgets and the custom title-bar geometry are unaffected.
        // The menu bar must use the same vertical padding used to reserve its height
        // at Begin(). Popup row height is controlled by the compact ItemSpacing above.
        imgui::ImGuiScopedStyleVar menuPadding{ ImGuiStyleVar_FramePadding,
            ImVec2{ 4.0f, mContext.mWindow->HasCustomTitleBar() ? kTitleBarVerticalPadding : ImGui::GetStyle().FramePadding.y } };
        imgui::ImGuiScopedStyleVar menuRounding{ ImGuiStyleVar_PopupRounding, 4.0f };
        imgui::ImGuiScopedStyleVar menuItemRounding{ ImGuiStyleVar_MenuItemRounding, 4.0f };
        const ImVec4 selection{ ImGui::GetStyleColorVec4( ImGuiCol_HeaderActive ) };

        ImGui::PushStyleColor( ImGuiCol_Header, selection );
        ImGui::PushStyleColor( ImGuiCol_HeaderHovered, selection );
        ImGui::PushStyleColor( ImGuiCol_HeaderActive, selection );
        ImGui::PushStyleColor( ImGuiCol_Border, imgui::GetColor( imgui::ThemeColor::ePopupBorder ) );

        if ( ImGui::BeginMenuBar() ) {
            ImGui::PushStyleVar( ImGuiStyleVar_PopupBorderSize, 1.0f );
            mContext.mChrome->DrawTitleBarIcon();

            if ( mContext.mEditorState->mViewerMode ) {
                ImGui::TextUnformatted( MKT_LOC( "scene_viewer_label" ).c_str() );
            }

            ImGui::BeginDisabled( mContext.mEditorState->mRuntimeActive );

            DrawFileMenu();
            DrawEditMenu();
            DrawGameObjectMenu();
            DrawWindowMenu();
            DrawToolsMenu();
            DrawPlatformMenu();
            DrawHelpMenu();

            ImGui::EndDisabled();

            mContext.mChrome->DrawTitleBarControls();

            ImGui::EndMenuBar();
            ImGui::PopStyleVar();
        }

        ImGui::PopStyleColor( 4 );
    }

    auto EditorMenuBar::DrawFileMenu() -> void {
        MKT_BEGIN_PROFILER();

        if ( EditorBeginMenu( MKT_LOC( "editor_layer_menu_file" ).c_str() ) ) {
            ImGui::BeginDisabled( !mContext.mEditorState->HasWorkspace() || mContext.mEditorState->mViewerMode );

            if ( EditorMenuItem( MKT_LOC( "editor_layer_new_scene" ).c_str(), "Ctrl + N" ) ) {
                mContext.mWorkspace->CreateScene();
            }

            if ( EditorMenuItem( MKT_LOC( "editor_layer_open_scene" ).c_str(), "Ctrl + L" ) ) {
                mContext.mWorkspace->OpenScene();
            }

            if ( EditorMenuItem( MKT_LOC( "editor_layer_save_scene" ).c_str(), "Ctrl + S" ) ) {
                mContext.mWorkspace->SaveScene();
            }

            if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_save_scene_as", "Save Scene As..." ).c_str(), "Ctrl+Shift+S" ) ) {
                mContext.mWorkspace->SaveSceneAs();
            }

            bool compressScene{ mContext.mEditorState->mActiveScene && mContext.mEditorState->mActiveScene->IsCompressionEnabled() };

            if ( EditorMenuItem( MKT_LOC( "editor_layer_compress_scene" ).c_str(), nullptr, &compressScene,
                     !mContext.mEditorState->mRuntimeActive && !mContext.mWorkspaceOperation.IsVisible() ) ) {
                mContext.mEditorState->mActiveScene->SetCompressionEnabled( compressScene );
                mContext.mEditorState->mHasUnsavedChanges = true;
            }

            ImGui::EndDisabled();

            ImGui::Separator();

            if ( EditorMenuItem( MKT_LOC( "editor_layer_new_project" ).c_str(), "Ctrl + P" ) ) {
                mContext.mWorkspace->CreateProject();
            }

            if ( EditorMenuItem( MKT_LOC( "editor_layer_open_project" ).c_str(), "Ctrl + U" ) ) {
                mContext.mWorkspace->OpenProject();
            }

            if ( EditorMenuItem( MKT_LOC( "start_screen_menu" ).c_str(), nullptr, false,
                     !mContext.mEditorState->mRuntimeActive && !mContext.mWorkspace->IsWorkspaceBusy() ) ) {
                mContext.mWorkspace->OpenStartScreen();
            }

            if ( EditorMenuItem( MKT_LOC( "world_selector_button" ).c_str(), nullptr, false,
                     !mContext.mEditorState->mRuntimeActive && !mContext.mWorkspace->IsWorkspaceBusy() ) ) {
                mContext.mWorldSelector.Open();
            }

            DrawDefaultProjectsMenu();

            if ( EditorMenuItem( MKT_LOC( "editor_layer_save_project" ).c_str(), "Ctrl + G", false, mContext.mEditorState->mHasProject && !mContext.mEditorState->mViewerMode ) ) {
                mContext.mWorkspace->SaveProject();
            }

            // The World Selector shows <project>.preview.png beside the project file.
            auto *capture{ mContext.mEditorState->mEditorRenderer ? mContext.mEditorState->mEditorRenderer->GetCapture() : nullptr };

            if ( EditorMenuItem( MKT_LOC( "editor_layer_save_project_preview" ).c_str(), nullptr, false,
                     capture && mContext.mProject && mContext.mEditorState->mHasProject && !mContext.mEditorState->mViewerMode ) ) {
                auto preview{ mContext.mProject->GetLocation().GetPathTyped<std::filesystem::path>() };
                preview.replace_extension( ".preview.png" );

                if ( !capture->RequestCapture( filesystem::Path{ preview } ) ) {
                    MKT_CORE_LOGGER_INFO( "A viewport capture is already in progress." );
                }
            }

            ImGui::Separator();

            // Screen mode
            const auto &screenMode{ MKT_LOC(
                mContext.mWindow->IsMaximized() ? "editor_layer_windowed" : "editor_layer_fullscreen" ) };

            if ( EditorMenuItem( screenMode.c_str(), "Windows + H" ) ) {
                try {
                    if ( !mContext.mWindow->IsScreenMode( platform::ScreenMode::eBorderless ) ) {
                        mContext.mWindow->SetScreenMode( platform::ScreenMode::eBorderless );
                    }
                    else {
                        mContext.mWindow->SetScreenMode( platform::ScreenMode::eWindowed );
                    }
                } catch ( const std::exception &e ) {
                    MKT_CORE_LOGGER_ERROR( "Error while changing screen modes. e.what() {}", e.what() );
                }
            }

            ImGui::Separator();

            if ( EditorMenuItem( MKT_LOC( "editor_layer_menu_close" ).c_str(), nullptr, false ) ) {
                platform::EventSystem::Get()->Queue<platform::WindowCloseEvent>();
            }

            ImGui::EndMenu();
        }
    }

    auto EditorMenuBar::DrawDefaultProjectsMenu() -> void {
        MKT_BEGIN_PROFILER();

        if ( EditorBeginMenu( imgui::widget::LocalizedLabel( "editor_layer_default_projects", "Default Projects" ).c_str() ) ) {
            for ( const auto &path: WorldSelector::FindDemoProjects() ) {
                const eastl::string name{ path.GetStem() };

                if ( EditorMenuItem( name.c_str() ) ) {
                    mContext.mWorkspace->OpenProject( path );
                }
            }

            ImGui::EndMenu();
        }
    }

    auto EditorMenuBar::DrawEditMenu() -> void {
        MKT_BEGIN_PROFILER();

        if ( EditorBeginMenu( MKT_LOC( "editor_layer_menu_edit" ).c_str(), mContext.mEditorState->HasWorkspace() ) ) {
            auto &undo{ mContext.mEditorState->mUndo };

            // "Undo Move Cube": the label names the step the item reverts.
            const auto stepLabel = []( core::cstr key, eastl::string_view step ) -> eastl::string {
                eastl::string label{ MKT_LOC( key ) };

                if ( !step.empty() ) {
                    label += " ";
                    label.append( step.data(), step.size() );
                }

                label += "###";
                label += key;
                return label;
            };

            if ( EditorMenuItem( stepLabel( "editor_layer_undo", undo.GetUndoLabel() ).c_str(), "Ctrl+Z", false, undo.CanUndo() ) ) {
                undo.RequestUndo();
            }

            if ( EditorMenuItem( stepLabel( "editor_layer_redo", undo.GetRedoLabel() ).c_str(), "Ctrl+Shift+Z", false, undo.CanRedo() ) ) {
                undo.RequestRedo();
            }

            if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_history", "History" ).c_str() ) ) {
                mContext.mPanelRegistry.Get<HistoryPanel>()->SetVisible( true );
            }

            ImGui::Separator();

            if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_cut", "Cut" ).c_str(), "Ctrl+X" ) ) {
                // TODO
            }

            if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_copy", "Copy" ).c_str(), "Ctrl+C" ) ) {
                // TODO
            }

            if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_paste", "Paste" ).c_str(), "Ctrl+V" ) ) {
                // TODO
            }

            const bool hasSelection{ !mContext.mEditorState->mSelectedEntityIDs.empty() && !mContext.mEditorState->mRuntimeActive };

            if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_duplicate", "Duplicate" ).c_str(), "Ctrl+D", false, hasSelection ) ) {
                ( void )DuplicateActors( *mContext.mEditorState, mContext.mEditorState->mSelectedEntityIDs );
            }

            if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_delete", "Delete" ).c_str(), MKT_LOC( "editor_layer_delete" ).c_str(), false, hasSelection ) ) {
                const auto selection{ mContext.mEditorState->mSelectedEntityIDs };
                DeleteActors( *mContext.mEditorState, selection );
            }

            ImGui::Separator();
            if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_select_all", "Select All" ).c_str(), "Ctrl+A" ) ) {
                // TODO
            }

            if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_preferences", "Preferences..." ).c_str() ) ) {
                mContext.mPanelRegistry.Get<PreferencesPanel>()->SetVisible( true );
            }

            ImGui::EndMenu();
        }
    }

    auto EditorMenuBar::DrawGameObjectMenu() -> void {
        MKT_BEGIN_PROFILER();

        if ( EditorBeginMenu( MKT_LOC( "editor_layer_menu_game_object" ).c_str(), mContext.mEditorState->HasWorkspace() ) ) {
            if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_create_empty", "Create Empty" ).c_str(), "Ctrl+Shift+N" ) ) {
                scene::ActorCreateInfo createInfo{
                    .mRoot = nullptr,
                    .mName = "Empty Object"
                };
                mContext.mEditorState->mActiveScene->PushActor( createInfo );
            }

            ImGui::Separator();

            if ( EditorBeginMenu( imgui::widget::LocalizedLabel( "editor_layer_3d_object", "3D Object" ).c_str() ) ) {
                if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_cube", "Cube" ).c_str() ) ) {
                    const scene::ActorCreateInfo entityCreateInfo{
                        .mRoot = nullptr,
                        .mName{ "Cube" },
                        .mModelAsset = mContext.mEditorState->GetPrefabReference( PrefabModelType::eCube )
                    };
                    mContext.mEditorState->mActiveScene->PushActor( entityCreateInfo );
                }

                if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_sphere", "Sphere" ).c_str() ) ) {
                    const scene::ActorCreateInfo entityCreateInfo{
                        .mRoot = nullptr,
                        .mName{ "Sphere" },
                        .mModelAsset = mContext.mEditorState->GetPrefabReference( PrefabModelType::eSphere )
                    };
                    mContext.mEditorState->mActiveScene->PushActor( entityCreateInfo );
                }

                if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_capsule", "Capsule" ).c_str() ) ) {
                    const scene::ActorCreateInfo entityCreateInfo{
                        .mRoot = nullptr,
                        .mName{ "Capsule" },
                        .mModelAsset = mContext.mEditorState->GetPrefabReference( PrefabModelType::eSphere )
                    };
                    mContext.mEditorState->mActiveScene->PushActor( entityCreateInfo );
                }

                if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_plane", "Plane" ).c_str() ) ) {
                    const scene::ActorCreateInfo entityCreateInfo{
                        .mRoot = nullptr,
                        .mName{ "Plane" },
                        .mModelAsset = mContext.mEditorState->GetPrefabReference( PrefabModelType::eCube )
                    };
                    mContext.mEditorState->mActiveScene->PushActor( entityCreateInfo );
                }

                if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_cylinder", "Cylinder" ).c_str() ) ) {
                    const scene::ActorCreateInfo entityCreateInfo{
                        .mRoot = nullptr,
                        .mName{ "Cylinder" },
                        .mModelAsset = mContext.mEditorState->GetPrefabReference( PrefabModelType::eCylinder )
                    };
                    mContext.mEditorState->mActiveScene->PushActor( entityCreateInfo );
                }

                if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_cone", "Cone" ).c_str() ) ) {
                    const scene::ActorCreateInfo entityCreateInfo{
                        .mRoot = nullptr,
                        .mName{ "Cone" },
                        .mModelAsset = mContext.mEditorState->GetPrefabReference( PrefabModelType::eCone )
                    };
                    mContext.mEditorState->mActiveScene->PushActor( entityCreateInfo );
                }

                ImGui::EndMenu();
            }

            if ( EditorBeginMenu( imgui::widget::LocalizedLabel( "editor_layer_2d_object", "2D Object" ).c_str() ) ) {
                if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_sprite", "Sprite" ).c_str() ) ) { /* Spawn Sprite */
                }

                if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_tilemap", "Tilemap" ).c_str() ) ) { /* Spawn Tilemap */
                }

                ImGui::EndMenu();
            }

            if ( EditorBeginMenu( imgui::widget::LocalizedLabel( "editor_layer_effects", "Effects" ).c_str() ) ) {
                if ( EditorMenuItem( MKT_LOC( "particle_simulator_component" ).c_str() ) ) {
                    if ( auto *entity{ mContext.mEditorState->mActiveScene->CreateActor( MKT_LOC( "particle_simulator_component" ) ) } ) {
                        entity->AddComponent<particles::ParticleSimulatorComponent>();
                    }
                }

                if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_line", "Line" ).c_str() ) ) { /* Spawn Line Renderer */
                }

                ImGui::EndMenu();
            }

            if ( EditorBeginMenu( imgui::widget::LocalizedLabel( "editor_layer_light", "Light" ).c_str() ) ) {
                if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_directional_light", "Directional Light" ).c_str() ) ) { /* Spawn Directional Light */
                }

                if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_point_light", "Point Light" ).c_str() ) ) { /* Spawn Point Light */
                }

                if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_spot_light", "Spot Light" ).c_str() ) ) { /* Spawn Spot Light */
                }

                ImGui::EndMenu();
            }

            if ( EditorBeginMenu( imgui::widget::LocalizedLabel( "editor_layer_audio", "Audio" ).c_str() ) ) {
                if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_audio_source", "Audio Source" ).c_str() ) ) { /* Spawn Audio Source */
                }

                ImGui::EndMenu();
            }

            if ( EditorBeginMenu( "UI" ) ) {
                if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_canvas", "Canvas" ).c_str() ) ) { /* Spawn Canvas */
                }

                if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_text", "Text" ).c_str() ) ) { /* Spawn Text */
                }

                if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_button", "Button" ).c_str() ) ) { /* Spawn Button */
                }

                if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_image", "Image" ).c_str() ) ) { /* Spawn Image */
                }

                ImGui::EndMenu();
            }

            ImGui::Separator();

            if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_camera", "Camera" ).c_str() ) ) { /* Spawn Camera */
            }

            ImGui::EndMenu();
        }
    }

    auto EditorMenuBar::DrawWindowMenu() -> void {
        MKT_BEGIN_PROFILER();

        if ( EditorBeginMenu( MKT_LOC( "editor_layer_menu_window" ).c_str() ) ) {
            if ( EditorBeginMenu( MKT_LOC( "editor_layer_menu_panels" ).c_str() ) ) {
                static constexpr std::array<std::pair<eastl::string_view, core::cstr>, 9> groupTitles{ { { "Animation", "panel_group_animation" },
                    { "Assets", "panel_group_assets" },
                    { "Audio", "panel_group_audio" },
                    { "Diagnostics", "panel_group_diagnostics" },
                    { "Rendering", "panel_group_rendering" },
                    { "Scene", "panel_group_scene" },
                    { "Scripting", "panel_group_scripting" },
                    { "Settings", "panel_group_settings" },
                    { "Other", "panel_group_other" } } };
                const auto panelGroup{ []( const Panel &panel ) -> eastl::string_view {
                    return panel.GetGroup().empty() ? eastl::string_view{ "Other" } : eastl::string_view{ panel.GetGroup() };
                } };
                eastl::vector<eastl::string_view> groups{};

                for ( const auto &panel: mContext.mPanelRegistry | std::ranges::views::values ) {
                    if ( !panel->IsToggleable() ) {
                        continue;
                    }

                    const auto group{ panelGroup( *panel ) };

                    if ( eastl::find( groups.begin(), groups.end(), group ) == groups.end() ) {
                        groups.push_back( group );
                    }
                }

                eastl::sort( groups.begin(), groups.end() );

                for ( const auto group: groups ) {
                    eastl::string label{ group };

                    for ( const auto &[name, key]: groupTitles ) {
                        if ( group == name ) {
                            label = MKT_LOC( key );
                            break;
                        }
                    }

                    label += "###PanelGroup:";
                    label.append( group.data(), group.size() );

                    if ( EditorBeginMenu( label.c_str() ) ) {
                        for ( const auto &panel: mContext.mPanelRegistry | std::ranges::views::values ) {
                            if ( !panel->IsToggleable() || panelGroup( *panel ) != group ) {
                                continue;
                            }

                            ImGui::PushID( panel.get() );
                            bool isActive{ panel->IsVisible() };

                            if ( EditorMenuItem( panel->GetDisplayName().data(), nullptr, std::addressof( isActive ) ) ) {
                                panel->SetVisible( isActive );
                            }

                            ImGui::PopID();
                        }

                        ImGui::EndMenu();
                    }
                }

                ImGui::EndMenu();
            }

            if ( EditorBeginMenu( MKT_LOC( "editor_layer_menu_language" ).c_str() ) ) {
                static constexpr std::array languages{
                    text::ISOLanguage::EN_US,
                    text::ISOLanguage::EN_GB,
                    text::ISOLanguage::ES_ES,
                    text::ISOLanguage::JA_JP,
                    text::ISOLanguage::ZH_CN
                };
                const text::ISOLanguage current{ text::LocalizationService::Get()->GetCurrentLanguage() };

                for ( const text::ISOLanguage lang: languages ) {
                    const bool isSelected{ ( lang == current ) };

                    if ( EditorMenuItem( text::GetIsoName( lang ).data(), nullptr, isSelected ) ) {
                        text::LocalizationService::Get()->SetLanguage( lang );
                    }
                }

                ImGui::EndMenu();
            }

            ImGui::EndMenu();
        }
    }

    auto EditorMenuBar::DrawToolsMenu() -> void {
        MKT_BEGIN_PROFILER();

        if ( EditorBeginMenu( MKT_LOC( "editor_layer_menu_tools" ).c_str(), mContext.mEditorState->HasWorkspace() ) ) {
            DrawPhysicsMenu();
            DrawAudioMenu();
            DrawGraphicsMenu();

            ImGui::Separator();

            if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_profiler", "Profiler" ).c_str(), "Ctrl+7" ) ) {
                mContext.mPanelRegistry.Get<StatsPanel>()->SetVisible( true );
            }

            if ( EditorMenuItem( imgui::widget::LocalizedLabel( "gpu_profiler_title", "GPU Profiler" ).c_str(), "Ctrl+Shift+," ) ) {
                mContext.mPanelRegistry.Get<GpuProfilerPanel>()->SetVisible( true );
            }

            if ( EditorMenuItem( imgui::widget::LocalizedLabel( "network_panel_title", "Network" ).c_str() ) ) {
                mContext.mPanelRegistry.Get<NetworkPanel>()->SetVisible( true );
            }

            if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_console", "Console" ).c_str(), "Ctrl+Shift+C" ) ) {
                mContext.mPanelRegistry.Get<RuntimeConsolePanel>()->FocusCommandInput();
            }

            if ( auto *panel{ mContext.mPanelRegistry.Get<GamePreviewPanel>() } ) {
                bool visible{ panel->IsVisible() };

                if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_game", "Game" ).c_str(), nullptr, &visible ) ) {
                    panel->SetVisible( visible );
                }
            }

            if ( auto *panel = mContext.mPanelRegistry.Get<PassVisualizerPanel>() ) {
                bool visible{ panel->IsVisible() };

                if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_pass_visualizer", "Pass Visualizer" ).c_str(), nullptr, &visible ) ) {
                    panel->SetVisible( visible );
                }
            }

            if ( auto *panel{ mContext.mPanelRegistry.Get<ShaderPanel>() } ) {
                bool visible{ panel->IsVisible() };

                if ( EditorMenuItem( imgui::widget::LocalizedLabel( "shader_panel_title", "Shaders" ).c_str(), nullptr, &visible ) ) {
                    panel->SetVisible( visible );
                }
            }

            if ( auto *panel{ mContext.mPanelRegistry.Get<SequencerPanel>() } ) {
                bool visible{ panel->IsVisible() };

                if ( EditorMenuItem( imgui::widget::LocalizedLabel( "sequencer_title" ).c_str(), nullptr, &visible ) ) {
                    panel->SetVisible( visible );
                }
            }

            if ( auto *panel{ mContext.mPanelRegistry.Get<AnimationGraphPanel>() } ) {
                bool visible{ panel->IsVisible() };

                if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_animation_graph", "Animation Graph" ).c_str(), nullptr, &visible ) ) {
                    panel->SetVisible( visible );
                }
            }

            if ( auto *panel{ mContext.mPanelRegistry.Get<RigPanel>() } ) {
                bool visible{ panel->IsVisible() };

                if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_rig", "Rig" ).c_str(), nullptr, &visible ) ) {
                    panel->SetVisible( visible );
                }
            }

            if ( auto *panel{ mContext.mPanelRegistry.Get<ClipSettingsPanel>() } ) {
                bool visible{ panel->IsVisible() };

                if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_clip_settings", "Clip Settings" ).c_str(), nullptr, &visible ) ) {
                    panel->SetVisible( visible );
                }
            }

            if ( auto *panel{ mContext.mPanelRegistry.Get<ScriptGraphPanel>() } ) {
                bool visible{ panel->IsVisible() };

                if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_script_graph", "Script Graph" ).c_str(), nullptr, &visible ) ) {
                    panel->SetVisible( visible );
                }
            }

            ImGui::EndMenu();
        }
    }

    auto EditorMenuBar::DrawPhysicsMenu() -> void {
        MKT_BEGIN_PROFILER();

        if ( EditorBeginMenu( imgui::widget::LocalizedLabel( "editor_layer_physics", "Physics" ).c_str() ) ) {
            auto settings{ mContext.mEditorRenderer->GetSettings() };
            auto &debug{ settings.mView.mPhysicsDebug };
            const bool available{ mContext.mEditorState->mPhysicsDebugRendererSimple != nullptr };
            ImGui::BeginDisabled( !available );
            EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_show_physics_debug", "Show Physics Debug" ).c_str(), nullptr, &debug.mEnabled );

            ImGui::Separator();
            
            EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_collider_wireframes", "Collider Wireframes" ).c_str(), nullptr, &debug.mShapes );
            EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_bounding_boxes", "Bounding Boxes" ).c_str(), nullptr, &debug.mBoundingBoxes );
            EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_body_axes", "Body Axes" ).c_str(), nullptr, &debug.mBodyAxes );
            EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_center_of_mass", "Center of Mass" ).c_str(), nullptr, &debug.mCenterOfMass );
            EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_velocity_vectors", "Velocity Vectors" ).c_str(), nullptr, &debug.mVelocities );
            EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_constraints", "Constraints" ).c_str(), nullptr, &debug.mConstraints );
            EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_constraint_limits", "Constraint Limits" ).c_str(), nullptr, &debug.mConstraintLimits );
            EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_constraint_frames", "Constraint Frames" ).c_str(), nullptr, &debug.mConstraintFrames );

            // Only the 2D world draws its contacts.
            const auto *scene{ mContext.mEditorState->mActiveScene };
            const auto *physics{ scene ? scene->GetPhysics() : nullptr };
            ImGui::BeginDisabled( !physics || !physics::HasCapabilities( physics->GetCapabilities(), physics::PhysicsCapabilityFlagsBits::Simulation2D ) );
            EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_contact_points", "Contact Points" ).c_str(), nullptr, &debug.mContactPoints );
            ImGui::EndDisabled();
            
            ImGui::Separator();
            
            EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_show_through_geometry", "Show Through Geometry" ).c_str(), nullptr, &debug.mShowThroughGeometry );
            
            mContext.mEditorRenderer->ApplySettings( settings );

            const auto &diagnostics{ GetDiagnostics( *mContext.mEditorRenderer ) };
            ImGui::TextDisabled( MKT_LOC( "editor_layer_lines" ).c_str(), diagnostics.GetPhysicsDebugLineCount() );

            if ( const auto dropped{ diagnostics.GetDroppedPhysicsDebugLineCount() }; dropped > 0 ) {
                ImGui::TextDisabled( MKT_LOC( "editor_layer_line_limit_reached_omitted" ).c_str(), dropped );
            }

            ImGui::TextDisabled( MKT_LOC( "editor_layer_static_gray_dynamic_yellow_sleeping_red" ).c_str() );
            ImGui::TextDisabled( MKT_LOC( "editor_layer_kinematic_green" ).c_str() );
            ImGui::EndDisabled();

            if ( !available ) {
                ImGui::TextDisabled( MKT_LOC( "editor_layer_physics_debug_drawing_requires_a_debug_build" ).c_str() );
            }

            ImGui::Separator();

            if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_simulation_settings", "Simulation Settings" ).c_str() ) ) {
                mContext.mPanelRegistry.Get<SimulationSettingsPanel>()->SetVisible( true );
            }

            ImGui::EndMenu();
        }
    }

    auto EditorMenuBar::DrawAudioMenu() -> void {
        MKT_BEGIN_PROFILER();

        if ( EditorBeginMenu( imgui::widget::LocalizedLabel( "editor_layer_audio", "Audio" ).c_str() ) ) {
            if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_audio_mixer", "Audio Mixer" ).c_str() ) ) {
                mContext.mPanelRegistry.Get<AudioMixerPanel>()->SetVisible( true );
            }

            if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_profiler", "Profiler" ).c_str() ) ) {
                mContext.mPanelRegistry.Get<AudioProfilerPanel>()->SetVisible( true );
            }

            ImGui::EndMenu();
        }
    }

    auto EditorMenuBar::DrawGraphicsMenu() -> void {
        MKT_BEGIN_PROFILER();

        if ( EditorBeginMenu( imgui::widget::LocalizedLabel( "editor_layer_graphics", "Graphics" ).c_str() ) ) {
            if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_render_pipeline_settings", "Render Pipeline Settings" ).c_str() ) ) {
                mContext.mPanelRegistry.Get<RendererPanel>()->SetVisible( true );
            }

            if ( EditorMenuItem( MKT_LOC( "particle_simulation_title" ).c_str() ) ) {
                mContext.mPanelRegistry.Get<ParticleSimulationPanel>()->SetVisible( true );
            }

            if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_compiler_status_c_shaders", "Compiler Status (C# / Shaders)" ).c_str() ) ) {
                mContext.mPanelRegistry.Get<CompilerStatusPanel>()->SetVisible( true );
            }

            if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_display_grid", "Display Grid" ).c_str(), nullptr, mContext.mEditorState->mViewSettings.mShowGrid ) ) {
                mContext.mEditorState->mViewSettings.mShowGrid = !mContext.mEditorState->mViewSettings.mShowGrid;
            }

            if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_display_imgui_debug_info", "Display ImGui Debug Info" ).c_str(), "Ctrl+I", mContext.mShowImGuiDebugInfo ) ) {
                mContext.mShowImGuiDebugInfo = !mContext.mShowImGuiDebugInfo;
            }

            if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_display_polygon_complexity", "Display Polygon Complexity" ).c_str(), nullptr, mContext.mShowPolygonComplexity ) ) {
                mContext.mShowPolygonComplexity = !mContext.mShowPolygonComplexity;
            }

            if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_display_performance_overlay", "Display Performance Overlay" ).c_str(), nullptr, mContext.mShowPerformanceOverlay ) ) {
                mContext.mShowPerformanceOverlay = !mContext.mShowPerformanceOverlay;

                ViewportPanel *panel{ mContext.mPanelRegistry.Get<ViewportPanel>() };
                panel->SetEnablePerformanceOverlay( mContext.mShowPerformanceOverlay );
            }

            DrawRenderOutputMenu();
            ImGui::EndMenu();
        }
    }

    auto EditorMenuBar::DrawRenderOutputMenu() -> void {
        MKT_BEGIN_PROFILER();

        if ( EditorBeginMenu( imgui::widget::LocalizedLabel( "editor_layer_output", "Output" ).c_str(), mContext.mEditorRenderer->IsRenderAvailable() ) ) {
            DrawRenderOutputChoices( *mContext.mEditorRenderer, mContext.mEditorState->mFinalComposition );
            ImGui::EndMenu();
        }
    }

    auto EditorMenuBar::DrawPlatformMenu() -> void {
        MKT_BEGIN_PROFILER();

        if ( EditorBeginMenu( imgui::widget::LocalizedLabel( "platform_title" ).c_str() ) ) {
            if ( EditorMenuItem( imgui::widget::LocalizedLabel( "platform_settings" ).c_str() ) ) {
                mContext.mPanelRegistry.Get<PreferencesPanel>()->OpenPlatformSettings();
            }

            // Reserve build actions without implying that packaging or deployment is available.
            ImGui::Separator();
            EditorMenuItem( imgui::widget::LocalizedLabel( "platform_build" ).c_str(), nullptr, false, false );
            EditorMenuItem( imgui::widget::LocalizedLabel( "platform_package" ).c_str(), nullptr, false, false );
            EditorMenuItem( imgui::widget::LocalizedLabel( "platform_deploy" ).c_str(), nullptr, false, false );
            ImGui::Separator();
            ImGui::TextDisabled( "%s", MKT_LOC( "platform_coming_soon" ).c_str() );
            ImGui::EndMenu();
        }
    }

    auto EditorMenuBar::DrawHelpMenu() -> void {
        MKT_BEGIN_PROFILER();

        if ( EditorBeginMenu( MKT_LOC( "editor_layer_menu_help" ).c_str() ) ) {
            if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_about_mikoto", "About Mikoto" ).c_str() ) ) {
                mContext.mPanelRegistry.Get<AboutPanel>()->SetVisible( true );
            }

            ImGui::Separator();

            if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_documentation", "Documentation" ).c_str() ) ) {
                filesystem::OpenInBrowser( "https://katebea.github.io/Mikoto-Website/" );
            }

            if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_scripting_reference", "Scripting Reference" ).c_str() ) ) {
                filesystem::OpenInBrowser( "https://github.com/kateBea/Mikoto/tree/develop/Mikoto/Scripting" );
            }

            ImGui::Separator();

            if ( EditorBeginMenu( imgui::widget::LocalizedLabel( "editor_layer_support", "Support" ).c_str() ) ) {
                if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_report_a_bug", "Report a Bug" ).c_str() ) ) {
                    filesystem::OpenInBrowser( "https://github.com/kateBea/Mikoto/issues/new" );
                }

                ImGui::EndMenu();
            }

            ImGui::Separator();

            if ( EditorMenuItem( imgui::widget::LocalizedLabel( "editor_layer_check_for_updates", "Check for Updates" ).c_str() ) ) {
                filesystem::OpenInBrowser( "https://github.com/kateBea/Mikoto/releases" );
            }

            ImGui::EndMenu();
        }
    }
}// namespace mikoto::editor
