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


#ifndef MIKOTO_SCENE_COMPONENTS_NETWORK_ACTOR_COMPONENT_HH
#define MIKOTO_SCENE_COMPONENTS_NETWORK_ACTOR_COMPONENT_HH

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scene {

    /** Which players an actor exists for. */
    enum class NetworkRelevance : core::u8 {
        eDistance, /**< those with an actor of theirs within its range */
        eAlways,
        eOwner,
        eTeam,     /**< those of its team, and its owner */
    };

    /** How others see it move. */
    enum class NetworkSmoothing : core::u8 {
        eInterpolate, /**< between two states that have arrived, slightly in the past */
        eNone,        /**< from one state to the next */
    };

    /**
     * Makes an actor exist on every machine of a game that is played together. The server decides where it is and
     * what its values are; the others show it. Where it is, its scale, whether it is active and its animator's
     * parameters travel by themselves, and so do the script fields marked as replicated.
     */
    struct NetworkActorComponent {
        NetworkRelevance mRelevance{ NetworkRelevance::eDistance };
        NetworkSmoothing mSmoothing{ NetworkSmoothing::eInterpolate };

        core::f32 mRange{ 150.0f };  /**< metres, for eDistance */
        core::f32 mPriority{ 1.0f }; /**< how soon it is sent when not everything fits, compared to others */

        /** Sends where it is. An actor that never moves can do without. */
        bool mSendsMovement{ true };

        /** Component properties that travel as well, such as "Light.Intensity". */
        eastl::vector<eastl::string> mProperties{};

        // Runtime only, not saved.

        core::u8 mOwner{}; /**< the player whose input drives it, or 0 */
        core::u8 mTeam{};

        /** It is in the scene's file, so every machine has it already. */
        bool mIsInScene{};

        /** Every actor made with it, in the prefab's order, if it is the first actor of a prefab. */
        eastl::vector<core::u64> mPrefabActors{};

        /** Forgets what belongs to the running game: copies start their own. */
        auto ResetRuntime() -> void {
            mOwner = {};
            mTeam = {};
            mIsInScene = false;
            mPrefabActors.clear();
        }
    };

}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_NETWORK_ACTOR_COMPONENT_HH
