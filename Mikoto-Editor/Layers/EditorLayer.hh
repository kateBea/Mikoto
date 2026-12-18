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

#include <Engine/Layer.hh>

#include <Layers/EditorAssetDrop.hh>
#include <Layers/EditorChrome.hh>
#include <Layers/EditorContext.hh>
#include <Layers/EditorMcp.hh>
#include <Layers/EditorMenuBar.hh>
#include <Layers/EditorPlaySession.hh>
#include <Layers/EditorWorkspace.hh>

namespace mikoto::editor {
    /** The editor: owns the shared context and the parts ( menus, chrome, workspace, play
     * session, asset drops ), sets up renderers and panels, routes events and runs the frame.
     */
    class EditorLayer final : public engine::ILayer {
    public:
        explicit EditorLayer( platform::IWindow *window );

        auto OnCreate() -> void override;
        auto OnDestroy() -> void override;
        auto OnUpdate( float timeStep ) -> void override;
        auto OnRender( float deltaTime ) -> void override;
        auto OnEvent( platform::Event &event ) -> void override;

        MKT_NODISCARD auto GetName() const -> eastl::string_view override;

        // Used by the parts.
        auto SetCameraCapture( bool enabled ) -> void;
        auto UpdateDockSpacePanels( float ts ) -> void;
        auto UpdateSceneState( float ts ) -> void;

    private:
        // Frame update and rendering.
        /**
         * @brief Draws disabled workspace panels and operation progress while loading.
         * @param timeStep Elapsed frame time in seconds passed to panels.
         */
        auto DrawLoadingWorkspace( float timeStep ) -> void;

        /**
         * @brief Applies pending preferences, import policy and script build updates.
         */
        auto UpdateEditorServices() -> void;

        /**
         * @brief Presents the launcher without submitting scene or viewport work.
         */
        auto DrawEmptyWorkspace() -> void;

        /**
         * @brief Draws docked panels and import controls, or updates fullscreen picking.
         * @param timeStep Elapsed frame time in seconds passed to panels.
         */
        auto UpdateWorkspaceViews( float timeStep ) -> void;

        /**
         * @brief Renders measured scene and game viewports and publishes the final image.
         * @param timeStep Elapsed frame time in seconds passed to scene rendering.
         */
        auto RenderWorkspace( float timeStep ) -> void;

        /**
         * @brief Draws ImGui diagnostics, fullscreen workspace dialogs and operation progress.
         */
        auto DrawEditorOverlays() -> void;

        /**
         * @brief Defers closing while work is pending and prompts for unsaved project settings.
         * @param event Close event marked handled when the editor must remain open.
         */
        auto HandleWindowClose( platform::Event &event ) -> void;

        /**
         * @brief Routes diagnostic and authoring shortcuts while respecting text input.
         * @param event Key press to route.
         */
        auto HandleKeyPressed( const platform::KeyPressedEvent &event ) -> void;

        /**
         * @brief Dispatches console and profiler shortcuts even without an editable workspace.
         * @param event Key press to inspect.
         * @returns True when a diagnostic shortcut was dispatched.
         */
        MKT_NODISCARD auto HandleDiagnosticShortcut( const platform::KeyPressedEvent &event ) -> bool;

        /**
         * @brief Starts camera capture in the fullscreen editor view and releases it on button-up.
         * @param button Mouse button that changed state.
         * @param pressed True when the button was pressed.
         */
        auto HandleCameraButton( platform::MouseButton button, bool pressed ) -> void;

        // Application setup.
        auto InitAssets() -> void;
        auto InitEditorState() -> void;
        auto InitSceneRenderers() -> void;

        auto InitEditorCamera() -> void;
        auto InitEditorPanels() -> void;
        auto InitActionCallbacks() -> void;


        auto RenderScene( float ts ) -> void;
        auto DrawRenderingUnavailableNotice() -> void;

        auto UpdateViewportState( float ts ) -> void;
        auto UpdateCameraState( float ts ) -> void;
        auto UpdateRendererState( float ts ) -> void;

    private:
        EditorContext mContext{};
        eastl::unique_ptr<EditorMenuBar> mMenuBar{};
        eastl::unique_ptr<EditorChrome> mChrome{};
        eastl::unique_ptr<EditorWorkspace> mWorkspace{};
        eastl::unique_ptr<EditorPlaySession> mPlaySession{};
        eastl::unique_ptr<EditorAssetDrop> mAssetDrop{};
        eastl::unique_ptr<EditorMcp> mMcp{};
        MaterialMergePrompt mMaterialMerge{};

        eastl::string mName{};
        eastl::vector<eastl::pair<eastl::string, bool>> mPendingPanelVisibility{};
        bool mShowRenderingUnavailableNotice{};
        bool mDisplayPhysicsPanelLines{};
        bool mDisplayPhysicsPanelTriangles{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_LAYERS_EDITOR_LAYER_HH
