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


#ifndef MIKOTO_SCRIPT_JSON_HH
#define MIKOTO_SCRIPT_JSON_HH

// The JSON native script modules read and write: saved behaviour fields and class schemas.
// Small on purpose ( std only, no dependency for modules ). Numbers keep their text, so an
// actor id ( a 64-bit integer ) survives without passing through a double.

#include <charconv>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace mikoto::script::json {

    /** A JSON value. Whole numbers of 64 bits stay exact, as actors' identifiers need. */
    class Value {
    private:
        // [Internal types]

        // Recursive descent over RFC 8259: https://www.rfc-editor.org/rfc/rfc8259
        class Parser {
        public:
            explicit Parser( std::string_view text ) : mText{ text } {
            }

            auto AtEnd() const -> bool {
                return mPosition == mText.size();
            }

            auto SkipSpace() -> void {
                while ( !AtEnd() && ( mText[mPosition] == ' ' || mText[mPosition] == '\n' || mText[mPosition] == '\r' || mText[mPosition] == '\t' ) ) {
                    ++mPosition;
                }
            }

            auto ParseValue() -> std::optional<Value> {
                SkipSpace();

                if ( AtEnd() ) {
                    return std::nullopt;
                }

                switch ( mText[mPosition] ) {
                    case '{': return ParseObject();
                    case '[': return ParseArray();
                    case '"': {
                        auto text{ ParseString() };
                        return text ? std::optional<Value>{ Value::String( std::move( *text ) ) } : std::nullopt;
                    }
                    case 't': return ParseWord( "true", Value::Bool( true ) );
                    case 'f': return ParseWord( "false", Value::Bool( false ) );
                    case 'n': return ParseWord( "null", Value::Null() );
                    default: return ParseNumber();
                }
            }

        private:
            // [Internal usage]
            auto ParseWord( std::string_view word, Value value ) -> std::optional<Value> {
                if ( mText.substr( mPosition, word.size() ) != word ) {
                    return std::nullopt;
                }

                mPosition += word.size();
                return value;
            }

            auto ParseNumber() -> std::optional<Value> {
                const auto start{ mPosition };

                while ( !AtEnd() && std::string_view{ "+-0123456789.eE" }.find( mText[mPosition] ) != std::string_view::npos ) {
                    ++mPosition;
                }

                if ( mPosition == start ) {
                    return std::nullopt;
                }

                return Value::Number( std::string{ mText.substr( start, mPosition - start ) } );
            }

            auto ParseString() -> std::optional<std::string> {
                static constexpr int kHexDigits{ 4 };
                std::string text{};
                ++mPosition;

                while ( !AtEnd() && mText[mPosition] != '"' ) {
                    const char character{ mText[mPosition++] };

                    if ( character != '\\' ) {
                        text += character;
                        continue;
                    }

                    if ( AtEnd() ) {
                        return std::nullopt;
                    }

                    switch ( const char escaped{ mText[mPosition++] } ) {
                        case 'n': text += '\n'; break;
                        case 'r': text += '\r'; break;
                        case 't': text += '\t'; break;
                        case 'b': text += '\b'; break;
                        case 'f': text += '\f'; break;
                        case 'u': {
                            unsigned code{};

                            if ( mPosition + kHexDigits > mText.size() ||
                                 std::from_chars( mText.data() + mPosition, mText.data() + mPosition + kHexDigits, code, 16 ).ec != std::errc{} ) {
                                return std::nullopt;
                            }

                            mPosition += kHexDigits;
                            AppendUtf8( code, text );
                            break;
                        }
                        default: text += escaped;
                    }
                }

                if ( AtEnd() ) {
                    return std::nullopt;
                }

                ++mPosition;
                return text;
            }

            auto ParseArray() -> std::optional<Value> {
                auto array{ Value::Array() };
                ++mPosition;
                SkipSpace();

                if ( !AtEnd() && mText[mPosition] == ']' ) {
                    ++mPosition;
                    return array;
                }

                while ( true ) {
                    auto element{ ParseValue() };

                    if ( !element ) {
                        return std::nullopt;
                    }

                    array.Add( std::move( *element ) );
                    SkipSpace();

                    if ( AtEnd() ) {
                        return std::nullopt;
                    }

                    if ( mText[mPosition++] == ']' ) {
                        return array;
                    }

                    if ( mText[mPosition - 1] != ',' ) {
                        return std::nullopt;
                    }
                }
            }

            auto ParseObject() -> std::optional<Value> {
                auto object{ Value::Object() };
                ++mPosition;
                SkipSpace();

                if ( !AtEnd() && mText[mPosition] == '}' ) {
                    ++mPosition;
                    return object;
                }

                while ( true ) {
                    SkipSpace();

                    if ( AtEnd() || mText[mPosition] != '"' ) {
                        return std::nullopt;
                    }

                    auto key{ ParseString() };
                    SkipSpace();

                    if ( !key || AtEnd() || mText[mPosition++] != ':' ) {
                        return std::nullopt;
                    }

                    auto member{ ParseValue() };

                    if ( !member ) {
                        return std::nullopt;
                    }

                    object.Set( std::move( *key ), std::move( *member ) );
                    SkipSpace();

                    if ( AtEnd() ) {
                        return std::nullopt;
                    }

                    if ( mText[mPosition++] == '}' ) {
                        return object;
                    }

                    if ( mText[mPosition - 1] != ',' ) {
                        return std::nullopt;
                    }
                }
            }

            // A \u escape as UTF-8; surrogate pairs are not joined ( fields never contain them ).
            static auto AppendUtf8( unsigned code, std::string &text ) -> void {
                if ( code < 0x80 ) {
                    text += static_cast<char>( code );
                }
                else if ( code < 0x800 ) {
                    text += static_cast<char>( 0xC0 | ( code >> 6 ) );
                    text += static_cast<char>( 0x80 | ( code & 0x3F ) );
                }
                else {
                    text += static_cast<char>( 0xE0 | ( code >> 12 ) );
                    text += static_cast<char>( 0x80 | ( ( code >> 6 ) & 0x3F ) );
                    text += static_cast<char>( 0x80 | ( code & 0x3F ) );
                }
            }

        private:
            std::string_view mText{};
            std::size_t mPosition{};
        };

    public:
        enum class Kind : std::uint8_t {
            eNull,
            eBool,
            eNumber,
            eString,
            eArray,
            eObject,
        };

        Value() = default;

        auto GetKind() const -> Kind {
            return mKind;
        }

        auto IsNumber() const -> bool {
            return mKind == Kind::eNumber;
        }

        auto IsString() const -> bool {
            return mKind == Kind::eString;
        }

        auto IsArray() const -> bool {
            return mKind == Kind::eArray;
        }

        auto IsObject() const -> bool {
            return mKind == Kind::eObject;
        }

        auto AsBool( bool fallback = false ) const -> bool {
            return mKind == Kind::eBool ? mFlag : fallback;
        }

        /** The number as Number ( an integer or floating-point type ), if it is one and fits. */
        template<typename Number>
        auto As() const -> std::optional<Number> {
            if ( mKind != Kind::eNumber ) {
                return std::nullopt;
            }

            Number number{};
            const auto *begin{ mText.data() };
            const auto *end{ begin + mText.size() };
            const auto [last, error]{ std::from_chars( begin, end, number ) };

            if ( error == std::errc{} && last == end ) {
                return number;
            }

            // An integer field saved as "2.0", or a float saved as an integer: go through double.
            double wide{};

            if ( std::from_chars( begin, end, wide ).ec != std::errc{} ) {
                return std::nullopt;
            }

            return static_cast<Number>( wide );
        }

        auto AsString() const -> const std::string & {
            static const std::string empty{};
            return mKind == Kind::eString ? mText : empty;
        }

        auto GetElements() const -> const std::vector<Value> & {
            return mElements;
        }

        auto Add( Value element ) -> Value & {
            mElements.push_back( std::move( element ) );
            return mElements.back();
        }

        auto GetMembers() const -> const std::vector<std::pair<std::string, Value>> & {
            return mMembers;
        }

        /** The member @p name of an object, or nullptr. */
        auto Find( std::string_view name ) const -> const Value * {
            for ( const auto &[key, member]: mMembers ) {
                if ( key == name ) {
                    return &member;
                }
            }

            return nullptr;
        }

        auto Set( std::string name, Value member ) -> void {
            for ( auto &[key, existing]: mMembers ) {
                if ( key == name ) {
                    existing = std::move( member );
                    return;
                }
            }

            mMembers.emplace_back( std::move( name ), std::move( member ) );
        }

        /** Compact JSON text. */
        auto Write() const -> std::string {
            std::string out{};
            Write( out );
            return out;
        }

        auto Write( std::string &out ) const -> void {
            switch ( mKind ) {
                case Kind::eNull: out += "null"; return;
                case Kind::eBool: out += mFlag ? "true" : "false"; return;
                case Kind::eNumber: out += mText; return;
                case Kind::eString: WriteString( mText, out ); return;
                case Kind::eArray:
                    out += '[';

                    for ( std::size_t index{}; index < mElements.size(); ++index ) {
                        out += index > 0 ? "," : "";
                        mElements[index].Write( out );
                    }

                    out += ']';
                    return;
                case Kind::eObject:
                    out += '{';

                    for ( std::size_t index{}; index < mMembers.size(); ++index ) {
                        out += index > 0 ? "," : "";
                        WriteString( mMembers[index].first, out );
                        out += ':';
                        mMembers[index].second.Write( out );
                    }

                    out += '}';
                    return;
            }
        }

        static auto Null() -> Value {
            return {};
        }

        static auto Bool( bool flag ) -> Value {
            Value value{};
            value.mKind = Kind::eBool;
            value.mFlag = flag;
            return value;
        }

        /** A number, from its JSON text ( "12", "-0.5", "1e3" ). */
        static auto Number( std::string text ) -> Value {
            Value value{};
            value.mKind = Kind::eNumber;
            value.mText = std::move( text );
            return value;
        }

        template<typename Number>
        static auto From( Number number ) -> Value {
            char buffer[32]{};
            const auto [end, error]{ std::to_chars( buffer, buffer + sizeof( buffer ), number ) };
            return Value::Number( std::string{ buffer, error == std::errc{} ? end : buffer } );
        }

        static auto String( std::string text ) -> Value {
            Value value{};
            value.mKind = Kind::eString;
            value.mText = std::move( text );
            return value;
        }

        static auto Array() -> Value {
            Value value{};
            value.mKind = Kind::eArray;
            return value;
        }

        static auto Object() -> Value {
            Value value{};
            value.mKind = Kind::eObject;
            return value;
        }

        /** The value of @p text, or nothing when it is not valid JSON. */
        static auto Parse( std::string_view text ) -> std::optional<Value> {
            Parser parser{ text };
            auto value{ parser.ParseValue() };
            parser.SkipSpace();
            return value && parser.AtEnd() ? value : std::nullopt;
        }

    private:
        // [Internal usage]
        static auto WriteString( std::string_view text, std::string &out ) -> void {
            static constexpr char kHex[]{ "0123456789abcdef" };
            static constexpr unsigned char kFirstPrintable{ 0x20 };
            out += '"';

            for ( const char character: text ) {
                switch ( character ) {
                    case '"': out += "\\\""; break;
                    case '\\': out += "\\\\"; break;
                    case '\n': out += "\\n"; break;
                    case '\r': out += "\\r"; break;
                    case '\t': out += "\\t"; break;
                    default:
                        if ( static_cast<unsigned char>( character ) < kFirstPrintable ) {
                            out += "\\u00";
                            out += kHex[( character >> 4 ) & 0xF];
                            out += kHex[character & 0xF];
                        }
                        else {
                            out += character;
                        }
                }
            }

            out += '"';
        }

    private:
        Kind mKind{ Kind::eNull };
        bool mFlag{};
        std::string mText{};
        std::vector<Value> mElements{};
        std::vector<std::pair<std::string, Value>> mMembers{};
    };

}// namespace mikoto::script::json

#endif// MIKOTO_SCRIPT_JSON_HH
