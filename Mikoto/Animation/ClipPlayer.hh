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

#ifndef MIKOTO_ANIMATION_CLIP_PLAYER_HH
#define MIKOTO_ANIMATION_CLIP_PLAYER_HH

#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <ozz/animation/runtime/sampling_job.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Assets/AssetAnimation.hh>
#include <Assets/AssetModel.hh>

#include <Animation/AnimationRig.hh>
#include <Animation/ClipSettings.hh>
#include <Animation/Pose.hh>
#include <Animation/Retargeter.hh>
#include <Animation/SkinnedAnimation.hh>

namespace mikoto::animation {

    /** How a character moved, relative to where it stood and faced before. */
    struct RootStep {
        core::float3 mMove{};
        /** To the left, in radians. */
        core::f32 mTurn{};
    };

    /** The path a clip carries its character along, taken out of the pose. */
    class RootPath final {
    public:
        explicit RootPath( const SkinnedAnimation &clip, const Skeleton &skeleton, core::i32 joint, bool turns );

        /** Puts the joint of @p pose, sampled at @p time, back over its start. */
        auto Remove( PoseView pose, core::f32 time ) const -> void;

        /** The way from one time of the clip to another, as the character faces at the first. */
        MKT_NODISCARD auto GetStep( core::f32 from, core::f32 to ) const -> RootStep;

    private:
        // [Internal types]
        struct Place {
            core::float3 mPosition{};
            core::f32 mTurn{};
        };

    private:
        // [Internal usage]
        MKT_NODISCARD auto Sample( core::f32 time ) const -> Place;
        /** Where @p pose has the joint's parent, in the model's space. */
        MKT_NODISCARD auto GetParent( ConstPoseView pose ) const -> JointTransform;

    private:
        core::i32 mJoint{ kInvalidJointID };
        /** The joints above it, topmost first: a clip may move any of them. */
        eastl::vector<core::i32> mAbove{};
        core::f32 mDuration{};
        eastl::vector<Place> mPlaces{};
    };

    /** One clip as a character plays it: on each of its armatures, straight from its own model or handed
     * over from another character. */
    struct CharacterClip {
        /** The clip on one armature. The retargeter is null when the clip was made for this skeleton. */
        struct Track {
            const SkinnedAnimation *mClip{};
            const Skeleton *mSkeleton{};
            const Retargeter *mRetargeter{};
        };

        eastl::string mName{};
        core::f32 mDuration{};
        ClipSettings mSettings{};
        /** Of a clip with a file of its own, which it reads from. */
        core::Ref<asset::Animation> mAsset{};
        /** By armature; one the clip has nothing for rests. */
        eastl::vector<Track> mTracks{};
        eastl::unique_ptr<RootPath> mRootPath{};
        /** What the path is scaled by for this character. */
        core::f32 mRootScale{ 1.0f };
    };

    /** Finds clips by name: the character's own first, then those of the model its graph was made with. */
    class CharacterClips final : public core::INonCopyable {
    public:
        explicit CharacterClips( asset::ModelHandle model, asset::ModelHandle library, eastl::shared_ptr<const AnimationRig> rig );

        /** Whether the settings it was made with are still those of the two models. */
        MKT_NODISCARD auto IsCurrent() const -> bool;

        /** Null when neither has a clip of the name. It stays where it is while this lives. */
        MKT_NODISCARD auto Find( eastl::string_view name ) -> const CharacterClip *;
        /** A clip asset, for the armatures it fits. */
        MKT_NODISCARD auto Add( const core::Ref<asset::Animation> &animation ) -> const CharacterClip *;

    private:
        // [Internal usage]
        auto Finish( CharacterClip &clip ) -> void;

    private:
        asset::ModelHandle mModel{};
        asset::ModelHandle mLibrary{};
        eastl::shared_ptr<const AnimationRig> mRig{};
        eastl::shared_ptr<const ClipSettingsFile> mSettings{};
        eastl::shared_ptr<const ClipSettingsFile> mLibrarySettings{};
        eastl::unique_ptr<Retargeter> mRetargeter{};
        ankerl::unordered_dense::map<eastl::string, eastl::unique_ptr<CharacterClip>> mClips{};
    };

    /** Something a clip had to say while it played. */
    struct AnimationEvent {
        eastl::string mName{};
        eastl::string mClip{};
        core::f32 mValue{};
    };

    /** What an update gathers from every clip that plays. */
    struct AnimationOutput {
        RootStep mRoot{};
        eastl::vector<AnimationEvent> mEvents{};
        ankerl::unordered_dense::map<eastl::string, core::f32> mCurves{};

        auto Clear() -> void;
    };

    /** How much time passes for a clip and how much it counts. */
    struct AnimationStep {
        core::f32 mSeconds{};
        core::f32 mWeight{ 1.0f };
        /** Only the clip that counts most speaks, so two walks mixed make one footstep. */
        bool mSpeaks{ true };
    };

    /** Plays one clip. */
    class ClipPlayer final : public core::INonCopyable {
    public:
        explicit ClipPlayer( const CharacterClip *clip, bool loop );

        /** Goes on by @p loops, a share of the clip that may be over one. */
        auto Advance( core::f32 loops, const AnimationStep &step, AnimationOutput &output ) -> void;
        auto SetProgress( core::f32 loops ) -> void;

        /** Adds what the curves of the clip say at this time, by @p weight. Advance does so by itself. */
        auto AddCurves( core::f32 weight, AnimationOutput &output ) const -> void;
        /** Blends from the curves that are there to those of the clip; the ones it doesn't have stay. */
        auto BlendCurves( core::f32 weight, AnimationOutput &output ) const -> void;

        auto Sample( core::u32 armature, PoseView output ) -> void;

        MKT_NODISCARD auto GetClip() const -> const CharacterClip *;
        MKT_NODISCARD auto GetDuration() const -> core::f32;
        /** How often it has played; 1.5 is halfway through the second time. */
        MKT_NODISCARD auto GetProgress() const -> core::f32;
        MKT_NODISCARD auto GetTime() const -> core::f32;

    private:
        // [Internal usage]
        /** Calls @p visit with the name and the value of each curve, those of the model file first. */
        template<typename Visitor>
        auto VisitCurves( const Visitor &visit ) const -> void;
        auto Gather( core::f32 from, core::f32 to, const AnimationStep &step, AnimationOutput &output ) const -> void;

    private:
        const CharacterClip *mClip{};
        bool mLoop{ true };
        core::u32 mLoops{};
        /** Of the clip, from 0 to 1. */
        core::f32 mPlace{};
        eastl::vector<ozz::unique_ptr<ozz::animation::SamplingJob::Context>> mContexts{};
    };
}// namespace mikoto::animation

#endif// MIKOTO_ANIMATION_CLIP_PLAYER_HH
