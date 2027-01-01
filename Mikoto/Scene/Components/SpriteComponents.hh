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

#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Scene/SpriteSheet.hh>

namespace mikoto::scene {

    /**
     * A sprite in the world ( Unity's SpriteRenderer ): one frame of a sheet, or a whole image,
     * drawn on the actor's XY plane, PixelsPerUnit pixels to a metre, around its pivot. Sprites
     * draw after opaque geometry, by SortingOrder, then depth; FlipX and FlipY mirror them. Its
     * animations step through frames during Play ( SpritePlayback ).
     */
    struct SpriteRendererComponent {
        /** The sprite sheet or image file ( SpriteSheet ); project paths are absolute once loaded. */
        filesystem::Path mSource{};

        /** The frame shown; empty shows the first, or the whole image. */
        eastl::string mFrame{};

        core::float4 mColor{ 1.0f };
        core::f32 mPixelsPerUnit{ 100.0f };
        core::float2 mPivot{ 0.5f, 0.5f };
        core::i32 mSortingOrder{};
        bool mFlipX{};
        bool mFlipY{};

        /** How it looks when it is enlarged; nothing leaves that to the sheet. */
        eastl::optional<SpriteLook> mLook{};

        /** Lamps, shadows and fog reach it, as a flat mesh ( SpriteMeshSystem ). Parts that are less than half opaque are cut out. */
        bool mIsLit{};

        /** A color that is added, as much as its alpha says: white for a moment when it is hit. */
        core::float4 mFlash{};

        /** Its own animations, beside those of the sheet. */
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
        core::u64 mRevision{}; /**< SpriteSheet::GetRevision it was asked for at */
    };

    /** A tile map's sheet; its own type, for an actor with a sprite as well. */
    class TilemapSheetSlot final : public SpriteSheetSlot {};

    /** The animation a SpriteRendererComponent plays: runtime state, as SpriteSheetSlot. */
    class SpritePlayback {
    public:
        /** Starts an animation of the sprite or its sheet from the first frame; false when neither has one of that name. */
        auto Play( const SpriteRendererComponent &sprite, const SpriteSheet *sheet, eastl::string_view animation ) -> bool;
        auto Stop() -> void;

        /** Steps the animation by @p seconds and gathers the events on the way. One that doesn't loop ends on its last frame. */
        auto Advance( const SpriteRendererComponent &sprite, const SpriteSheet *sheet, core::f32 seconds ) -> void;

        /** Puts the default animation back to its start ( Play start ). */
        auto Reset( const SpriteRendererComponent &sprite, const SpriteSheet *sheet ) -> void;

        /** The names of the last Advance's events, in their order. */
        MKT_NODISCARD auto TakeEvents() -> eastl::vector<eastl::string>;

        MKT_NODISCARD auto IsPlaying() const -> bool;
        MKT_NODISCARD auto GetAnimation() const -> const eastl::string &;

        /** The frame of @p sheet shown now: the animation's, else the sprite's, else the first. */
        MKT_NODISCARD auto GetFrame( const SpriteRendererComponent &sprite, const SpriteSheet &sheet ) const -> const SpriteFrame *;

    private:
        eastl::string mAnimation{};
        core::f32 mTime{};
        bool mPlaying{};

        // The step whose events are next: the first frame has some, too.
        core::u64 mNextStep{};
        eastl::vector<eastl::string> mEvents{};
    };

    /** The character that stands for a tile in a map's rows. */
    using TileSymbol = char32_t;

    inline constexpr TileSymbol kNoTile{ U' ' };

    /** How a tile finds the frame for a cell. */
    enum class TileKind : core::u8 {
        eSingle, /**< always the same one */
        eEdges,  /**< one of nine, by which of its neighbors are the same tile: corners, sides and middle */
        eMix,    /**< one of several by chance, always the same in a cell */
        eCount,
    };

    /** A tile that moves: its other pictures lie beside the first one on the sheet, always as far apart. */
    struct TileMotion {
        core::u32 mPictures{ 1 };
        core::f32 mPicturesPerSecond{ 6.0f };
        core::int2 mStep{}; /**< from one picture to the next, in the sheet's pixels */

        auto operator==( const TileMotion & ) const -> bool = default;
    };

    /** A tile map's key: a character in its rows and what it draws. */
    struct TileLegendEntry {
        static constexpr core::usize kEdgeFrames{ 9 };

        TileSymbol mSymbol{};
        eastl::string mFrame{}; /**< the one that stands for it: the middle of edges, the first of a mix */
        bool mSolid{ true };

        TileKind mKind{ TileKind::eSingle };

        /** eEdges: nine, row by row from the upper left corner. eMix: each as often as it should come up. */
        eastl::vector<eastl::string> mFrames{};
        TileMotion mMotion{};

        auto operator==( const TileLegendEntry & ) const -> bool = default;
    };

    /** How a tile lies in its cell: quarter turns clockwise, after it was mirrored left to right. */
    struct TileTurn {
        static constexpr core::u8 kQuarters{ 3 };
        static constexpr core::u8 kMirrored{ 4 };
        static constexpr core::u8 kCount{ 8 };

        core::u8 mValue{};

        MKT_NODISCARD auto IsMirrored() const -> bool;
        MKT_NODISCARD auto GetQuarters() const -> core::u32;

        /** As it lies now, and then turned once more or mirrored as a whole. */
        MKT_NODISCARD auto TurnRight() const -> TileTurn;
        MKT_NODISCARD auto FlipX() const -> TileTurn;
        MKT_NODISCARD auto FlipY() const -> TileTurn;

        auto operator==( const TileTurn & ) const -> bool = default;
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
        auto SetTile( core::i32 x, core::i32 y, TileSymbol symbol, TileTurn turn = {} ) -> void;

        auto MarkChanged() -> void;

        MKT_NODISCARD auto GetWidth() const -> core::i32;
        MKT_NODISCARD auto GetHeight() const -> core::i32;

        /** The symbol at column @p x, row @p y counted upward; kNoTile outside the grid. */
        MKT_NODISCARD auto GetTile( core::i32 x, core::i32 y ) const -> TileSymbol;
        MKT_NODISCARD auto GetTurn( core::i32 x, core::i32 y ) const -> TileTurn;

        MKT_NODISCARD auto FindLegend( TileSymbol symbol ) const -> const TileLegendEntry *;

        /** Counts changes to the cells, so colliders follow ( 2D physics ). */
        MKT_NODISCARD auto GetRevision() const -> core::u64;

        /** Cells, by their legend, as few rectangles: pairs of corners in the actor's space, lower left, then upper right. */
        MKT_NODISCARD auto FindRectangles( bool ( *isWanted )( const TileLegendEntry & ) ) const -> eastl::vector<core::float2>;

    public:
        filesystem::Path mSource{};
        core::f32 mCellSize{ 1.0f };
        core::int2 mFirstCell{}; /**< the grid's bottom left: below zero once a tile was set left of the actor or below it */
        eastl::vector<eastl::u32string> mRows{};

        /** TileTurn::mValue as a digit for each cell of mRows. Rows can be shorter or missing, which is 0. */
        eastl::vector<eastl::string> mTurns{};
        eastl::vector<TileLegendEntry> mLegend{};
        core::float4 mColor{ 1.0f };
        core::i32 mSortingOrder{};
        eastl::optional<SpriteLook> mLook{}; /**< as SpriteRendererComponent::mLook */
        bool mIsLit{};                       /**< as SpriteRendererComponent::mIsLit */

    private:
        // [Internal usage]

        /** The row of mRows, from the top; nothing outside the grid. */
        MKT_NODISCARD auto FindRow( core::i32 y ) const -> eastl::optional<core::usize>;

    private:
        core::u64 mRevision{};
    };

    /** A row of a tile map as text in UTF-8, and back. */
    MKT_NODISCARD auto WriteTileSymbols( eastl::u32string_view symbols ) -> eastl::string;
    MKT_NODISCARD auto ReadTileSymbols( eastl::string_view utf8 ) -> eastl::u32string;

    /**
     * Keeps light from what lies behind the actor in a flat picture ( Unity's Shadow Caster 2D ): behind the visible part of
     * its sprite, the solid cells of its tile map, or its 2D collider, whichever it has first. The actor itself stays lit.
     */
    struct ShadowCaster2DComponent {
        /** How far it reaches out of the picture, in metres. A light that is farther away shines over it. */
        core::f32 mHeight{ 10.0f };
    };

}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_SPRITE_COMPONENTS_HH
