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

#ifndef MIKOTO_PANELS_SPRITE_SHEET_PANEL_HH
#define MIKOTO_PANELS_SPRITE_SHEET_PANEL_HH

#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>

#include <imgui.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Assets/Image.hh>

#include <Filesystem/Path.hh>

#include <Scene/SpriteSheet.hh>

#include <Application/EditorState.hh>

#include <Panels/Panel.hh>

namespace mikoto::editor {

    /** What the Sprite Sheet panel is made with. */
    struct SpriteSheetPanelCreateInfo {
        EditorState *mState{};

        // It opens for a picture, not from the Window menu.
        eastl::string mGroup{};
        bool mIsToggleable{ false };
    };

    /**
     * Cuts a picture into sprites and makes animations of them: the window for `.sprites` files
     * ( scene::SpriteSheetFile ). Nothing is written before Save.
     */
    class SpriteSheetPanel final : public Panel {
    public:
        explicit SpriteSheetPanel( const SpriteSheetPanelCreateInfo &info );

        auto OnRender( core::f32 timeStep ) -> void override;

    private:
        // [Internal types]

        /** What the mouse does to a sprite that is cut by hand. */
        enum class HandEdit : core::u8 {
            eNone,
            eDraw,
            eMove,
            eResize,
        };

    private:
        // [Internal usage]
        auto Open( const SpriteSheetRequest &request ) -> void;
        auto Save() -> bool;

        /** Cuts the picture again, as the settings say. */
        auto Recut() -> void;

        auto DrawStage( const ImVec2 &size ) -> void;
        auto DrawPicture( const core::float2 &corner ) const -> void;
        auto DrawSprites( const core::float2 &corner, core::i32 hovered ) const -> void;
        auto DrawStatus() const -> void;

        /** Draws, moves and resizes sprites with the mouse at a pixel of the picture. */
        auto EditByHand( const core::float2 &pixel, core::i32 hovered ) -> void;

        auto DrawSettings() -> void;
        auto DrawCut() -> void;
        auto DrawPickedSprite() -> void;
        auto DrawAnimations() -> void;
        auto DrawPlayer( scene::SpriteAnimation &animation ) -> void;
        auto DrawStrip( scene::SpriteAnimation &animation ) -> void;
        auto DrawFooter() -> void;

        /** A sprite of the sheet, as large as it fits into a square. */
        auto DrawThumbnail( eastl::string_view sprite, const ImVec2 &corner, core::f32 side ) const -> void;

        auto ToggleInAnimation( const scene::SpriteRectangle &sprite ) -> void;
        auto RemoveSprite( core::usize index ) -> void;

        /** A name no sprite or animation has yet: the base, or with the first free number. */
        MKT_NODISCARD auto GetFreeSpriteName() const -> eastl::string;
        MKT_NODISCARD auto GetFreeAnimationName() const -> eastl::string;

        MKT_NODISCARD auto GetAnimation() -> scene::SpriteAnimation *;
        MKT_NODISCARD auto FindSprite( eastl::string_view name ) const -> const scene::SpriteRectangle *;

        /** The topmost sprite at a pixel of the picture, or -1. */
        MKT_NODISCARD auto FindSpriteAt( const core::float2 &pixel ) const -> core::i32;

        MKT_NODISCARD auto GetTextureID() const -> ImTextureID;
        MKT_NODISCARD auto GetPictureSize() const -> core::int2;

    private:
        EditorState *mState{};

        filesystem::Path mPath{}; /**< the .sprites file */
        scene::SpriteSheetFile mFile{};
        core::u64 mActor{};       /**< whose sprite takes the sheet when it is saved */
        eastl::string mError{};

        asset::ImageHandle mImage{};
        eastl::shared_ptr<const scene::SpriteSheet> mPicture{}; /**< for its texture */

        // The view: screen pixels for one of the picture's, and how far its middle is from the stage's.
        core::f32 mZoom{};
        core::float2 mPan{};

        core::i32 mPicked{ -1 };
        HandEdit mHandEdit{ HandEdit::eNone };
        core::int2 mGrabbed{}; /**< where the mouse took hold: eMove from the sprite's corner, else the corner that stays */

        core::i32 mAnimation{ -1 };
        core::f32 mTime{};
        eastl::string mEventName{};
    };

}// namespace mikoto::editor

#endif// MIKOTO_PANELS_SPRITE_SHEET_PANEL_HH
