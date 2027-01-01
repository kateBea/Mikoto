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


#ifndef MIKOTO_SEQUENCER_SEQUENCE_VALUES_HH
#define MIKOTO_SEQUENCER_SEQUENCE_VALUES_HH

#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Animation/Animator.hh>
#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Material/Material.hh>
#include <Scene/Components/AnimationComponents.hh>
#include <Scripting/Api/AnimatableProperties.hh>

namespace mikoto::scene {
    class Actor;
    class World;
}// namespace mikoto::scene

namespace mikoto::sequencer {

    /** A place relative to the parent. */
    struct SequenceTransform {
        core::double3 mPosition{};
        core::quat mRotation{ 1.0f, 0.0f, 0.0f, 0.0f };
        core::float3 mScale{ 1.0f };
    };

    /**
     * Everything a sequence changes in a world, kept with what was there before. A frame starts with
     * Begin; then tracks take a value, as it was before the sequence or as an earlier track of this
     * frame left it, and change it. Finish writes them all, and gives back whatever this frame no longer
     * touched. So a frame depends on its time alone, and nothing stays behind.
     */
    class SequenceValues final {
    public:
        explicit SequenceValues( scene::World &world );

        auto Begin() -> void;
        auto Finish() -> void;

        /** Gives everything back; with @p leaveKept what a track means to keep stays as it is. */
        auto Restore( bool leaveKept ) -> void;

        /** Gives everything back for a while, then writes again what was seen before. */
        auto Suspend() -> void;
        auto Resume() -> void;

        // The pointers are good until the next call.

        MKT_NODISCARD auto TakeTransform( const scene::Actor &actor, bool keeps ) -> SequenceTransform *;
        /** Null where the actor has no such property. */
        MKT_NODISCARD auto TakeProperty( scene::Actor &actor, const scripting::api::AnimatableProperty &property, bool keeps ) -> core::float4 *;
        MKT_NODISCARD auto TakeActive( const scene::Actor &actor, bool keeps ) -> bool *;
        /** How fast the world's time goes: 1, or what earlier tracks of this frame made of it. */
        MKT_NODISCARD auto TakeTimeDilation() -> core::f32 *;

        auto AddClip( const scene::Actor &animated, animation::ClipLayer layer ) -> void;
        auto SetGoal( const scene::Actor &animated, const scene::AnimatorGoal &goal ) -> void;
        /** How much of a morph target shows, of an actor with a MorphTargetsComponent. */
        MKT_NODISCARD auto TakeMorph( const scene::Actor &morphed, eastl::string_view target, bool keeps ) -> core::f32 *;

        /** The transform a track set in the last frame; none for an actor it left alone. */
        MKT_NODISCARD auto FindTransform( core::u64 actor ) const -> const SequenceTransform *;
        MKT_NODISCARD auto FindProperty( core::u64 actor, const scripting::api::AnimatableProperty &property ) const -> const core::float4 *;
        MKT_NODISCARD auto FindMorph( core::u64 actor, eastl::string_view target ) const -> const core::f32 *;

    private:
        // [Internal types]
        template<typename Value>
        struct Entry {
            core::u64 mActor{};
            Value mRest{};
            Value mValue{};
            bool mTouched{};
            bool mKeeps{};
        };

        struct TransformEntry : Entry<SequenceTransform> {
            /** Physics moved the body before; meanwhile it follows the sequence. */
            bool mStoppedBody{};
        };

        struct PropertyEntry : Entry<core::float4> {
            const scripting::api::AnimatableProperty *mProperty{};
            /** The material before a property of it was written, which gives the actor a copy of its own. */
            material::MaterialHandle mMaterial{};
        };

        struct ClipEntry {
            core::u64 mActor{};
            eastl::vector<animation::ClipLayer> mLayers{};
        };

        struct GoalEntry : Entry<eastl::optional<scene::AnimatorGoal>> {
            eastl::string mName{};
        };

        struct MorphEntry : Entry<core::f32> {
            eastl::string mName{};
            /** Nobody had set it, so it goes back to the model and the clips. */
            bool mWasFree{};
        };

    private:
        // [Internal usage]
        MKT_NODISCARD auto Capture( const scene::Actor &actor ) -> TransformEntry;
        /** The material the actor had before the sequence; null for a property of something else. */
        MKT_NODISCARD auto FindMaterial( const scene::Actor &actor, const scripting::api::AnimatableProperty &property ) const -> material::MaterialHandle;
        auto GiveMaterialBack( const PropertyEntry &entry ) const -> void;
        auto Write( const TransformEntry &entry, const SequenceTransform &value ) const -> void;
        auto Write( const PropertyEntry &entry, const core::float4 &value ) const -> void;
        auto Write( const Entry<bool> &entry, bool value ) const -> void;
        auto Write( const GoalEntry &entry, const eastl::optional<scene::AnimatorGoal> &value ) const -> void;
        auto Write( const MorphEntry &entry, core::f32 value ) const -> void;
        auto GiveBack( const MorphEntry &entry ) const -> void;
        auto WriteClips( const ClipEntry &entry, bool give ) const -> void;
        auto GiveBack( const TransformEntry &entry ) const -> void;
        auto GiveAllBack() -> void;
        auto GiveTimeBack() -> void;
        auto WriteAll() -> void;

    private:
        scene::World &mWorld;
        eastl::vector<TransformEntry> mTransforms{};
        eastl::vector<PropertyEntry> mProperties{};
        eastl::vector<Entry<bool>> mActives{};
        eastl::vector<ClipEntry> mClips{};
        eastl::vector<GoalEntry> mGoals{};
        eastl::vector<MorphEntry> mMorphs{};
        core::f32 mTimeDilation{ 1.0f };
        /** The world's time goes by it; else it is left to other sequences. */
        bool mDilates{};
    };

}// namespace mikoto::sequencer

#endif// MIKOTO_SEQUENCER_SEQUENCE_VALUES_HH
