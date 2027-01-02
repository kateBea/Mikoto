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

#ifndef MIKOTO_LAYERS_EDITOR_CONTEXT_HH
#define MIKOTO_LAYERS_EDITOR_CONTEXT_HH

#include <ankerl/unordered_dense.h>

#include <EASTL/functional.h>
#include <EASTL/memory.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>


#include <Application/AnimationAssignment.hh>
#include <Application/AssetImportDialog.hh>
#include <Application/BackgroundTasks.hh>
#include <Application/GitRepository.hh>
#include <Application/ModelImport.hh>
#include <Application/ScenePlacement.hh>
#include <Application/Notifications.hh>
#include <Application/ProjectCreationDialog.hh>
#include <Application/TerrainTools.hh>
#include <Application/ViewGrid.hh>
#include <Application/WorkspaceOperation.hh>

#include <Assets/AssetAudioClip.hh>
#include <Assets/AssetMaterial.hh>
#include <Assets/AssetModel.hh>
#include <Assets/AssetRegistryService.hh>
#include <Assets/ImageProcessing.hh>

#include <Core/Core.hh>
#include <Engine/Layer.hh>
#include <Core/Registry.hh>

#include <Panels/Panel.hh>

#include <Platform/ActionManager.hh>
#include <Platform/Event.hh>
#include <Platform/Window.hh>

#include <Project/Project.hh>
#include <Project/ProjectSerializer.hh>

#include <Graphics/Core/SceneRenderer.hh>
#include <Application/ThumbnailRenderer.hh>
#include <Graphics/Modules/Geometry/ImpostorModule.hh>
#include <Graphics/Modules/Overlays/PhysicsDebugRenderer.hh>

#include <Rhi/Types.hh>

#include <Scene/Actor.hh>
#include <Scene/World.hh>
#include <Scene/SceneCamera.hh>

#include <Application/ActorClipboard.hh>
#include <Application/EditorState.hh>

namespace mikoto::editor {
    class EditorLayer;
    class EditorMenuBar;
    class EditorChrome;
    class EditorLayouts;
    class EditorWorkspace;
    class EditorPlaySession;
    class EditorPrefabStage;
    class EditorAssetDrop;
    class EditorDebugging;
    class EditorMcp;

    inline constexpr float kTitleBarVerticalPadding{ 8.0f };

    /** Workspace changes that may wait for a save or a confirmation. */
    enum class WorkspaceAction : core::u8 {
        eNone,
        eCreateProject,
        eOpenProject,
        eCreateScene,
        eOpenScene,
        eOpenSceneViewer,
        eCloseEditor
    };

    /** What the editor's parts share. The EditorLayer owns it and every part; each part
     * keeps its own state and reaches the others through here.
     */
    struct EditorContext {
        // Window, device and panels.
        platform::IWindow *mWindow{};
        rhi::IGpuDevice *mDevice{};
        core::Registry<Panel> mPanelRegistry{};

        /** State the panels share. */
        eastl::unique_ptr<EditorState> mEditorState{};
        ActorClipboard mClipboard{};

        /** The editor's camera and the renderers of its views. */
        eastl::unique_ptr<scene::SceneCamera> mEditorCamera{};
        eastl::unique_ptr<graphics::ISceneRenderer> mEditorRenderer{};
        eastl::unique_ptr<graphics::ISceneRenderer> mGameRenderer{};
        ViewGrid mSceneGrid{}; /**< of the Scene view */
        eastl::unique_ptr<ThumbnailRenderer> mThumbnailRenderer{};
        eastl::unique_ptr<graphics::ImpostorBaker> mImpostorBaker{};

        eastl::unique_ptr<platform::ActionManager> mActionManager{};
        project::ProjectHandle mProject{};
        eastl::string mSavedProjectView{}; /**< DescribeProjectView when the project was opened or saved */

        // Work in progress.
        WorkspaceOperation mWorkspaceOperation{};
        BackgroundTasks mBackgroundTasks{}; /**< non-modal work, shown in the status bar */
        Notifications mNotifications{};     /**< the bell of the status bar */
        GitRepository mGit{ mBackgroundTasks, mNotifications };
        eastl::unique_ptr<ScenePlacer> mScenePlacer{};
        eastl::unique_ptr<PrefabPlacer> mPrefabPlacer{};

        /** Dock area, and the message of the last failed workflow. */
        ImVec2 mWorkspacePosition{};
        ImVec2 mWorkspaceSize{};
        eastl::string mWorkflowError{};

        // Dialogs.
        ProjectCreationDialog mNewProjectDialog{};

        // Requests, handled between frames.
        bool mCloseApproved{};
        WorkspaceAction mPendingWorkspaceAction{ WorkspaceAction::eNone };
        bool mPlayRequested{};
        bool mStopRequested{};

        rhi::TextureHandle mTitleBarIcon{};
        // Renderer display settings
        bool mShowImGuiDebugInfo{};
        bool mShowPolygonComplexity{};

        /** The parts, set by the EditorLayer at construction. */
        EditorLayer *mLayer{};

        EditorMenuBar *mMenuBar{};
        EditorChrome *mChrome{};
        EditorLayouts *mLayouts{};
        EditorWorkspace *mWorkspace{};
        EditorPlaySession *mPlaySession{};
        EditorPrefabStage *mPrefabStage{};
        EditorAssetDrop *mAssetDrop{};
        EditorDebugging *mDebugging{};
        EditorMcp *mMcp{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_LAYERS_EDITOR_CONTEXT_HH
