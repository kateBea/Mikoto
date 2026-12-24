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

#include <Application/SceneUndo.hh>
#include <Application/UndoGestureTracker.hh>

#include <Panels/Panel.hh>

namespace mikoto::editor {
    struct EditorState;

    /** What the Audio Mixer panel is made with. */
    struct AudioMixerPanelCreateInfo {
        EditorState* mState{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** Volumes of the master and of each group. */
    class AudioMixerPanel final : public Panel {
    public:
        explicit AudioMixerPanel( const AudioMixerPanelCreateInfo& info );

        auto OnRender( core::f32 timeStep ) -> void override;

    private:
        EditorState* mState{};

        // One undo step per finished edit of the scene's sources.
        UndoGestureTracker<ActorSnapshot> mUndoGesture{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_AUDIO_MIXER_PANEL_HH
