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

#include <string>
#include <cstdlib>
#include <iterator>

#include <EASTL/utility.h>

#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Networking/Server.hh>
#include <Networking/Utility.hh>

namespace mikoto::network {

    class HttpServer::Session final : public std::enable_shared_from_this<HttpServer::Session> {
    public:
        Session( HttpServer& server, asio::io_context& context )
            : mServer{ server }, mSocket{ context } {
        }

        auto Start() -> void {
            MKT_BEGIN_PROFILER();
            asio::async_read_until( mSocket, mInput, "\r\n\r\n",
                [self = shared_from_this()]( const asio::error_code& error, const core::usize ) {
                if ( error ) {
                    return;
                }

                self->ReadBodyOrDispatch();
            } );
        }

    public:
        asio::ip::tcp::socket mSocket;

    private:
        // [Internal usage]
        auto ReadBodyOrDispatch() -> void {
            MKT_BEGIN_PROFILER();
            const std::string raw{ asio::buffers_begin( mInput.data() ), asio::buffers_end( mInput.data() ) };
            const std::size_t headerEnd{ raw.find( "\r\n\r\n" ) };

            if ( headerEnd == std::string::npos ) {
                WriteError( "400", "Bad Request" );
                return;
            }

            HttpRequest request{};

            if ( !ParseHttpRequest( eastl::string_view{ raw.data(), raw.size() }, request ) ) {
                WriteError( "400", "Bad Request" );
                return;
            }

            const auto contentLength{ GetHttpHeader( request.mHeaders, "content-length" ) };

            if ( !contentLength ) {
                Dispatch();
                return;
            }

            char* end{};
            const unsigned long expected{ std::strtoul( contentLength->c_str(), &end, 10 ) };

            if ( end == contentLength->c_str() || *end != '\0' ) {
                WriteError( "400", "Bad Request" );
                return;
            }

            const core::usize received{ raw.size() - ( headerEnd + 4 ) };

            if ( received >= expected ) {
                Dispatch();
                return;
            }

            asio::async_read( mSocket, mInput, asio::transfer_exactly( expected - received ),
                [self = shared_from_this()]( const asio::error_code& error, const core::usize ) {
                if ( error ) {
                    return;
                }

                self->Dispatch();
            } );
        }

        auto Dispatch() -> void {
            MKT_BEGIN_PROFILER();
            HttpRequest request{};
            const std::string raw{ asio::buffers_begin( mInput.data() ), asio::buffers_end( mInput.data() ) };

            if ( !ParseHttpRequest( eastl::string_view{ raw.data(), raw.size() }, request ) ) {
                WriteError( "400", "Bad Request" );
                return;
            }

            // Deferred handlers answer from other threads, so the write always runs on the socket's executor.
            mServer.Dispatch( request, [self = shared_from_this()]( HttpResponse response ) {
                asio::post( self->mSocket.get_executor(), [self, response = eastl::move( response )]() {
                    self->Write( response );
                } );
            } );
        }

        auto Write( const HttpResponse& response ) -> void {
            MKT_BEGIN_PROFILER();
            mOutput = SerializeHttpResponse( response );
            asio::async_write( mSocket, asio::buffer( mOutput.data(), mOutput.size() ),
                [self = shared_from_this()]( const asio::error_code&, const core::usize ) {
                asio::error_code ignored{};
                self->mSocket.shutdown( asio::ip::tcp::socket::shutdown_both, ignored );
                self->mSocket.close( ignored );
            } );
        }

        auto WriteError( const eastl::string_view status, const eastl::string_view reason ) -> void {
            MKT_BEGIN_PROFILER();
            mOutput = SerializeHttpResponse( HttpResponse{ .mStatus = eastl::string{ status }, .mReason = eastl::string{ reason } } );
            asio::async_write( mSocket, asio::buffer( mOutput.data(), mOutput.size() ),
                [self = shared_from_this()]( const asio::error_code&, const core::usize ) {
                asio::error_code ignored{};
                self->mSocket.close( ignored );
            } );
        }

    private:
        HttpServer& mServer;
        asio::streambuf mInput{};
        eastl::string mOutput{};
    };

    HttpServer::HttpServer( NetworkService& network )
        : mNetwork{ network } {
    }

    HttpServer::~HttpServer() {
        MKT_BEGIN_PROFILER();
        Stop();
        Unregister();
    }

    auto HttpServer::Unregister() -> void {
        if ( !mContextOwner ) {
            return;
        }

        std::lock_guard lock{ mContextOwner->mutex };
        eastl::erase( mContextOwner->servers, this );
        mContextOwner.reset();
    }

    auto HttpServer::Get( const std::string_view path, Handler handler ) -> void {
        MKT_BEGIN_PROFILER();
        mGetRoutes[eastl::string{ path.data(), path.size() }] = eastl::move( handler );
    }

    auto HttpServer::Post( const std::string_view path, Handler handler ) -> void {
        MKT_BEGIN_PROFILER();
        mPostRoutes[eastl::string{ path.data(), path.size() }] = eastl::move( handler );
    }

    auto HttpServer::PostDeferred( const std::string_view path, DeferredHandler handler ) -> void {
        MKT_BEGIN_PROFILER();
        mDeferredRoutes[eastl::string{ path.data(), path.size() }] = eastl::move( handler );
    }

    auto HttpServer::Listen( const std::string_view address, const core::u16 port ) -> bool {
        MKT_BEGIN_PROFILER();

        if ( !mNetwork.IsInitialized() || port == 0 || IsListening() ) {
            return false;
        }

        asio::error_code error{};
        const auto endpoint{ asio::ip::tcp::endpoint{ asio::ip::make_address( std::string{ address }, error ), port } };

        if ( error ) {
            return false;
        }

        mAcceptor = eastl::make_unique<asio::ip::tcp::acceptor>( mNetwork.GetContext() );
        mAcceptor->open( endpoint.protocol(), error );

        if ( !error ) {
            mAcceptor->set_option( asio::socket_base::reuse_address( true ), error );
        }

        if ( !error ) {
            mAcceptor->bind( endpoint, error );
        }

        if ( !error ) {
            mAcceptor->listen( asio::socket_base::max_listen_connections, error );
        }

        if ( error ) {
            mAcceptor.reset();
            return false;
        }

        mStopping = false;

        if ( mContextOwner != mNetwork.mContext ) {
            Unregister();
            mContextOwner = mNetwork.mContext;

            std::lock_guard lock{ mContextOwner->mutex };
            mContextOwner->servers.push_back( this );
        }

        AcceptNext();

        return true;
    }

    auto HttpServer::Stop() -> void {
        MKT_BEGIN_PROFILER();
        mStopping = true;

        if ( mAcceptor ) {
            asio::error_code ignored{};
            mAcceptor->close( ignored );
            mAcceptor.reset();
        }

        // Connections still reading or waiting close on their own executor; a deferred answer for one is dropped.
        std::lock_guard lock{ mSessionsMutex };

        for ( const auto& entry: mSessions ) {
            if ( auto session{ entry.lock() } ) {
                asio::post( session->mSocket.get_executor(), [session]() {
                    asio::error_code ignored{};
                    session->mSocket.close( ignored );
                } );
            }
        }

        mSessions.clear();
    }

    auto HttpServer::IsListening() const -> bool {
        MKT_BEGIN_PROFILER();
        return mAcceptor && mAcceptor->is_open() && !mStopping;
    }

    auto HttpServer::AcceptNext() -> void {
        MKT_BEGIN_PROFILER();

        if ( !IsListening() ) {
            return;
        }

        auto session{ std::make_shared<Session>( *this, mNetwork.GetContext() ) };
        mAcceptor->async_accept( session->mSocket, [this, session]( const asio::error_code& error ) {
            // A connection accepted just as the server stopped is closed instead of read.
            if ( mStopping ) {
                asio::error_code ignored{};
                session->mSocket.close( ignored );
                return;
            }

            if ( !error ) {
                {
                    std::lock_guard lock{ mSessionsMutex };
                    eastl::erase_if( mSessions, []( const std::weak_ptr<Session>& entry ) { return entry.expired(); } );
                    mSessions.push_back( session );
                }

                session->Start();
            }

            if ( !mStopping ) {
                AcceptNext();
            }
        } );
    }

    auto HttpServer::Dispatch( const HttpRequest& request, const Responder& respond ) const -> void {
        MKT_BEGIN_PROFILER();

        if ( request.mMethod != "GET" && request.mMethod != "POST" ) {
            respond( HttpResponse{ .mStatus = "405", .mReason = "Method Not Allowed" } );
            return;
        }

        if ( request.mMethod == "POST" ) {
            if ( const auto deferred{ mDeferredRoutes.find( request.mPath ) }; deferred != mDeferredRoutes.end() ) {
                deferred->second( request, respond );
                return;
            }
        }

        const auto& routes{ request.mMethod == "GET" ? mGetRoutes : mPostRoutes };
        const auto route{ routes.find( request.mPath ) };

        if ( route == routes.end() ) {
            respond( HttpResponse{
                .mBody = "Route not found",
                .mStatus = "404",
                .mReason = "Not Found"
            } );
            return;
        }

        HttpResponse response{};
        route->second( request, response );
        respond( eastl::move( response ) );
    }
}
