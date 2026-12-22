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

#ifndef MIKOTO_NETWORKING_SERVER_HH
#define MIKOTO_NETWORKING_SERVER_HH

#include <mutex>
#include <atomic>
#include <memory>
#include <functional>
#include <string_view>

#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <asio.hpp>

#include <Core/Types.hh>

#include <Networking/HttpRequest.hh>
#include <Networking/HttpResponse.hh>
#include <Networking/NetworkService.hh>

namespace mikoto::network {

    /**
     * @brief Asynchronous HTTP/1.1 server. One request is served per connection.
     *
     * A listening server registers with the NetworkService, which stops it on shutdown. */
    class HttpServer final {
    public:
        using Handler = std::function<void( const HttpRequest&, HttpResponse& )>;

        /** @brief Sends a deferred request's response. Call it once, from any thread. */
        using Responder = std::function<void( HttpResponse )>;

        /** @brief Handles a request whose response comes later, possibly from another thread. */
        using DeferredHandler = std::function<void( const HttpRequest&, Responder )>;

        explicit HttpServer( NetworkService& network );

        auto Get( std::string_view path, Handler handler ) -> void;
        auto Post( std::string_view path, Handler handler ) -> void;

        /**
         * @brief Routes POST requests to a handler that answers later.
         * @param path Request target to match.
         * @param handler Receives the request and the responder that writes the answer.
         */
        auto PostDeferred( std::string_view path, DeferredHandler handler ) -> void;

        auto Stop() -> void;

        MKT_NODISCARD auto IsListening() const -> bool;
        MKT_NODISCARD auto Listen( std::string_view address, core::u16 port ) -> bool;

        ~HttpServer();

    private:
        // [Internal types]
        class Session;

    private:
        // [Internal usage]
        auto AcceptNext() -> void;
        auto Unregister() -> void;
        auto Dispatch( const HttpRequest& request, const Responder& respond ) const -> void;

    private:
        NetworkService& mNetwork;

        eastl::unique_ptr<asio::ip::tcp::acceptor> mAcceptor{};

        // The context this server registered with while listening.
        std::shared_ptr<SocketContext> mContextOwner{};

        // Open connections, closed on Stop. Accepts add to it on the networking thread.
        std::mutex mSessionsMutex{};
        eastl::vector<std::weak_ptr<Session>> mSessions{};

        ankerl::unordered_dense::map<eastl::string, Handler> mGetRoutes{};
        ankerl::unordered_dense::map<eastl::string, Handler> mPostRoutes{};
        ankerl::unordered_dense::map<eastl::string, DeferredHandler> mDeferredRoutes{};

        std::atomic<bool> mStopping{};
    };
}

#endif// MIKOTO_NETWORKING_SERVER_HH
