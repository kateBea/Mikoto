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

#ifndef MIKOTO_ANIMATION_ANIMATION_NODES_HH
#define MIKOTO_ANIMATION_ANIMATION_NODES_HH

// The nodes of an animation graph as one character runs them.

#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Animation/AnimationGraph.hh>
#include <Animation/ClipPlayer.hh>
#include <Animation/Pose.hh>
#include <Animation/RigInstance.hh>

namespace mikoto::animation {

    class AnimationGraphInstance;

    /** Goes from one pose to the next over a time. Begun again before it is over, it goes on from the
     * mixed pose it had reached. */
    class PoseFade final {
    public:
        /** @p frozen when what is left behind doesn't play on; then the last remembered pose is. */
        auto Begin( core::f32 seconds, bool frozen ) -> void;
        auto Stop() -> void;
        auto Advance( core::f32 seconds ) -> void;

        /** Mixes the frozen pose or @p from into @p pose and remembers the result. */
        auto Apply( core::u32 armature, ConstPoseView from, PoseView pose ) -> void;
        /** Remembers @p pose, so the next fade can leave from it. */
        auto Remember( core::u32 armature, ConstPoseView pose ) -> void;

        MKT_NODISCARD auto IsActive() const -> bool;
        MKT_NODISCARD auto IsFrozen() const -> bool;
        /** How far it is, from 0 to 1. */
        MKT_NODISCARD auto GetWeight() const -> core::f32;

    private:
        core::f32 mElapsed{};
        core::f32 mDuration{};
        bool mFrozen{};
        /** By armature: the pose left behind, and the last mixed one. */
        eastl::vector<Pose> mFrom{};
        eastl::vector<Pose> mLast{};
    };

    /** What a node needs of the character while it makes a pose. */
    struct PoseContext {
        const Skeleton &mSkeleton;
        core::u32 mArmature{};
        core::f32 mSeconds{};
        /** The rig, for the first armature. */
        RigInstance *mRig{};
        const RigInstance::WeightReader &mWeights;
        PosePool &mPool;
    };

    /** A node: it moves on in time, then makes a pose for each armature. */
    class IAnimationNode {
    public:
        /** Starts over. */
        virtual auto Restart() -> void = 0;
        /** Goes on from where @p previous, the same node before the graph was edited, is. */
        virtual auto Continue( const IAnimationNode &previous ) -> void = 0;

        virtual auto Update( AnimationGraphInstance &graph, const AnimationStep &step ) -> void = 0;
        virtual auto Evaluate( const PoseContext &context, PoseView output ) -> void = 0;

        /** How often it has played through; 0 for one without a length. */
        MKT_NODISCARD virtual auto GetProgress() const -> core::f32 = 0;
        /** Seconds it takes to play through. */
        MKT_NODISCARD virtual auto GetDuration() const -> core::f32 = 0;
        /** How much of a pose it has, from 0 to 1. A state machine in a state without a pose has none, so
         * what it lies over shows. */
        MKT_NODISCARD virtual auto GetPresence() const -> core::f32 = 0;

        virtual ~IAnimationNode() = default;
    };

    using AnimationNodeHandle = eastl::unique_ptr<IAnimationNode>;

    /** What a state machine is doing. */
    struct MachineStatus {
        GraphID mMachine{};
        GraphID mState{};
        /** The state it comes from, while it does. */
        GraphID mPrevious{};
        GraphID mTransition{};
        core::f32 mWeight{ 1.0f };
        core::f32 mSeconds{};
        core::f32 mProgress{};
    };

    /** The node @p settings describes, with everything that feeds it. */
    MKT_NODISCARD auto CreateAnimationNode( AnimationGraphInstance &instance, const PoseGraph &graph, GraphID node ) -> AnimationNodeHandle;
}// namespace mikoto::animation

#endif// MIKOTO_ANIMATION_ANIMATION_NODES_HH
