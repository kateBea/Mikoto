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


#ifndef MIKOTO_SEQUENCER_SEQUENCE_INSTANCE_HH
#define MIKOTO_SEQUENCER_SEQUENCE_INSTANCE_HH

#include <EASTL/optional.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Filesystem/Path.hh>
#include <Sequencer/SequenceRun.hh>
#include <Sequencer/SequenceValues.hh>

namespace mikoto::sequencer {

    /** A sequence in a world, with the time it is at. The game and the editor's preview both use it. */
    class SequenceInstance final : public core::INonCopyable {
    public:
        explicit SequenceInstance( scene::World &world, const filesystem::Path &sequence );

        auto SetRoles( const eastl::vector<scene::SequenceRole> &roles ) -> void;
        /** How fast it plays, from 0. */
        auto SetSpeed( core::f32 speed ) -> void;
        auto SetLoops( bool loops ) -> void;

        /** From where it stands, or from the start when it is at its end. */
        auto Play() -> void;
        /** Holds everything where it is. */
        auto Pause() -> void;
        /** Gives everything back and returns to the start; with @p leaveKept, what its tracks mean to keep stays. */
        auto Stop( bool leaveKept ) -> void;
        /** Has the next update show the end, as if everything had played. */
        auto Skip() -> void;
        /** Jumps, without the events on the way. */
        auto SetTime( core::f64 ticks ) -> void;

        /** Goes on by @p seconds if it plays, and makes its frame. */
        auto Update( core::f32 seconds ) -> void;
        /** After animation and physics: places what others hold. */
        auto UpdateAttached() -> void;

        /** Leaves the world as it was for a while. */
        auto Suspend() -> void;
        auto Resume() -> void;

        ~SequenceInstance();

        MKT_NODISCARD auto IsPlaying() const -> bool;
        /** Whether it shows in the world: from Play or SetTime until Stop. */
        MKT_NODISCARD auto IsShown() const -> bool;
        /** Whether it has come to its end, which it does once for every time it plays. */
        MKT_NODISCARD auto HasFinished() const -> bool;

        MKT_NODISCARD auto GetTime() const -> core::f64;
        MKT_NODISCARD auto GetSpeed() const -> core::f32;
        MKT_NODISCARD auto IsLooping() const -> bool;
        MKT_NODISCARD auto GetDocument() const -> const SequenceDocument *;
        MKT_NODISCARD auto GetActor( SequenceID binding ) const -> core::u64;
        MKT_NODISCARD auto GetValues() const -> const SequenceValues &;

        /** What the last frame has beside the values: events, the camera, and what covers the picture. */
        MKT_NODISCARD auto GetFrame() const -> const SequenceFrame &;

    private:
        scene::World &mWorld;
        SequenceValues mValues;
        SequenceRun mRun;
        SequenceFrame mFrame;

        core::f64 mTime{};
        core::f32 mSpeed{ 1.0f };
        bool mLoops{};
        bool mPlaying{};
        bool mShown{};
        bool mFinished{};
        core::u32 mPauses{};
    };

}// namespace mikoto::sequencer

#endif// MIKOTO_SEQUENCER_SEQUENCE_INSTANCE_HH
