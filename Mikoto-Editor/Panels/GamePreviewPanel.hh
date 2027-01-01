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

#ifndef MIKOTO_PANELS_GAME_PREVIEW_PANEL_HH
#define MIKOTO_PANELS_GAME_PREVIEW_PANEL_HH

#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Panels/Panel.hh>

#include <Platform/Window.hh>

#include <Ui/UiPanels.hh>

namespace mikoto::scene {
    class SceneCamera;
    class World;
}

namespace mikoto::renderer {
    class ISceneRenderer;
}

namespace mikoto::editor {

    struct EditorState;

    /** What the Game Preview panel is made with. */
    struct GamePreviewPanelCreateInfo {
        EditorState* mState{};
        platform::IWindow* mWindow{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** The game as its main camera sees it. */
    class GamePreviewPanel final : public Panel {
    public:
        explicit GamePreviewPanel( const GamePreviewPanelCreateInfo& createInfo );

        auto OnRender( float timeStep ) -> void override;

        ~GamePreviewPanel() override = default;

    private:
        // [Internal usage]

        /** One player's picture of the game. */
        struct View {
            scene::World* mWorld{};
            const scene::SceneCamera* mCamera{};
            renderer::ISceneRenderer* mRenderer{};
            core::float2* mSize{};
            bool* mIsRequested{};
        };

        /** Where a picture is, in the pixels of its window. */
        struct ViewArea {
            core::float2 mPosition{};
            core::float2 mSize{};
        };

        /** The first player's picture, then those of the players that Play lets in. */
        MKT_NODISCARD auto CollectViews() const -> eastl::vector<View>;

        /** All of them side by side, in the rest of the window. */
        auto DrawViews() -> void;
        auto DrawView( const View& view, core::u32 index, core::float2 position, core::float2 size ) -> void;

        /** The pointer and the keys go to the view that is played. */
        auto FeedView( const View& view, const ViewArea& area, core::float2 pointer, bool hovered ) -> void;
        static auto CancelView( const View& view ) -> void;

        /** Lets the playing game hide or keep the cursor while its picture has the keyboard. */
        auto UpdateCursor() -> void;

        /** Gives the game's UI documents this frame's pointer and, while the view is focused, the
         * keys. Returns whether a document element is under the pointer. */
        auto FeedGameUi( const View& view, core::float2 pointer, bool hovered ) -> ui::UiViewInput;

        /** Starts and stops a recording, over the picture's top right corner while playing.
         * Returns whether the pointer is on it, so the game leaves that click alone. */
        auto DrawRecordButton( core::float2 corner ) -> bool;

    private:
        EditorState* mState{};
        platform::IWindow* mWindow{};

        // The played picture in the editor's window, while the game may hold the cursor.
        eastl::optional<platform::WindowArea> mCursorArea{};

        // Escape gave the cursor back; a click into the picture ends that.
        bool mCursorIsFreed{};
    };
}

#endif// MIKOTO_PANELS_GAME_PREVIEW_PANEL_HH

