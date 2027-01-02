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

#include <EASTL/array.h>
#include <EASTL/optional.h>

#include <Application/HomeScreen.hh>
#include <Application/ProjectApiDialog.hh>
#include <Application/SceneViewer.hh>
#include <Application/StarterWorld.hh>

#include <Layers/EditorContext.hh>

namespace mikoto::editor {
    /** Opens, saves and closes projects and scenes. */
    class EditorWorkspace {
    public:
        explicit EditorWorkspace( EditorContext &context )
            : mContext{ context } {
        }

        auto InitEmptyScene() -> void;

        auto ApplyTextureCompression( bool enabled ) -> void;

        auto ActivateProject( project::ProjectHandle project, scene::World *scene ) -> void;

        auto PersistEditorCamera() -> void;

        /** Saves the project's settings and starts the editor again with the graphics API they name. */
        auto RestartWithProjectApi() -> void;

        /** Gives the editor camera the look of the scene's main camera ( gamma, exposure and its metering, background, lens effects ). */
        auto ApplySceneLook( scene::World &scene ) -> void;

        auto ActivateScene( scene::World *scene, const filesystem::Path &path ) -> void;

        auto CreateProject() -> void;

        auto CreateProjectFromSettings() -> void;
        /** Copies the template and reads the project that it became. */
        MKT_NODISCARD auto CopyTemplate( const ProjectTemplate &source, const filesystem::Path &target ) -> project::ProjectHandle;
        /** Makes the new project a Git repository if the settings say so. */
        auto CreateRepository( const ProjectCreationSettings &settings, const std::filesystem::path &folder ) -> void;

        /** An empty path opens the project file picker. Asks first if the project wants another graphics API. */
        auto OpenProject( filesystem::Path path = filesystem::Path{} ) -> void;

        /** Reads the open project or its scene again after git has changed these files. */
        auto ReloadFiles( const eastl::vector<std::filesystem::path> &files ) -> void;

        auto SaveProject() -> void;

        auto CreateScene() -> void;

        /** An empty path opens the scene file picker. */
        auto OpenScene( filesystem::Path path = filesystem::Path{} ) -> void;

        auto QueueSceneSave( bool saveAs, bool projectSave = false, WorkspaceAction nextAction = WorkspaceAction::eNone,
            filesystem::Path nextPath = filesystem::Path{} ) -> bool;

        auto SaveScene() -> void;

        auto SaveSceneAs() -> void;

        /** Asks for a new name of the scene. */
        auto RenameScene() -> void;

        auto DrawSceneRename() -> void;

        auto ConfirmWorkspaceChange( WorkspaceAction action, const filesystem::Path &path = filesystem::Path{} ) -> bool;

        auto DrawProjectLauncher() -> void;

        // Projects, scene files and workspace transitions.
        /**
         * Draws Save, Discard and Cancel and dispatches an approved workspace action.
         */
        auto DrawWorkspaceConfirmation() -> void;

        /**
         * Executes a workspace action after its save or discard decision.
         * @param action Approved workspace operation.
         * @param path Destination used when opening a project or scene.
         */
        auto ExecuteWorkspaceAction( WorkspaceAction action, const filesystem::Path &path ) -> void;

        /**
         * Draws the home screen ( always while no project is open ) and carries out what is chosen there.
         */
        auto DrawHome() -> void;

        /** Shows a page of the home screen over the workspace ( File > Home, File > Demos ). */
        auto OpenHome( HomePage page ) -> void;

        /** After a save of the project's scene or settings: the recent list's saved time and a new preview. */
        auto RecordProjectSave() -> void;

        /**
         * Captures the scene view as the project's home screen preview ( RecentProjects::GetPreviewPath ).
         * @return False when another viewport capture is still running, so it should be tried again.
         */
        auto CaptureProjectPreview() -> bool;

        /** After a project opens: a preview is captured shortly after, if it has none yet. */
        auto SchedulePreviewCapture() -> void;

        /** Takes the scheduled preview once the editor shows a loaded scene; called every frame. */
        auto UpdatePreviewCapture() -> void;

        /**
         * Displays a workspace failure until the user acknowledges its diagnostic.
         */
        auto DrawWorkflowError() -> void;

        auto DrawWorkspaceProgress() -> void;

        // The scene viewer ( SceneViewer.hh ).
        /** Picks a model or Mikoto scene ( an empty path opens the file picker ), then shows the
         * viewer's settings before it opens. */
        auto OpenSceneFile( filesystem::Path path = filesystem::Path{} ) -> void;

        /** The scene a new project starts with. */
        auto CreateStarterScene( const project::Project &project, StarterTemplate type = StarterTemplate::ePlayground ) -> scene::World *;

        // Input routing.
        /**
         * Checks whether a workspace operation or confirmation owns editor input.
         * @returns True while loading, saving or awaiting a workspace decision.
         */
        /** Whether the project's settings, the editor camera or the style of the Scene view differ from its file. */
        MKT_NODISCARD auto HasUnsavedProject() const -> bool;

        MKT_NODISCARD auto IsWorkspaceBusy() const -> bool;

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

        /** Leaves the open project for another one, once its changes are saved or thrown away.
         * @param restartApi Has the editor start again with it for that. */
        auto LeaveForProject( const filesystem::Path &path, eastl::optional<rhi::GraphicsAPI> restartApi = {} ) -> void;

        /** Reads the project and its scene, over the next frames. */
        auto LoadProject( const filesystem::Path &path ) -> void;

        /** Asks about the project's graphics API, and does what the answer says. */
        auto DrawProjectApiQuestion() -> void;
        auto UpdateNewProject() -> void;

        /** Names the scene, its file and its baked light. Throws when that name can't be used. */
        auto SetSceneName( const eastl::string &name ) -> void;

        /** Opens the dialog's file in a new temporary project, read-only. */
        auto StartSceneViewer( const filesystem::Path &file ) -> void;

        /** Finishes what waits for a viewer model's meshes: hidden file lights and the camera. */
        auto UpdateSceneViewer() -> void;

        /** Points the editor camera, and the viewer's scene camera, at every visible mesh. */
        auto FrameSceneViewer() -> void;

        /** Saves a changed project after a while, and says so a few seconds before. */
        auto UpdateAutoSave() -> void;

    private:
        EditorContext &mContext;
        HomeScreen mHome{};

        // Automatic saving, in ImGui's seconds: when, and whether one is on its way.
        eastl::optional<core::f64> mAutoSaveTime{};
        bool mIsAutoSaving{};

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

        // The question about a project's graphics API, and the one that the editor starts again with after a workspace change.
        ProjectApiDialog mProjectApiDialog{};
        eastl::optional<rhi::GraphicsAPI> mRestartApi{};
        filesystem::Path mNewProject{};// made a moment ago; its graphics API is still to be looked at

        project::ProjectSerializer mProjectSerializer{};

        bool mWorkspaceChangeApproved{};

        // While somebody types a new name for the scene.
        bool mIsRenaming{};
        eastl::array<char, 128> mSceneName{};
        eastl::string mRenameError{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_LAYERS_EDITOR_WORKSPACE_HH
