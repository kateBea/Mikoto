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


#ifndef MIKOTO_MCP_MCP_PROTOCOL_HH
#define MIKOTO_MCP_MCP_PROTOCOL_HH

#include <array>
#include <string>
#include <string_view>

#include <EASTL/span.h>

#include <nlohmann/json.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>

// Model Context Protocol: the JSON-RPC messages agents send to the editor.
// https://modelcontextprotocol.io/specification/2026-07-28
namespace mikoto::editor::mcp {

    /** The modern revision is stateless: every request names its version in _meta. */
    inline constexpr std::string_view kModernVersion{ "2026-07-28" };

    /**
     * Legacy revisions open with an initialize handshake. The first is the one offered
     * to a client that asks for a version this list does not hold.
     */
    inline constexpr std::array<std::string_view, 3> kLegacyVersions{ "2025-11-25", "2025-06-18", "2025-03-26" };

    inline constexpr std::string_view kServerName{ "mikoto-editor" };
    inline constexpr std::string_view kServerTitle{ "Mikoto Editor" };
    inline constexpr std::string_view kServerVersion{ "1.0.0" };

    inline constexpr std::string_view kMetaProtocolVersion{ "io.modelcontextprotocol/protocolVersion" };
    inline constexpr std::string_view kMetaClientInfo{ "io.modelcontextprotocol/clientInfo" };
    inline constexpr std::string_view kMetaServerInfo{ "io.modelcontextprotocol/serverInfo" };

    /** How long clients may cache list and discovery results. */
    inline constexpr core::i64 kListCacheMilliseconds{ 0 };
    inline constexpr core::i64 kDiscoverCacheMilliseconds{ 60'000 };

    /** JSON-RPC's error codes and the protocol's own. */
    enum class ErrorCode : core::i32 {
        eParseError = -32700,
        eInvalidRequest = -32600,
        eMethodNotFound = -32601,
        eInvalidParams = -32602,
        eInternalError = -32603,
        eHeaderMismatch = -32020,
        eUnsupportedProtocolVersion = -32022,
    };

    /**
     * Builds a JSON-RPC success response.
     * @param id Request id, copied as sent.
     * @param result Result object.
     */
    MKT_NODISCARD auto MakeResult( const nlohmann::json& id, nlohmann::json result ) -> nlohmann::json;

    /**
     * Builds a JSON-RPC error response.
     * @param id Request id, or null when the request could not be read.
     * @param code Error code.
     * @param message Short description.
     * @param data Optional details.
     */
    MKT_NODISCARD auto MakeError( const nlohmann::json& id, ErrorCode code, std::string_view message, nlohmann::json data = nullptr ) -> nlohmann::json;

    /** Encodes bytes as standard Base64 with padding. */
    MKT_NODISCARD auto EncodeBase64( eastl::span<const core::u8> bytes ) -> std::string;

    /**
     * Decodes standard Base64; padding is optional.
     * @param[out] bytes Receives the decoded bytes.
     * @returns False on a character outside the alphabet.
     */
    MKT_NODISCARD auto DecodeBase64( std::string_view text, std::string& bytes ) -> bool;

    /** Decodes a header value written as =?base64?...?=; other values pass through. */
    MKT_NODISCARD auto DecodeHeaderValue( std::string_view value ) -> std::string;

    /** Makes a random secret: 32 bytes from the system's random device, as hex. */
    MKT_NODISCARD auto MakeRandomToken() -> std::string;

    /**
     * Reads a member of a JSON object, or the fallback when it is absent or of another type.
     * @param object Object to read; anything else yields the fallback.
     * @param key Member name.
     * @param fallback Value used when the member cannot be read as T.
     */
    template<typename T>
    MKT_NODISCARD auto GetMember( const nlohmann::json& object, std::string_view key, T fallback ) -> T {
        if ( !object.is_object() ) {
            return fallback;
        }

        const auto member{ object.find( key ) };

        if ( member == object.end() || member->is_null() ) {
            return fallback;
        }

        try {
            return member->get<T>();
        } catch ( const nlohmann::json::exception& ) {
            return fallback;
        }
    }
}// namespace mikoto::editor::mcp

#endif// MIKOTO_MCP_MCP_PROTOCOL_HH
