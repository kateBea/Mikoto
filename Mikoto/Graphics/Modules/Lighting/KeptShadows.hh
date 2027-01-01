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

#ifndef MIKOTO_GRAPHICS_KEPT_SHADOWS_HH
#define MIKOTO_GRAPHICS_KEPT_SHADOWS_HH

#include <EASTL/array.h>
#include <EASTL/fixed_vector.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <FrameGraph/FrameGraph.hh>

#include <Graphics/Core/Light.hh>
#include <Graphics/Modules/Geometry/GeometryModule.hh>
#include <Graphics/Modules/Geometry/GeometryScene.hh>
#include <Graphics/Modules/Geometry/HairWorld.hh>
#include <Graphics/Modules/Geometry/VirtualCulling.hh>

#include <Scene/Camera.hh>

namespace mikoto::graphics {

    enum class ShadowMapQuality;

    // =================================================
    // Pages of a large shadow map
    // =================================================

    /** Each level is twice as wide as the last; as many as shadow records have room for. */
    inline constexpr core::u32 kShadowPageLevels{ 12 };

    /** What a finished frame did with its pages, a frame or two late. */
    struct ShadowPagesStatistics {
        core::u32 mCapacity{};
        core::u32 mWanted{}; /**< by the picture; more than there is room for means coarser shadows */
        core::u32 mDrawn{};
    };

    /** For whoever looks up shadows. */
    struct ShadowPagesInfo {
        FGBufferHandle mFrame{}; /**< ShadowPagesFrame of base/ShadowPages.slang */
        FGBufferHandle mTable{};
        FGBufferHandle mPool{};
    };

    /**
     * The sun's virtual shadow map ( base/ShadowPages.slang ): only pages that the picture looks up exist, at the detail it
     * sees, and only those whose casters changed are drawn again. It holds meshes; what else casts shadows stays in the
     * cascades, and receivers multiply the two.
     *
     * Everything is decided on the GPU. The CPU tells it where the camera and the sun are, and which casters changed.
     */
    class ShadowPages final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Shadows" };

        auto SetScene( const scene::World *scene ) -> void;

        /** Before registering. */
        auto SetQuality( ShadowMapQuality quality ) -> void;
        auto SetVirtualGeometryEnabled( bool enabled, bool withPlants ) -> void;

        /** Whether something averages the picture over frames, which then hides the noise of soft shadows. */
        auto SetAveraged( bool enabled ) -> void;

        /**
         * This frame's sun and camera, before Upload. The matrices of the levels, which @p matrices receives, belong into
         * the shadow records.
         */
        auto Prepare( const scene::Camera &camera, const core::float4x4 &lightView, core::f32 sunRadius, core::uint2 resolution,
            eastl::span<core::float4x4, kShadowPageLevels> matrices ) -> void;
        /** Without a sun that casts shadows. */
        auto Skip() -> void;

        /** After the G-buffer: far away the depth buffer is too coarse. @p records are the shadow records. */
        auto Register( FrameGraph &graph, FGBufferHandle records, core::uint2 resolution ) -> void;

        /** Whether this frame's passes run. Known before the graph runs, unlike IsActive. */
        MKT_NODISCARD auto IsPlanned() const -> bool;

        /** Whether this frame has a sun to draw, once Prepare or Skip was called. */
        MKT_NODISCARD auto IsActive() const -> bool;
        MKT_NODISCARD auto GetStatistics() const -> const ShadowPagesStatistics &;

    private:
        // [Internal types]

        /** ShadowPagesFrame of base/ShadowPages.slang. */
        struct alignas( 16 ) Frame {
            core::float4 mRight{};
            core::float4 mDown{};
            core::float4 mForward{};
            core::float4 mEye{};

            core::u64 mTable{};
            core::u64 mPool{};
            core::u64 mWanted{};
            core::u64 mOwners{};
            core::u64 mLists{};
            core::u64 mCounts{};
            core::u64 mStale{};
            core::u64 mDrawn{};

            core::u32 mLevels{ kShadowPageLevels };
            core::u32 mPoolPages{};
            core::f32 mBias{};
            core::u32 mFlags{};

            core::u32 mFrame{};
            core::u32 mNoise{};
            core::u32 mRays{};
            core::f32 mSunRadius{};

            eastl::array<glm::ivec4, 16> mOrigins{};
        };

    private:
        // [Internal usage]
        auto CreateResources( FrameGraph &graph ) -> void;
        auto RegisterUpdate( FrameGraph &graph, core::uint2 resolution ) -> void;
        auto RegisterCulling( FrameGraph &graph, FGBufferHandle records ) -> void;
        auto RegisterDraw( FrameGraph &graph, FGBufferHandle records ) -> void;

        auto Upload( TransferContext &context ) -> void;
        auto BuildViews( eastl::vector<GeometryCullView> &views ) const -> void;
        auto Draw( RasterContext &context, const GeometrySceneInfo &scene, FGBufferHandle records ) const -> void;
        auto ReadBack( const FGResources &manager ) -> void;

    private:
        const scene::World *mScene{};
        GeometryWorld *mWorld{};
        GeometryViewBatch mCasters{};
        VirtualCulling mClusters{}; /**< the same views */

        // Settings.
        core::u32 mPoolPages{ 2048 };
        core::u32 mRays{ 8 };
        core::f32 mQualityBias{};
        bool mVirtualGeometryEnabled{};
        bool mPlantClustersEnabled{}; /**< what sways in the wind, too */
        bool mIsAveraged{};

        // This frame.
        Frame mFrame{};
        eastl::array<core::float4x4, kShadowPageLevels> mMatrices{};
        core::u64 mFrameAddress{};
        core::u32 mBoxCount{};
        bool mIsActive{};
        bool mIsReset{ true };

        // What the pages were drawn with.
        core::float3 mDirection{};
        core::f32 mDepthStart{};
        core::u64 mChangeFrame{};

        core::f32 mShortageBias{}; /**< coarser until the wanted pages fit */
        ShadowPagesStatistics mStatistics{};

        // Resources.
        ShadowPagesInfo mInfo{};
        FGBufferHandle mWanted{};
        FGBufferHandle mOwners{};
        FGBufferHandle mLists{};
        FGBufferHandle mCounts{};
        FGBufferHandle mStale{};
        FGBufferHandle mDrawn{};
        FGBufferHandle mBoxes{};
        FGBufferHandle mCountsReadback{};

        FGPipelineHandle mResetPipeline{};
        FGPipelineHandle mWantedPipeline{};
        FGPipelineHandle mStalePipeline{};
        FGPipelineHandle mUpdatePipeline{};
        FGPipelineHandle mTakePipeline{};
        FGPipelineHandle mMarksPipeline{};
        FGPipelineHandle mEmptyPipeline{};
        eastl::array<FGPipelineHandle, kGeometryLightPathCount> mCasterPipelines{};
        eastl::array<FGPipelineHandle, 2> mClusterPipelines{};
    };

    // =================================================
    // The cascade that is kept
    // =================================================

    /** Texels of a square map from its first to behind its last. */
    struct ShadowArea {
        glm::ivec2 mFirst{};
        glm::ivec2 mLast{};

        MKT_NODISCARD auto IsEmpty() const -> bool;
        MKT_NODISCARD auto GetSize() const -> core::u64;
    };

    /** Where a part of the light's view lies in the texture that keeps it: the view starts at mShift, which may be outside. */
    struct ShadowPiece {
        ShadowArea mArea{};
        glm::ivec2 mShift{};
    };

    /** What a sun's cascade should cover. */
    struct CascadeFit {
        core::float4x4 mRotation{ 1.0f }; /**< the light's view, without its place */
        core::float3 mCenter{};          /**< in the world */
        core::f32 mRadius{};
        core::f32 mPadding{};            /**< meters in front of and behind the sphere */
        core::u32 mSize{};               /**< texels across */
        bool mIsNear{}; /**< right around the camera, where every step shows: it follows a turning sun at once, and finer clusters soon */
    };

    /**
     * A cascade whose map of what stands still is kept from frame to frame.
     *
     * The texture repeats like a tiled floor: a texel always holds the same place in the world as long as it is in view.
     * When the camera moves on, only the edge that has come into view is drawn, and where a caster changed, only that
     * place. What moves is drawn into a copy.
     * After M. Acton, "CSM Scrolling", SIGGRAPH 2012.
     */
    class KeptCascade final {
    public:
        static constexpr core::usize kMostAreas{ 4 };
        using Pieces = eastl::fixed_vector<ShadowPiece, 4, false>;

        /** Everything has to be drawn again. */
        auto Reset() -> void;

        /** Works out this frame's view and what of it has to be drawn.
         * @param geometry Whose changes count.
         * @param mayRefresh Whether it may be drawn anew for a sun that has turned a little, or because it is old. */
        auto Update( const CascadeFit &fit, const GeometryWorld &geometry, bool mayRefresh ) -> void;

        MKT_NODISCARD auto GetMatrix() const -> const core::float4x4 &;
        /** Areas of the light's view to draw again; none when the map still holds. */
        MKT_NODISCARD auto GetAreas() const -> const eastl::fixed_vector<ShadowArea, kMostAreas, false> &;
        /** The view of an area alone, for culling. */
        MKT_NODISCARD auto GetAreaMatrix( const ShadowArea &area ) const -> core::float4x4;
        MKT_NODISCARD auto GetPieces( const ShadowArea &area ) const -> Pieces;
        /** The texture's texel that the light's view starts at. */
        MKT_NODISCARD auto GetShift() const -> core::uint2;

        /** Texels that the view may lie beside the camera, which the fit has to leave room for. */
        MKT_NODISCARD static auto GetBorder() -> core::u32;

    private:
        // [Internal usage]
        auto AddArea( ShadowArea area ) -> void;

    private:
        CascadeFit mFit{};
        core::float4x4 mMatrix{ 1.0f };
        glm::ivec2 mOrigin{}; /**< the view's first texel, counted from the world's origin */
        core::f32 mDepthCenter{};

        bool mIsReset{ true };
        core::u64 mChangeFrame{};
        core::u64 mAge{};
        core::u64 mClusterRevision{}; /**< of the clusters it was last drawn whole with */
        eastl::fixed_vector<ShadowArea, kMostAreas, false> mAreas{};
    };

    // =================================================
    // Shadows of lamps
    // =================================================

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

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_KEPT_SHADOWS_HH
