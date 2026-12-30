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

#ifndef MIKOTO_LAYERS_EDITOR_PLAY_SESSION_HH
#define MIKOTO_LAYERS_EDITOR_PLAY_SESSION_HH

#include <Layers/EditorContext.hh>

namespace mikoto::editor {
    /** Starts and stops Play, and shows the game's view while it runs. */
    class EditorPlaySession {
    public:
        explicit EditorPlaySession( EditorContext &context )
            : mContext{ context } {
        }

        /**
         * Applies queued Stop and Play requests before updating the scene.
         */
        auto UpdatePlayRequests() -> void;

        auto UpdateGameCamera() -> void;

        auto UpdateGameViewport() -> void;

        auto RenderGamePreview( core::f32 timeStep ) -> void;

        /** Updates the worlds of the other players, once the first one's is. */
        auto UpdateGuests( core::f32 timeStep ) -> void;

        auto StartPlay() -> void;

        auto StopPlay() -> void;

    private:
        // [Internal usage]
        /** Hosts the running game and lets the other players in, who start from @p snapshot too. */
        auto StartGuests( const filesystem::Path &snapshot ) -> void;
        auto JoinGuest( PlayGuest &guest, core::u32 index ) -> void;
        auto StopGuests() -> void;
        auto RenderGuests( renderer::SceneRenderSettings settings ) -> void;

        /** Shows the game, and after it the view from before. */
        auto ShowGame() -> void;
        auto ShowViewBefore() -> void;

    private:
        EditorContext &mContext;
        scene::World *mEditScene{};

        /** The view that had the focus when the game started. */
        ScreenPresentTarget mViewBefore{ ScreenPresentTarget::eGame };
        ankerl::unordered_dense::map<core::u64, bool> mEditorAnimatorSuspensions{};
        eastl::vector<audio::AudioSourceHandle> mEditorAudioPreviews{};
        scene::SceneCamera mGameCamera{};
        scene::WorldHandle mRuntimeScene{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_LAYERS_EDITOR_PLAY_SESSION_HH
