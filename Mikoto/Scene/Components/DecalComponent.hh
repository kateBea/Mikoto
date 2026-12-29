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

#ifndef MIKOTO_SCENE_COMPONENTS_DECAL_COMPONENT_HH
#define MIKOTO_SCENE_COMPONENTS_DECAL_COMPONENT_HH

// Projected decals: a box that lays textures over whatever surfaces it encloses, blended into their
// material before lighting ( renderer/DecalModule, shaders/base/Decal_Helpers ). The look ( textures,
// blending, fades ) comes from a decal asset ( .mktdecal ) or from the component itself; the box,
// order, layers and tint are each decal's own. Decals spawned at runtime ( impacts, footprints ) live
// in the world's DecalPool instead of being actors.

#include <string>

#include <EASTL/array.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Renderer/Rhi/Texture.hh>

namespace mikoto::yaml {
    class Emitter;
    class Node;
}// namespace mikoto::yaml

namespace mikoto::scene {

    /** The material channels a decal writes ( DecalSettings::mChannels ). Mirrored by Decal_Helpers.slang. */
    inline constexpr core::u32 kDecalChannelColor{ 1u << 0 };
    inline constexpr core::u32 kDecalChannelNormal{ 1u << 1 };
    inline constexpr core::u32 kDecalChannelRoughness{ 1u << 2 };
    inline constexpr core::u32 kDecalChannelMetallic{ 1u << 3 };
    inline constexpr core::u32 kDecalChannelOcclusion{ 1u << 4 };
    inline constexpr core::u32 kDecalChannelEmission{ 1u << 5 };
    inline constexpr core::u32 kDecalChannelCount{ 6 };
    inline constexpr core::u32 kDecalChannelAll{ ( 1u << kDecalChannelCount ) - 1 };

    /** Decal layers: a decal lands only on receivers that share one of its layers ( MeshComponent ). */
    inline constexpr core::u32 kDecalLayerCount{ 8 };
    inline constexpr core::u32 kDecalLayersAll{ ( 1u << kDecalLayerCount ) - 1 };
    inline constexpr core::u32 kDecalLayerDefault{ 1u << 0 };

    /** The texture slots of a decal; DecalSettings::mTextures is indexed by these. */
    enum class DecalTexture : core::u32 {
        eBaseColor,
        eNormal,
        eOrm, /**< occlusion, roughness, metallic, as glTF packs them */
        eEmission,
        eCount,
    };

    inline constexpr core::usize kDecalTextureCount{ static_cast<core::usize>( DecalTexture::eCount ) };

    /** Where a decal's frame comes from when its textures are atlases. */
    enum class DecalFrameSource : core::u32 {
        eNone, /**< the whole image */
        eGrid, /**< columns x rows of equal frames, numbered left to right from the top */
        eSheet, /**< a TexturePacker XML sheet ( SpriteSheet ), Kenney's included; frames in file order */
    };

    inline constexpr core::f32 kDefaultDecalFramesPerSecond{ 12.0f };

    /**
     * A decal's frame in its textures ( every texture of the decal shares the layout ), and an
     * optional flipbook: mFrameCount frames from the first, played at mFramesPerSecond. Placed
     * decals play from the start of Play; spawned ones from their spawn.
     */
    struct DecalFrames {
        DecalFrameSource mSource{ DecalFrameSource::eNone };

        // The atlas.
        core::u32 mColumns{ 1 };
        core::u32 mRows{ 1 };
        filesystem::Path mSheet{};
        eastl::string mFrameName{}; /**< a sheet's first frame by name; empty uses mFirstFrame */

        // Playback.
        core::u32 mFirstFrame{};
        core::u32 mFrameCount{ 1 }; /**< 1 is a still frame */
        core::f32 mFramesPerSecond{ kDefaultDecalFramesPerSecond };
        bool mLoop{ true };        /**< else the flipbook holds its last frame */

        auto operator==( const DecalFrames & ) const -> bool = default;
    };

    /**
     * The frame's rectangle in texture space ( top-left origin ): scale in xy, offset in zw; the whole
     * image is ( 1, 1, 0, 0 ). @p firstFrame replaces the first frame when not negative ( a decal's
     * own choice ); @p seconds is how long the flipbook has played.
     */
    MKT_NODISCARD auto GetDecalFrameRect( const DecalFrames &frames, core::i32 firstFrame, core::f32 seconds ) -> core::float4;

    /** The frames as the YAML map that decal assets and scenes store under "Frames". The sheet's path
     * is written as @p sheetPath ( an asset passes it relative to itself ). */
    auto WriteDecalFrames( yaml::Emitter &out, const DecalFrames &frames, const std::string &sheetPath ) -> void;

    /** Frames read from that map; the sheet's path as stored, for the caller to resolve. */
    MKT_NODISCARD auto ReadDecalFrames( const yaml::Node &node ) -> DecalFrames;

    /**
     * What a decal looks like. A decal asset holds one; a decal without an asset carries its own.
     * The base colour's alpha masks the decal; without a base colour map the whole box applies.
     */
    struct DecalSettings {
        eastl::array<filesystem::Path, kDecalTextureCount> mTextures{};

        /** How much of the colour channel replaces the surface's: 0 keeps the surface's colour,
         * for decals that only change normals or roughness ( footprints, wet patches ). */
        core::f32 mAlbedoMix{ 1.0f };
        core::f32 mNormalStrength{ 1.0f };

        /** Light emitted, from the emission map or else the decal's colour; 0 emits nothing. */
        core::f32 mEmissionStrength{};

        /** Roughness and metallic where there is no ORM map. */
        core::f32 mRoughness{ 0.5f };
        core::f32 mMetallic{};

        core::u32 mChannels{ kDecalChannelAll };

        /** Surfaces facing the projection within mAngleFadeStart degrees take the whole decal; it is
         * gone by mAngleFadeEnd. */
        core::f32 mAngleFadeStart{ 60.0f };
        core::f32 mAngleFadeEnd{ 85.0f };

        /** The share of the box's half depth, at each end of the projection, over which it fades. */
        core::f32 mDepthFade{ 0.25f };

        core::float2 mTiling{ 1.0f, 1.0f };
        core::float2 mOffset{ 0.0f, 0.0f };

        /** Lands on transparent ( blended ) surfaces too, such as glass. */
        bool mAffectsTransparent{};

        DecalFrames mFrames{};

        /** A surface material ( .mktmtl ) evaluated in decal space in place of the textures: its maps,
         * factors and graph, with the decal's UVs as its UV sets and the box as its object space. Such
         * a decal draws through the DBuffer: raster only, on opaque surfaces. */
        filesystem::Path mMaterial{};

        MKT_NODISCARD auto GetTexture( DecalTexture slot ) const -> const filesystem::Path &;
        auto SetTexture( DecalTexture slot, const filesystem::Path &path ) -> void;

        auto operator==( const DecalSettings & ) const -> bool = default;
    };

    /**
     * A decal asset ( .mktdecal, YAML ): settings shared by every decal that names it. Texture paths
     * in the file are relative to it. Assets are read once per file and shared; Save reads it again
     * everywhere. Edits made outside the editor show after the next start.
     */
    class DecalAsset final {
    public:
        static constexpr const char *kExtension{ ".mktdecal" };

        MKT_NODISCARD auto GetPath() const -> const filesystem::Path &;
        MKT_NODISCARD auto GetSettings() const -> const DecalSettings &;

        /** The asset at @p path; null when it cannot be read. */
        MKT_NODISCARD static auto Load( const filesystem::Path &path ) -> eastl::shared_ptr<const DecalAsset>;

        /** Writes @p settings to @p path, texture paths relative to it; false on failure. */
        static auto Save( const filesystem::Path &path, const DecalSettings &settings ) -> bool;

        /** Counts saves, so decals holding an asset know to read it again. */
        MKT_NODISCARD static auto GetRevision() -> core::u64;

    private:
        filesystem::Path mPath{};
        DecalSettings mSettings{};
    };

    /**
     * A decal in the world ( Unity's Decal Projector, Godot's Decal ). The box is mSize metres in the
     * actor's space, centred on it, and projects along its local -Y: X across, Y the projection
     * depth, Z along. The actor's scale scales the box.
     */
    struct DecalComponent {
        auto operator==( const DecalComponent & ) const -> bool = default;

        /** A decal asset; empty uses mSettings. */
        filesystem::Path mAsset{};
        DecalSettings mSettings{};

        core::float3 mSize{ 1.0f, 1.0f, 1.0f };

        /** Multiplies the colour; alpha multiplies the opacity. */
        core::float4 mTint{ 1.0f };

        /** Stacking: higher draws on top. */
        core::i32 mSortOrder{};

        core::u32 mLayers{ kDecalLayersAll };

        /** Fades out from this distance to the camera over mFadeLength metres; 0 never fades. */
        core::f32 mFadeDistance{};
        core::f32 mFadeLength{ 10.0f };

        /** The first frame of the look's atlas, replacing the look's; -1 keeps it. */
        core::i32 mFrame{ -1 };
    };

    /**
     * A decal's asset, read, and its flipbook's time. Runtime state, a component of its own on the same
     * entity ( as in AudioRuntime.hh ), kept by AnimationWorldSystem; pooled decals carry theirs.
     */
    class DecalPlayback {
    public:
        /** Reads the asset when the decal names another one, or any was saved since. */
        auto Follow( const DecalComponent &decal ) -> void;

        /** The settings in use: the asset's when it reads, else the component's own. */
        MKT_NODISCARD auto GetLook( const DecalComponent &decal ) const -> const DecalSettings &;

    public:
        /** Seconds the flipbook has played in Play. */
        core::f32 mTime{};

    private:
        filesystem::Path mLoadedAsset{};
        core::u64 mLoadedRevision{};
        eastl::shared_ptr<const DecalAsset> mAsset{};
    };

    /** One decal spawned at runtime ( DecalPool ). */
    struct PooledDecal {
        core::float4x4 mTransform{ 1.0f }; /**< box to world, the size included */
        DecalComponent mDecal{};          /**< look and options; its mSize is folded into mTransform */
        DecalPlayback mPlayback{};
        core::f32 mAge{};
        core::f32 mLifetime{};            /**< 0 lives until recycled */
        core::f32 mFadeOut{};             /**< seconds at the end of its life over which it fades */
    };

    /** A decal that a script or an effect leaves behind, such as a bullet hole. */
    struct DecalSpawn {
        filesystem::Path mAsset{};

        // Placement.
        core::float3 mPosition{};
        core::float3 mNormal{ 0.0f, 1.0f, 0.0f }; /**< the surface's normal: the decal projects against it */
        core::float3 mSize{ 0.5f, 0.5f, 0.5f };
        core::f32 mRotation{};                    /**< degrees about the normal */

        core::f32 mLifetime{};
        core::f32 mFadeOut{ 1.0f };

        core::float4 mTint{ 1.0f };
        core::i32 mSortOrder{};
        core::u32 mLayers{ kDecalLayersAll };

        core::i32 mFrame{ -1 }; /**< the atlas frame to start from; -1 keeps the asset's */
    };

    /**
     * Decals spawned during play: bullet holes, scorch marks, footprints. They need no actor; the
     * pool holds at most its capacity and recycles the oldest. Each lives for its lifetime, fading out
     * over its last seconds. One per world, in its registry's context ( GetDecalPool ).
     */
    class DecalPool final {
    public:
        static constexpr core::u32 kDefaultCapacity{ 256 };

        /** Places a decal on a surface; returns its handle ( for Remove ). */
        auto Spawn( const DecalSpawn &spawn ) -> core::u64;
        auto Remove( core::u64 handle ) -> void;
        auto Clear() -> void;

        /** Ages the decals and drops those past their lifetime ( the scene systems, during Play ). */
        auto Advance( core::f32 seconds ) -> void;

        auto SetCapacity( core::u32 capacity ) -> void;

        MKT_NODISCARD auto GetCapacity() const -> core::u32;

        MKT_NODISCARD auto GetDecals() const -> eastl::span<const PooledDecal>;

        /** The opacity a decal has now: 1, falling to 0 over its fade-out. */
        MKT_NODISCARD static auto GetFade( const PooledDecal &decal ) -> core::f32;

    private:
        eastl::vector<PooledDecal> mDecals{};
        eastl::vector<core::u64> mHandles{};
        core::u64 mNextHandle{ 1 };
        core::u32 mCapacity{ kDefaultCapacity };
    };

    class World;

    /** The world's decal pool, made on first use. */
    MKT_NODISCARD auto GetDecalPool( World &world ) -> DecalPool &;

    /** The world's decal pool, or null when nothing has been spawned in it. */
    MKT_NODISCARD auto FindDecalPool( const World &world ) -> const DecalPool *;

}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_DECAL_COMPONENT_HH
