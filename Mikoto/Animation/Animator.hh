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

#ifndef MIKOTO_ANIMATION_ANIMATOR_HH
#define MIKOTO_ANIMATION_ANIMATOR_HH

#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <ozz/base/containers/vector.h>
#include <ozz/base/maths/simd_math.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Assets/AssetAnimation.hh>
#include <Assets/AssetModel.hh>

#include <Filesystem/Path.hh>

#include <Animation/AnimationGraphInstance.hh>
#include <Animation/AnimationNodes.hh>
#include <Animation/ClipPlayer.hh>
#include <Animation/JointConstraints.hh>
#include <Animation/Pose.hh>
#include <Animation/RigInstance.hh>
#include <Animation/SkinnedAnimation.hh>

namespace mikoto::animation {

    /** A clip at a time, over whatever else the character plays. */
    struct ClipLayer {
        eastl::string mClip{};
        /** Set: a clip from a file of its own, instead of the character's clip of the name. */
        core::Ref<asset::Animation> mAsset{};
        core::f32 mSeconds{};
        core::f32 mWeight{ 1.0f };
        bool mLoops{};

        auto operator==( const ClipLayer & ) const -> bool = default;
    };

    /** How much work a character is worth: a far one moves in larger steps and leaves its rig alone. */
    struct AnimationDetail {
        /** It is animated every this many frames. */
        core::u32 mInterval{ 1 };
        /** Which of them, so far characters take turns. */
        core::u32 mTurn{};
        bool mSolvesRig{ true };
    };

    /** Animates one character. It plays a clip or a graph, then its rig and what scripts ask of single
     * joints change the pose; physics may take over last. A model may have several armatures, such as a
     * cape's beside the body's; they play together, and the rig is the first one's. */
    class Animator {
    public:
        explicit Animator( asset::ModelHandle handle );

        /** Looks whether the graph, the rig or the clips' settings were edited. Main thread. */
        auto FollowAssets() -> void;

        auto Update( core::f32 deltaTime ) -> void;

        /** Makes the pose again without moving on in time: from the clips, then the rig. */
        auto EvaluatePose() -> void;

        auto SetSuspended( bool suspended ) -> void;
        auto SetDetail( const AnimationDetail &detail ) -> void;

        // Clips

        /** Lays clips over the pose, each over the one before, until others or none are given. They stand
         * where they are told to; a sequence moves them on. */
        auto SetClipLayers( eastl::span<const ClipLayer> layers ) -> void;
        /** Seconds from one clip to another when nothing else says so. */
        auto SetTransitionDuration( core::f32 seconds ) -> void;
        auto SetAnimationTime( core::f32 seconds ) -> void;
        /** Chooses a clip without playing it. */
        auto SetCurrentAnimation( eastl::string_view name ) -> void;
        /** Plays a clip asset, if it fits. */
        auto SetAnimation( core::Ref<asset::Animation> animation, asset::AssetRef<asset::Animation> reference = {} ) -> void;

        /** Remembers a clip asset that can't be played here, so that a scene that is saved again still has it. */
        auto KeepAnimationReference( asset::AssetRef<asset::Animation> reference ) -> void;

        /** Fades over to a clip. Names that don't exist are logged. */
        auto PlayAnimation( eastl::string_view name ) -> void;

        /** Plays from the start: the graph if it has one, or else the chosen clip. */
        auto PlayCurrentAnimation() -> void;

        /** Stops without a fade; the character goes back to its rest pose. */
        auto StopCurrentAnimation() -> void;

        /** Graph and rig */
        auto SetGraph( const filesystem::Path &path ) -> void;
        /** None gives it the rig that belongs to its model. */
        auto SetRig( const filesystem::Path &path ) -> void;

        /** Ragdoll */
        auto CopyAnimationPose( eastl::vector<core::float4x4> &matrices, core::u32 armature = 0 ) const -> void;

        /** Blends the pose with one made by physics, joint by joint: a weight of 1 takes the physics. */
        auto PublishPhysicsPose( eastl::span<const core::float4x4> matrices, eastl::span<const core::f32> weights, core::u32 armature = 0 ) -> void;

        /** The number of the event scripts are being told of. */
        auto SetEventValue( core::f32 value ) -> void;
        MKT_NODISCARD auto GetEventValue() const -> core::f32;

        /** What the clips called out since they were last asked. */
        MKT_NODISCARD auto TakeEvents() -> eastl::vector<AnimationEvent>;

        /** False when it has no clip of the name. */
        MKT_NODISCARD auto CrossFadeAnimation( eastl::string_view name, core::f32 seconds ) -> bool;
        /** Plays a clip once, then hands over to the graph, or stays at the clip's end without one. */
        MKT_NODISCARD auto PlayOnce( eastl::string_view name, core::f32 seconds ) -> bool;
        /** The joints of the first armature as a clip begins; empty when it has no clip of the name. */
        MKT_NODISCARD auto GetFirstPose( eastl::string_view name ) -> eastl::vector<core::float4x4>;
        /** How a clip that moves its character has moved it after @p seconds; at rest for another. */
        MKT_NODISCARD auto GetRootStep( eastl::string_view name, core::f32 seconds, bool loops ) -> RootStep;

        /** Hands over to the graph, from a clip that played instead; false without one. */
        MKT_NODISCARD auto PlayGraph( core::f32 seconds ) -> bool;

        MKT_NODISCARD auto IsPlaying() const -> bool;
        MKT_NODISCARD auto IsSuspended() const -> bool;
        MKT_NODISCARD auto GetModel() const -> asset::ModelHandle;

        MKT_NODISCARD auto GetCurrentAnimation() const -> const SkinnedAnimation *;
        MKT_NODISCARD auto GetAnimationList() const -> const asset::AnimationList &;
        MKT_NODISCARD auto GetAnimationTime() const -> core::f32;
        MKT_NODISCARD auto GetAnimationAsset() const -> core::Ref<asset::Animation>;
        MKT_NODISCARD auto GetAnimationReference() const -> const asset::AssetRef<asset::Animation> &;
        MKT_NODISCARD auto GetTransitionDuration() const -> core::f32;

        /** The graph as it runs here; null without one. */
        MKT_NODISCARD auto GetGraph() -> AnimationGraphInstance *;
        MKT_NODISCARD auto GetGraph() const -> const AnimationGraphInstance *;
        MKT_NODISCARD auto GetGraphPath() const -> const filesystem::Path &;
        MKT_NODISCARD auto IsGraphPlaying() const -> bool;

        /** Null for a model without a skeleton. */
        MKT_NODISCARD auto GetRig() -> RigInstance *;
        MKT_NODISCARD auto GetRig() const -> const RigInstance *;
        MKT_NODISCARD auto GetRigPath() const -> const filesystem::Path &;

        /** What the clips had to say in the last update: events, curves, and how the root moved. */
        MKT_NODISCARD auto GetOutput() const -> const AnimationOutput &;

        MKT_NODISCARD auto GetConstraints( core::u32 armature = 0 ) -> JointConstraints &;

        /** The final pose: each joint in the model's space. */
        MKT_NODISCARD auto GetJointModelMatrices( core::u32 armature = 0 ) const -> const eastl::vector<core::float4x4> &;
        /** The pose before scripts' constraints. */
        MKT_NODISCARD auto GetUnconstrainedJointModelMatrices( core::u32 armature = 0 ) const -> const eastl::vector<core::float4x4> &;
        MKT_NODISCARD auto GetPoseRevision( core::u32 armature = 0 ) const -> core::u64;
        MKT_NODISCARD auto FindJoint( eastl::string_view name, core::u32 armature = 0 ) const -> core::i32;

    private:
        // [Internal types]
        struct ArmaturePose {
            /** What the clips or the graph make. */
            Pose mLocals{};
            /** With the rig and the constraints. */
            Pose mSolved{};
            ozz::vector<ozz::math::Float4x4> mModels{};

            // Results: with constraints, and before them.
            eastl::vector<core::float4x4> mFinalMatrices{};
            eastl::vector<core::float4x4> mUnconstrainedMatrices{};

            JointConstraints mConstraints{};
            core::u64 mRevision{};
        };

        struct Layer {
            ClipLayer mSettings{};
            eastl::unique_ptr<ClipPlayer> mPlayer{};
        };

    private:
        // [Internal usage]
        auto MakeRig() -> void;
        auto MakeClips() -> void;
        auto MakeGraph() -> void;

        /** Has the next pose blend from the present one. */
        auto LeavePose( core::f32 seconds ) -> void;
        auto Play( const CharacterClip *clip, core::f32 seconds, bool loop ) -> void;
        auto Advance( core::f32 seconds ) -> void;
        auto Evaluate( core::f32 seconds ) -> void;
        auto EvaluateArmature( core::u32 armature, core::f32 seconds, const RigInstance::WeightReader &weights ) -> void;
        auto FinishArmature( core::u32 armature ) -> void;

        MKT_NODISCARD auto IsHeld() const -> bool;

    private:
        asset::ModelHandle mModel{};
        eastl::vector<ArmaturePose> mPoses{};

        filesystem::Path mRigPath{};
        eastl::unique_ptr<RigInstance> mRig{};

        // The clip it plays, the one it leaves, and the way from one to the other.
        eastl::shared_ptr<CharacterClips> mClips{};
        eastl::unique_ptr<ClipPlayer> mPlayer{};
        eastl::unique_ptr<ClipPlayer> mPrevious{};
        PoseFade mFade{};
        eastl::vector<Layer> mLayers{};
        core::f32 mTransitionDuration{ 0.2f };
        /** The clip plays once, and the graph takes over at its end. */
        bool mPlaysOnce{};
        core::Ref<asset::Animation> mAnimation{};
        asset::AssetRef<asset::Animation> mAnimationReference{};

        filesystem::Path mGraphPath{};
        eastl::unique_ptr<AnimationGraphInstance> mGraph{};
        bool mUsesGraph{};

        AnimationOutput mOutput{};
        core::f32 mEventValue{};
        core::u64 mAssetRevision{};

        AnimationDetail mDetail{};
        core::u32 mFrame{};
        core::f32 mPending{};

        bool mIsPlaying{};
        bool mIsSuspended{};
        /** Something changed the pose last time, so it has to be made again without it. */
        bool mWasHeld{};
        bool mWasLayered{};
    };
}// namespace mikoto::animation

#endif// MIKOTO_ANIMATION_ANIMATOR_HH
