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


#include <cstring>
#include <system_error>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <asio/io_context.hpp>
#include <asio/ip/udp.hpp>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Logging/Logger.hh>

#include <Networking/GameNetworkingSockets.hh>
#include <Networking/NetworkTransport.hh>

namespace mikoto::network {

    using namespace mikoto::core;

    static constexpr i32 kReceiveBatch{ 64 };
    static constexpr f32 kMillisecondsPerSecond{ 1000.0f };
    static constexpr f32 kPercent{ 100.0f };

    /** What the library writes where the other end has closed without a word. */
    static constexpr eastl::string_view kNoText{ "Application closed connection" };

    /** Somebody who holds up a lane of ours this long, in bytes, isn't reading anymore. */
    static constexpr i32 kMostWaitingBytes{ 4 * 1024 * 1024 };

    // Every transport shares the library, which has one list of connections for the process.
    static eastl::vector<NetworkTransport *> sTransports{};

    MKT_NODISCARD static auto GetApi() -> ISteamNetworkingSockets & {
        return *SteamNetworkingSockets();
    }

    // Runs on the library's own thread too; the logger can take that.
    static auto Report( const ESteamNetworkingSocketsDebugOutputType type, const char *text ) -> void {
        ( void )type;
        MKT_CORE_LOGGER_ERROR( "Network: {}", text );
    }

    MKT_NODISCARD static auto ToReason( const SteamNetConnectionInfo_t &info, const bool wasOpen ) -> DisconnectReason {
        const auto code{ info.m_eEndReason - k_ESteamNetConnectionEnd_App_Min };

        if ( info.m_eEndReason >= k_ESteamNetConnectionEnd_App_Min && code <= static_cast<i32>( DisconnectReason::eUnreachable ) ) {
            return static_cast<DisconnectReason>( code );
        }

        return wasOpen ? DisconnectReason::eLost : DisconnectReason::eUnreachable;
    }

    // Snapshots come every frame, so nothing waits for company.
    static auto ConfigureLanes( const HSteamNetConnection connection ) -> void {
        // Events first; what they leave is for the state.
        constexpr eastl::array<int, kNetworkLaneCount> kPriorities{ 1, 0 };
        constexpr eastl::array<uint16, kNetworkLaneCount> kWeights{ 1, 1 };
        GetApi().ConfigureConnectionLanes( connection, static_cast<int>( kNetworkLaneCount ), kPriorities.data(), kWeights.data() );
        SteamNetworkingUtils()->SetConnectionConfigValueInt32( connection, k_ESteamNetworkingConfig_SendBufferSize, kMostWaitingBytes );
    }

    NetworkTransport::~NetworkTransport() {
        Shutdown();
    }

    auto NetworkTransport::Initialize() -> bool {
        MKT_BEGIN_PROFILER();

        if ( mIsInitialized ) {
            return true;
        }

        if ( sTransports.empty() ) {
            SteamNetworkingErrMsg error{};

            if ( !GameNetworkingSockets_Init( nullptr, error ) ) {
                MKT_CORE_LOGGER_ERROR( "Network: GameNetworkingSockets can't start: {}", error );
                return false;
            }

            auto &utilities{ *SteamNetworkingUtils() };
            utilities.SetDebugOutputFunction( k_ESteamNetworkingSocketsDebugOutputType_Error, &Report );
            utilities.SetGlobalCallback_SteamNetConnectionStatusChanged( []( SteamNetConnectionStatusChangedCallback_t *change ) { OnStatusChanged( change ); } );
            // There is no authority that hands out certificates; the login hook decides who may play.
            utilities.SetGlobalConfigValueInt32( k_ESteamNetworkingConfig_IP_AllowWithoutAuth, 2 );
        }

        mPollGroup = GetApi().CreatePollGroup();
        mIsInitialized = true;
        sTransports.push_back( this );
        return true;
    }

    auto NetworkTransport::Shutdown() -> void {
        MKT_BEGIN_PROFILER();

        if ( !mIsInitialized ) {
            return;
        }

        auto &api{ GetApi() };

        for ( const auto connection: mConnections ) {
            // Lingers, so a last goodbye still leaves.
            api.CloseConnection( connection, k_ESteamNetConnectionEnd_App_Min + static_cast<i32>( DisconnectReason::eLeft ), nullptr, true );
        }

        if ( mSocket != k_HSteamListenSocket_Invalid ) {
            api.CloseListenSocket( mSocket );
        }

        api.DestroyPollGroup( mPollGroup );
        mConnections.clear();
        mEvents.clear();
        mSocket = k_HSteamListenSocket_Invalid;
        mPollGroup = k_HSteamNetPollGroup_Invalid;
        mIsInitialized = false;
        eastl::erase( sTransports, this );

        if ( sTransports.empty() ) {
            SetConditions( {} );
            GameNetworkingSockets_Kill();
        }
    }

    auto NetworkTransport::SetConditions( const NetworkConditions &conditions ) -> void {
        // Without a transport there is no library to tell.
        if ( sTransports.empty() ) {
            return;
        }

        // Half on each way.
        auto &utilities{ *SteamNetworkingUtils() };
        const auto delay{ static_cast<i32>( eastl::max( conditions.mDelay, 0.0f ) * kMillisecondsPerSecond * 0.5f ) };
        const auto jitter{ eastl::max( conditions.mJitter, 0.0f ) * kMillisecondsPerSecond * 0.5f };
        const auto loss{ eastl::clamp( conditions.mLoss, 0.0f, 1.0f ) * kPercent };
        utilities.SetGlobalConfigValueInt32( k_ESteamNetworkingConfig_FakePacketLag_Send, delay );
        utilities.SetGlobalConfigValueFloat( k_ESteamNetworkingConfig_FakePacketJitter_Send_Avg, jitter );
        utilities.SetGlobalConfigValueFloat( k_ESteamNetworkingConfig_FakePacketLoss_Send, loss );
    }

    auto NetworkTransport::OnStatusChanged( void *change ) -> void {
        const auto &status{ *static_cast<const SteamNetConnectionStatusChangedCallback_t *>( change ) };
        const auto &info{ status.m_info };
        auto &api{ GetApi() };

        const auto found{ eastl::find_if( sTransports.begin(), sTransports.end(), [&]( const NetworkTransport *transport ) {
            return transport->Owns( status.m_hConn ) || ( info.m_hListenSocket != k_HSteamListenSocket_Invalid && transport->mSocket == info.m_hListenSocket );
        } ) };

        if ( found == sTransports.end() ) {
            // Closed by us, or by a transport that is gone.
            if ( info.m_eState == k_ESteamNetworkingConnectionState_ClosedByPeer || info.m_eState == k_ESteamNetworkingConnectionState_ProblemDetectedLocally ) {
                api.CloseConnection( status.m_hConn, 0, nullptr, false );
            }

            return;
        }

        auto &transport{ **found };

        switch ( info.m_eState ) {
            case k_ESteamNetworkingConnectionState_Connecting: {
                if ( transport.Owns( status.m_hConn ) ) {
                    break;
                }

                if ( transport.mConnections.size() >= transport.mMostConnections ) {
                    api.CloseConnection( status.m_hConn, k_ESteamNetConnectionEnd_App_Min + static_cast<i32>( DisconnectReason::eFull ), nullptr, false );
                    break;
                }

                if ( api.AcceptConnection( status.m_hConn ) == k_EResultOK ) {
                    transport.Adopt( status.m_hConn );
                }
                else {
                    api.CloseConnection( status.m_hConn, 0, nullptr, false );
                }

                break;
            }

            case k_ESteamNetworkingConnectionState_Connected:
                transport.mEvents.push_back( {
                    .mConnection = status.m_hConn,
                    .mIsOpen = true,
                } );
                break;

            case k_ESteamNetworkingConnectionState_ClosedByPeer:
            case k_ESteamNetworkingConnectionState_ProblemDetectedLocally: {
                const bool wasOpen{ status.m_eOldState == k_ESteamNetworkingConnectionState_Connected };
                transport.mEvents.push_back( {
                    .mConnection = status.m_hConn,
                    .mReason = ToReason( info, wasOpen ),
                    .mText = kNoText == info.m_szEndDebug ? "" : info.m_szEndDebug,
                } );
                transport.Forget( status.m_hConn );
                api.CloseConnection( status.m_hConn, 0, nullptr, false );
                break;
            }

            default:
                break;
        }
    }

    auto NetworkTransport::Update() -> void {
        if ( mIsInitialized ) {
            GetApi().RunCallbacks();
        }
    }

    auto NetworkTransport::Send( const NetworkMessage &message, const NetworkDelivery delivery ) -> void {
        if ( !Owns( message.mConnection ) || message.mBytes.empty() ) {
            return;
        }

        auto *sent{ SteamNetworkingUtils()->AllocateMessage( static_cast<int>( message.mBytes.size() ) ) };
        std::memcpy( sent->m_pData, message.mBytes.data(), message.mBytes.size() );
        sent->m_conn = message.mConnection;
        sent->m_idxLane = message.mLane;
        sent->m_nFlags = delivery == NetworkDelivery::eReliable ? k_nSteamNetworkingSend_ReliableNoNagle : k_nSteamNetworkingSend_UnreliableNoNagle;

        // Takes the message, whatever comes of it.
        GetApi().SendMessages( 1, &sent, nullptr, true );
    }

    auto NetworkTransport::Receive( const eastl::function<void( const NetworkMessage & )> &handle ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mIsInitialized ) {
            return;
        }

        eastl::array<SteamNetworkingMessage_t *, kReceiveBatch> messages{};

        // Handling one can close a connection, or all of it.
        while ( mIsInitialized ) {
            const auto count{ GetApi().ReceiveMessagesOnPollGroup( mPollGroup, messages.data(), kReceiveBatch ) };

            if ( count <= 0 ) {
                return;
            }

            for ( i32 index{}; index < count; ++index ) {
                auto *message{ messages[static_cast<usize>( index )] };

                if ( Owns( message->m_conn ) ) {
                    handle( NetworkMessage{
                        .mConnection = message->m_conn,
                        .mLane = static_cast<u8>( message->m_idxLane ),
                        .mBytes = { static_cast<const u8 *>( message->m_pData ), static_cast<usize>( message->m_cbSize ) },
                    } );
                }

                message->Release();
            }
        }
    }

    auto NetworkTransport::Disconnect( const ConnectionID connection, const DisconnectReason reason, const eastl::string_view text ) -> void {
        if ( !Owns( connection ) ) {
            return;
        }

        const eastl::string closing{ text };
        Forget( connection );
        GetApi().CloseConnection( connection, k_ESteamNetConnectionEnd_App_Min + static_cast<i32>( reason ), closing.c_str(), true );
    }

    auto NetworkTransport::Listen( const u16 port, const u32 mostConnections ) -> bool {
        MKT_BEGIN_PROFILER();

        if ( !mIsInitialized || mSocket != k_HSteamListenSocket_Invalid ) {
            return false;
        }

        SteamNetworkingIPAddr address{};
        address.Clear();
        address.m_port = port;
        mSocket = GetApi().CreateListenSocketIP( address, 0, nullptr );
        mMostConnections = mostConnections;

        if ( mSocket == k_HSteamListenSocket_Invalid ) {
            MKT_CORE_LOGGER_ERROR( "Network: can't listen on port {}; another program may use it.", port );
            return false;
        }

        return true;
    }

    auto NetworkTransport::Connect( const eastl::string_view address ) -> ConnectionID {
        MKT_BEGIN_PROFILER();

        const eastl::string text{ address };
        SteamNetworkingIPAddr target{};

        if ( !mIsInitialized || !target.ParseString( text.c_str() ) || target.m_port == 0 ) {
            return kNoConnection;
        }

        const auto connection{ GetApi().ConnectByIPAddress( target, 0, nullptr ) };

        if ( connection == k_HSteamNetConnection_Invalid ) {
            return kNoConnection;
        }

        Adopt( connection );
        return connection;
    }

    auto NetworkTransport::ConnectLocally( NetworkTransport &a, NetworkTransport &b, const bool usesSockets ) -> eastl::pair<ConnectionID, ConnectionID> {
        MKT_BEGIN_PROFILER();

        HSteamNetConnection first{};
        HSteamNetConnection second{};

        if ( !a.mIsInitialized || !b.mIsInitialized || !GetApi().CreateSocketPair( &first, &second, usesSockets, nullptr, nullptr ) ) {
            return {};
        }

        a.Adopt( first );
        b.Adopt( second );
        return { first, second };
    }

    auto NetworkTransport::TakeEvents() -> eastl::vector<ConnectionEvent> {
        return eastl::exchange( mEvents, {} );
    }

    auto NetworkTransport::GetStatistics( const ConnectionID connection ) const -> ConnectionStatistics {
        SteamNetConnectionRealTimeStatus_t status{};

        if ( !Owns( connection ) || GetApi().GetConnectionRealTimeStatus( connection, &status, 0, nullptr ) != k_EResultOK ) {
            return {};
        }

        // Below 0 is "not known yet".
        const auto quality{ status.m_flConnectionQualityLocal < 0.0f ? 1.0f : status.m_flConnectionQualityLocal };
        return {
            .mRoundTrip = static_cast<f32>( eastl::max( status.m_nPing, 0 ) ) / kMillisecondsPerSecond,
            .mJitter = static_cast<f32>( eastl::max( status.m_usecMaxJitter, 0 ) ) / ( kMillisecondsPerSecond * kMillisecondsPerSecond ),
            .mLoss = eastl::clamp( 1.0f - quality, 0.0f, 1.0f ),
            .mBytesIn = status.m_flInBytesPerSec,
            .mBytesOut = status.m_flOutBytesPerSec,
            .mPacketsIn = status.m_flInPacketsPerSec,
            .mPacketsOut = status.m_flOutPacketsPerSec,
            .mWaitingBytes = static_cast<u32>( eastl::max( status.m_cbPendingUnreliable + status.m_cbPendingReliable, 0 ) ),
        };
    }

    auto NetworkTransport::GetAddress( const ConnectionID connection ) const -> eastl::string {
        SteamNetConnectionInfo_t info{};

        if ( !Owns( connection ) || !GetApi().GetConnectionInfo( connection, &info ) ) {
            return {};
        }

        eastl::array<char, SteamNetworkingIPAddr::k_cchMaxString> text{};
        info.m_addrRemote.ToString( text.data(), text.size(), true );
        return eastl::string{ text.data() };
    }

    auto NetworkTransport::IsInitialized() const -> bool {
        return mIsInitialized;
    }

    auto NetworkTransport::Adopt( const ConnectionID connection ) -> void {
        mConnections.push_back( connection );
        GetApi().SetConnectionPollGroup( connection, mPollGroup );
        ConfigureLanes( connection );
    }

    auto NetworkTransport::Forget( const ConnectionID connection ) -> void {
        eastl::erase( mConnections, connection );
    }

    auto NetworkTransport::Owns( const ConnectionID connection ) const -> bool {
        return eastl::find( mConnections.begin(), mConnections.end(), connection ) != mConnections.end();
    }

    auto NetworkTransport::FindAddress( const eastl::string_view text, const u16 port ) -> eastl::optional<eastl::string> {
        MKT_BEGIN_PROFILER();

        // "[::1]:7777", "::1", "10.0.0.2:7777", "name:7777" or "name".
        const auto closing{ text.rfind( ']' ) };
        const auto colon{ text.rfind( ':' ) };
        const bool hasBrackets{ !text.empty() && text.front() == '[' && closing != eastl::string_view::npos };
        const bool isBareIpv6{ !hasBrackets && colon != eastl::string_view::npos && text.find( ':' ) != colon };
        const bool hasPort{ colon != eastl::string_view::npos && !isBareIpv6 && ( !hasBrackets || colon == closing + 1 ) };

        auto host{ hasPort ? text.substr( 0, colon ) : text };
        host = hasBrackets ? host.substr( 1, closing - 1 ) : host;
        const auto service{ hasPort ? eastl::string{ text.substr( colon + 1 ) } : string::Format( "{}", port ) };

        if ( host.empty() ) {
            return eastl::nullopt;
        }

        try {
            asio::io_context context{};
            asio::ip::udp::resolver resolver{ context };
            std::error_code error{};
            const auto results{ resolver.resolve( std::string_view{ host.data(), host.size() }, service.c_str(), error ) };

            if ( error || results.empty() ) {
                return eastl::nullopt;
            }

            // Most home networks still have no way out for IPv6.
            auto chosen{ results.begin()->endpoint() };

            for ( const auto &result: results ) {
                if ( result.endpoint().address().is_v4() ) {
                    chosen = result.endpoint();
                    break;
                }
            }

            const auto address{ chosen.address().to_string() };
            return string::Format( fmt::runtime( chosen.address().is_v4() ? "{}:{}" : "[{}]:{}" ), address, chosen.port() );
        } catch ( const std::exception & ) {
            return eastl::nullopt;
        }
    }

}// namespace mikoto::network
