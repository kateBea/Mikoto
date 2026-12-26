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


#ifndef MIKOTO_MULTIPLAYER_LAN_DISCOVERY_HH
#define MIKOTO_MULTIPLAYER_LAN_DISCOVERY_HH

#include <memory>

#include <EASTL/array.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <asio/io_context.hpp>
#include <asio/ip/udp.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Multiplayer/ByteStream.hh>

namespace mikoto::multiplayer {

    /** A game somebody hosts in the local network. */
    struct FoundGame {
        eastl::string mName{};
        eastl::string mAddress{}; /**< for NetworkSession::Connect */
        core::u32 mPlayers{};
        core::u32 mMostPlayers{};
    };

    /** What a host says about its game. */
    struct AnnouncedGame {
        eastl::string mName{};
        core::u16 mPort{};
        core::u32 mPlayers{};
        core::u32 mMostPlayers{};
    };

    /** Finds games in the local network, and lets this machine's be found: a question to everybody, and answers. */
    class LanDiscovery final {
    public:
        /** @param game Only machines with the same one hear each other ( NetworkIdentity::mGame ). */
        explicit LanDiscovery( core::u64 game );

        DISABLE_COPY_AND_MOVE_FOR( LanDiscovery );

        /** Answers from now on, or not anymore without a name. */
        auto Announce( const AnnouncedGame &game ) -> void;

        /** Asks everybody; the games found before are forgotten. */
        auto Search() -> void;

        /** Takes in questions and answers. Call it every frame. */
        auto Update() -> void;

        MKT_NODISCARD auto GetGames() const -> const eastl::vector<FoundGame> &;

        ~LanDiscovery();

    private:
        // [Internal usage]
        auto Receive( asio::ip::udp::socket &socket ) -> void;
        auto Handle( asio::ip::udp::socket &socket, ByteView bytes, const asio::ip::udp::endpoint &from ) -> void;

    private:
        core::u64 mGame{};
        AnnouncedGame mAnnounced{};
        eastl::vector<FoundGame> mGames{};

        asio::io_context mContext{};
        asio::ip::udp::socket mAnswering{ mContext };
        asio::ip::udp::socket mAsking{ mContext };
    };

}// namespace mikoto::multiplayer

#endif// MIKOTO_MULTIPLAYER_LAN_DISCOVERY_HH
