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


#include <system_error>

#include <EASTL/algorithm.h>

#include <asio/buffer.hpp>

#include <Core/String.hh>

#include <Logging/Logger.hh>

#include <Multiplayer/LanDiscovery.hh>

namespace mikoto::multiplayer {

    using namespace mikoto::core;
    using asio::ip::udp;

    /** Where hosts hear questions. */
    static constexpr u16 kDiscoveryPort{ 47'810 };

    /** The first bytes of every message, so nothing else is taken for one. */
    static constexpr u32 kQuestion{ 0x3f544b4d };
    static constexpr u32 kAnswer{ 0x21544b4d };

    static constexpr usize kMostMessageBytes{ 512 };
    static constexpr usize kMostNameBytes{ 64 };
    static constexpr usize kMostGames{ 64 };

    /** Messages per call: a flood can't hold up the game. */
    static constexpr u32 kMostMessages{ 32 };

    // Nothing here is worth stopping for: a network that doesn't allow it has no games.
    MKT_NODISCARD static auto Open( udp::socket &socket, const u16 port ) -> bool {
        if ( socket.is_open() ) {
            return true;
        }

        std::error_code error{};
        socket.open( udp::v4(), error );

        if ( error ) {
            return false;
        }

        // Two games on one machine can both be found.
        socket.set_option( udp::socket::reuse_address{ true }, error );
        socket.set_option( asio::socket_base::broadcast{ true }, error );
        socket.non_blocking( true, error );
        socket.bind( { udp::v4(), port }, error );

        if ( error ) {
            socket.close( error );
            return false;
        }

        return true;
    }

    LanDiscovery::LanDiscovery( const u64 game )
        : mGame{ game } {
    }

    LanDiscovery::~LanDiscovery() {
        std::error_code error{};
        mAnswering.close( error );
        mAsking.close( error );
    }

    auto LanDiscovery::Announce( const AnnouncedGame &game ) -> void {
        mAnnounced = game;

        if ( mAnnounced.mName.empty() ) {
            std::error_code error{};
            mAnswering.close( error );
        }
        else if ( !Open( mAnswering, kDiscoveryPort ) ) {
            MKT_CORE_LOGGER_WARN( "Network: the local network can't find this game; port {} is taken.", kDiscoveryPort );
            mAnnounced = {};
        }
    }

    auto LanDiscovery::Search() -> void {
        mGames.clear();

        if ( !Open( mAsking, 0 ) ) {
            return;
        }

        ByteWriter writer{};
        writer.WriteFixed32( kQuestion );
        writer.WriteFixed64( mGame );
        const auto &bytes{ writer.GetBytes() };
        std::error_code error{};

        // To everybody, and to a game on this machine, which some networks leave out.
        mAsking.send_to( asio::buffer( bytes.data(), bytes.size() ), { asio::ip::address_v4::broadcast(), kDiscoveryPort }, 0, error );
        mAsking.send_to( asio::buffer( bytes.data(), bytes.size() ), { asio::ip::address_v4::loopback(), kDiscoveryPort }, 0, error );
    }

    auto LanDiscovery::Update() -> void {
        Receive( mAnswering );
        Receive( mAsking );
    }

    auto LanDiscovery::Receive( udp::socket &socket ) -> void {
        eastl::array<u8, kMostMessageBytes> bytes{};

        for ( u32 message{}; message < kMostMessages && socket.is_open(); ++message ) {
            udp::endpoint from{};
            std::error_code error{};
            const auto size{ socket.receive_from( asio::buffer( bytes.data(), bytes.size() ), from, 0, error ) };

            if ( error == asio::error::would_block || error == asio::error::try_again ) {
                return;
            }

            // Windows tells here that an earlier answer found nobody; that says nothing about the next message.
            if ( !error ) {
                Handle( socket, { bytes.data(), size }, from );
            }
        }
    }

    auto LanDiscovery::Handle( udp::socket &socket, const ByteView bytes, const udp::endpoint &from ) -> void {
        ByteReader reader{ bytes };
        const auto kind{ reader.ReadFixed32() };
        const auto game{ reader.ReadFixed64() };

        if ( reader.HasFailed() || game != mGame ) {
            return;
        }

        if ( kind == kQuestion && !mAnnounced.mName.empty() ) {
            ByteWriter writer{};
            writer.WriteFixed32( kAnswer );
            writer.WriteFixed64( mGame );
            writer.WriteUnsigned( mAnnounced.mPort );
            writer.WriteUnsigned( mAnnounced.mPlayers );
            writer.WriteUnsigned( mAnnounced.mMostPlayers );
            writer.WriteText( eastl::string_view{ mAnnounced.mName }.substr( 0, kMostNameBytes ) );
            std::error_code error{};
            socket.send_to( asio::buffer( writer.GetBytes().data(), writer.GetSize() ), from, 0, error );
            return;
        }

        if ( kind != kAnswer || mGames.size() >= kMostGames ) {
            return;
        }

        const auto port{ static_cast<u16>( reader.ReadUnsigned() ) };
        FoundGame found{
            .mAddress = string::Format( "{}:{}", from.address().to_string(), port ),
            .mPlayers = static_cast<u32>( reader.ReadUnsigned() ),
            .mMostPlayers = static_cast<u32>( reader.ReadUnsigned() ),
        };
        found.mName = reader.ReadText( kMostNameBytes );

        if ( !reader.HasFailed() && eastl::none_of( mGames.begin(), mGames.end(), [&]( const FoundGame &known ) { return known.mAddress == found.mAddress; } ) ) {
            mGames.push_back( eastl::move( found ) );
        }
    }

    auto LanDiscovery::GetGames() const -> const eastl::vector<FoundGame> & {
        return mGames;
    }

}// namespace mikoto::multiplayer
