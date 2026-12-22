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

#ifndef MIKOTO_LAYERS_EDITOR_WORKSPACE_HH
#define MIKOTO_LAYERS_EDITOR_WORKSPACE_HH

#include <filesystem>

#include <Application/SceneViewer.hh>
#include <Application/StartScreen.hh>
#include <Application/StarterWorld.hh>
#include <Layers/EditorContext.hh>

namespace mikoto::editor {
    class EditorWorkspace {
    public:
        explicit EditorWorkspace( EditorContext &context )
            : mContext{ context } {
        }

        auto InitEmptyScene() -> void;

        auto ApplyTextureCompression( bool enabled ) -> void;

        auto ActivateProject( project::ProjectHandle project, scene::World *scene ) -> void;

        auto PersistEditorCamera() -> void;

        /** Gives the editor camera the look of the scene's main camera ( gamma, exposure and its metering, background, lens effects ). */
        auto ApplySceneLook( scene::World &scene ) -> void;

        auto ActivateScene( scene::World *scene, const filesystem::Path &path ) -> void;

        auto CreateProject() -> void;

        auto CreateProjectFromSettings() -> void;

        auto OpenProject( filesystem::Path path = filesystem::Path{}, bool sandbox = false ) -> void;

        auto SaveProject() -> void;

        auto CreateScene() -> void;

        // An empty path opens the scene file picker.
        auto OpenScene( filesystem::Path path = filesystem::Path{} ) -> void;

        auto QueueSceneSave( bool saveAs, bool projectSave = false, WorkspaceAction nextAction = WorkspaceAction::eNone,
            filesystem::Path nextPath = filesystem::Path{} ) -> bool;

        auto SaveScene() -> void;

        auto SaveSceneAs() -> void;

        auto ConfirmWorkspaceChange( WorkspaceAction action, const filesystem::Path &path = filesystem::Path{} ) -> bool;

        auto DrawProjectLauncher() -> void;

        // Projects, scene files and workspace transitions.
        /**
         * @brief Draws Save, Discard and Cancel and dispatches an approved workspace action.
         */
        auto DrawWorkspaceConfirmation() -> void;

        /**
         * @brief Executes a workspace action after its save or discard decision.
         * @param action Approved workspace operation.
         * @param path Destination used when opening a project or scene.
         */
        auto ExecuteWorkspaceAction( WorkspaceAction action, const filesystem::Path &path ) -> void;

        /**
         * @brief Draws the start screen ( always on the empty workspace ) and carries out what is chosen there.
         */
        auto DrawStartScreen() -> void;

        /** Shows the start screen over the workspace ( File > Start screen ). */
        auto OpenStartScreen() -> void;

        /** After a save of the project's scene or settings: the recent list's saved time and a new preview. */
        auto RecordProjectSave() -> void;

        /**
         * @brief Captures the scene view as the project's start screen preview ( RecentProjects::GetPreviewPath ).
         * @return False when another viewport capture is still running, so it should be tried again.
         */
        auto CaptureProjectPreview() -> bool;

        /** After a project opens: a preview is captured shortly after, if it has none yet. */
        auto SchedulePreviewCapture() -> void;

        /** Takes the scheduled preview once the editor shows a loaded scene; called every frame. */
        auto UpdatePreviewCapture() -> void;

        /**
         * @brief Shows the Sandbox explanation and the location of the standalone demo projects.
         */
        auto DrawSandboxNotice() -> void;

        /**
         * @brief Displays a workspace failure until the user acknowledges its diagnostic.
         */
        auto DrawWorkflowError() -> void;

        auto DrawWorkspaceProgress() -> void;

        auto EnterSandbox() -> void;

        // The scene viewer ( SceneViewer.hh ).
        /** Picks a model or Mikoto scene ( an empty path opens the file picker ), then shows the
         * viewer's settings before it opens. */
        auto OpenSceneFile( filesystem::Path path = filesystem::Path{} ) -> void;

        auto MatchEditorCameraToScene() -> void;

        // Sandbox showcase and new-project starter scene.
        auto CreateStarterScene( const project::Project &project, StarterTemplate type = StarterTemplate::ePlayground ) -> scene::World *;

        // Input routing.
        /**
         * @brief Checks whether a workspace operation or confirmation owns editor input.
         * @returns True while loading, saving or awaiting a workspace decision.
         */
        MKT_NODISCARD auto IsWorkspaceBusy() const -> bool;

        MKT_NODISCARD auto GetWorkspaceCacheDirectory() const -> filesystem::Path;

        /** Deletes the scene viewer's temporary project, if one is open. */
        ~EditorWorkspace();

    private:
        // [Internal constants]

        // A project opened without a preview gets one this long after it opens, so the first
        // frames ( textures still streaming, exposure adapting ) are not what is kept.
        static constexpr core::f64 kPreviewCaptureDelay{ 3.0 };
        static constexpr core::f64 kNoPreviewCapture{ -1.0 };

    private:
        // [Internal usage]

        /** Opens the dialog's file in a new temporary project, read-only. */
        auto StartSceneViewer( const filesystem::Path &file ) -> void;

        /** Finishes what waits for a viewer model's meshes: hidden file lights and the camera. */
        auto UpdateSceneViewer() -> void;

        /** Points the editor camera, and the viewer's scene camera, at every visible mesh. */
        auto FrameSceneViewer() -> void;

    private:
        EditorContext &mContext;
        StartScreen mStartScreen{};

        core::f64 mPreviewCaptureTime{ kNoPreviewCapture };
        SceneViewerDialog mSceneViewerDialog{};
        SceneViewerSettings mViewerSettings{};
        std::filesystem::path mViewerFolder{};

        // A model is created over several frames: its root, and the camera the viewer added.
        core::u64 mViewerModelRoot{};
        core::u64 mViewerCamera{};
        core::u64 mViewerSun{};
        core::f64 mViewerWaitStart{};

        bool mViewerPending{};

        // A workspace change waiting for the user's answer or the next frame.
        WorkspaceAction mDeferredWorkspaceAction{ WorkspaceAction::eNone };
        filesystem::Path mDeferredWorkspacePath{};
        filesystem::Path mPendingWorkspacePath{};

        project::ProjectSerializer mProjectSerializer{};

        bool mShowSandboxNotice{};
        bool mWorkspaceChangeApproved{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_LAYERS_EDITOR_WORKSPACE_HH
