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

#ifndef MIKOTO_GRAPHICS_SMOKE_HH
#define MIKOTO_GRAPHICS_SMOKE_HH

#include <atomic>

#include <EASTL/array.h>
#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Assets/SmokeClip.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <FrameGraph/FrameGraph.hh>

#include <Graphics/Core/Obstacles.hh>
#include <Graphics/Core/WorldRenderGraph.hh>

namespace mikoto::scene {
    struct SmokeComponent;
    class World;
}// namespace mikoto::scene

namespace mikoto::graphics {

    class ComputeContext;
    class TransferContext;
    struct VolumeRecord;
    class WorldRenderState;

    // =================================================
    // Import of clips
    // =================================================

    /** How a numbered row of `.vdb` files becomes a clip. */
    struct SmokeClipImportSettings {
        filesystem::Path mSource{}; /**< any file of the row; one without a number is a clip of one frame */
        core::f32 mFramesPerSecond{ 24.0f };
        core::u32 mMaxSide{ 128 }; /**< voxels along the longest side, up to asset::kMaxSmokeSide */
        core::f32 mScale{ 1.0f }; /**< metres per unit of the files */
        bool mIsZUp{};            /**< as Blender writes them */
    };

    /** Turns `.vdb` files into a `.mktsmoke` clip next to them, on a worker. */
    class SmokeClipImport final {
    public:
        enum class State : core::u8 {
            eRunning,
            eDone,
            eFailed,
        };

        explicit SmokeClipImport( const SmokeClipImportSettings &settings );

        MKT_NODISCARD auto GetState() const -> State;
        /** From 0 to 1. */
        MKT_NODISCARD auto GetProgress() const -> core::f32;
        /** What went wrong, once it failed. */
        MKT_NODISCARD auto GetError() const -> const eastl::string &;
        MKT_NODISCARD auto GetTarget() const -> const filesystem::Path &;

        /** The files of a row in their order. */
        MKT_NODISCARD static auto FindFiles( const filesystem::Path &source ) -> eastl::vector<filesystem::Path>;

        /** Stops a running import. */
        ~SmokeClipImport();

    private:
        /** Outlives the import while its worker runs. */
        struct Progress {
            std::atomic<State> mState{ State::eRunning };
            std::atomic<core::f32> mDone{};
            std::atomic<bool> mIsCancelled{};
            eastl::string mError{};
        };

        static auto Run( const SmokeClipImportSettings &settings, const filesystem::Path &target, Progress &progress ) -> void;

    private:
        eastl::shared_ptr<Progress> mProgress{ eastl::make_shared<Progress>() };
        filesystem::Path mTarget{};
    };

    // =================================================
    // Playing them
    // =================================================

    /** Reads a smoke clip on workers, always one frame ahead of the time it is asked for. */
    class SmokeClipPlayer final {
    public:
        explicit SmokeClipPlayer( const filesystem::Path &path );

        /** What to change to get to a time in seconds; null while nothing does. Hand every result on: each builds on the one before. */
        MKT_NODISCARD auto Advance( core::f64 seconds, bool isLooping ) -> eastl::unique_ptr<asset::SmokeClipFrame>;

        /** Lets the next frame bring everything that isn't empty again. */
        auto Rewind() -> void;

        /** Null until the file is open, and if it can't be read. */
        MKT_NODISCARD auto GetHeader() const -> const asset::SmokeClipHeader *;
        MKT_NODISCARD auto HasFailed() const -> bool;
        MKT_NODISCARD auto GetPath() const -> const filesystem::Path & { return mPath; }

    private:
        /** A worker's and the main thread's by turns: whoever sees mIsBusy as its own may touch the rest. */
        struct Reading {
            std::atomic<bool> mIsBusy{};
            std::atomic<bool> mIsOpen{}; /**< from then on the header stays as it is */
            std::atomic<bool> mHasFailed{};
            eastl::optional<asset::SmokeClip> mClip{};
            eastl::unique_ptr<asset::SmokeClipFrame> mFrame{};
        };

        auto Read( core::u32 frame ) -> void;

    private:
        filesystem::Path mPath{};
        eastl::shared_ptr<Reading> mReading{ eastl::make_shared<Reading>() };
        eastl::optional<core::u32> mShown{};
        bool mIsRewinding{};
    };

    // =================================================
    // The volume
    // =================================================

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
     * One smoke on the GPU Device: a simulation, or a clip that is played. It has a graph of its own, so that others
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

    // =================================================
    // The smoke of a world
    // =================================================

    /** More of them than this in a world wait until others are gone. */
    inline constexpr core::usize kMaxSmokeVolumes{ 16 };

    /** A world's smoke: moved once a frame for all views, which read it from one buffer. */
    class SmokeWorld final : public IWorldRenderExtension {
    public:
        static constexpr char kExtensionKey{};

        /** One that can be seen. */
        struct Visible {
            core::u64 mActor{};
            const SmokeVolume *mVolume{};
        };

        explicit SmokeWorld( WorldRenderState &state );

        /** The first view of a frame moves the smoke on, the others find it done. */
        auto Prepare( const scene::World &world, core::u64 frame ) -> void;
        auto Execute( core::u64 frame ) -> void;

        auto Invalidate() -> void override;

        /** The buffer of all voxels, for the views' graphs. */
        MKT_NODISCARD auto GetVoxels() const -> const eastl::shared_ptr<FGSharedBufferStorage> &;
        MKT_NODISCARD auto GetVisible() const -> const eastl::vector<Visible> &;

        /** Null while the actor has no smoke on the GPU Device. */
        MKT_NODISCARD auto Find( core::u64 actor ) const -> const SmokeVolume *;

        ~SmokeWorld() override = default;

    private:
        struct Slot {
            core::u64 mActor{}; /**< 0: free */
            eastl::unique_ptr<SmokeVolume> mVolume{};
            core::u32 mOffset{};
            core::u32 mBytes{}; /**< 0: not in the buffer */
            bool mIsUsed{};
        };

        auto Update( const scene::World &world ) -> void;
        auto Arrange() -> void;

        MKT_NODISCARD auto FindSlot( core::u64 actor ) -> Slot *;
        /** Where so many bytes are free, or the end of all. */
        MKT_NODISCARD auto FindGap( core::u32 bytes ) const -> core::u32;

    private:
        eastl::shared_ptr<FGSharedBufferStorage> mVoxels{};
        eastl::array<Slot, kMaxSmokeVolumes> mSlots{};
        eastl::vector<Visible> mVisible{};
        core::usize mCapacity{};

        ObstacleTracker mObstacles{};

        core::u64 mFrame{ ~core::u64{} };
        core::u64 mWorldFrame{ ~core::u64{} };
        bool mHasTooMany{};
    };

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_SMOKE_HH
