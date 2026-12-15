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


#ifndef MIKOTO_SCRIPTING_GAME_CLASSES_HH
#define MIKOTO_SCRIPTING_GAME_CLASSES_HH

#include <Scene/World.hh>

namespace mikoto::scripting {

    /** The project's game classes ( Project Settings > Game classes ): the Game
     * Instance, and the GameMode and GameState of scenes that name none.
     */
    struct GameClasses {
        scene::GameClassReference mGameInstance{};
        scene::GameClassReference mGameMode{};
        scene::GameClassReference mGameState{};

        auto operator==( const GameClasses & ) const -> bool = default;
    };

}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_GAME_CLASSES_HH
