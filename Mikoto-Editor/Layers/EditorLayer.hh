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

#ifndef MIKOTO_LAYERS_EDITOR_LAYER_HH
#define MIKOTO_LAYERS_EDITOR_LAYER_HH

#include <EASTL/unique_ptr.h>

#include <Application/MaterialMerging.hh>
#include <Application/SystemWatch.hh>

#include <Engine/Layer.hh>

#include <Layers/EditorAssetDrop.hh>
#include <Layers/EditorChrome.hh>
#include <Layers/EditorContext.hh>
#include <Layers/EditorLayouts.hh>
#include <Layers/EditorMcp.hh>
#include <Layers/EditorDebugging.hh>
#include <Layers/EditorFrame.hh>
#include <Layers/EditorMenuBar.hh>
#include <Layers/EditorPlaySession.hh>
#include <Layers/EditorPrefabStage.hh>
#include <Layers/EditorWorkspace.hh>

namespace mikoto::editor {

    /** The editor: owns the shared context and the parts ( menus, chrome, workspace, play
     * session, asset drops ), sets up renderers and panels, routes events and runs the frame.
     */
    class EditorLayer final : public engine::ILayer {
    public:
        /** @param frame The application's, for the time a script stands still. */
        EditorLayer( platform::IWindow *window, EditorFrame frame );

        auto OnCreate() -> void override;
        auto OnDestroy() -> void override;
        auto OnUpdate( float timeStep ) -> void override;
        auto OnRender( float deltaTime ) -> void override;
        auto OnEvent( platform::Event &event ) -> void override;

        /** Used by the parts. */
        auto UpdateSceneState( float ts ) -> void;
        auto SetCameraCapture( bool enabled ) -> void;
        auto UpdateDockSpacePanels( float ts ) -> void;

        MKT_NODISCARD auto GetName() const -> eastl::string_view override;

    private:
        // [Internal usage]
        auto UpdateEditorServices() -> void;

        /** Photographs imported plants, and loads models again whose pictures are new. */
        auto UpdateImpostors() -> void;
        auto UpdateGit() -> void;

        /** A notice for work that failed or took a while. */
        auto NotifyFinished( const BackgroundTaskResult &result ) -> void;
        auto RenderWorkspace( float timeStep ) -> void;
        auto DrawLoadingWorkspace( float timeStep ) -> void;
        auto UpdateWorkspaceViews( float timeStep ) -> void;
        auto DrawViews( float timeStep ) -> void;

        /**
         * Runs whole frames until @p isOver, while the world and everything that changes it waits: a script stands still
         * in the middle of OnUpdate ( EditorDebugging ). Goes back with a frame that is as far as the one it began with.
         */
        auto RunFrames( const std::function<bool()> &isOver ) -> void;

        auto DrawEmptyWorkspace() -> void;
        auto DrawEditorOverlays() -> void;

        auto HandleWindowClose( platform::Event &event ) -> void;
        auto HandleKeyPressed( const platform::KeyPressedEvent &event ) -> void;
        auto HandleCameraButton( platform::MouseButton button, bool pressed ) -> void;

        auto HandleControllerInputEvents( platform::Event &event ) -> void;

        // Application setup.
        auto InitAssets() -> void;
        auto InitEditorState() -> void;
        auto InitSceneRenderers() -> void;

        auto InitEditorCamera() -> void;
        auto InitEditorPanels() -> void;
        auto InitActionCallbacks() -> void;

        auto RenderScene( float ts ) -> void;
        auto DrawRenderingUnavailableNotice() -> void;

        auto UpdateCameraState( float ts ) -> void;
        auto UpdateViewportState( float ts ) -> void;
        auto UpdateRendererState( float ts ) -> void;

        /**
         * Dispatches console and profiler shortcuts even without an editable workspace.
         * @param event Key press to inspect.
         * @returns True when a diagnostic shortcut was dispatched.
         */
        MKT_NODISCARD auto HandleDiagnosticShortcut( const platform::KeyPressedEvent &event ) -> bool;

    private:
        EditorContext mContext{};

        // The parts, in construction order.
        eastl::unique_ptr<EditorMenuBar> mMenuBar{};
        eastl::unique_ptr<EditorChrome> mChrome{};
        eastl::unique_ptr<EditorLayouts> mLayouts{};
        eastl::unique_ptr<EditorWorkspace> mWorkspace{};
        eastl::unique_ptr<EditorPlaySession> mPlaySession{};
        eastl::unique_ptr<EditorPrefabStage> mPrefabStage{};
        eastl::unique_ptr<EditorAssetDrop> mAssetDrop{};
        eastl::unique_ptr<EditorDebugging> mDebugging{};
        eastl::unique_ptr<EditorMcp> mMcp{};

        MaterialMergePrompt mMaterialMerge{};
        SystemWatch mSystemWatch{};

        EditorFrame mFrame{};
        bool mAreViewsDrawn{}; /**< in this frame */

        eastl::string mName{};
        bool mShowRenderingUnavailableNotice{};
        bool mDisplayPhysicsPanelLines{};
        bool mDisplayPhysicsPanelTriangles{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_LAYERS_EDITOR_LAYER_HH
