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

#ifndef MIKOTO_PANELS_AUDIO_MIXER_PANEL_HH
#define MIKOTO_PANELS_AUDIO_MIXER_PANEL_HH

#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <imgui.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Application/SceneUndo.hh>
#include <Application/UndoGestureTracker.hh>

#include <Panels/Panel.hh>

namespace mikoto::editor {
    struct EditorState;

    /** What the Audio Mixer panel is made with. */
    struct AudioMixerPanelCreateInfo {
        EditorState *mState{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** The scene's sounds, groups and mixers with their volume and how loud they are, as strips or as a list. */
    class AudioMixerPanel final : public Panel {
    public:
        explicit AudioMixerPanel( const AudioMixerPanelCreateInfo &info );

        auto OnRender( core::f32 timeStep ) -> void override;

    private:
        // [Internal types]
        enum class ChannelKind : core::u8 {
            eSource,
            eGroup,
            eMixer,
            eDevice,
        };

        struct Channel;

    private:
        // [Internal usage]
        auto DrawToolbar( eastl::span<Channel> channels ) -> void;
        auto DrawStrips( eastl::span<Channel> channels ) -> void;
        auto DrawStrip( Channel &channel, const ImVec2 &size ) -> void;
        auto DrawList( eastl::span<Channel> channels ) -> void;
        auto DrawListRow( Channel &channel ) -> void;
        auto DrawFooter( eastl::span<const Channel> channels ) -> void;

        /** Scrolls to the channel that was just drawn if another panel asked for it. */
        auto Reveal( const Channel &channel ) -> void;

        // Parts that a strip and a row have in common. Each says whether it was edited.
        auto DrawName( const Channel &channel, core::f32 width ) const -> void;
        auto DrawRoute( Channel &channel ) const -> bool;
        auto DrawSwitches( Channel &channel, core::f32 width ) const -> bool;

        /** Writes what was edited to where it belongs. */
        auto Apply( const Channel &channel ) const -> void;

        MKT_NODISCARD auto IsShown( const Channel &channel ) const -> bool;
        MKT_NODISCARD auto CollectChannels() const -> eastl::vector<Channel>;
        MKT_NODISCARD auto CaptureChannels() const -> eastl::optional<ActorSnapshot>;

    private:
        EditorState *mState{};

        core::usize mView{}; /**< strips, then the list */
        bool mShowsOnlyPlaying{};
        core::u64 mRevealed{}; /**< the actor whose channel is scrolled to next */
        ImGuiTextFilter mSearch{};

        // One undo step per finished edit.
        UndoGestureTracker<ActorSnapshot> mUndoGesture{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_AUDIO_MIXER_PANEL_HH
