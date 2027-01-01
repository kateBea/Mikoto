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


#ifndef MIKOTO_EDITOR_SPRITE_INSPECTOR_HH
#define MIKOTO_EDITOR_SPRITE_INSPECTOR_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Scene/Components/SpriteComponents.hh>

namespace mikoto::editor {
    struct EditorState;

    /** What the Content Browser calls a file with several sprites when it is dragged: `.sprites` and Aseprite's drawings. */
    inline constexpr core::cstr kSpriteSheetDragPayload{ "CONTENT_BROWSER_SPRITE_SHEET" };

    /** Whether the Sprite Sheet panel can cut the file, or change how it is cut. */
    MKT_NODISCARD auto CanCutIntoSprites( const filesystem::Path &file ) -> bool;

    /** The Inspector's sections for 2D: sprites and tile maps. Animations, the
     * legend and the rows edit as text, one entry per line; the frames come from the sheet.
     */
    class SpriteInspector final {
    public:
        /** True in the frame a value changed. @param actor Whose component it is. */
        static auto DrawSprite( EditorState &state, core::u64 actor, scene::SpriteRendererComponent &sprite ) -> bool;
        static auto DrawTilemap( EditorState &state, scene::TilemapComponent &tilemap ) -> bool;
        static auto DrawShadowCaster( scene::ShadowCaster2DComponent &caster ) -> bool;
    };

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_SPRITE_INSPECTOR_HH
