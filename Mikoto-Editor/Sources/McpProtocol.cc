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


#include <random>

#include <Mcp/McpProtocol.hh>

// https://modelcontextprotocol.io/docs/2026-07-28/learn/architecture

namespace mikoto::editor::mcp {

    static constexpr std::string_view kBase64Alphabet{ "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/" };
    static constexpr std::string_view kBase64HeaderPrefix{ "=?base64?" };
    static constexpr std::string_view kBase64HeaderSuffix{ "?=" };
    static constexpr std::string_view kHexDigits{ "0123456789abcdef" };
    static constexpr core::usize kTokenBytes{ 32 };

    // Base64 packs three bytes ( 24 bits ) into four 6-bit symbols.
    static constexpr core::u32 kSymbolBits{ 6 };
    static constexpr core::u32 kSymbolMask{ 0x3F };
    static constexpr core::u32 kByteBits{ 8 };
    static constexpr core::u32 kByteMask{ 0xFF };
    static constexpr core::u32 kNibbleBits{ 4 };
    static constexpr core::u32 kNibbleMask{ 0xF };

    auto MakeResult( const nlohmann::json& id, nlohmann::json result ) -> nlohmann::json {
        return nlohmann::json{ { "jsonrpc", "2.0" }, { "id", id }, { "result", std::move( result ) } };
    }

    auto MakeError( const nlohmann::json& id, const ErrorCode code, const std::string_view message, nlohmann::json data ) -> nlohmann::json {
        nlohmann::json error{ { "code", static_cast<core::i32>( code ) }, { "message", message } };

        if ( !data.is_null() ) {
            error["data"] = std::move( data );
        }

        return nlohmann::json{ { "jsonrpc", "2.0" }, { "id", id }, { "error", std::move( error ) } };
    }

    auto EncodeBase64( const eastl::span<const core::u8> bytes ) -> std::string {
        std::string text{};
        text.reserve( ( bytes.size() + 2 ) / 3 * 4 );
        core::u32 buffer{};
        core::u32 bits{};

        for ( const core::u8 byte: bytes ) {
            buffer = ( buffer << kByteBits ) | byte;
            bits += kByteBits;

            while ( bits >= kSymbolBits ) {
                bits -= kSymbolBits;
                text.push_back( kBase64Alphabet[( buffer >> bits ) & kSymbolMask] );
            }
        }

        if ( bits > 0 ) {
            text.push_back( kBase64Alphabet[( buffer << ( kSymbolBits - bits ) ) & kSymbolMask] );
        }

        while ( text.size() % 4 != 0 ) {
            text.push_back( '=' );
        }

        return text;
    }

    auto DecodeBase64( const std::string_view text, std::string& bytes ) -> bool {
        bytes.clear();
        core::u32 buffer{};
        core::u32 bits{};

        for ( const char symbol: text ) {
            if ( symbol == '=' ) {
                break;
            }

            const auto value{ kBase64Alphabet.find( symbol ) };

            if ( value == std::string_view::npos ) {
                return false;
            }

            buffer = ( buffer << kSymbolBits ) | static_cast<core::u32>( value );
            bits += kSymbolBits;

            if ( bits >= kByteBits ) {
                bits -= kByteBits;
                bytes.push_back( static_cast<char>( ( buffer >> bits ) & kByteMask ) );
            }
        }

        return true;
    }

    auto DecodeHeaderValue( const std::string_view value ) -> std::string {
        if ( !value.starts_with( kBase64HeaderPrefix ) || !value.ends_with( kBase64HeaderSuffix ) ||
             value.size() < kBase64HeaderPrefix.size() + kBase64HeaderSuffix.size() ) {
            return std::string{ value };
        }

        const auto encoded{ value.substr( kBase64HeaderPrefix.size(), value.size() - kBase64HeaderPrefix.size() - kBase64HeaderSuffix.size() ) };
        std::string decoded{};
        return DecodeBase64( encoded, decoded ) ? decoded : std::string{ value };
    }

    auto MakeRandomToken() -> std::string {
        std::random_device device{};
        std::string token{};
        token.reserve( kTokenBytes * 2 );

        for ( core::usize index{}; index < kTokenBytes; ++index ) {
            const auto byte{ device() & kByteMask };
            token.push_back( kHexDigits[byte >> kNibbleBits] );
            token.push_back( kHexDigits[byte & kNibbleMask] );
        }

        return token;
    }
}// namespace mikoto::editor::mcp
