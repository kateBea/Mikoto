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


#ifndef MIKOTO_EDITOR_APPLICATION_SEQUENCE_TIMELINE_HH
#define MIKOTO_EDITOR_APPLICATION_SEQUENCE_TIMELINE_HH

#include <EASTL/functional.h>
#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>
#include <imgui.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Sequencer/SequenceDocument.hh>

namespace mikoto::editor {

    /** A key by where it is: keys have no names of their own. */
    struct SequenceKeyPlace {
        sequencer::SequenceID mSection{};
        core::usize mChannel{};
        sequencer::Tick mTime{};

        auto operator==( const SequenceKeyPlace & ) const -> bool = default;
    };

    /** What is selected in a sequence. */
    struct SequenceSelection {
        sequencer::SequenceID mBinding{};
        sequencer::SequenceID mTrack{};
        sequencer::SequenceID mSection{};
        eastl::vector<SequenceKeyPlace> mKeys{};
        /** An event of the selected track, by its place in it. */
        eastl::optional<core::usize> mEvent{};
        eastl::optional<core::usize> mMarker{};

        MKT_NODISCARD auto HasKey( const SequenceKeyPlace &key ) const -> bool;
        auto Clear() -> void;
    };

    /** The part of time that is seen, and how wide it is drawn. */
    struct SequenceView {
        core::f64 mStart{};
        core::f64 mPixelsPerTick{ 0.005 };
        /** Where time 'mStart' is on the screen. */
        core::f32 mLeft{};
        core::f32 mWidth{};

        MKT_NODISCARD auto ToScreen( core::f64 time ) const -> core::f32;
        MKT_NODISCARD auto ToTime( core::f32 x ) const -> core::f64;
        /** Closer or farther, around the time under @p x. */
        auto Zoom( core::f32 x, core::f32 factor ) -> void;
        auto Fit( const sequencer::TickRange &range ) -> void;
    };

    /** The time as minutes, seconds and frames. */
    MKT_NODISCARD auto FormatTime( const sequencer::SequenceDocument &document, core::f64 time ) -> eastl::string;

    /** The words for a track, such as Transform or Light, Intensity. */
    MKT_NODISCARD auto GetTrackLabel( const sequencer::SequenceTrack &track ) -> eastl::string;
    MKT_NODISCARD auto GetTrackIcon( sequencer::SequenceTrackType type ) -> core::cstr;

    /** Whether the track's sections hold something with a length: a clip, a sound, another sequence. */
    MKT_NODISCARD auto HasClips( sequencer::SequenceTrackType type ) -> bool;

    /** Changes the selected keys; a key that moves onto another takes its place. The selection follows them. */
    auto EditKeys( sequencer::SequenceDocument &document, SequenceSelection &selection, const eastl::function<void( sequencer::CurveKey & )> &edit ) -> void;
    auto RemoveKeys( sequencer::SequenceDocument &document, SequenceSelection &selection ) -> void;

    /** The tracks of a sequence over time: names on the left, sections and keys on the right. Everything is
     * moved with the mouse; what it changes, it changes in the document at once. */
    class SequenceTimeline final {
    public:
        /** What the panel around it does for it. */
        struct Actions {
            /** Fills the menu that adds tracks to a binding; 0 is the sequence itself. */
            eastl::function<void( sequencer::SequenceID )> mDrawAddMenu{};
            /** Keys a track as its actor is now. */
            eastl::function<void( sequencer::SequenceTrack & )> mKeyTrack{};
            /** An actor was dropped on the list. */
            eastl::function<void( core::u64 )> mAddActor{};
        };

        struct Result {
            bool mChanged{};
            /** The playhead was moved to this time. */
            eastl::optional<core::f64> mTime{};
        };

        MKT_NODISCARD auto Draw( sequencer::SequenceDocument &document, core::f64 time, bool showsCurves, const Actions &actions ) -> Result;

        /** Shows the whole sequence at the next frame. */
        auto Fit() -> void;
        auto Reset() -> void;

        MKT_NODISCARD auto GetSelection() -> SequenceSelection &;
        MKT_NODISCARD auto GetView() const -> const SequenceView &;

    private:
        // [Internal types]
        enum class Drag : core::u8 {
            eNone,
            eTime,
            ePan,
            eBox,
            eKeys,
            eSection,
            eSectionStart,
            eSectionEnd,
            eEaseIn,
            eEaseOut,
            eEvent,
            eMarker,
            eRangeStart,
            eRangeEnd,
            eCurveKeys,
            eTangent,
        };

        struct Row {
            sequencer::SequenceID mBinding{};
            sequencer::SequenceID mTrack{};
            /** A single curve of the track; none for the track itself. */
            eastl::optional<core::usize> mChannel{};
            core::f32 mTop{};
            core::f32 mHeight{};
        };

        /** A key as drawn. On a track's own row one mark stands for the keys of all its curves at a time. */
        struct KeyMark {
            ImVec2 mPlace{};
            eastl::vector<SequenceKeyPlace> mKeys{};
        };

        struct SectionMark {
            ImVec2 mMin{};
            ImVec2 mMax{};
            sequencer::SequenceID mTrack{};
            sequencer::SequenceID mSection{};
        };

        struct EventMark {
            ImVec2 mPlace{};
            sequencer::SequenceID mTrack{};
            core::usize mEvent{};
        };

        struct CopiedKey {
            sequencer::SequenceID mTrack{};
            core::usize mChannel{};
            sequencer::CurveKey mKey{};
        };

    private:
        // [Internal usage]
        auto BuildRows( const sequencer::SequenceDocument &document ) -> void;

        auto DrawRuler( sequencer::SequenceDocument &document, core::f64 time, Result &result ) -> void;
        auto DrawNames( sequencer::SequenceDocument &document, const Actions &actions, Result &result ) -> void;
        auto DrawBindingName( sequencer::SequenceDocument &document, const Row &row, const Actions &actions, Result &result ) -> void;
        auto DrawTrackName( sequencer::SequenceDocument &document, const Row &row, const Actions &actions, Result &result ) -> void;
        auto DrawLanes( sequencer::SequenceDocument &document, ImVec2 min, ImVec2 max ) -> void;
        auto DrawSections( const sequencer::SequenceTrack &track, const Row &row, core::f32 top ) -> void;
        auto DrawKeys( const sequencer::SequenceTrack &track, const Row &row, core::f32 top ) -> void;
        auto DrawCurves( const sequencer::SequenceDocument &document, ImVec2 min, ImVec2 max ) -> void;

        auto HandleLanes( sequencer::SequenceDocument &document, core::f64 time, Result &result ) -> void;
        auto HandleCurves( sequencer::SequenceDocument &document, ImVec2 min, ImVec2 max, Result &result ) -> void;
        auto HandleDrag( sequencer::SequenceDocument &document, Result &result ) -> void;
        auto HandleKeyboard( sequencer::SequenceDocument &document, core::f64 time, Result &result ) -> void;
        auto DrawContextMenu( sequencer::SequenceDocument &document, core::f64 time, Result &result ) -> void;

        auto StartDrag( const sequencer::SequenceDocument &document, Drag drag ) -> void;
        auto CopyKeys( const sequencer::SequenceDocument &document ) -> void;
        auto PasteKeys( sequencer::SequenceDocument &document, sequencer::Tick time ) -> void;
        auto FitCurves( const sequencer::SequenceDocument &document ) -> void;

        MKT_NODISCARD auto GetValueY( core::f64 value ) const -> core::f32;
        MKT_NODISCARD auto IsFolded( sequencer::SequenceID id ) const -> bool;
        /** The tracks whose curves the curve view shows. */
        MKT_NODISCARD auto GetCurveTracks( const sequencer::SequenceDocument &document ) const -> eastl::vector<const sequencer::SequenceTrack *>;

    private:
        SequenceView mView{};
        SequenceSelection mSelection{};
        bool mFits{ true };
        core::f32 mNamesWidth{ 260.0f };

        /** Bindings that are closed, and tracks that are open to their curves. */
        ankerl::unordered_dense::set<sequencer::SequenceID> mClosed{};
        ankerl::unordered_dense::set<sequencer::SequenceID> mOpened{};

        // As drawn last, for the mouse.
        eastl::vector<Row> mRows{};
        eastl::vector<KeyMark> mKeyMarks{};
        eastl::vector<SectionMark> mSectionMarks{};
        eastl::vector<EventMark> mEventMarks{};
        core::f32 mRowsTop{};

        Drag mDrag{};
        ImVec2 mDragStart{};
        /** The document and the selection as they were when the drag began; each step starts from them. */
        sequencer::SequenceDocument mOriginal{};
        SequenceSelection mOriginalSelection{};
        /** The side of the key whose tangent is dragged: into it, or out of it. */
        bool mDragsArrival{};

        eastl::vector<CopiedKey> mCopied{};
        /** Where the menu was opened. */
        core::f64 mMenuTime{};

        // The curve view's values: its middle, and how much a pixel is worth.
        core::f64 mCurveCenter{};
        core::f64 mValuePerPixel{ 0.01 };
        core::f32 mCurveMiddle{};
        bool mFitsCurves{ true };
        eastl::vector<sequencer::SequenceID> mCurveTracks{};
    };

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_SEQUENCE_TIMELINE_HH
