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


#ifndef MIKOTO_SEQUENCER_SEQUENCE_RUN_HH
#define MIKOTO_SEQUENCER_SEQUENCE_RUN_HH

#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <Assets/AssetAnimation.hh>
#include <Audio/AudioSource.hh>
#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Filesystem/Path.hh>
#include <Scene/CameraDirector.hh>
#include <Scene/Components/SequencePlayerComponent.hh>
#include <Sequencer/SequenceDocument.hh>
#include <Sequencer/SequenceValues.hh>

namespace mikoto::sequencer {

    /** An event that came up: its name, and the actor its track is about, or 0. */
    struct SequenceMessage {
        eastl::string mName{};
        core::u64 mActor{};
    };

    /** What a frame of a sequence is made with, and what comes out of it beside the values. */
    struct SequenceFrame {
        scene::World &mWorld;
        SequenceValues &mValues;

        /** Time goes on by itself: sounds, particles and videos run. Else it stands or is dragged. */
        bool mRuns{};
        /** The parts of time that have passed since the last frame, for events; none after a jump. */
        eastl::vector<TickRange> mPassed{};

        /** Over the picture, with the share it covers. */
        core::float4 mFade{ 0.0f };
        eastl::string mSubtitle{};
        core::f32 mSubtitleOpacity{};
        eastl::optional<scene::CameraCut> mCut{};
        eastl::vector<SequenceMessage> mMessages{};
    };

    /** One sequence as it plays in a world: its actors, its sounds, and the sequences inside it. */
    class SequenceRun final : public core::INonCopyable {
    public:
        explicit SequenceRun( scene::World &world, filesystem::Path path, core::u32 depth = 0 );

        /** Has an actor take a part, instead of the one the sequence names. */
        auto SetRoles( const eastl::vector<scene::SequenceRole> &roles ) -> void;

        /** Makes everything as it is at @p time, in ticks. */
        auto Evaluate( SequenceFrame &frame, core::f64 time ) -> void;

        /** Puts held actors where what holds them has come to; after animation and physics. */
        auto EvaluateAttached( SequenceValues &values, core::f64 time ) -> void;

        /** Ends sounds, particles and videos, which would go on by themselves. */
        auto Silence() -> void;

        /** With the actors it made. */
        ~SequenceRun();

        MKT_NODISCARD auto GetDocument() const -> const SequenceDocument *;
        /** The actor of a binding; 0 when it isn't there. */
        MKT_NODISCARD auto GetActor( SequenceID binding ) const -> core::u64;

    private:
        // [Internal types]
        struct ClipFile {
            eastl::string mPath{};
            core::Ref<asset::Animation> mClip{};
        };

    private:
        // [Internal usage]
        auto FollowDocument() -> void;
        auto SpawnActors() -> void;
        auto RemoveSpawned() -> void;

        auto EvaluateTransform( SequenceFrame &frame, const SequenceTrack &track, core::f64 time ) -> void;
        auto EvaluateProperty( SequenceFrame &frame, const SequenceTrack &track, core::f64 time ) -> void;
        auto EvaluateActive( SequenceFrame &frame, const SequenceTrack &track, core::f64 time ) -> void;
        /** The clip of a section that has a file for it. */
        MKT_NODISCARD auto GetClip( const SequenceSection &section ) -> core::Ref<asset::Animation>;
        auto EvaluateAnimation( SequenceFrame &frame, const SequenceTrack &track, core::f64 time ) -> void;
        auto EvaluateGoal( SequenceFrame &frame, const SequenceTrack &track, core::f64 time ) -> void;
        auto EvaluateMorph( SequenceFrame &frame, const SequenceTrack &track, core::f64 time ) -> void;
        auto EvaluatePlay( SequenceFrame &frame, const SequenceTrack &track, core::f64 time ) -> void;
        auto EvaluateAudio( SequenceFrame &frame, const SequenceTrack &track, core::f64 time ) -> void;
        auto EvaluateEvents( SequenceFrame &frame, const SequenceTrack &track ) const -> void;
        auto EvaluateCamera( SequenceFrame &frame, const SequenceTrack &track, core::f64 time ) const -> void;
        auto EvaluateScreen( SequenceFrame &frame, const SequenceTrack &track, core::f64 time ) const -> void;
        auto EvaluateSlowMotion( SequenceFrame &frame, const SequenceTrack &track, core::f64 time ) const -> void;
        auto EvaluateSequence( SequenceFrame &frame, const SequenceTrack &track, core::f64 time ) -> void;

        /** Calls back with every section that counts at @p time, with its weight and the time it is at: one that
         * keeps what it did still counts after its end, at its end, until the next one. */
        template<typename Callback>
        auto ForEachSection( const SequenceTrack &track, core::f64 time, const Callback &callback ) const -> void;

        MKT_NODISCARD auto FindActor( SequenceID binding ) const -> scene::Actor *;

    private:
        scene::World &mWorld;
        filesystem::Path mPath{};
        core::u32 mDepth{};
        eastl::shared_ptr<const SequenceDocument> mDocument{};
        core::u64 mRevision{};
        eastl::vector<scene::SequenceRole> mRoles{};

        ankerl::unordered_dense::map<SequenceID, core::u64> mActors{};
        eastl::vector<core::u64> mSpawned{};
        ankerl::unordered_dense::map<SequenceID, audio::AudioSourceHandle> mVoices{};
        /** The clips of sections that name a file. */
        ankerl::unordered_dense::map<SequenceID, ClipFile> mClips{};
        /** The sections of play tracks that run, with the actor each started. */
        ankerl::unordered_dense::map<SequenceID, core::u64> mStarted{};
        ankerl::unordered_dense::map<SequenceID, eastl::unique_ptr<SequenceRun>> mInner{};
    };

    /** The actor that is animated: the given one, or the first below it with an animator; null without one. */
    MKT_NODISCARD auto FindAnimated( scene::World &world, core::u64 actor ) -> scene::Actor *;

    /** The actor with the MorphTargetsComponent of @p actor's model: itself, or the first below it. */
    MKT_NODISCARD auto FindMorphed( scene::World &world, core::u64 actor ) -> scene::Actor *;

    /** Where @p joint of an actor is in the world, or the actor itself without a joint of the name. */
    MKT_NODISCARD auto GetHolderPose( scene::World &world, const scene::Actor &holder, eastl::string_view joint ) -> SequenceTransform;

    /** Wraps @p time around @p range when it starts over, or holds it at the end. */
    MKT_NODISCARD auto PlaceInRange( core::f64 time, const TickRange &range, bool loops ) -> core::f64;

}// namespace mikoto::sequencer

#endif// MIKOTO_SEQUENCER_SEQUENCE_RUN_HH
