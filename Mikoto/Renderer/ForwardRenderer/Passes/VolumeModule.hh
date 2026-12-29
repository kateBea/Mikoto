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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_VOLUME_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_VOLUME_MODULE_HH

#include <EASTL/shared_ptr.h>
#include <EASTL/vector.h>

#include <Core/Types.hh>
#include <Material/ColorGradient.hh>
#include <Material/VolumeMaterial.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/MaterialGraphPayload.hh>

namespace mikoto::scene {
    class World;
}// namespace mikoto::scene

namespace mikoto::renderer {
    class SmokeWorld;

    /** Shared medium coefficients and analytic boundaries for both render paths. */
    struct VolumeRecord {
        core::float4x4 mWorldToLocal{ 1.0f };
        core::float4 mAbsorptionDensity{};
        core::float4 mScatteringPhase{};
        core::float4 mDimensionsHeight{};
        core::float4 mNoise{};

        core::uint4 mFlags{}; /**< sphere, density model, cast shadows, receive shadows */
        core::float4 mWindOctaves{};
        core::uint4 mGrid{};               /**< dimensions, byte offset */
        core::float4 mExtinctionMajorant{}; /**< Base RGB/density bounds; height varies per ray segment. */
        core::uint4 mMajorantGrid{};       /**< Coarse density bounds XYZ and byte offset. */

        /** Seeded procedural clouds share their rounded formation geometry with raster. */
        core::uint4 mCloudPattern{}; /**< Formation count, seed, reserved. */
        core::float4 mCloudProfile{}; /**< Form, profile depth, formation scale, variation. */
        core::float4 mCloudWeather{}; /**< Frequency, coverage/type/height variation. */
        material::ColorGradientSettings mColorGradient{};
        material::MaterialGraphBinding mGraph{};
        core::uint4 mGraphOptions{};
    };

    /** VolumeRecord::mFlags.y of smoke, whose voxels lie in the buffer of SmokeWorld; above every VolumeDensityModel. */
    inline constexpr core::u32 kVolumeSmoke{ 5 };
    inline constexpr core::u32 kVolumeWeather{ 6 };

    /** The volumes' data in the graph. */
    struct VolumeModuleInfo {
        FGBufferHandle mData{};
        FGBufferHandle mSmoke{}; /**< the voxels of all smoke; next to nothing without any */
        FGSamplerHandle mGraphSampler{};
    };

    /** Declares that a task's shaders look into the volumes ( Volume_Helpers.slang ). */
    auto ReadVolumes( FGTask &task, const FrameGraph &graph, FGPipelineStage stage ) -> FGTask &;
    /** The same at the stage where the task's kind usually reads. */
    auto ReadVolumes( FGTask &task, const FrameGraph &graph ) -> FGTask &;

    /** The scene's participating media on the graphics card, for raster and path tracing alike. */
    class VolumeModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Fog" };

        VolumeModule();

        /** Moves the world's smoke on; the first view of a frame does it for all. */
        auto PrepareWorldGraph( const scene::World *scene, core::u64 frame ) -> void;
        auto ExecuteWorldGraph( core::u64 frame ) -> void;

        auto RegisterUpload( FrameGraph &graph ) -> void;

        /** Returns true if density, shape or wind changed, which invalidates path accumulation. */
        auto Prepare( const scene::World *scene ) -> bool;

        /** Whether that was more than smoke that moved. */
        MKT_NODISCARD auto HasFogChanged() const -> bool {
            return mHasFogChanged;
        }

        /** Whether any volume that casts shadows has to be marched, because its density has no closed form. */
        MKT_NODISCARD auto HasSampledShadowCasters() const -> bool {
            return mHasSampledShadowCasters;
        }

        /** A number for which volumes there are, whatever they look like. */
        MKT_NODISCARD auto GetVolumeSet() const -> core::u64 {
            return mVolumeSet;
        }

        MKT_NODISCARD auto GetCount() const -> core::u32 {
            return mCount;
        }

        MKT_NODISCARD auto GetSmokeCount() const -> core::u32 {
            return mSmokeCount;
        }

        MKT_NODISCARD auto GetData() const -> const eastl::vector<core::ubyte> &;

    private:
        /** The buffer can be another one in every frame. */
        auto AddSmokeAddress( core::u64 address ) -> void;

        MKT_NODISCARD auto NeedsUpload() const -> bool;

    private:
        eastl::vector<core::ubyte> mData{};
        eastl::vector<VolumeRecord> mWeatherRecords{};
        eastl::vector<VolumeRecord> mSmokeRecords{};

        eastl::shared_ptr<FGSharedBufferStorage> mNoSmoke{};
        SmokeWorld *mSmoke{};

        eastl::vector<material::VolumeMaterialHandle> mMaterials{};
        MaterialGraphPayload mGraphPayload{};
        eastl::vector<material::MaterialGraphBinding> mResolvedGraphBindings{};

        eastl::vector<core::u32> mGridOffsets{};
        eastl::vector<core::uint4> mMajorantLayouts{};

        core::u64 mPayloadHash{};
        core::u64 mHash{};
        core::u64 mVolumeSet{};
        core::u64 mFogHash{};
        core::u64 mSmokeAddress{};
        core::u32 mCount{};
        core::u32 mSmokeCount{};

        bool mUploadDirty{ true };
        bool mPayloadDirty{ true };
        bool mHasSampledShadowCasters{};
        bool mHasFogChanged{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_VOLUME_MODULE_HH
