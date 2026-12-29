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


#ifndef MIKOTO_RENDERER_SMOKE_SMOKE_VOLUME_HH
#define MIKOTO_RENDERER_SMOKE_SMOKE_VOLUME_HH

#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/Obstacles.hh>
#include <Renderer/Core/WorldRenderGraph.hh>
#include <Renderer/Smoke/SmokeClipPlayer.hh>

namespace mikoto::scene {
    struct SmokeComponent;
}

namespace mikoto::renderer {

    class ComputeContext;
    class TransferContext;
    struct VolumeRecord;

    inline constexpr core::u32 kMaxSmokeColliders{ 32 };

    /** SmokeSimulationFrame in base/SmokeSimulation.slang. */
    struct SmokeSimulationFrame {
        core::uint4 mBricks{};
        core::float4 mStep{};
        core::float4 mForces{};
        core::float4 mWind{};
        core::float4 mUp{};
        core::float4 mHeat{};
        core::uint4 mCounts{};
    };

    struct SmokeSourceRecord {
        core::float4 mPlace{};
        core::float4 mVelocity{};
        core::float4 mHeat{};
    };

    struct SmokeColliderRecord {
        core::float4x4 mToShape{ 1.0f };
        core::float4 mShape{};
        core::float4 mVelocity{};
    };

    /** What moves a smoke this frame. */
    struct SmokeInputs {
        core::float4x4 mTransform{ 1.0f };
        core::float3 mWind{};
        eastl::optional<core::float3> mToSun{};
        core::f32 mDelta{}; /**< seconds */
        eastl::span<const Obstacle> mObstacles{};
    };

    /**
     * One smoke on the graphics card: a simulation, or a clip that is played. It has a graph of its own, so that others
     * don't start over when one comes or goes, and puts its voxels where every view reads them: in a part of the
     * buffer of SmokeWorld ( base/SmokeVoxels.slang ).
     */
    class SmokeVolume final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Smoke" };

        /** @param voxels The buffer of all smokes. */
        explicit SmokeVolume( eastl::shared_ptr<FGSharedBufferStorage> voxels );

        /** Takes over what the component says. Afterwards GetBytes tells how much room it needs. */
        auto Update( const scene::SmokeComponent &smoke, const SmokeInputs &inputs ) -> void;

        /** Forgets whose it was, for another actor. */
        auto Clear() -> void;

        /** Where its part begins. What was there is gone if it moved, or if the buffer is a new one. */
        auto Place( core::u32 offset, bool isMoved ) -> void;

        /** @param bytes What the buffer has to hold. */
        auto Prepare( core::u64 frame, core::usize bytes ) -> void;
        auto Execute( core::u64 frame ) -> void;

        /** 0 while there is nothing to show yet. */
        MKT_NODISCARD auto GetBytes() const -> core::u32;
        MKT_NODISCARD auto GetBricks() const -> const core::uint3 & { return mBricks; }
        MKT_NODISCARD auto GetVoxelSize() const -> core::f32 { return mVoxelSize; }

        /** For whoever looks at it, without the buffer's address. */
        MKT_NODISCARD auto MakeRecord() const -> VolumeRecord;

        /** Null unless it plays a clip. */
        MKT_NODISCARD auto GetClip() const -> const SmokeClipPlayer *;

    private:
        struct Resources;

        auto UpdateLayout( const scene::SmokeComponent &smoke ) -> void;
        auto UpdateSimulation( const scene::SmokeComponent &smoke, const SmokeInputs &inputs ) -> void;

        auto Register( FrameGraph &graph ) -> void;
        auto RegisterSimulation( FrameGraph &graph ) -> void;
        auto RegisterShadow( FrameGraph &graph ) -> void;
        auto Upload( TransferContext &context, const Resources &resources ) -> void;

        MKT_NODISCARD auto IsSimulated() const -> bool;
        MKT_NODISCARD auto GetMaximaOffset() const -> core::u32;
        MKT_NODISCARD auto GetShadowOffset() const -> core::u32;

    private:
        eastl::shared_ptr<FGSharedBufferStorage> mVoxels{};
        WorldRenderGraph mGraph{ "Smoke" };
        core::usize mBufferBytes{};

        // Its shape.
        eastl::unique_ptr<SmokeClipPlayer> mClip{};
        core::uint3 mBricks{ 0 };
        core::f32 mVoxelSize{}; /**< metres, without the actor's scale */
        core::u32 mOffset{};

        // Its look.
        core::float4x4 mBox{ 1.0f }; /**< from the box, -0.5 to 0.5 along each side, to the world */
        core::f32 mScale{ 1.0f };
        core::float4 mColor{}; /**< w: density */
        core::float4 mLight{}; /**< anisotropy, fire, casts and receives shadows */
        core::u32 mRevision{}; /**< of its voxels */

        // What this frame does.
        SmokeSimulationFrame mFrame{};
        eastl::vector<SmokeSourceRecord> mSources{};
        eastl::vector<SmokeColliderRecord> mColliders{};
        eastl::unique_ptr<asset::SmokeClipFrame> mClipFrame{};
        core::float3 mToSun{};
        core::float3 mLitToSun{}; /**< what the shadows were made for */
        core::u32 mIterations{};
        core::u32 mRestarts{};
        core::f64 mTime{};

        bool mIsReset{};     /**< starts from nothing */
        bool mIsMoved{};     /**< its part of the buffer holds anything */
        bool mIsStepping{};
        bool mIsShadowDue{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_SMOKE_SMOKE_VOLUME_HH
