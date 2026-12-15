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


#include <cctype>

#include "../HeaderTool.hh"

namespace mikoto::headertool {

    static auto IsIdentifierStart( char character ) -> bool {
        return std::isalpha( static_cast<unsigned char>( character ) ) || character == '_';
    }

    static auto IsIdentifierPart( char character ) -> bool {
        return std::isalnum( static_cast<unsigned char>( character ) ) || character == '_';
    }

    // A lexer for what headers declare, not a full C++ lexer: comments and preprocessor lines go,
    // literals stay whole, and "::" is one token.
    auto Tokenize( std::string_view text ) -> std::vector<Token> {
        std::vector<Token> tokens{};
        std::size_t position{};
        int line{ 1 };
        bool lineStart{ true };

        const auto peek{ [&]( std::size_t offset ) -> char {
            return position + offset < text.size() ? text[position + offset] : '\0';
        } };

        while ( position < text.size() ) {
            const char character{ text[position] };

            if ( character == '\n' ) {
                ++line;
                ++position;
                lineStart = true;
                continue;
            }

            if ( std::isspace( static_cast<unsigned char>( character ) ) ) {
                ++position;
                continue;
            }

            // Preprocessor lines, with their continuations.
            if ( character == '#' && lineStart ) {
                while ( position < text.size() && text[position] != '\n' ) {
                    if ( text[position] == '\\' && peek( 1 ) == '\n' ) {
                        ++line;
                        ++position;
                    }

                    ++position;
                }

                continue;
            }

            lineStart = false;

            if ( character == '/' && peek( 1 ) == '/' ) {
                while ( position < text.size() && text[position] != '\n' ) {
                    ++position;
                }

                continue;
            }

            if ( character == '/' && peek( 1 ) == '*' ) {
                position += 2;

                while ( position < text.size() && !( text[position] == '*' && peek( 1 ) == '/' ) ) {
                    line += text[position] == '\n' ? 1 : 0;
                    ++position;
                }

                position += 2;
                continue;
            }

            const auto start{ position };
            const auto startLine{ line };

            // Raw strings: R"delimiter( ... )delimiter".
            if ( character == 'R' && peek( 1 ) == '"' ) {
                const auto open{ text.find( '(', position ) };
                const auto delimiter{ std::string{ ")" } + std::string{ text.substr( position + 2, open - position - 2 ) } + "\"" };
                const auto close{ text.find( delimiter, open ) };
                const auto end{ close == std::string_view::npos ? text.size() : close + delimiter.size() };

                for ( auto index{ position }; index < end; ++index ) {
                    line += text[index] == '\n' ? 1 : 0;
                }

                tokens.push_back( { TokenKind::eString, std::string{ text.substr( open + 1, close - open - 1 ) }, startLine } );
                position = end;
                continue;
            }

            if ( IsIdentifierStart( character ) ) {
                while ( position < text.size() && IsIdentifierPart( text[position] ) ) {
                    ++position;
                }

                tokens.push_back( { TokenKind::eIdentifier, std::string{ text.substr( start, position - start ) }, startLine } );
                continue;
            }

            if ( std::isdigit( static_cast<unsigned char>( character ) ) || ( character == '.' && std::isdigit( static_cast<unsigned char>( peek( 1 ) ) ) ) ) {
                while ( position < text.size() && ( IsIdentifierPart( text[position] ) || text[position] == '.' || text[position] == '\'' ||
                                                    ( ( text[position] == '+' || text[position] == '-' ) && ( text[position - 1] == 'e' || text[position - 1] == 'E' ) ) ) ) {
                    ++position;
                }

                tokens.push_back( { TokenKind::eNumber, std::string{ text.substr( start, position - start ) }, startLine } );
                continue;
            }

            if ( character == '"' || character == '\'' ) {
                std::string value{};
                ++position;

                while ( position < text.size() && text[position] != character ) {
                    if ( text[position] == '\\' && position + 1 < text.size() ) {
                        const char escaped{ text[++position] };
                        value += escaped == 'n' ? '\n' : escaped == 't' ? '\t' : escaped;
                    }
                    else {
                        value += text[position];
                    }

                    ++position;
                }

                ++position;
                tokens.push_back( { character == '"' ? TokenKind::eString : TokenKind::eCharacter, value, startLine } );
                continue;
            }

            if ( character == ':' && peek( 1 ) == ':' ) {
                tokens.push_back( { TokenKind::ePunctuation, "::", startLine } );
                position += 2;
                continue;
            }

            tokens.push_back( { TokenKind::ePunctuation, std::string( 1, character ), startLine } );
            ++position;
        }

        tokens.push_back( { TokenKind::eEnd, {}, line } );
        return tokens;
    }

}// namespace mikoto::headertool
