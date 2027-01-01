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

#ifndef MIKOTO_GRAPHICS_PROBE_VOLUMES_HH
#define MIKOTO_GRAPHICS_PROBE_VOLUMES_HH

#include <ankerl/unordered_dense.h>

#include <glm/glm.hpp>

#include <EASTL/array.h>
#include <EASTL/deque.h>
#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Assets/TextureUploader.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Graphics/Core/WorldRenderGraph.hh>

#include <Rhi/GpuDevice.hh>
#include <Rhi/Texture.hh>

// Baked light in a box: where its probes stand, what they found, and the file and textures that keep it.
// base/ProbeVolume.slang reads the textures.

namespace mikoto::scene {
    struct ProbeVolumeComponent;
    class World;
}// namespace mikoto::scene

namespace mikoto::graphics {

    class WorldRenderState;

    // =================================================
    // Filling them
    // =================================================

    /** Probes along one side of a brick; neighbors share their outer ones. */
    inline constexpr core::u32 kProbeBrickSide{ 4 };
    inline constexpr core::u32 kProbesPerBrick{ kProbeBrickSide * kProbeBrickSide * kProbeBrickSide };
    /** How much wider bricks get from one level to the next. */
    inline constexpr core::u32 kProbeLevelScale{ 3 };
    inline constexpr core::u32 kMaxProbeLevels{ 4 };
    inline constexpr core::u32 kProbeColorCount{ 3 };

    /** The box a volume fills. */
    struct ProbeVolumeDescription {
        core::float3 mCorner{};      /**< the lowest one, in the world */
        glm::mat3 mAxes{ 1.0f };     /**< the box's own axes, one per column */
        core::float3 mSize{ 1.0f };  /**< in metres */
        core::f32 mSpacing{ 1.0f };  /**< metres between the closest probes */
        core::u32 mLevels{ 1 };

        /** From the world to metres from the corner. */
        MKT_NODISCARD auto ToLocal( const core::float3 &position ) const -> core::float3;
        MKT_NODISCARD auto ToWorld( const core::float3 &local ) const -> core::float3;
    };

    /** What shaders need to find their way in a volume. */
    struct ProbeVolumeShape {
        core::float4 mRows[3]{};
        core::float4 mSize{};
        core::float4 mBricks{};
        core::float4 mAtlasScale{};
    };

    /** A cube of probes, placed in bricks of the finest kind. */
    struct ProbeBrick {
        glm::uvec3 mCorner{};
        core::u32 mLevel{};
    };

    /** Where a volume's probes stand. */
    struct ProbeLayout {
        glm::uvec3 mFinestBricks{};
        core::f32 mBrickSize{}; /**< edge of the finest, in metres */

        eastl::vector<ProbeBrick> mBricks{};
        eastl::vector<glm::uvec3> mProbes{};      /**< each place once, in steps of the closest spacing */
        eastl::vector<core::u32> mProbeSteps{};   /**< to the next probe of its own brick, in the same steps */
        eastl::vector<core::u32> mBrickProbes{};  /**< kProbesPerBrick indices per brick */

        MKT_NODISCARD auto GetPosition( core::usize probe ) const -> core::float3;
    };

    /** Puts small bricks where things are, and wide ones elsewhere. */
    class ProbeLayoutBuilder final {
    public:
        explicit ProbeLayoutBuilder( const ProbeVolumeDescription &description );

        /** Something is there. Corners in metres from the volume's own. */
        auto AddTriangle( const core::float3 &a, const core::float3 &b, const core::float3 &c ) -> void;

        MKT_NODISCARD auto Build() const -> ProbeLayout;

    private:
        MKT_NODISCARD auto IsOccupied( glm::uvec3 corner, core::u32 width ) const -> bool;
        auto AddBricks( glm::uvec3 corner, core::u32 level, core::u32 smallest, eastl::vector<ProbeBrick> &bricks ) const -> void;

    private:
        core::u32 mLevels{ 1 };
        glm::uvec3 mBricks{};
        core::f32 mBrickSize{};
        eastl::vector<bool> mOccupied{};
    };

    /** What the rays of one probe add up to. Mirrored by ProbeBake_Comp.slang. */
    struct ProbeBakeSum {
        core::float4 mColors[kProbeColorCount]{}; /**< light, and light times direction */
        core::float4 mSky{};
        core::float4 mCounts{};                  /**< rays that left from outside of walls, and all */
    };

    /** A volume's light as it is kept. */
    struct BakedProbeVolume {
        glm::uvec3 mFinestBricks{};
        core::f32 mBrickSize{};
        glm::uvec3 mAtlasBricks{};

        eastl::vector<core::ubyte> mIndex{};                              /**< RGBA8 per finest brick */
        eastl::array<eastl::vector<core::u16>, kProbeColorCount> mColors{}; /**< RGBA16F per probe of the atlas */
        eastl::vector<core::u32> mSky{};                                  /**< RGBA8 signed */
        eastl::vector<core::ubyte> mValidity{};

        MKT_NODISCARD auto GetShape( const ProbeVolumeDescription &description, core::f32 blendDistance ) const -> ProbeVolumeShape;
    };

    /** Probes inside of walls take over what their neighbors found. Slow, for a worker. */
    MKT_NODISCARD auto MakeProbeVolume( const ProbeLayout &layout, eastl::span<const ProbeBakeSum> sums ) -> BakedProbeVolume;

    /** The file a bake writes, and the settings it stands for. */
    struct ProbeVolumeFile {
        filesystem::Path mPath{};
        eastl::string mStamp{};
    };

    /** @return Whether the file was written; failures are logged. */
    auto WriteProbeVolume( const ProbeVolumeFile &file, const BakedProbeVolume &volume ) -> bool;

    /** Empty without a file, or with one of other settings. */
    MKT_NODISCARD auto ReadProbeVolume( const ProbeVolumeFile &file ) -> eastl::optional<BakedProbeVolume>;

    /** The textures shaders read. */
    struct ProbeVolumeTextures {
        eastl::array<rhi::TextureHandle, kProbeColorCount> mColors{};
        rhi::TextureHandle mSky{};
        rhi::TextureHandle mValidity{};
        rhi::TextureHandle mIndex{};
    };

    /** @param uploads Takes the texels; submitting them is the caller's. */
    MKT_NODISCARD auto CreateProbeVolumeTextures( rhi::IGpuDevice &device, asset::TextureUploader &uploads, const BakedProbeVolume &volume ) -> ProbeVolumeTextures;

    // =================================================
    // The volumes of a world
    // =================================================

    /** Where a volume's light comes from. */
    enum class ProbeVolumeState : core::u8 {
        eMissing,  /**< never baked: the sky lights what is in it */
        eOutOfDate, /**< baked for another place or size, and not used */
        eBaking,
        eSaved,
    };

    /** What a bake needs to know. */
    struct ProbeVolumeBakeRequest {
        core::u64 mVolume{}; /**< the actor's ID */
        ProbeVolumeDescription mDescription{};
        ProbeVolumeFile mFile{};
        ProbeLayout mLayout{};
    };

    /** A bake under way ( RayTracingModule traces it ). */
    struct ProbeVolumeBake {
        ProbeVolumeBakeRequest mRequest{};
        eastl::vector<core::float4> mPositions{}; /**< in the world */
        core::u32 mNextProbe{};
        core::u32 mRays{}; /**< each probe before mNextProbe has sent more than this */
        const void *mTracer{}; /**< the one view that traces it */

        /** From 0 to 1. */
        MKT_NODISCARD auto GetProgress() const -> core::f32;
        MKT_NODISCARD auto IsTraced() const -> bool;
    };

    /** Rays each probe sends out, and how many of them in one frame. */
    inline constexpr core::u32 kProbeRays{ 512 };
    inline constexpr core::u32 kProbeRaysPerFrame{ 8 };

    /**
     * A world's baked light: the textures of its volumes, shared by every view, and the bakes that make them.
     * Used on the main thread only. One bake runs at a time; the view that traces it hands over what it found,
     * and a worker writes the file.
     */
    class ProbeVolumeWorld final : public IWorldRenderExtension {
    public:
        static constexpr char kExtensionKey{};

        /** A baked volume, ready for shading. */
        struct Volume {
            BakedProbeVolume mBaked{}; /**< without its texels */
            ProbeVolumeTextures mTextures{};
            asset::UploadPoint mUpload{};
        };

        explicit ProbeVolumeWorld( WorldRenderState &state );

        /** @return False without a file, or when it was baked with other settings. */
        auto Load( core::u64 volume, const ProbeVolumeFile &file ) -> bool;

        /** Queues a bake. */
        auto Bake( ProbeVolumeBakeRequest request ) -> void;
        /** What every probe of the bake under way found. */
        auto FinishBake( eastl::span<const ProbeBakeSum> sums ) -> void;

        auto SetState( core::u64 volume, ProbeVolumeState state ) -> void;

        /** Forgets volumes that are not among these. */
        auto Retain( eastl::span<const core::u64> volumes ) -> void;

        /** The bake under way, or null. */
        MKT_NODISCARD auto GetBake() -> ProbeVolumeBake *;
        MKT_NODISCARD auto GetState( core::u64 volume ) const -> ProbeVolumeState;
        /** Null while a volume has no light, or its textures are still on their way: fog reads them on the compute queue. */
        MKT_NODISCARD auto Find( core::u64 volume ) const -> const Volume *;

        ~ProbeVolumeWorld() override = default;

    private:
        auto Publish( core::u64 volume, BakedProbeVolume baked ) -> void;

    private:
        ankerl::unordered_dense::map<core::u64, Volume> mVolumes{};
        ankerl::unordered_dense::map<core::u64, ProbeVolumeState> mStates{};
        eastl::deque<ProbeVolumeBake> mBakes{};

        /** Workers ask it whether this is still there. */
        eastl::shared_ptr<bool> mAlive{ eastl::make_shared<bool>( true ) };
    };

    // =================================================
    // What they see
    // =================================================

    /** A volume with light, where its actor is now. */
    struct PlacedProbeVolume {
        ProbeVolumeShape mShape{};
        ProbeVolumeTextures mTextures{};
        core::float3 mCenter{};
        core::f32 mCubicMeters{};
    };

    MKT_NODISCARD auto GetProbeVolumeDescription( const scene::ProbeVolumeComponent &volume, const core::float4x4 &transform ) -> ProbeVolumeDescription;

    /** Every baked volume of a world. The smallest first: a room inside of a house goes before the house. */
    MKT_NODISCARD auto GetProbeVolumes( const scene::World &world ) -> eastl::vector<PlacedProbeVolume>;

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_PROBE_VOLUMES_HH
