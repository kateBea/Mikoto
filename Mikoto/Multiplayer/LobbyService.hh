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


#ifndef MIKOTO_MULTIPLAYER_LOBBY_SERVICE_HH
#define MIKOTO_MULTIPLAYER_LOBBY_SERVICE_HH

#include <EASTL/functional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::multiplayer {

    /** A place where players meet before a game. */
    struct Lobby {
        eastl::string mId{}; /**< the service's own name for it */
        eastl::string mName{};
        core::u32 mPlayers{};
        core::u32 mMostPlayers{};
    };

    /**
     * Lobbies of a service such as Steam's or Epic's. The engine has none: a game with such a service implements this, and
     * gives the address it answers with to NetworkSession::Connect. Answers come from Update, on the calling thread.
     */
    class ILobbyService {
    public:
        /** Takes in what the service has to say. */
        virtual auto Update() -> void = 0;

        /** Opens a lobby for the game this machine hosts. @param opened Gets it, or an empty one. */
        virtual auto Create( eastl::string_view name, core::u32 mostPlayers, const eastl::function<void( const Lobby & )> &opened ) -> void = 0;

        virtual auto Search( const eastl::function<void( const eastl::vector<Lobby> & )> &found ) -> void = 0;

        /** @param joined Gets the address of the lobby's host, or an empty one. */
        virtual auto Join( const Lobby &lobby, const eastl::function<void( eastl::string_view )> &joined ) -> void = 0;

        virtual auto Leave() -> void = 0;

        virtual ~ILobbyService() = default;
    };

}// namespace mikoto::multiplayer

#endif// MIKOTO_MULTIPLAYER_LOBBY_SERVICE_HH
