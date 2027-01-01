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

#ifndef MIKOTO_GRAPHICS_MODULES_SCENE_TEXTS_HH
#define MIKOTO_GRAPHICS_MODULES_SCENE_TEXTS_HH

#include <ankerl/unordered_dense.h>

#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Graphics/Modules/Gui/Canvas.hh>
#include <Graphics/Modules/Gui/Font.hh>

#include <Text/TextLayout.hh>

namespace mikoto::scene {
    class Camera;
    class TextComponent;
    class TransformComponent;
    class World;
}// namespace mikoto::scene

namespace mikoto::graphics {

    /** A text component that is drawn this frame. */
    struct SceneText {
        const scene::TextComponent *mText{};
        const scene::TransformComponent *mTransform{};
    };

    /**
     * The scene's visible texts, laid out and placed for drawing as quads. Text with depth is made of
     * meshes instead ( scene::TextMeshSystem ); only its emoji are left here.
     */
    class SceneTexts final {
    public:
        /** Finds the visible texts and makes the glyphs they need. */
        auto Gather( const scene::World *world ) -> void;

        MKT_NODISCARD auto GetTexts() const -> eastl::span<const SceneText>;

        /** Lays out a text in the world. The layout lives until the next text is placed.
         * @param limit The most glyphs to lay out.
         */
        MKT_NODISCARD auto PlaceInWorld( const SceneText &text, const core::float4x4 &viewProjection, core::usize limit ) -> CanvasText;

        /** The same for a text on the screen, with GetScreenProjection. */
        MKT_NODISCARD auto PlaceOnScreen( const SceneText &text, const core::float4x4 &projection, core::usize limit ) -> CanvasText;

        /** The card behind a placed screen text, when it has one. */
        MKT_NODISCARD static auto MakeCard( const SceneText &text, const CanvasText &placed ) -> CanvasQuad;
        MKT_NODISCARD static auto HasCard( const SceneText &text ) -> bool;

        /** The view a text in the world is seen with: its own camera's, else the given one's. */
        MKT_NODISCARD static auto GetViewProjection( const SceneText &text, const scene::Camera *camera ) -> eastl::optional<core::float4x4>;

        /** Screen text is laid out in a space of the displayed viewport's shape and as tall as the target, so
         * letters stay square when the target is stretched into a viewport of another shape.
         */
        MKT_NODISCARD static auto GetScreenProjection( const scene::Camera *camera, core::float2 targetSize ) -> core::float4x4;

    private:
        // [Internal types]
        struct GlyphRequest {
            eastl::vector<core::u32> mCharacters{};
            bool mIsUsed{};
        };

    private:
        // [Internal usage]
        auto Layout( const scene::TextComponent &text, core::usize limit ) -> void;

    private:
        eastl::vector<SceneText> mTexts{};

        // Reused from frame to frame.
        text::TextLayout mLayout{};
        ankerl::unordered_dense::map<Font *, GlyphRequest> mGlyphRequests{};
    };
}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_MODULES_SCENE_TEXTS_HH
