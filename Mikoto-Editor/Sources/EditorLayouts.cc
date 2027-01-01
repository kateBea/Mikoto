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

#include <exception>
#include <filesystem>
#include <fstream>
#include <ranges>
#include <string>

#include <imgui.h>
#include <imgui_internal.h>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/span.h>

#include <glm/glm.hpp>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Logging/Logger.hh>

#include <Text/LocalizationService.hh>

#include <Application/EditorFolders.hh>

#include <Layers/EditorChrome.hh>
#include <Layers/EditorLayouts.hh>

#include <Panels/HierarchyPanel.hh>

#include <Theme/PopupStyle.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    static constexpr cstr kLayoutsFolder{ "Layouts" };
    static constexpr cstr kIndexFile{ "Workspaces.yaml" };
    static constexpr cstr kPresetExtension{ ".yaml" };
    static constexpr cstr kOwnPrefix{ "own-" };
    static constexpr usize kMostProjects{ 50 };

    static constexpr cstr kFlatWorkspace{ "2d" };
    static constexpr cstr kAnimationWorkspace{ "animation" };
    static constexpr cstr kInterfaceWorkspace{ "ui" };

    // The window of the scripts, which is no panel.
    static constexpr cstr kScriptEditor{ "Script Editor" };
    static constexpr cstr kScriptEditorWindow{ "###HierarchyScriptEditor" };

    // In font sizes.
    static constexpr f32 kNarrowestList{ 9.5f };
    static constexpr f32 kWidestList{ 18.0f };
    static constexpr f32 kListArrow{ 1.5f };
    static constexpr f32 kRenameWidth{ 16.0f };
    static constexpr f32 kQuestionWidth{ 26.0f };

    static constexpr u32 kFramesUntilFront{ 3 };

    // How a flat scene is looked at first.
    static constexpr f32 kFlatHeight{ 12.0f };
    static constexpr f32 kFlatDistance{ 500.0f };
    static constexpr f32 kFlatStep{ 1.0f };
    static constexpr float4 kFlatBackdrop{ 0.045f, 0.05f, 0.06f, 1.0f };

    // =================================================
    // Standard places

    enum class DockArea : u8 {
        eCenter,
        eLeft,
        eRight,
        eRightBelow,
        eBottom,
        eCount,
    };

    struct StandardPlace {
        cstr mPanel{};
        DockArea mArea{};
    };

    // The first panel of each area is in front.
    static constexpr eastl::array<StandardPlace, 9> kScenePlaces{
        StandardPlace{ "Scene", DockArea::eCenter },
        StandardPlace{ "Game", DockArea::eCenter },
        StandardPlace{ "Hierarchy", DockArea::eLeft },
        StandardPlace{ "Inspector", DockArea::eRight },
        StandardPlace{ "Renderer", DockArea::eRight },
        StandardPlace{ "Settings", DockArea::eRight },
        StandardPlace{ "Explorer", DockArea::eBottom },
        StandardPlace{ "Materials Browser", DockArea::eBottom },
        StandardPlace{ "Console", DockArea::eBottom },
    };

    static constexpr eastl::array<StandardPlace, 7> kFlatPlaces{
        StandardPlace{ "Scene", DockArea::eCenter },
        StandardPlace{ "Game", DockArea::eCenter },
        StandardPlace{ "Hierarchy", DockArea::eLeft },
        StandardPlace{ "Inspector", DockArea::eRight },
        StandardPlace{ "Tile Palette", DockArea::eRightBelow },
        StandardPlace{ "Explorer", DockArea::eBottom },
        StandardPlace{ "Console", DockArea::eBottom },
    };

    static constexpr eastl::array<StandardPlace, 8> kScriptPlaces{
        StandardPlace{ kScriptEditor, DockArea::eCenter },
        StandardPlace{ "Hierarchy", DockArea::eLeft },
        StandardPlace{ "Game", DockArea::eRight },
        StandardPlace{ "Debugger", DockArea::eRightBelow },
        StandardPlace{ "Inspector", DockArea::eRightBelow },
        StandardPlace{ "Console", DockArea::eBottom },
        StandardPlace{ "Compiler Status", DockArea::eBottom },
        StandardPlace{ "Explorer", DockArea::eBottom },
    };

    static constexpr eastl::array<StandardPlace, 9> kAnimationPlaces{
        StandardPlace{ "Animation Graph", DockArea::eCenter },
        StandardPlace{ "Rig", DockArea::eLeft },
        StandardPlace{ "Hierarchy", DockArea::eLeft },
        StandardPlace{ "Scene", DockArea::eRight },
        StandardPlace{ "Clip Settings", DockArea::eRightBelow },
        StandardPlace{ "Inspector", DockArea::eRightBelow },
        StandardPlace{ "Sequencer", DockArea::eBottom },
        StandardPlace{ "Animations Browser", DockArea::eBottom },
        StandardPlace{ "Explorer", DockArea::eBottom },
    };

    static constexpr eastl::array<StandardPlace, 8> kInterfacePlaces{
        StandardPlace{ "Canvas Editor", DockArea::eCenter },
        StandardPlace{ "Scene", DockArea::eCenter },
        StandardPlace{ "Game", DockArea::eCenter },
        StandardPlace{ "Canvas Elements", DockArea::eLeft },
        StandardPlace{ "Hierarchy", DockArea::eLeft },
        StandardPlace{ "Inspector", DockArea::eRight },
        StandardPlace{ "Explorer", DockArea::eBottom },
        StandardPlace{ "Console", DockArea::eBottom },
    };

    /** A workspace that comes with the editor. The shares are of what is left when each area is cut off, in this order. */
    struct StandardLayout {
        cstr mId{};
        cstr mNameKey{};
        cstr mIcon{};
        eastl::span<const StandardPlace> mPlaces{};
        f32 mLeft{ 0.18f };
        f32 mRight{ 0.25f };
        f32 mBottom{ 0.25f };
    };

    static const eastl::array<StandardLayout, 5> kStandardLayouts{
        StandardLayout{ .mId = EditorLayouts::kSceneWorkspace, .mNameKey = "workspaces_3d", .mIcon = ICON_MD_VIEW_IN_AR, .mPlaces = kScenePlaces },
        StandardLayout{ .mId = kFlatWorkspace, .mNameKey = "workspaces_2d", .mIcon = ICON_MD_IMAGE, .mPlaces = kFlatPlaces },
        StandardLayout{ .mId = EditorLayouts::kScriptWorkspace, .mNameKey = "workspaces_script", .mIcon = ICON_MD_CODE, .mPlaces = kScriptPlaces, .mRight = 0.36f },
        StandardLayout{ .mId = kAnimationWorkspace, .mNameKey = "workspaces_animation", .mIcon = ICON_MD_ANIMATION, .mPlaces = kAnimationPlaces, .mRight = 0.38f, .mBottom = 0.34f },
        StandardLayout{ .mId = kInterfaceWorkspace, .mNameKey = "workspaces_ui", .mIcon = ICON_MD_WEB_ASSET, .mPlaces = kInterfacePlaces },
    };

    static auto FindStandard( const eastl::string_view id ) -> const StandardLayout * {
        const auto *found{ eastl::find_if( kStandardLayouts.begin(), kStandardLayouts.end(), [id]( const StandardLayout &layout ) -> bool {
            return id == layout.mId;
        } ) };
        return found == kStandardLayouts.end() ? nullptr : found;
    }

    static auto GetIcon( const EditorLayoutPreset &preset ) -> cstr {
        const auto *standard{ FindStandard( preset.mId ) };
        return standard ? standard->mIcon : ICON_MD_DASHBOARD;
    }

    static auto GetShownName( const EditorLayoutPreset &preset ) -> eastl::string {
        const auto *standard{ FindStandard( preset.mId ) };
        return standard ? MKT_LOC( standard->mNameKey ) : preset.mName;
    }

    static auto GetLabel( const EditorLayoutPreset &preset ) -> eastl::string {
        return string::Format( "{}  {}", GetIcon( preset ), GetShownName( preset ) );
    }

    static auto IsFlat( const eastl::string_view id ) -> bool {
        return id == kFlatWorkspace;
    }

    static auto FindPanel( EditorContext &context, const eastl::string_view name ) -> Panel * {
        for ( const auto &panel: context.mPanelRegistry | std::ranges::views::values ) {
            if ( panel->GetName() == name ) {
                return panel.get();
            }
        }

        return nullptr;
    }

    // =================================================
    // Files

    template<typename Vector>
    static auto ToNode( const Vector &vector ) -> yaml::Node {
        yaml::Node node{ yaml::NodeType::eSequence };

        for ( i32 axis{}; axis < 3; ++axis ) {
            node.push_back( vector[axis] );
        }

        return node;
    }

    template<typename Vector>
    static auto ReadVector( const yaml::Node &node, Vector fallback ) -> Vector {
        for ( i32 axis{}; node.IsSequence() && axis < 3; ++axis ) {
            fallback[axis] = node[axis].template as<typename Vector::value_type>( fallback[axis] );
        }

        return fallback;
    }

    static auto WriteDocument( const std::filesystem::path &path, const yaml::Node &document ) -> void {
        std::error_code error{};
        std::filesystem::create_directories( path.parent_path(), error );
        yaml::Emitter output{};
        output << document;
        std::ofstream file{ path, std::ios::binary | std::ios::trunc };
        file.write( output.c_str(), static_cast<std::streamsize>( output.size() ) );

        if ( !file ) {
            MKT_CORE_LOGGER_ERROR( "Cannot write the workspace file '{}'.", path.string() );
        }
    }

    EditorLayouts::EditorLayouts( EditorContext &context )
        : mContext{ context } {
    }

    auto EditorLayouts::Initialize() -> void {
        MKT_BEGIN_PROFILER();
        mFolder = GetEditorPreferencePath( kLayoutsFolder );

        for ( const auto &standard: kStandardLayouts ) {
            mPresets.push_back( { .mId = standard.mId } );
        }

        mActive = kSceneWorkspace;

        if ( mFolder.empty() ) {
            return;
        }

        ReadPresets();
        ReadIndex();

        // The windows are where they were already, from ImGui's own file.
        if ( const auto &active{ GetActive() }; !active.mPanels.empty() ) {
            mPendingPanels = active.mPanels;
        }

        mContext.mEditorState->mIsFlatWorkspace = IsFlat( mActive );
        mContext.mEditorCamera->SetPlanar( IsFlat( mActive ) );
    }

    auto EditorLayouts::ReadPresets() -> void {
        std::error_code error{};

        for ( std::filesystem::directory_iterator entry{ mFolder, error }, end; !error && entry != end; entry.increment( error ) ) {
            const auto &path{ entry->path() };

            if ( path.extension() != kPresetExtension || path.filename() == kIndexFile ) {
                continue;
            }

            try {
                const auto document{ YamlParser::ParseFile( path ) };
                EditorLayoutPreset preset{ .mId = eastl::string{ filesystem::Path{ path.stem() }.GetPath() }, .mName = document["Name"].as<std::string>( "" ).c_str() };
                preset.mWindows = document["ImGui"].as<std::string>( "" ).c_str();

                for ( const auto &panel: document["Panels"] ) {
                    preset.mPanels.emplace_back( panel.first.as<std::string>().c_str(), panel.second.as<bool>( false ) );
                }

                if ( auto *known{ Find( preset.mId ) } ) {
                    *known = eastl::move( preset );
                }
                else {
                    mPresets.push_back( eastl::move( preset ) );
                }
            } catch ( const std::exception &problem ) {
                MKT_CORE_LOGGER_WARN( "Cannot read the workspace '{}': {}", path.string(), problem.what() );
            }
        }
    }

    auto EditorLayouts::ReadIndex() -> void {
        const auto path{ mFolder / kIndexFile };
        std::error_code error{};

        if ( !std::filesystem::is_regular_file( path, error ) ) {
            return;
        }

        try {
            const auto document{ YamlParser::ParseFile( path ) };
            usize place{};

            for ( const auto &entry: document["Tabs"] ) {
                const eastl::string id{ entry["Id"].as<std::string>( "" ).c_str() };
                auto *preset{ Find( id ) };

                if ( !preset ) {
                    continue;
                }

                preset->mIsHidden = entry["Hidden"].as<bool>( false );
                eastl::swap( mPresets[place], *preset );
                ++place;
            }

            if ( const eastl::string active{ document["Active"].as<std::string>( "" ).c_str() }; Find( active ) ) {
                mActive = active;
            }

            if ( const auto snapping{ document["OtherSnapping"] } ) {
                mOtherSnapping = Snapping{ .mIsAlwaysOn = snapping["Always"].as<bool>( false ), .mMove = snapping["Move"].as<f32>( kFlatStep ) };
            }

            for ( const auto &entry: document["Projects"] ) {
                ProjectMemory memory{ .mPath = entry["Path"].as<std::string>( "" ).c_str(), .mWorkspace = entry["Workspace"].as<std::string>( "" ).c_str() };

                if ( const auto pose{ entry["OtherView"] } ) {
                    const Pose standard{};
                    memory.mOtherPose = Pose{
                        .mPosition = ReadVector( pose["Position"], standard.mPosition ),
                        .mDirection = ReadVector( pose["Direction"], standard.mDirection ),
                        .mOrbitDistance = pose["OrbitDistance"].as<f32>( 1.0f ),
                        .mHeight = pose["Height"].as<f32>( kFlatHeight ),
                        .mFieldOfView = pose["FieldOfView"].as<f32>( scene::SceneCamera::kStandardFieldOfView ),
                        .mIsOrthographic = pose["Orthographic"].as<bool>( false ),
                    };
                }

                mProjects.push_back( eastl::move( memory ) );
            }
        } catch ( const std::exception &problem ) {
            MKT_CORE_LOGGER_WARN( "Cannot read '{}': {}", path.string(), problem.what() );
        }

        // Never without a tab.
        if ( CountShown() == 0 ) {
            GetActive().mIsHidden = false;
        }
    }

    auto EditorLayouts::WriteIndex() -> void {
        MKT_BEGIN_PROFILER();

        if ( mFolder.empty() ) {
            return;
        }

        yaml::Node document{};
        document["Active"] = mActive.c_str();

        for ( const auto &preset: mPresets ) {
            yaml::Node tab{};
            tab["Id"] = preset.mId.c_str();
            tab["Hidden"] = preset.mIsHidden;
            document["Tabs"].push_back( tab );
        }

        if ( mOtherSnapping ) {
            document["OtherSnapping"]["Always"] = mOtherSnapping->mIsAlwaysOn;
            document["OtherSnapping"]["Move"] = mOtherSnapping->mMove;
        }

        for ( const auto &memory: mProjects ) {
            yaml::Node project{};
            project["Path"] = memory.mPath.c_str();
            project["Workspace"] = memory.mWorkspace.c_str();

            if ( const auto &pose{ memory.mOtherPose } ) {
                yaml::Node view{};
                view["Position"] = ToNode( pose->mPosition );
                view["Direction"] = ToNode( pose->mDirection );
                view["OrbitDistance"] = pose->mOrbitDistance;
                view["Height"] = pose->mHeight;
                view["FieldOfView"] = pose->mFieldOfView;
                view["Orthographic"] = pose->mIsOrthographic;
                project["OtherView"] = view;
            }

            document["Projects"].push_back( project );
        }

        WriteDocument( mFolder / kIndexFile, document );
    }

    auto EditorLayouts::WritePreset( const EditorLayoutPreset &preset ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mFolder.empty() ) {
            return;
        }

        yaml::Node document{};
        document["Name"] = preset.mName.c_str();
        document["ImGui"] = preset.mWindows.c_str();

        for ( const auto &[panel, isVisible]: preset.mPanels ) {
            document["Panels"][panel.c_str()] = isVisible;
        }

        WriteDocument( mFolder / ( std::string{ preset.mId.c_str() } + kPresetExtension ), document );
    }

    auto EditorLayouts::Shutdown() -> void {
        MKT_BEGIN_PROFILER();

        if ( mPresets.empty() || !ImGui::GetCurrentContext() ) {
            return;
        }

        Capture();
        WriteIndex();
    }

    // =================================================
    // Switching

    auto EditorLayouts::Find( const eastl::string_view id ) -> EditorLayoutPreset * {
        auto *found{ eastl::find_if( mPresets.begin(), mPresets.end(), [id]( const EditorLayoutPreset &preset ) -> bool {
            return preset.mId == id;
        } ) };
        return found == mPresets.end() ? nullptr : found;
    }

    auto EditorLayouts::GetActive() -> EditorLayoutPreset & {
        auto *active{ Find( mActive ) };
        return active ? *active : mPresets.front();
    }

    auto EditorLayouts::CountShown() const -> usize {
        return static_cast<usize>( eastl::count_if( mPresets.begin(), mPresets.end(), []( const EditorLayoutPreset &preset ) -> bool {
            return !preset.mIsHidden;
        } ) );
    }

    auto EditorLayouts::CapturePanels() const -> Panels {
        Panels panels{};

        for ( const auto &panel: mContext.mPanelRegistry | std::ranges::views::values ) {
            panels.emplace_back( eastl::string{ panel->GetName() }, panel->IsVisible() && panel.get() != mShownForNow );
        }

        panels.emplace_back( kScriptEditor, mContext.mPanelRegistry.Get<HierarchyPanel>()->GetScriptEditor().IsVisible() );
        return panels;
    }

    // A panel that a later version added isn't in the list, and stays closed until it is opened.
    auto EditorLayouts::SetPanels( const Panels &panels ) -> void {
        const auto isShown{ [&panels]( const eastl::string_view name ) -> bool {
            return eastl::any_of( panels.begin(), panels.end(), [name]( const auto &entry ) -> bool {
                return entry.first == name && entry.second;
            } );
        } };

        for ( const auto &panel: mContext.mPanelRegistry | std::ranges::views::values ) {
            if ( panel->IsToggleable() ) {
                panel->SetVisible( isShown( panel->GetName() ) );
            }
        }

        mContext.mPanelRegistry.Get<HierarchyPanel>()->GetScriptEditor().SetVisible( isShown( kScriptEditor ) );
    }

    auto EditorLayouts::Capture() -> void {
        auto &active{ GetActive() };
        active.mWindows = imgui::ImGuiService::CaptureLayout();
        active.mPanels = CapturePanels();
        WritePreset( active );
    }

    auto EditorLayouts::Select( const eastl::string_view id ) -> void {
        if ( id != mActive && Find( id ) ) {
            mNext = Switch{ .mId = eastl::string{ id } };
        }
    }

    auto EditorLayouts::Step( const i32 direction ) -> void {
        const auto count{ static_cast<i32>( mPresets.size() ) };
        auto place{ static_cast<i32>( &GetActive() - mPresets.data() ) };

        for ( i32 step{}; step < count; ++step ) {
            place = ( place + direction + count ) % count;

            if ( !mPresets[static_cast<usize>( place )].mIsHidden ) {
                Select( mPresets[static_cast<usize>( place )].mId );
                return;
            }
        }
    }

    auto EditorLayouts::Update() -> void {
        MKT_BEGIN_PROFILER();

        if ( mPendingPanels ) {
            SetPanels( *mPendingPanels );
            mPendingPanels.reset();
        }

        UpdateBackdrop();
        BringToFront();

        if ( !mNext ) {
            return;
        }

        // A maximized or immersive view has its own window, and would hide the new workspace.
        if ( const auto &state{ *mContext.mEditorState }; state.mScreenPresentTarget != ScreenPresentTarget::ePanels ) {
            mContext.mChrome->ToggleViewportPresentation( state.mScreenPresentTarget );
        }

        // A field that is being edited gets a frame to take what was typed.
        if ( !mNext->mIsReady ) {
            ImGui::ClearActiveID();
            mNext->mIsReady = true;
            return;
        }

        const auto next{ *mNext };
        mNext.reset();
        Capture();
        Apply( next );
        WriteIndex();
    }

    auto EditorLayouts::Apply( const Switch &next ) -> void {
        const auto *preset{ Find( next.mId ) };

        if ( !preset ) {
            return;
        }

        mActive = next.mId;
        mShownForNow = nullptr;
        SetFlat( IsFlat( mActive ), next.mKeepsCamera );

        if ( preset->mWindows.empty() ) {
            mBuildsStandard = true;
        }
        else {
            // Both take effect in the next frame, before any window is drawn.
            imgui::ImGuiService::Get()->QueueLayoutRestore( preset->mWindows );
            mPendingPanels = preset->mPanels;
        }

        if ( mProject.IsEmpty() ) {
            return;
        }

        // The latest project is the last one.
        const eastl::string path{ mProject.GetPath() };
        mProjects.erase( eastl::remove_if( mProjects.begin(), mProjects.end(), [&path]( const ProjectMemory &memory ) -> bool { return memory.mPath == path; } ), mProjects.end() );

        if ( mProjects.size() >= kMostProjects ) {
            mProjects.erase( mProjects.begin() );
        }

        mProjects.push_back( { .mPath = path, .mWorkspace = mActive, .mOtherPose = mOtherPose } );
    }

    auto EditorLayouts::OpenProject( const filesystem::Path &project ) -> void {
        MKT_BEGIN_PROFILER();
        mProject = project;
        mOtherPose.reset();
        const auto *memory{ eastl::find_if( mProjects.begin(), mProjects.end(), [&project]( const ProjectMemory &entry ) -> bool { return entry.mPath == project.GetPath(); } ) };
        eastl::string workspace{ mActive };

        if ( memory != mProjects.end() ) {
            mOtherPose = memory->mOtherPose;
            workspace = memory->mWorkspace;
        }
        // A project that wasn't saved in the flat one has a camera that isn't flat.
        else if ( IsFlat( mActive ) && !mContext.mEditorCamera->IsOrthographic() ) {
            workspace = kSceneWorkspace;
        }

        if ( workspace != mActive && Find( workspace ) ) {
            mNext = Switch{ .mId = workspace, .mKeepsCamera = true };
        }
    }

    auto EditorLayouts::Reset() -> void {
        mBuildsStandard = true;
    }

    auto EditorLayouts::ShowForNow( Panel &panel ) -> void {
        if ( !panel.IsVisible() ) {
            panel.SetVisible( true );
            mShownForNow = MKT_ADDRESSOF( panel );
        }
    }

    auto EditorLayouts::EndShowForNow() -> void {
        if ( mShownForNow ) {
            mShownForNow->SetVisible( false );
            mShownForNow = nullptr;
        }
    }

    auto EditorLayouts::BuildStandard( const ImGuiID dockSpace ) -> void {
        if ( !mBuildsStandard ) {
            return;
        }

        MKT_BEGIN_PROFILER();
        mBuildsStandard = false;

        // One of the user's own starts from the first.
        const auto *found{ FindStandard( mActive ) };
        const auto &layout{ found ? *found : kStandardLayouts.front() };

        ImGui::DockBuilderRemoveNode( dockSpace );
        ImGui::DockBuilderAddNode( dockSpace, ImGuiDockNodeFlags_DockSpace );
        ImGui::DockBuilderSetNodeSize( dockSpace, ImGui::GetContentRegionAvail() );

        static constexpr f32 kHalf{ 0.5f };
        eastl::array<ImGuiID, static_cast<usize>( DockArea::eCount )> nodes{};
        const auto getNode{ [&nodes]( const DockArea area ) -> ImGuiID & { return nodes[static_cast<usize>( area )]; } };
        auto &center{ getNode( DockArea::eCenter ) };
        auto &right{ getNode( DockArea::eRight ) };
        center = dockSpace;
        getNode( DockArea::eLeft ) = ImGui::DockBuilderSplitNode( center, ImGuiDir_Left, layout.mLeft, nullptr, &center );
        right = ImGui::DockBuilderSplitNode( center, ImGuiDir_Right, layout.mRight, nullptr, &center );
        getNode( DockArea::eBottom ) = ImGui::DockBuilderSplitNode( center, ImGuiDir_Down, layout.mBottom, nullptr, &center );

        if ( eastl::any_of( layout.mPlaces.begin(), layout.mPlaces.end(), []( const StandardPlace &place ) -> bool { return place.mArea == DockArea::eRightBelow; } ) ) {
            getNode( DockArea::eRightBelow ) = ImGui::DockBuilderSplitNode( right, ImGuiDir_Down, kHalf, nullptr, &right );
        }

        Panels panels{};
        mFrontWindows.clear();

        for ( const auto &[name, area]: layout.mPlaces ) {
            const auto *panel{ FindPanel( mContext, name ) };
            const eastl::string window{ panel ? panel->GetHeaderName() : eastl::string_view{ kScriptEditorWindow } };
            const auto node{ getNode( area ) };
            ImGui::DockBuilderDockWindow( window.c_str(), node );
            panels.emplace_back( name, true );

            // The tab of a window has this ID ( ImGuiWindow::TabId ), also before the window exists.
            if ( auto *dockNode{ ImGui::DockBuilderGetNode( node ) }; dockNode && dockNode->SelectedTabId == 0 ) {
                const auto id{ ImHashStr( window.c_str() ) };
                dockNode->SelectedTabId = ImHashStr( "#TAB", 0, id );
                mFrontWindows.push_back( id );
            }
        }

        SetPanels( panels );
        mFrontFrames = kFramesUntilFront;
        ImGui::DockBuilderFinish( dockSpace );
    }

    // A window that is drawn for the first time puts itself in front, so the others follow once all of them are there.
    auto EditorLayouts::BringToFront() -> void {
        if ( mFrontFrames == 0 || --mFrontFrames > 0 ) {
            return;
        }

        for ( const auto id: mFrontWindows ) {
            auto *window{ ImGui::FindWindowByID( id ) };

            if ( window && window->DockNode && window->DockNode->TabBar ) {
                window->DockNode->TabBar->NextSelectedTabId = window->TabId;
            }
        }

        // The first is the one in the middle.
        if ( auto *window{ mFrontWindows.empty() ? nullptr : ImGui::FindWindowByID( mFrontWindows.front() ) } ) {
            ImGui::FocusWindow( window );
        }
    }

    // =================================================
    // Scene view

    auto EditorLayouts::CapturePose() const -> Pose {
        const auto &camera{ *mContext.mEditorCamera };
        const auto *scene{ mContext.mEditorState->mActiveScene };
        return {
            .mPosition = double3{ camera.GetPosition() } + ( scene ? scene->GetOrigin() : double3{ 0.0 } ),
            .mDirection = camera.GetTargetForward(),
            .mOrbitDistance = camera.GetOrbitDistance(),
            .mHeight = camera.GetOrthographicHeight(),
            .mFieldOfView = camera.GetFOV(),
            .mIsOrthographic = camera.IsOrthographic(),
        };
    }

    auto EditorLayouts::SetPose( const Pose &pose ) -> void {
        auto &camera{ *mContext.mEditorCamera };
        const auto *scene{ mContext.mEditorState->mActiveScene };
        const float3 position{ pose.mPosition - ( scene ? scene->GetOrigin() : double3{ 0.0 } ) };
        camera.SetProjectionType( pose.mIsOrthographic ? scene::ProjectionType::eOrthographic : scene::ProjectionType::ePerspective );
        camera.SetFieldOfView( pose.mFieldOfView );
        camera.SetOrthographicHeight( pose.mHeight );
        camera.SetViewPose( position, pose.mDirection );
        camera.SetOrbitDistance( pose.mOrbitDistance );
    }

    auto EditorLayouts::GetStandardPose( const bool isFlat ) const -> Pose {
        const auto &camera{ *mContext.mEditorCamera };
        const auto now{ CapturePose() };

        if ( !isFlat ) {
            static constexpr double3 kEye{ 8.0, 6.5, 10.0 };
            static constexpr double3 kTarget{ 0.0, 1.0, 0.0 };
            return {
                .mPosition = kEye,
                .mDirection = float3{ glm::normalize( kTarget - kEye ) },
                .mOrbitDistance = static_cast<f32>( glm::distance( kEye, kTarget ) ),
                .mHeight = now.mHeight,
                .mFieldOfView = now.mFieldOfView,
            };
        }

        // Straight at what the user works on, or at the middle of the world.
        double3 center{ 0.0 };

        if ( const auto *selected{ mContext.mEditorState->mSelectedEntity } ) {
            center = double3{ float3{ selected->GetComponent<scene::TransformComponent>().GetWorldTransform()[3] } } + mContext.mEditorState->mActiveScene->GetOrigin();
        }

        // Far enough that nothing in front of the pictures is cut off.
        const auto distance{ glm::min( kFlatDistance, camera.GetFarPlane() * 0.5f ) };
        return {
            .mPosition = center + double3{ 0.0, 0.0, distance },
            .mOrbitDistance = distance,
            .mHeight = kFlatHeight,
            .mFieldOfView = now.mFieldOfView,
            .mIsOrthographic = true,
        };
    }

    auto EditorLayouts::SetFlat( const bool isFlat, const bool keepsCamera ) -> void {
        auto &state{ *mContext.mEditorState };

        if ( state.mIsFlatWorkspace == isFlat ) {
            return;
        }

        state.mIsFlatWorkspace = isFlat;
        mContext.mEditorCamera->SetPlanar( isFlat );

        auto &view{ state.mViewSettings };
        const Snapping snapping{ .mIsAlwaysOn = view.mSnapsAlways, .mMove = view.mSnap.mMove };
        const auto other{ mOtherSnapping.value_or( isFlat ? Snapping{ .mIsAlwaysOn = true, .mMove = kFlatStep } : Snapping{ .mMove = TransformSnap{}.mMove } ) };
        view.mSnapsAlways = other.mIsAlwaysOn;
        view.mSnap.mMove = other.mMove;
        mOtherSnapping = snapping;

        if ( !keepsCamera ) {
            const auto pose{ CapturePose() };
            SetPose( mOtherPose.value_or( GetStandardPose( isFlat ) ) );
            mOtherPose = pose;
        }
    }

    auto EditorLayouts::UpdateBackdrop() -> void {
        auto &camera{ *mContext.mEditorCamera };

        if ( !mContext.mEditorState->mIsFlatWorkspace ) {
            if ( mLookBefore ) {
                camera.SetLook( *mLookBefore );
                mLookBefore.reset();
            }

            return;
        }

        // Another scene or a game gives the camera its own look.
        if ( auto look{ camera.GetLook() }; look.mClearFlags != scene::CameraClearFlags::eClearColor || look.mClearColor != kFlatBackdrop ) {
            mLookBefore = look;
            look.mClearFlags = scene::CameraClearFlags::eClearColor;
            look.mClearColor = kFlatBackdrop;
            camera.SetLook( look );
        }
    }

    // =================================================
    // The user's own

    auto EditorLayouts::Add( EditorLayoutPreset preset ) -> void {
        u32 number{ 1 };

        while ( Find( string::Format( "{}{}", kOwnPrefix, number ) ) ) {
            ++number;
        }

        preset.mId = string::Format( "{}{}", kOwnPrefix, number );
        preset.mIsHidden = false;
        WritePreset( preset );
        Select( mPresets.emplace_back( eastl::move( preset ) ).mId );
        mStartsRename = true;
    }

    auto EditorLayouts::Duplicate() -> void {
        const auto name{ string::Format( fmt::runtime( MKT_LOC( "workspaces_copy_name" ).c_str() ), GetShownName( GetActive() ).c_str() ) };
        Add( { .mName = name, .mWindows = imgui::ImGuiService::CaptureLayout(), .mPanels = CapturePanels() } );
    }

    auto EditorLayouts::Delete() -> void {
        const eastl::string id{ mActive };
        Step( 1 );

        // The last one stays.
        if ( !mNext || FindStandard( id ) ) {
            return;
        }

        // Nothing of it is kept, so the switch happens without a last look at it.
        const auto next{ *mNext };
        mNext.reset();
        Apply( next );
        mPresets.erase( Find( id ) );

        std::error_code error{};
        std::filesystem::remove( mFolder / ( std::string{ id.c_str() } + kPresetExtension ), error );
        WriteIndex();
    }

    auto EditorLayouts::Move( const i32 direction ) -> void {
        const auto place{ static_cast<i32>( &GetActive() - mPresets.data() ) };
        auto other{ place + direction };

        // Over the hidden ones, which nobody sees.
        while ( other >= 0 && other < static_cast<i32>( mPresets.size() ) && mPresets[static_cast<usize>( other )].mIsHidden ) {
            other += direction;
        }

        if ( other >= 0 && other < static_cast<i32>( mPresets.size() ) ) {
            eastl::swap( mPresets[static_cast<usize>( place )], mPresets[static_cast<usize>( other )] );
            WriteIndex();
        }
    }

    auto EditorLayouts::SetHidden( const eastl::string_view id, const bool isHidden ) -> void {
        auto *preset{ Find( id ) };

        if ( !preset || ( isHidden && CountShown() <= 1 ) ) {
            return;
        }

        preset->mIsHidden = isHidden;

        if ( !isHidden ) {
            Select( id );
        }
        else if ( id == mActive ) {
            Step( 1 );
        }

        WriteIndex();
    }

    // =================================================
    // The list in the top bar

    // As wide as the longest name needs, so that nothing beside it moves with the choice.
    auto EditorLayouts::GetListWidth( const f32 available ) const -> f32 {
        const auto unit{ ImGui::GetFontSize() };
        f32 width{ kNarrowestList * unit };

        for ( const auto &preset: mPresets ) {
            if ( !preset.mIsHidden ) {
                const auto text{ ImGui::CalcTextSize( GetLabel( preset ).c_str() ).x };
                width = glm::max( width, text + ImGui::GetStyle().FramePadding.x * 2.0f + kListArrow * unit );
            }
        }

        const auto room{ available - ImGui::GetFrameHeight() - ImGui::GetStyle().ItemSpacing.x };
        return glm::max( glm::min( glm::min( width, kWidestList * unit ), room ), 1.0f );
    }

    auto EditorLayouts::GetBarWidth( const f32 available ) const -> f32 {
        return GetListWidth( available ) + ImGui::GetStyle().ItemSpacing.x + ImGui::GetFrameHeight();
    }

    auto EditorLayouts::DrawBar( const f32 available ) -> void {
        MKT_BEGIN_PROFILER();

        // A choice shows at once, although the switch takes a moment.
        const auto *next{ mNext ? Find( mNext->mId ) : nullptr };
        const auto label{ GetLabel( next ? *next : GetActive() ) };
        ImGui::SetNextItemWidth( GetListWidth( available ) );

        if ( const PopupStyle popupStyle{}; imgui::widget::BeginDropdown( "##Workspaces", label.c_str(), ImGuiComboFlags_HeightLargest ) ) {
            DrawMenu();
            ImGui::EndCombo();
        }

        ImGui::SameLine();

        {
            const auto height{ ImGui::GetFrameHeight() };
            const imgui::ImGuiScopedColor empty{ ImGuiCol_Button, ImVec4{} };

            if ( imgui::widget::IconButton( "NewWorkspace", ICON_MD_ADD, { height, height } ) ) {
                ImGui::OpenPopup( "##NewWorkspace" );
            }
        }

        imgui::widget::TooltipText( MKT_LOC( "workspaces_new" ) );

        if ( const PopupStyle popupStyle{}; ImGui::BeginPopup( "##NewWorkspace" ) ) {
            DrawNewMenu();
            ImGui::EndPopup();
        }

        DrawRename();
        DrawQuestion();
    }

    auto EditorLayouts::DrawActions( const EditorLayoutPreset &preset ) -> void {
        using imgui::widget::MenuItem;
        const bool isOwn{ FindStandard( preset.mId ) == nullptr };
        const bool isReady{ !mNext && preset.mId == mActive };
        const eastl::string id{ preset.mId };

        if ( isOwn && MenuItem( MKT_LOC( "workspaces_rename" ).c_str(), nullptr, false, isReady ) ) {
            mStartsRename = true;
        }

        if ( MenuItem( MKT_LOC( "workspaces_duplicate" ).c_str(), nullptr, false, isReady ) ) {
            Duplicate();
            return;
        }

        if ( MenuItem( MKT_LOC( "workspaces_reset" ).c_str(), nullptr, false, isReady ) ) {
            mQuestion = Question::eReset;
        }

        ImGui::Separator();

        if ( MenuItem( MKT_LOC( "workspaces_move_left" ).c_str(), nullptr, false, isReady ) ) {
            Move( -1 );
            return;
        }

        if ( MenuItem( MKT_LOC( "workspaces_move_right" ).c_str(), nullptr, false, isReady ) ) {
            Move( 1 );
            return;
        }

        ImGui::Separator();

        if ( isOwn && MenuItem( MKT_LOC( "workspaces_delete" ).c_str(), nullptr, false, isReady && CountShown() > 1 ) ) {
            mQuestion = Question::eDelete;
        }

        if ( !isOwn && MenuItem( MKT_LOC( "workspaces_hide" ).c_str(), nullptr, false, isReady && CountShown() > 1 ) ) {
            SetHidden( id, true );
        }
    }

    auto EditorLayouts::DrawNewMenu() -> void {
        using imgui::widget::MenuItem;

        if ( MenuItem( MKT_LOC( "workspaces_from_this" ).c_str() ) ) {
            Duplicate();
        }

        // Those that were hidden come back from here.
        for ( const auto &standard: kStandardLayouts ) {
            const auto *preset{ Find( standard.mId ) };

            if ( preset && preset->mIsHidden && MenuItem( string::Format( fmt::runtime( MKT_LOC( "workspaces_show" ).c_str() ), MKT_LOC( standard.mNameKey ).c_str() ).c_str() ) ) {
                SetHidden( standard.mId, false );
            }
        }
    }

    auto EditorLayouts::DrawMenu() -> void {
        using imgui::widget::MenuItem;

        for ( usize place{}; place < mPresets.size(); ++place ) {
            const auto &preset{ mPresets[place] };

            if ( preset.mIsHidden ) {
                continue;
            }

            ImGui::PushID( preset.mId.c_str() );

            if ( MenuItem( GetLabel( preset ).c_str(), nullptr, preset.mId == mActive ) ) {
                Select( preset.mId );
            }

            ImGui::PopID();
        }

        ImGui::Separator();
        DrawNewMenu();
        ImGui::Separator();
        DrawActions( GetActive() );
        ImGui::Separator();

        if ( MenuItem( MKT_LOC( "workspaces_open_folder" ).c_str(), nullptr, false, !mFolder.empty() ) ) {
            std::error_code error{};
            std::filesystem::create_directories( mFolder, error );
            filesystem::OpenInExplorer( filesystem::Path{ mFolder } );
        }
    }

    auto EditorLayouts::DrawRename() -> void {
        static constexpr cstr kPopup{ "##RenameWorkspace" };

        // A new one is open first.
        if ( mStartsRename && !mNext ) {
            mStartsRename = false;
            mNewName = GetActive().mName;
            ImGui::OpenPopup( kPopup );
        }

        // Below the list, whether it was asked for there or in the menu.
        const auto position{ ImGui::GetWindowPos() };
        const auto size{ ImGui::GetWindowSize() };
        ImGui::SetNextWindowPos( { position.x + size.x - ImGui::GetFontSize(), position.y + size.y }, ImGuiCond_Appearing, { 1.0f, 0.0f } );
        const PopupStyle popupStyle{};

        if ( !ImGui::BeginPopup( kPopup ) ) {
            return;
        }

        ImGui::TextUnformatted( MKT_LOC( "workspaces_name" ).c_str() );
        ImGui::SetNextItemWidth( kRenameWidth * ImGui::GetFontSize() );

        if ( ImGui::IsWindowAppearing() ) {
            ImGui::SetKeyboardFocusHere();
        }

        eastl::array<char, 64> text{};
        mNewName.copy( text.data(), text.size() - 1 );
        const bool isEntered{ ImGui::InputText( "##Name", text.data(), text.size(), ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll ) };
        mNewName = text.data();
        const bool isValid{ mNewName.find_first_not_of( ' ' ) != eastl::string::npos };
        ImGui::BeginDisabled( !isValid );

        if ( ImGui::Button( MKT_LOC( "workspaces_rename" ).c_str() ) || ( isEntered && isValid ) ) {
            auto &active{ GetActive() };
            active.mName = mNewName;
            Capture();
            ImGui::CloseCurrentPopup();
        }

        ImGui::EndDisabled();
        ImGui::EndPopup();
    }

    auto EditorLayouts::DrawQuestion() -> void {
        static constexpr cstr kPopup{ "###WorkspaceQuestion" };

        if ( mQuestion == Question::eNone ) {
            return;
        }

        const bool isReset{ mQuestion == Question::eReset };
        const auto title{ string::Format( "{}{}", MKT_LOC( isReset ? "workspaces_reset" : "workspaces_delete" ).c_str(), kPopup ) };

        if ( !ImGui::IsPopupOpen( title.c_str() ) ) {
            ImGui::OpenPopup( title.c_str() );
        }

        const PopupStyle popupStyle{};
        ImGui::SetNextWindowSize( { kQuestionWidth * ImGui::GetFontSize(), 0.0f } );
        ImGui::SetNextWindowPos( ImGui::GetMainViewport()->GetWorkCenter(), ImGuiCond_Always, { 0.5f, 0.5f } );

        if ( !imgui::widget::BeginDialog( title.c_str(), nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking ) ) {
            return;
        }

        ImGui::PushTextWrapPos( 0.0f );
        ImGui::TextUnformatted( string::Format( fmt::runtime( MKT_LOC( isReset ? "workspaces_reset_question" : "workspaces_delete_question" ).c_str() ), GetShownName( GetActive() ).c_str() ).c_str() );
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        const auto &answer{ MKT_LOC( isReset ? "workspaces_reset" : "workspaces_delete" ) };
        const bool isAccepted{ isReset ? imgui::widget::AccentButton( answer.c_str() ) : imgui::widget::DangerButton( answer.c_str() ) };
        ImGui::SameLine();
        const bool isCancelled{ ImGui::Button( MKT_LOC( "editor_layer_cancel" ).c_str() ) || ImGui::IsKeyPressed( ImGuiKey_Escape ) };

        if ( isAccepted || isCancelled ) {
            mQuestion = Question::eNone;
            ImGui::CloseCurrentPopup();
        }

        imgui::widget::EndDialog();

        if ( !isAccepted ) {
            return;
        }

        if ( isReset ) {
            Reset();
        }
        else {
            Delete();
        }
    }

}// namespace mikoto::editor
