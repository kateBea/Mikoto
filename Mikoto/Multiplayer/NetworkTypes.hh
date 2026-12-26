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


#ifndef MIKOTO_MULTIPLAYER_NETWORK_TYPES_HH
#define MIKOTO_MULTIPLAYER_NETWORK_TYPES_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::multiplayer {

    /** A player of a game, from 1; the server itself is nobody. */
    using PlayerID = core::u8;

    inline constexpr PlayerID kNobody{};
    inline constexpr PlayerID kHostPlayer{ 1 };

    /** An actor on every machine of a game, from 1. Numbers aren't used twice in a scene. */
    using NetworkID = core::u32;

    /** A step of the simulation, counted by the server. */
    using Tick = core::u32;

    /** Where games listen when nobody says otherwise. */
    inline constexpr core::u16 kDefaultNetworkPort{ 7777 };

    /** What a machine is in a game. */
    enum class NetworkRole : core::u8 {
        eOffline, /**< plays alone: decides everything itself */
        eClient,
        eHost,   /**< the server, with a player of its own */
        eServer, /**< the server alone */
    };

    /** How a game is kept together. */
    struct NetworkSettings {
        core::u32 mSendRate{ 30 };              /**< how often the server sends, per second */
        core::u32 mMostPlayers{ 16 };
        core::f32 mInterpolationDelay{ 0.1f };  /**< seconds others are shown in the past, so that there is always a next state to go to */
        core::u32 mBytesPerSecond{ 64'000 };    /**< for each player, from the server */

        MKT_NODISCARD auto operator==( const NetworkSettings & ) const -> bool = default;
    };

}// namespace mikoto::multiplayer

#endif// MIKOTO_MULTIPLAYER_NETWORK_TYPES_HH
