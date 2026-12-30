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


#ifndef MIKOTO_SCENE_COMPONENTS_SPRITE_COMPONENTS_HH
#define MIKOTO_SCENE_COMPONENTS_SPRITE_COMPONENTS_HH

// 2D in the world: sprites cut from sprite sheets, frame animation and tile maps,
// drawn in the world as textured quads ( GuiModule ) with an orthographic or perspective camera.

#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Assets/AssetTexture.hh>

namespace mikoto::scene {

    /** One sprite of a sheet: where it lies in the image ( normalized, top left first ) and its
     * size in pixels.
     */
    struct SpriteFrame {
        eastl::string mName{};
        core::float4 mUv{ 0.0f, 0.0f, 1.0f, 1.0f };
        core::float2 mPixels{};
    };

    /**
     * A sprite sheet: an image and the named rectangles in it, from a TexturePacker XML atlas, the
     * form Kenney's packs ship ( `<TextureAtlas imagePath="..."><SubTexture name x y width height/>` ).
     * https://www.codeandweb.com/texturepacker/documentation/data-file-formats
     * Sheets are read once per file and shared; a sheet whose file changes is read again.
     */
    class SpriteSheet final {
    public:
        MKT_NODISCARD auto GetImagePath() const -> const filesystem::Path &;
        MKT_NODISCARD auto GetFrames() const -> eastl::span<const SpriteFrame>;
        MKT_NODISCARD auto Find( eastl::string_view name ) const -> const SpriteFrame *;

        /** The image as a texture, loaded on first use. */
        MKT_NODISCARD auto GetTexture() const -> const asset::AssetHandle<asset::Texture> &;

        /** The sheet at @p path, read on first use; null when it cannot be read. */
        MKT_NODISCARD static auto Load( const filesystem::Path &path ) -> eastl::shared_ptr<const SpriteSheet>;

        /** A sheet of one sprite: the whole image at @p path. */
        MKT_NODISCARD static auto FromImage( const filesystem::Path &path ) -> eastl::shared_ptr<const SpriteSheet>;

    private:
        filesystem::Path mImagePath{};
        eastl::vector<SpriteFrame> mFrames{};
        mutable asset::AssetHandle<asset::Texture> mTexture{};
    };

    /** A named sequence of a sheet's frames ( a run cycle ). */
    struct SpriteAnimation {
        eastl::string mName{};
        eastl::vector<eastl::string> mFrames{};
        core::f32 mFramesPerSecond{ 10.0f };
        bool mLooping{ true };

        auto operator==( const SpriteAnimation & ) const -> bool = default;
    };

    /**
     * A sprite in the world ( Unity's SpriteRenderer ): one frame of a sheet, or a whole image,
     * drawn on the actor's XY plane, PixelsPerUnit pixels to a metre, around its pivot. Sprites
     * draw after opaque geometry, by SortingOrder, then depth; FlipX and FlipY mirror them. Its
     * animations step through frames during Play ( SpritePlayback ).
     */
    struct SpriteRendererComponent {
        /** The sprite sheet ( .xml ) or image file; project paths are absolute once loaded. */
        filesystem::Path mSource{};

        /** The frame shown; empty shows the first, or the whole image. */
        eastl::string mFrame{};

        core::float4 mColor{ 1.0f };
        core::f32 mPixelsPerUnit{ 100.0f };
        core::float2 mPivot{ 0.5f, 0.5f };
        core::i32 mSortingOrder{};
        bool mFlipX{};
        bool mFlipY{};

        eastl::vector<SpriteAnimation> mAnimations{};

        /** The animation that plays from the start of Play; empty plays none. */
        eastl::string mDefaultAnimation{};
    };

    /** A component's sheet, read when its source changes. Runtime state, a component of its own on the
     * same entity ( as in AudioRuntime.hh ), kept by AnimationWorldSystem. */
    class SpriteSheetSlot {
    public:
        auto Follow( const filesystem::Path &source ) -> void;

        MKT_NODISCARD auto GetSheet() const -> const eastl::shared_ptr<const SpriteSheet> &;

    private:
        filesystem::Path mSource{};
        eastl::shared_ptr<const SpriteSheet> mSheet{};
    };

    /** A tile map's sheet; its own type, for an actor with a sprite as well. */
    class TilemapSheetSlot final : public SpriteSheetSlot {};

    /** The animation a SpriteRendererComponent plays: runtime state, as SpriteSheetSlot. */
    class SpritePlayback {
    public:
        /** Starts an animation from its first frame; false when the sprite has none of that name. */
        auto Play( const SpriteRendererComponent &sprite, eastl::string_view animation ) -> bool;
        auto Stop() -> void;

        /** Steps the animation by @p seconds. */
        auto Advance( core::f32 seconds ) -> void;

        /** Puts the default animation back to its start ( Play start ). */
        auto Reset( const SpriteRendererComponent &sprite ) -> void;

        MKT_NODISCARD auto IsPlaying() const -> bool;
        MKT_NODISCARD auto GetAnimation() const -> const eastl::string &;

        /** The frame of @p sheet shown now: the animation's, else the sprite's, else the first. */
        MKT_NODISCARD auto GetFrame( const SpriteRendererComponent &sprite, const SpriteSheet &sheet ) const -> const SpriteFrame *;

    private:
        eastl::string mAnimation{};
        core::f32 mTime{};
        bool mPlaying{};
    };

    /** A tile map's key: a character in its rows and the frame it draws. */
    struct TileLegendEntry {
        char mSymbol{};
        eastl::string mFrame{};
        bool mSolid{ true };

        auto operator==( const TileLegendEntry & ) const -> bool = default;
    };

    /**
     * A grid of tiles from one sprite sheet ( Unity's Tilemap ), laid out as rows of characters
     * with a legend: a level can be typed. Row 0 is the top; a space is empty. Cells are CellSize
     * metres, and cell ( 0, 0 ) has the actor's origin at its bottom left; those left of it or below
     * it count down from there. Solid tiles collide in 2D physics.
     */
    class TilemapComponent {
    public:
        /** Sets a cell, growing the grid as needed; counts a revision. */
        auto SetTile( core::i32 x, core::i32 y, char symbol ) -> void;

        auto MarkChanged() -> void;

        MKT_NODISCARD auto GetWidth() const -> core::i32;
        MKT_NODISCARD auto GetHeight() const -> core::i32;

        /** The symbol at column @p x, row @p y counted upward; ' ' outside the grid. */
        MKT_NODISCARD auto GetTile( core::i32 x, core::i32 y ) const -> char;

        MKT_NODISCARD auto FindLegend( char symbol ) const -> const TileLegendEntry *;

        /** Counts changes to the cells, so colliders follow ( 2D physics ). */
        MKT_NODISCARD auto GetRevision() const -> core::u64;

    public:
        filesystem::Path mSource{};
        core::f32 mCellSize{ 1.0f };
        core::int2 mFirstCell{}; /**< the grid's bottom left: below zero once a tile was set left of the actor or below it */
        eastl::vector<eastl::string> mRows{};
        eastl::vector<TileLegendEntry> mLegend{};
        core::float4 mColor{ 1.0f };
        core::i32 mSortingOrder{};

    private:
        core::u64 mRevision{};
    };

}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_SPRITE_COMPONENTS_HH
