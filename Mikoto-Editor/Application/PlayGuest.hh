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


#ifndef MIKOTO_APPLICATION_PLAY_GUEST_HH
#define MIKOTO_APPLICATION_PLAY_GUEST_HH

#include <EASTL/unique_ptr.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Networking/NetworkTransport.hh>

#include <Graphics/Core/SceneRenderer.hh>

#include <Scene/SceneCamera.hh>
#include <Scene/World.hh>

namespace mikoto::editor {

    /** How Play starts a game for several players, all of them in this editor. */
    struct PlayOptions {
        static constexpr core::u32 kMostPlayers{ 4 };

        core::u32 mPlayers{ 1 };

        /** The line between them. */
        network::NetworkConditions mConditions{};
    };

    /** Another player of the game that Play runs: a world of its own, joined to the first player's, and its view. */
    struct PlayGuest {
        scene::WorldHandle mWorld{};
        bool mHasJoined{};

        scene::SceneCamera mCamera{};
        bool mHasCamera{};

        eastl::unique_ptr<graphics::ISceneRenderer> mRenderer{};
        core::float2 mSize{ 1920.0f, 1080.0f };
        bool mIsRequested{}; /**< the Game panel shows it this frame */
    };
}// namespace mikoto::editor

#endif// MIKOTO_APPLICATION_PLAY_GUEST_HH
