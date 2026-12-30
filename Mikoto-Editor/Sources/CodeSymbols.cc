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

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <Application/CodeSymbols.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    using imgui::TextLanguage;

    auto TrimSpaces( const eastl::string_view text ) -> eastl::string_view {
        constexpr eastl::string_view kSpaces{ " \t\r" };

        const auto first{ text.find_first_not_of( kSpaces ) };

        if ( first == eastl::string_view::npos ) {
            return {};
        }

        return text.substr( first, text.find_last_not_of( kSpaces ) - first + 1 );
    }

    // Lines of C# and C++ that start with one of these hold a statement, not a function.
    static constexpr eastl::array<eastl::string_view, 19> kStatementWords{
        "if", "else", "for", "foreach", "while", "do", "switch", "case", "default", "return",
        "catch", "try", "throw", "using", "lock", "new", "delete", "await", "co_return"
    };

    MKT_NODISCARD static auto IsWordLetter( const char letter ) -> bool {
        const bool isLetter{ ( letter >= 'a' && letter <= 'z' ) || ( letter >= 'A' && letter <= 'Z' ) };
        return isLetter || ( letter >= '0' && letter <= '9' ) || letter == '_';
    }

    MKT_NODISCARD static auto GetFirstWord( const eastl::string_view text ) -> eastl::string_view {
        usize length{};

        while ( length < text.size() && IsWordLetter( text[length] ) ) {
            ++length;
        }

        return text.substr( 0, length );
    }

    // The name that ends right before @p end, with what qualifies it: `Player::Update`, `Player.Update`, `Player:Update`.
    MKT_NODISCARD static auto GetNameBefore( const eastl::string_view text, const usize end ) -> eastl::string_view {
        const auto head{ TrimSpaces( text.substr( 0, end ) ) };
        auto begin{ head.size() };

        while ( begin > 0 && ( IsWordLetter( head[begin - 1] ) || head[begin - 1] == ':' || head[begin - 1] == '.' || head[begin - 1] == '~' ) ) {
            --begin;
        }

        return head.substr( begin );
    }

    // `function Player:Update(`, `local function Update(` and `Update = function(`.
    MKT_NODISCARD static auto GetLuaSymbol( const eastl::string_view line ) -> eastl::string_view {
        constexpr eastl::string_view kFunction{ "function" };

        const auto keyword{ line.find( kFunction ) };
        const auto parenthesis{ line.find( '(' ) };

        if ( keyword == eastl::string_view::npos || parenthesis == eastl::string_view::npos || parenthesis < keyword || line.starts_with( "--" ) ) {
            return {};
        }

        const auto before{ TrimSpaces( line.substr( 0, keyword ) ) };

        if ( before.empty() || before == "local" ) {
            return TrimSpaces( line.substr( keyword + kFunction.size(), parenthesis - keyword - kFunction.size() ) );
        }

        return before.ends_with( '=' ) ? GetNameBefore( before, before.size() - 1 ) : eastl::string_view{};
    }

    // `class Player : Behaviour`, `public enum State`.
    MKT_NODISCARD static auto GetTypeSymbol( const eastl::string_view line ) -> eastl::string_view {
        constexpr eastl::array<eastl::string_view, 5> kTypeWords{ "class", "struct", "enum", "interface", "record" };

        bool namesType{};
        usize position{};

        while ( position < line.size() ) {
            if ( !IsWordLetter( line[position] ) ) {
                if ( line[position] != ' ' ) {
                    return {};
                }

                ++position;
                continue;
            }

            const auto word{ GetFirstWord( line.substr( position ) ) };
            const bool isTypeWord{ eastl::find( kTypeWords.begin(), kTypeWords.end(), word ) != kTypeWords.end() };

            if ( namesType && !isTypeWord ) {
                return word;
            }

            namesType |= isTypeWord;
            position += word.size();
        }

        return {};
    }

    // A C# or C++ function starts with its type or an access word, and its line ends with its parameters or its body.
    MKT_NODISCARD static auto GetFunctionSymbol( const eastl::string_view line ) -> eastl::string_view {
        const auto parenthesis{ line.find( '(' ) };

        if ( parenthesis == eastl::string_view::npos || line.substr( 0, parenthesis ).find( '=' ) != eastl::string_view::npos ) {
            return {};
        }

        const bool opensBody{ line.ends_with( '{' ) || line.ends_with( ')' ) || line.ends_with( "const" ) || line.find( "=>" ) != eastl::string_view::npos };
        const auto name{ GetNameBefore( line, parenthesis ) };
        const auto type{ TrimSpaces( line.substr( 0, static_cast<usize>( name.data() - line.data() ) ) ) };

        if ( !opensBody || name.empty() || type.empty() || name.find( '.' ) != eastl::string_view::npos ) {
            return {};
        }

        const auto last{ type.back() };
        return IsWordLetter( last ) || last == '>' || last == '*' || last == '&' || last == ']' || last == '?' ? name : eastl::string_view{};
    }

    MKT_NODISCARD static auto GetSymbol( eastl::string_view line, const TextLanguage language ) -> eastl::string_view {
        line = TrimSpaces( line );

        if ( language == TextLanguage::eLua ) {
            return GetLuaSymbol( line );
        }

        line = TrimSpaces( line.substr( 0, line.find( "//" ) ) );

        // Comments, attributes and directives.
        if ( line.empty() || line.front() == '*' || line.front() == '/' || line.front() == '[' || line.front() == '#' || line.front() == '}' ) {
            return {};
        }

        if ( eastl::find( kStatementWords.begin(), kStatementWords.end(), GetFirstWord( line ) ) != kStatementWords.end() ) {
            return {};
        }

        if ( !line.ends_with( ';' ) ) {
            if ( const auto type{ GetTypeSymbol( line ) }; !type.empty() ) {
                return type;
            }
        }

        return GetFunctionSymbol( line );
    }

    auto FindCodeSymbols( const eastl::string_view text, const TextLanguage language ) -> eastl::vector<CodeSymbol> {
        eastl::vector<CodeSymbol> symbols{};

        ForEachLine( text, [&symbols, language]( const eastl::string_view line, const i32 number ) {
            if ( const auto name{ GetSymbol( line, language ) }; !name.empty() ) {
                symbols.push_back( { .mName = eastl::string{ name }, .mLine = number } );
            }
        } );

        return symbols;
    }

}// namespace mikoto::editor
