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


#ifndef MIKOTO_PANELS_SEQUENCER_PANEL_HH
#define MIKOTO_PANELS_SEQUENCER_PANEL_HH

#include <EASTL/optional.h>
#include <EASTL/string.h>

#include <Application/SequenceKeys.hh>
#include <Application/SequenceRecorder.hh>
#include <Application/SequenceTimeline.hh>
#include <Application/UndoGestureTracker.hh>
#include <Filesystem/Path.hh>
#include <Panels/Panel.hh>
#include <Sequencer/SequenceDocument.hh>
#include <Sequencer/SequenceInstance.hh>

namespace mikoto::editor {

    struct EditorState;

    /** What the Sequencer is made with. */
    struct SequencerPanelCreateInfo {
        EditorState *mState{};
        eastl::string mGroup{ "Animation" };
        bool mIsToggleable{ true };
    };

    /** Makes sequences: actors and what happens to them over time, on tracks. The scene shows the time under
     * the playhead without being changed. In Play the panel follows the sequence as the game plays it. */
    class SequencerPanel final : public Panel {
    public:
        explicit SequencerPanel( const SequencerPanelCreateInfo &info );

        auto OnRender( core::f32 timeStep ) -> void override;

    private:
        // [Internal types]
        struct UndoState {
            filesystem::Path mPath{};
            sequencer::SequenceDocument mDocument{};

            MKT_NODISCARD friend auto operator==( const UndoState &left, const UndoState &right ) -> bool {
                return left.mPath.GetPath() == right.mPath.GetPath() && left.mDocument == right.mDocument;
            }
        };

    private:
        // [Internal usage]
        auto New() -> void;
        auto Save() -> void;
        auto Open( const filesystem::Path &path ) -> void;
        auto RequestOpen( const filesystem::Path &path ) -> void;
        auto DrawDiscardPrompt() -> void;
        auto Changed() -> void;
        auto PushUndo( UndoState before, UndoState after ) -> void;
        auto ApplyUndoState( const UndoState &state ) -> void;

        auto DrawToolbar() -> void;
        auto DrawTransport() -> void;
        auto DrawAddMenu( sequencer::SequenceID binding ) -> void;

        auto AddActor( core::u64 id ) -> void;
        /** Lays what was dragged onto the timeline where it was let go: a camera, sound, clip or sequence. */
        auto TakeDrop() -> bool;
        /** Another section of the file's kind, as long as what is in it. */
        auto AddFile( sequencer::SequenceTrackType type, const filesystem::Path &file, sequencer::Tick time ) -> void;
        auto AddTrack( sequencer::SequenceTrackType type, sequencer::SequenceID binding ) -> void;
        /** Keys what the track's actor is like now, or lays another section or event. */
        auto KeyTrack( sequencer::SequenceTrack &track ) -> void;
        auto KeySelected() -> void;
        /** Takes what was moved by hand into the keys. */
        auto UpdateAutoKeys() -> void;
        auto AnswerKeyRequest() -> void;
        auto UpdateRecorder() -> void;
        /** Has the viewport look through the camera the sequence shows. */
        auto UpdatePilot() -> void;

        auto SetTime( core::f64 time ) -> void;
        auto TogglePlay() -> void;
        /** To the next key, or the last one with a negative @p way. */
        auto StepKey( core::i32 way ) -> void;

        /** The sequence as the running game plays it; null outside Play. */
        MKT_NODISCARD auto FindRunning() const -> sequencer::SequenceInstance *;
        MKT_NODISCARD auto GetTime() const -> core::f64;
        MKT_NODISCARD auto GetFrameTime() const -> sequencer::Tick;
        MKT_NODISCARD auto FindActor( sequencer::SequenceID binding ) const -> scene::Actor *;

    private:
        EditorState *mState{};
        SequenceTimeline mTimeline{};
        SequenceRecorder mRecorder{};

        sequencer::SequenceDocument mDocument{};
        filesystem::Path mPath{};
        bool mUnsaved{};
        eastl::string mMessage{};

        // Set when opening another file would drop edits.
        filesystem::Path mPendingPath{};
        bool mAsksToDiscard{};

        core::f64 mTime{};
        bool mShowsCurves{};
        bool mAutoKey{};
        bool mLoops{};
        /** The viewport looks through the sequence's cameras. */
        bool mLooksThrough{};
        core::u64 mLookedThrough{};
        core::f32 mDetailsWidth{ 300.0f };

        UndoGestureTracker<UndoState> mUndoGesture{};
        /** The sequence before keys were taken from outside the panel, until that gesture ends. */
        eastl::optional<UndoState> mBeforeAutoKey{};
    };

}// namespace mikoto::editor

#endif// MIKOTO_PANELS_SEQUENCER_PANEL_HH
