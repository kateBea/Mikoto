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

#ifndef MIKOTO_PANELS_CLIP_SETTINGS_PANEL_HH
#define MIKOTO_PANELS_CLIP_SETTINGS_PANEL_HH

#include <EASTL/optional.h>
#include <EASTL/string.h>

#include <Animation/Animator.hh>
#include <Animation/ClipSettings.hh>

#include <Filesystem/Path.hh>

#include <Application/CharacterPreview.hh>
#include <Application/EditorState.hh>
#include <Application/UndoGestureTracker.hh>

#include <Panels/Panel.hh>

namespace mikoto::editor {

    /** What the Clip Settings panel is made with. */
    struct ClipSettingsPanelCreateInfo {
        EditorState *mState{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** What a model's clips carry besides their poses: events that scripts hear, curves they read, and
     * whether a clip moves the actor. A double click on a row of the timeline puts something there. */
    class ClipSettingsPanel final : public Panel {
    public:
        explicit ClipSettingsPanel( const ClipSettingsPanelCreateInfo &info );

        auto OnRender( core::f32 timeStep ) -> void override;

    private:
        // [Internal types]
        enum class ItemKind : core::u8 {
            eNone,
            eEvent,
            eKey
        };

        struct Item {
            ItemKind mKind{ ItemKind::eNone };
            core::usize mCurve{};
            /** Its place among the events, or among the curve's keys. */
            core::usize mIndex{};
        };

        /** The part of the window that stands for the clip's length. */
        struct Track {
            ImVec2 mOrigin{};
            core::f32 mWidth{};
            core::f32 mDuration{};

            MKT_NODISCARD auto ToScreen( core::f32 seconds ) const -> core::f32;
            MKT_NODISCARD auto ToSeconds( core::f32 place ) const -> core::f32;
        };

        struct UndoState {
            filesystem::Path mModel{};
            animation::ClipSettingsFile mFile{};

            MKT_NODISCARD friend auto operator==( const UndoState &left, const UndoState &right ) -> bool {
                return left.mModel.GetPath() == right.mModel.GetPath() && left.mFile == right.mFile;
            }
        };

    private:
        // [Internal usage]
        auto Save() -> void;
        auto Changed() -> void;
        auto Open( const ClipSettingsRequest &request ) -> void;
        auto RequestOpen( const ClipSettingsRequest &request ) -> void;
        auto ApplyUndoState( const UndoState &state ) -> void;

        auto DrawToolbar() -> void;
        auto DrawDiscardPrompt() -> void;
        auto DrawClips() -> void;
        auto DrawPreview( ImVec2 size, core::f32 seconds ) -> void;

        auto DrawTimeline( animation::ClipSettings &settings, core::f32 duration ) -> void;
        auto DrawEvents( animation::ClipSettings &settings, const Track &track ) -> void;
        auto DrawCurve( animation::ClipCurve &curve, core::usize index, const Track &track ) -> void;
        auto DrawMorphButton( animation::ClipSettings &settings, core::f32 duration ) -> void;
        auto DrawDetails( animation::ClipSettings &settings, core::f32 duration ) -> void;

    private:
        EditorState *mState{};
        CharacterPreview mPreview{};

        filesystem::Path mModel{};
        animation::ClipSettingsFile mFile{};
        eastl::string mClip{};
        bool mUnsaved{};
        eastl::string mMessage{};

        eastl::optional<ClipSettingsRequest> mPending{};
        bool mAsksToDiscard{};

        Item mSelection{};
        bool mPlays{ true };
        core::f32 mTime{};
        ImGuiTextFilter mFilter{};

        core::f32 mListWidth{ 220.0f };
        core::f32 mDetailsWidth{ 300.0f };

        UndoGestureTracker<UndoState> mUndoGesture{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_CLIP_SETTINGS_PANEL_HH
