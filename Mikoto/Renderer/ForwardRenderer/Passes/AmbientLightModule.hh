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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_AMBIENT_LIGHT_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_AMBIENT_LIGHT_MODULE_HH

#include <EASTL/array.h>
#include <EASTL/vector.h>

#include <glm/vec3.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/ProbeVolumes/ProbeVolumeBake.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}

namespace mikoto::renderer {

    // Mirrored by base/AmbientLight.slang.
    inline constexpr core::u32 kAmbientCascadeCount{ 4 };
    inline constexpr core::u32 kAmbientCells{ 32 };
    /** Three for the colors, one for how much of a cell is outside of walls. */
    inline constexpr core::u32 kAmbientTextureCount{ 4 };

    /** One box of the live volume. */
    struct AmbientCascade {
        glm::ivec3 mOrigin{}; /**< its first cell, counted from the world's origin */
        core::f32 mCellSize{};
        glm::ivec3 mPreviousOrigin{};
        core::u32 mIsFilled{};

        core::uint4 mTextures{};
        core::uint4 mImages{};
    };

    /** A box of baked light. */
    struct ProbeVolumeRecord {
        ProbeVolumeShape mShape{};
        core::uint4 mColors{}; /**< textures: red, green, blue, the sky's share */
        core::u32 mValidity{};
        core::u32 mIndex{};
        core::uint2 mPadding{};
    };

    /** A place that the sky reaches less than the open. */
    struct SkyShelter {
        eastl::array<core::float4, 3> mToLocal{}; /**< rows, from the world to a box or ball whose sides are one away from its middle */

        core::float3 mHalfExtents{ 1.0f }; /**< meters */
        core::f32 mFade{};                 /**< meters over which it begins */
        core::f32 mReach{};                /**< meters it reaches past its sides */
        core::f32 mVisibility{ 1.0f };     /**< the part of the sky's light that comes in */
        core::u32 mIsBall{};
        core::u32 mPadding{};
    };

    /** The light around every point of a view, as shaders read it. */
    struct AmbientLightFrame {
        eastl::array<AmbientCascade, kAmbientCascadeCount> mCascades{};

        core::u64 mProbeVolumes{};
        core::u32 mProbeVolumeCount{};
        core::u32 mCascadeCount{};

        core::u32 mSampler{};
        core::u32 mAtlasSampler{};
        core::u32 mUpdatedCascade{};
        core::u32 mFrameIndex{};

        core::u64 mShelters{};
        core::u32 mShelterCount{};
        core::u32 mPadding{};
    };

    class AmbientLightModule;

    /** The volume's place in the graph. */
    struct AmbientLightInfo {
        AmbientLightModule *mModule{};

        FGBufferHandle mFrame{};  /**< AmbientLightFrame; CameraData::mAmbientLight points at it */
        FGBufferHandle mVolumes{}; /**< ProbeVolumeRecord per volume */
        FGBufferHandle mShelters{}; /**< SkyShelter per room */

        /** By cascade, then kAmbientTextureCount each. Invalid without a live volume. */
        eastl::array<FGTextureHandle, kAmbientCascadeCount * kAmbientTextureCount> mTextures{};
    };

    /** Declares that a task shades with the light around its points: it then runs after the volume's update. */
    auto ReadAmbientLight( FGTask &task, const FrameGraph &graph ) -> FGTask &;

    /**
     * The light that reaches a point from all around it, for whatever finds none by itself: glass, particles,
     * hair, water, fog, and with fast quality every surface. Boxes of cells around the camera are filled by
     * rays ( RayTracingModule::RegisterAmbientVolumePass ); baked probe volumes answer beyond them, or alone
     * where nothing traces rays. base/AmbientLight.slang reads both.
     */
    class AmbientLightModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Indirect light" };

        auto SetView( const scene::World *world, const scene::Camera *camera ) -> void;

        /**
         * The textures and this frame's record. Before the camera, which hands the record to shading.
         * @param isLive whether rays fill the boxes around the camera.
         */
        auto RegisterResources( FrameGraph &graph, bool isLive ) -> void;

        /** The rays of this frame's box are recorded. */
        auto FinishUpdate() -> void;

        /** Whether this frame has a box to fill. */
        MKT_NODISCARD auto HasUpdate() const -> bool;

    private:
        auto Upload( TransferContext &context, const AmbientLightInfo &info ) -> void;
        auto UploadShelters( TransferContext &context, const AmbientLightInfo &info ) -> void;
        auto UploadProbeVolumes( TransferContext &context, const AmbientLightInfo &info ) -> void;
        auto MoveCascade( core::float3 eye ) -> void;

    private:
        const scene::World *mWorld{};
        const scene::Camera *mCamera{};

        bool mIsLive{};
        AmbientLightFrame mFrame{};
        const scene::World *mFilledWorld{};
        bool mIsUpdateMissing{}; /**< a box has moved, and its rays are not recorded yet */

        FGSamplerHandle mSampler{};
        FGSamplerHandle mAtlasSampler{};
    };
}

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_AMBIENT_LIGHT_MODULE_HH
