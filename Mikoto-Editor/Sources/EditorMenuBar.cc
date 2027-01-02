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

#include <Application/DemoCatalog.hh>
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
#include <Panels/HierarchyPanel.hh>
#include <Panels/ExportPanel.hh>
#include <Panels/PreferencesPanel.hh>

#include <Physics/PhysicSystem.hh>
#include <Physics/PhysicsSceneBridge.hh>

#include <Platform/ActionManager.hh>
#include <Platform/CoreEvents.hh>
#include <Platform/InputSystem.hh>

#include <Graphics/Core/RenderSystem.hh>
#include <Graphics/Modules/Gui/CanvasStream.hh>

#include <Rhi/GpuDevice.hh>
#include <Rhi/Utility.hh>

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


#include <Layers/EditorWidgets.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using namespace mikoto::scene;
    using namespace mikoto::platform;
    using namespace mikoto::graphics;
    using namespace mikoto::rhi;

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
            DrawActorMenu();
            DrawViewMenu();
            DrawWindowMenu();
            DrawHelpMenu();

            ImGui::EndDisabled();

            mContext.mChrome->DrawTitleBarControls();

            ImGui::EndMenuBar();
            ImGui::PopStyleVar();
        }

        ImGui::PopStyleColor( 4 );
    }

    auto EditorMenuBar::GetShortcut( const cstr name ) const -> eastl::string {
        for ( const auto &[key, binding]: mContext.mActionManager->GetBindings() ) {
            if ( binding.mDescription == name ) {
                return key.GetName();
            }
        }

        return {};
    }

    auto EditorMenuBar::DrawFileMenu() -> void {
        MKT_BEGIN_PROFILER();

        if ( imgui::widget::BeginMenu( MKT_LOC( "editor_layer_menu_file" ).c_str() ) ) {
            ImGui::BeginDisabled( !mContext.mEditorState->HasWorkspace() || mContext.mEditorState->mViewerMode );

            if ( imgui::widget::MenuItem( MKT_LOC( "editor_layer_new_scene" ).c_str(), GetShortcut( "editor_layer_new_scene" ).c_str() ) ) {
                mContext.mWorkspace->CreateScene();
            }

            if ( imgui::widget::MenuItem( MKT_LOC( "editor_layer_open_scene" ).c_str(), GetShortcut( "editor_layer_open_scene" ).c_str() ) ) {
                mContext.mWorkspace->OpenScene();
            }

            if ( imgui::widget::MenuItem( MKT_LOC( "editor_layer_save_scene" ).c_str(), GetShortcut( "editor_layer_save_scene" ).c_str() ) ) {
                mContext.mWorkspace->SaveScene();
            }

            if ( imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "editor_layer_save_scene_as" ).c_str(), GetShortcut( "editor_layer_save_scene_as" ).c_str() ) ) {
                mContext.mWorkspace->SaveSceneAs();
            }

            bool compressScene{ mContext.mEditorState->mActiveScene && mContext.mEditorState->mActiveScene->IsCompressionEnabled() };

            if ( imgui::widget::MenuItem( MKT_LOC( "editor_layer_compress_scene" ).c_str(), nullptr, &compressScene,
                     !mContext.mEditorState->mRuntimeActive && !mContext.mWorkspaceOperation.IsVisible() ) ) {
                mContext.mEditorState->mActiveScene->SetCompressionEnabled( compressScene );
                mContext.mEditorState->mHasUnsavedChanges = true;
            }

            ImGui::EndDisabled();

            ImGui::Separator();

            if ( imgui::widget::MenuItem( MKT_LOC( "editor_layer_new_project" ).c_str(), GetShortcut( "editor_layer_new_project" ).c_str() ) ) {
                mContext.mWorkspace->CreateProject();
            }

            if ( imgui::widget::MenuItem( MKT_LOC( "editor_layer_open_project" ).c_str(), GetShortcut( "editor_layer_open_project" ).c_str() ) ) {
                mContext.mWorkspace->OpenProject();
            }

            if ( imgui::widget::MenuItem( MKT_LOC( "home_page_home" ).c_str(), nullptr, false,
                     !mContext.mEditorState->mRuntimeActive && !mContext.mWorkspace->IsWorkspaceBusy() ) ) {
                mContext.mWorkspace->OpenHome( HomePage::eHome );
            }

            if ( imgui::widget::MenuItem( MKT_LOC( "home_page_demos" ).c_str(), nullptr, false,
                     !mContext.mEditorState->mRuntimeActive && !mContext.mWorkspace->IsWorkspaceBusy() ) ) {
                mContext.mWorkspace->OpenHome( HomePage::eDemos );
            }

            DrawDefaultProjectsMenu();

            if ( imgui::widget::MenuItem( MKT_LOC( "editor_layer_save_project" ).c_str(), GetShortcut( "editor_layer_save_project" ).c_str(), false, mContext.mEditorState->mHasProject && !mContext.mEditorState->mViewerMode ) ) {
                mContext.mWorkspace->SaveProject();
            }

            if ( imgui::widget::MenuItem( MKT_LOC( "export_menu" ).c_str(), nullptr, false, mContext.mEditorState->mHasProject && !mContext.mEditorState->mViewerMode ) ) {
                mContext.mPanelRegistry.Get<ExportPanel>()->Open();
            }

            // The home screen shows <project>.preview.png beside the project file.
            auto *capture{ mContext.mEditorState->mEditorRenderer ? mContext.mEditorState->mEditorRenderer->GetCapture() : nullptr };

            if ( imgui::widget::MenuItem( MKT_LOC( "editor_layer_save_project_preview" ).c_str(), nullptr, false,
                     capture && mContext.mProject && mContext.mEditorState->mHasProject && !mContext.mEditorState->mViewerMode ) ) {
                auto preview{ mContext.mProject->GetLocation().GetPathTyped<std::filesystem::path>() };
                preview.replace_extension( ".preview.png" );

                if ( capture->RequestCapture( { .mFile = filesystem::Path{ preview } } ) ) {
                    MKT_CORE_LOGGER_INFO( "Saving the project's picture to {}.", preview.string() );
                }
                else {
                    MKT_CORE_LOGGER_INFO( "Another picture is being saved. Try again in a moment." );
                }
            }

            ImGui::Separator();

            if ( imgui::widget::MenuItem( MKT_LOC( "editor_layer_menu_close" ).c_str(), nullptr, false ) ) {
                platform::EventSystem::Get()->Queue<platform::WindowCloseEvent>();
            }

            ImGui::EndMenu();
        }
    }

    auto EditorMenuBar::DrawDefaultProjectsMenu() -> void {
        MKT_BEGIN_PROFILER();

        if ( imgui::widget::BeginMenu( imgui::widget::LocalizedLabel( "editor_layer_default_projects" ).c_str() ) ) {
            for ( const auto &path: DemoCatalog::FindProjects() ) {
                const eastl::string name{ path.GetStem() };

                if ( imgui::widget::MenuItem( name.c_str() ) ) {
                    mContext.mWorkspace->OpenProject( path );
                }
            }

            ImGui::EndMenu();
        }
    }

    auto EditorMenuBar::DrawEditMenu() -> void {
        MKT_BEGIN_PROFILER();

        if ( imgui::widget::BeginMenu( MKT_LOC( "editor_layer_menu_edit" ).c_str(), mContext.mEditorState->HasWorkspace() ) ) {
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

            if ( imgui::widget::MenuItem( stepLabel( "editor_layer_undo", undo.GetUndoLabel() ).c_str(), GetShortcut( "shortcut_undo" ).c_str(), false, undo.CanUndo() ) ) {
                undo.RequestUndo();
            }

            if ( imgui::widget::MenuItem( stepLabel( "editor_layer_redo", undo.GetRedoLabel() ).c_str(), GetShortcut( "shortcut_redo" ).c_str(), false, undo.CanRedo() ) ) {
                undo.RequestRedo();
            }

            ImGui::Separator();

            auto &state{ *mContext.mEditorState };
            const bool canEdit{ state.mActiveScene && !state.mRuntimeActive };
            const bool hasSelection{ canEdit && !state.mSelectedEntityIDs.empty() };

            if ( imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "editor_layer_cut" ).c_str(), GetShortcut( "editor_layer_cut" ).c_str(), false, hasSelection ) ) {
                mContext.mClipboard.Cut( state );
            }

            if ( imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "editor_layer_copy" ).c_str(), GetShortcut( "editor_layer_copy" ).c_str(), false, hasSelection ) ) {
                mContext.mClipboard.Copy( state );
            }

            if ( imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "editor_layer_paste" ).c_str(), GetShortcut( "editor_layer_paste" ).c_str(), false,
                     canEdit && !mContext.mClipboard.IsEmpty() ) ) {
                mContext.mClipboard.Paste( state );
            }

            if ( imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "editor_layer_duplicate" ).c_str(), GetShortcut( "shortcut_duplicate_selection" ).c_str(), false, hasSelection ) ) {
                ( void )DuplicateActors( state, state.mSelectedEntityIDs );
            }

            if ( imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "editor_layer_delete" ).c_str(), GetShortcut( "shortcut_delete_selection" ).c_str(), false, hasSelection ) ) {
                // A copy: deleting clears the selection.
                const auto selection{ state.mSelectedEntityIDs };
                DeleteActors( state, selection );
            }

            ImGui::Separator();

            if ( imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "editor_layer_select_all" ).c_str(), GetShortcut( "editor_layer_select_all" ).c_str(), false, canEdit ) ) {
                state.SelectAll();
            }

            ImGui::Separator();

            if ( imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "editor_rename_scene" ).c_str(), nullptr, false, canEdit && !state.mViewerMode ) ) {
                mContext.mWorkspace->RenameScene();
            }

            ImGui::Separator();

            if ( imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "editor_layer_preferences" ).c_str() ) ) {
                mContext.mPanelRegistry.Get<PreferencesPanel>()->SetVisible( true );
            }

            ImGui::EndMenu();
        }
    }

    auto EditorMenuBar::DrawActorMenu() -> void {
        MKT_BEGIN_PROFILER();

        if ( imgui::widget::BeginMenu( MKT_LOC( "editor_layer_menu_game_object" ).c_str(), mContext.mEditorState->HasWorkspace() && mContext.mEditorState->mActiveScene ) ) {
            mContext.mPanelRegistry.Get<HierarchyPanel>()->DrawCreateMenu();
            ImGui::EndMenu();
        }
    }

    auto EditorMenuBar::DrawViewMenu() -> void {
        MKT_BEGIN_PROFILER();

        if ( !imgui::widget::BeginMenu( MKT_LOC( "editor_layer_menu_view" ).c_str(), mContext.mEditorState->HasWorkspace() ) ) {
            return;
        }

        auto &state{ *mContext.mEditorState };
        ( void )imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "editor_layer_display_grid" ).c_str(), nullptr, &state.mViewSettings.mShowGrid );
        ( void )imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "editor_layer_display_polygon_complexity" ).c_str(), nullptr, &mContext.mShowPolygonComplexity );
        ( void )imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "editor_layer_display_performance_overlay" ).c_str(), nullptr, &state.mShowRendererInfo );

        ImGui::Separator();
        DrawRenderOutputMenu();
        DrawPhysicsMenu();

        ImGui::Separator();
        ( void )imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "editor_layer_display_imgui_debug_info" ).c_str(),
            GetShortcut( "editor_layer_display_imgui_debug_info" ).c_str(), &mContext.mShowImGuiDebugInfo );

        ImGui::Separator();

        if ( const bool isFullscreen{ mContext.mWindow->IsScreenMode( platform::ScreenMode::eBorderless ) };
            imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "editor_layer_fullscreen" ).c_str(), nullptr, isFullscreen ) ) {
            try {
                mContext.mWindow->SetScreenMode( isFullscreen ? platform::ScreenMode::eWindowed : platform::ScreenMode::eBorderless );
            } catch ( const std::exception &error ) {
                MKT_CORE_LOGGER_ERROR( "Error while changing screen modes: {}", error.what() );
            }
        }

        if ( imgui::widget::MenuItem( MKT_LOC( "editor_immersive" ).c_str(), GetShortcut( "shortcut_toggle_immersive" ).c_str() ) ) {
            mContext.mChrome->ToggleImmersive();
        }

        ImGui::EndMenu();
    }

    auto EditorMenuBar::DrawPanels( const eastl::string_view group ) -> void {
        // Panels with a shortcut, and the name it is bound with.
        static constexpr eastl::array<eastl::pair<eastl::string_view, cstr>, 3> kShortcuts{ {
            { "Console", "editor_layer_console" },
            { "Stats", "editor_layer_stats" },
            { "GPU Profiler", "gpu_profiler_title" },
        } };

        for ( const auto &panel: mContext.mPanelRegistry | std::ranges::views::values ) {
            if ( !panel->IsToggleable() || panel->GetGroup() != group ) {
                continue;
            }

            const auto *shortcut{ eastl::find_if( kShortcuts.begin(), kShortcuts.end(), [&]( const auto &entry ) { return entry.first == panel->GetName(); } ) };
            const auto keys{ shortcut == kShortcuts.end() ? eastl::string{} : GetShortcut( shortcut->second ) };
            bool isVisible{ panel->IsVisible() };
            ImGui::PushID( panel.get() );

            if ( imgui::widget::MenuItem( panel->GetDisplayName().data(), keys.c_str(), &isVisible ) ) {
                panel->SetVisible( isVisible );
            }

            ImGui::PopID();
        }
    }

    auto EditorMenuBar::DrawWindowMenu() -> void {
        MKT_BEGIN_PROFILER();

        if ( !imgui::widget::BeginMenu( MKT_LOC( "editor_layer_menu_window" ).c_str() ) ) {
            return;
        }

        DrawPanels( kPanelGroupFirst );
        ImGui::Separator();

        // The other groups, in the order their first panels were registered in.
        eastl::vector<eastl::string> groups{};

        for ( const auto &panel: mContext.mPanelRegistry | std::ranges::views::values ) {
            const auto &group{ panel->GetGroup() };
            const bool isSubmenu{ panel->IsToggleable() && !group.empty() && group != kPanelGroupFirst && group != kPanelGroupLast };

            if ( isSubmenu && eastl::find( groups.begin(), groups.end(), group ) == groups.end() ) {
                groups.push_back( group );
            }
        }

        for ( const auto &group: groups ) {
            if ( imgui::widget::BeginMenu( imgui::widget::LocalizedLabel( group.c_str() ).c_str() ) ) {
                DrawPanels( group );
                ImGui::EndMenu();
            }
        }

        ImGui::Separator();
        DrawPanels( kPanelGroupLast );
        ImGui::Separator();

        if ( imgui::widget::BeginMenu( imgui::widget::LocalizedLabel( "workspaces_title" ).c_str() ) ) {
            mContext.mLayouts->DrawMenu();
            ImGui::EndMenu();
        }

        ImGui::EndMenu();
    }

    auto EditorMenuBar::DrawPhysicsMenu() -> void {
        MKT_BEGIN_PROFILER();

        if ( imgui::widget::BeginMenu( imgui::widget::LocalizedLabel( "editor_layer_physics" ).c_str() ) ) {
            auto settings{ mContext.mEditorRenderer->GetSettings() };
            auto &debug{ settings.mView.mPhysicsDebug };
            const bool available{ mContext.mEditorState->mPhysicsDebugRendererSimple != nullptr };
            ImGui::BeginDisabled( !available );
            imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "editor_layer_show_physics_debug" ).c_str(), nullptr, &debug.mEnabled );

            ImGui::Separator();
            
            imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "editor_layer_collider_wireframes" ).c_str(), nullptr, &debug.mShapes );
            imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "editor_layer_bounding_boxes" ).c_str(), nullptr, &debug.mBoundingBoxes );
            imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "editor_layer_body_axes" ).c_str(), nullptr, &debug.mBodyAxes );
            imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "editor_layer_center_of_mass" ).c_str(), nullptr, &debug.mCenterOfMass );
            imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "editor_layer_velocity_vectors" ).c_str(), nullptr, &debug.mVelocities );
            imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "editor_layer_constraints" ).c_str(), nullptr, &debug.mConstraints );
            imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "editor_layer_constraint_limits" ).c_str(), nullptr, &debug.mConstraintLimits );
            imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "editor_layer_constraint_frames" ).c_str(), nullptr, &debug.mConstraintFrames );

            // Only the 2D world draws its contacts.
            const auto *scene{ mContext.mEditorState->mActiveScene };
            const auto *physics{ scene ? scene->GetPhysics() : nullptr };
            ImGui::BeginDisabled( !physics || !physics::HasCapabilities( physics->GetCapabilities(), physics::PhysicsCapabilityFlagsBits::Simulation2D ) );
            imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "editor_layer_contact_points" ).c_str(), nullptr, &debug.mContactPoints );
            ImGui::EndDisabled();
            
            if ( imgui::widget::BeginMenu( imgui::widget::LocalizedLabel( "physics_debug_vehicles" ).c_str() ) ) {
                auto &vehicles{ debug.mVehicles };

                const auto item{ []( const core::cstr key, const core::cstr helpKey, bool &value ) {
                    imgui::widget::MenuItem( imgui::widget::LocalizedLabel( key ).c_str(), nullptr, &value );

                    if ( helpKey ) {
                        imgui::widget::ItemTooltip( "%s", MKT_LOC( helpKey ).c_str() );
                    }
                } };

                item( "physics_debug_vehicles_show", "physics_debug_vehicles_help", vehicles.mEnabled );
                ImGui::Separator();
                ImGui::BeginDisabled( !vehicles.mEnabled );
                item( "physics_debug_vehicle_wheels", nullptr, vehicles.mWheels );
                item( "physics_debug_vehicle_suspension", "physics_debug_vehicle_suspension_help", vehicles.mSuspension );
                item( "physics_debug_vehicle_contacts", nullptr, vehicles.mContacts );
                item( "physics_debug_vehicle_forces", "physics_debug_vehicle_forces_help", vehicles.mForces );
                item( "physics_debug_vehicle_motion", nullptr, vehicles.mMotion );
                item( "physics_debug_vehicle_numbers", "physics_debug_vehicle_numbers_help", vehicles.mNumbers );
                ImGui::EndDisabled();
                ImGui::EndMenu();
            }

            ImGui::Separator();
            
            imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "physics_debug_in_game" ).c_str(), nullptr, &mContext.mEditorState->mShowsPhysicsInGame );
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "physics_debug_in_game_help" ).c_str() );
            imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "editor_layer_show_through_geometry" ).c_str(), nullptr, &debug.mShowThroughGeometry );
            
            mContext.mEditorRenderer->ApplySettings( settings );

            const auto statistics{ ReadStatistics( *mContext.mEditorRenderer ) };
            ImGui::TextDisabled( MKT_LOC( "editor_layer_lines" ).c_str(), statistics.mPhysicsLines );

            if ( const auto dropped{ statistics.mDroppedPhysicsLines }; dropped > 0 ) {
                ImGui::TextDisabled( MKT_LOC( "editor_layer_line_limit_reached_omitted" ).c_str(), dropped );
            }

            ImGui::TextDisabled( MKT_LOC( "editor_layer_static_gray_dynamic_yellow_sleeping_red" ).c_str() );
            ImGui::TextDisabled( MKT_LOC( "editor_layer_kinematic_green" ).c_str() );
            ImGui::EndDisabled();

            if ( !available ) {
                ImGui::TextDisabled( MKT_LOC( "editor_layer_physics_debug_drawing_requires_a_debug_build" ).c_str() );
            }

            ImGui::EndMenu();
        }
    }

    auto EditorMenuBar::DrawRenderOutputMenu() -> void {
        MKT_BEGIN_PROFILER();

        if ( imgui::widget::BeginMenu( imgui::widget::LocalizedLabel( "editor_layer_output" ).c_str(), mContext.mEditorRenderer->IsRenderAvailable() ) ) {
            DrawRenderOutputChoices( *mContext.mEditorRenderer, mContext.mEditorState->mFinalComposition );
            ImGui::EndMenu();
        }
    }

    auto EditorMenuBar::DrawHelpMenu() -> void {
        MKT_BEGIN_PROFILER();

        if ( imgui::widget::BeginMenu( MKT_LOC( "editor_layer_menu_help" ).c_str() ) ) {
            if ( imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "editor_layer_documentation" ).c_str() ) ) {
                filesystem::OpenInBrowser( "https://katebea.github.io/Mikoto-Website/" );
            }

            if ( imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "editor_layer_scripting_reference" ).c_str() ) ) {
                filesystem::OpenInBrowser( "https://github.com/kateBea/Mikoto/tree/develop/Mikoto/Scripting" );
            }

            ImGui::Separator();

            if ( imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "editor_layer_report_a_bug" ).c_str() ) ) {
                filesystem::OpenInBrowser( "https://github.com/kateBea/Mikoto/issues/new" );
            }

            if ( imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "editor_layer_check_for_updates" ).c_str() ) ) {
                filesystem::OpenInBrowser( "https://github.com/kateBea/Mikoto/releases" );
            }

            ImGui::Separator();

            if ( imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "editor_layer_about_mikoto" ).c_str() ) ) {
                mContext.mPanelRegistry.Get<AboutPanel>()->SetVisible( true );
            }

            ImGui::EndMenu();
        }
    }
}// namespace mikoto::editor
