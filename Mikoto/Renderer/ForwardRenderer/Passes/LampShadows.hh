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


#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_LAMP_SHADOWS_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_LAMP_SHADOWS_HH

#include <EASTL/array.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/Light.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryScene.hh>
#include <Renderer/Hair/HairWorld.hh>

#include <Scene/Camera.hh>

namespace mikoto::renderer {

    enum class ShadowMapQuality;

    /** Lamps of a view that may have a shadow, the most important ones first in line. */
    inline constexpr core::u32 kMaxShadowLamps{ 64 };
    inline constexpr core::u32 kLampFaces{ 6 };

    /** Faces drawn in one frame at most. Others keep what they showed. */
    inline constexpr core::u32 kMostLampFaces{ 64 };

    /** A point, spot or area light that casts shadows. */
    struct ShadowLamp {
        core::u32 mObject{};        /**< its actor, by which it is known from frame to frame */
        core::u32 mLeftOutObject{}; /**< the actor that casts no shadow in its light: its own body */
        core::u32 mRecord{};
        LightType mType{ LightType::ePoint };

        core::float3 mPosition{};
        core::float3 mDirection{};
        core::f32 mRange{};
        core::f32 mOuterCosine{};
        core::f32 mClearance{};   /**< meters around it in which nothing casts */
        bool mIsOneSided{};       /**< it shines along its direction only */

        core::f32 mScreenShare{}; /**< how much of the picture's height its reach takes */

        MKT_NODISCARD auto HasSamePose( const ShadowLamp &other ) const -> bool;
    };

    /** A square of the texture that all lamps share. */
    struct ShadowTile {
        core::uint2 mPlace{};
        core::u32 mSize{};
    };

    /** Hands out squares of a texture whose sides are powers of two, by halving larger ones. */
    class ShadowTileAtlas final {
    public:
        /** Forgets every tile. @param size A multiple of the largest tile. */
        auto Reset( core::uint2 size ) -> void;

        /** @return Size 0 if none is free. */
        MKT_NODISCARD auto Take( core::u32 size ) -> ShadowTile;
        auto Return( const ShadowTile &tile ) -> void;

        MKT_NODISCARD static auto GetLargestTile() -> core::u32;
        MKT_NODISCARD static auto GetSmallestTile() -> core::u32;

    private:
        static constexpr core::usize kLevels{ 6 };

        // [Internal usage]
        MKT_NODISCARD static auto GetLevel( core::u32 size ) -> core::usize;

    private:
        eastl::array<eastl::vector<core::uint2>, kLevels> mFree{}; /**< by size, the largest first */
    };

    /** What a lamp's shadow record holds of its maps. */
    struct LampShadowMaps {
        core::u32 mRecord{};
        core::u32 mFaceCount{};
        core::u32 mKeptFaces{}; /**< a bit for each that this frame doesn't draw */
        core::f32 mStrength{};  /**< how far the shadow has faded in */

        eastl::array<core::u32, kLampFaces> mTiles{}; /**< as shaders read them ( FindShadowMap ) */
        eastl::array<core::float4x4, kLampFaces> mViewProjection{};
        core::float4 mPositionRange{};
    };

    /** A face to draw this frame. */
    struct LampShadowDraw {
        ShadowTile mTile{};
        core::u32 mRecord{};
        core::u32 mFace{};
        core::u32 mLeftOutObject{};
        core::float4x4 mViewProjection{};
        core::float4 mPositionRange{};
    };

    /**
     * Decides which lamps have shadows, how large their maps are, and which of them are drawn this frame.
     *
     * All maps are tiles of one texture, so memory stays the same however many lamps there are. A lamp that fills the
     * picture gets large tiles, one far away small ones; when space runs out, everyone's get smaller, and then the least
     * important lamps go without. A tile is kept until its lamp or something in its reach changes.
     */
    class LampShadows final {
    public:
        auto SetQuality( ShadowMapQuality quality ) -> void;
        auto SetScene( const GeometryWorld *geometry, const HairWorld *hair ) -> void;

        /** Every map has to be drawn again. */
        auto Reset() -> void;

        /** @param lamps The most important first, at most kMaxShadowLamps. */
        auto Update( eastl::span<const ShadowLamp> lamps, const scene::Camera &camera ) -> void;

        MKT_NODISCARD auto GetMaps() const -> const eastl::vector<LampShadowMaps> &;
        MKT_NODISCARD auto GetDraws() const -> const eastl::vector<LampShadowDraw> &;
        MKT_NODISCARD auto GetAtlasSize() const -> core::uint2;

    private:
        // [Internal types]
        struct Lamp {
            ShadowLamp mSource{};
            bool mIsListed{}; /**< in this frame's light list */
            core::u64 mListedAt{};

            // Its maps.
            core::u32 mTileSize{}; /**< 0 without maps */
            core::u32 mFaceCount{};
            eastl::array<ShadowTile, kLampFaces> mTiles{};
            eastl::array<core::float4x4, kLampFaces> mViewProjection{};

            core::u32 mDrawnFaces{}; /**< bits: they hold this pose */
            core::u32 mStaleFaces{}; /**< bits: something in them has changed since */
            core::u64 mDrawnAt{};
            bool mHasRestless{ true }; /**< something in its reach never stands still */
            core::f32 mStrength{ 1.0f };

            // This frame's decision.
            core::u32 mWantedSize{};
            bool mHasRoom{};
        };

    private:
        // [Internal usage]
        auto MatchLamps( eastl::span<const ShadowLamp> lamps ) -> void;
        auto FindChanges() -> void;
        auto ShareRoom() -> void;
        auto AssignTiles() -> void;
        auto CollectDraws( const scene::Camera &camera ) -> void;
        auto CollectMaps() -> void;

        auto ReleaseTiles( Lamp &lamp ) -> void;
        auto TakeTiles( Lamp &lamp ) -> bool;

        MKT_NODISCARD auto GetWantedSize( const Lamp &lamp ) const -> core::u32;

    private:
        const GeometryWorld *mGeometry{};
        const HairWorld *mHair{};

        eastl::vector<Lamp> mLamps{};
        eastl::vector<core::u32> mOrder{}; /**< listed lamps, the most important first */

        ShadowTileAtlas mAtlas{};
        core::uint2 mAtlasSize{};
        core::u32 mLargestSpot{ 1024 };
        core::u32 mLargestFace{ 512 };
        core::u32 mHalvings{}; /**< how often every wanted size is halved to fit */

        core::u64 mFrame{};
        core::u64 mChangeFrame{};

        eastl::vector<LampShadowMaps> mMaps{};
        eastl::vector<LampShadowDraw> mDraws{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_LAMP_SHADOWS_HH
