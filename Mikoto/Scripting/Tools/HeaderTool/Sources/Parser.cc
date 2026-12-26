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


#include <array>
#include <string>

#include "MikotoScriptAbi.g.hh"

#include "../HeaderTool.hh"

namespace mikoto::headertool {

    static constexpr std::string_view kClassMarker{ "MKT_CLASS" };
    static constexpr std::string_view kPropertyMarker{ "MKT_PROPERTY" };
    static constexpr std::string_view kFunctionMarker{ "MKT_FUNCTION" };
    static constexpr std::string_view kEnumMarker{ "MKT_ENUM" };
    static constexpr std::string_view kGeneratedBody{ "MKT_GENERATED_BODY" };

    /** Walks one header's tokens, keeping the namespaces it is in. */
    class Parser {
    public:
        Parser( const std::filesystem::path &header, std::vector<Token> tokens ) : mHeader{ header }, mTokens{ std::move( tokens ) } {
        }

        auto Run() -> HeaderContents {
            while ( !At( TokenKind::eEnd ) ) {
                const auto &token{ Current() };

                if ( IsIdentifier( "namespace" ) ) {
                    ParseNamespace();
                }
                else if ( IsIdentifier( kClassMarker ) ) {
                    ParseClass();
                }
                else if ( IsIdentifier( kEnumMarker ) ) {
                    ParseEnum();
                }
                else if ( IsIdentifier( kPropertyMarker ) || IsIdentifier( kFunctionMarker ) ) {
                    throw HeaderError( token.mLine, std::string{ token.mText } + " outside an MKT_CLASS class" );
                }
                else if ( IsPunctuation( "{" ) ) {
                    mScopes.push_back( {} );
                    Advance();
                }
                else if ( IsPunctuation( "}" ) ) {
                    if ( !mScopes.empty() ) {
                        mScopes.pop_back();
                    }

                    Advance();
                }
                else {
                    Advance();
                }
            }

            return std::move( mContents );
        }

    private:
        // [Internal usage]
        auto Current() const -> const Token & {
            return mTokens[mPosition];
        }

        auto At( TokenKind kind ) const -> bool {
            return Current().mKind == kind;
        }

        auto IsIdentifier( std::string_view text ) const -> bool {
            return At( TokenKind::eIdentifier ) && Current().mText == text;
        }

        auto IsPunctuation( std::string_view text ) const -> bool {
            return At( TokenKind::ePunctuation ) && Current().mText == text;
        }

        auto Advance() -> const Token & {
            const auto &token{ mTokens[mPosition] };

            if ( !At( TokenKind::eEnd ) ) {
                ++mPosition;
            }

            return token;
        }

        auto Expect( std::string_view punctuation ) -> void {
            if ( !IsPunctuation( punctuation ) ) {
                throw HeaderError( Current().mLine, "expected '" + std::string{ punctuation } + "'" );
            }

            Advance();
        }

        // namespace a::b { ... }; an anonymous or inline namespace counts too.
        auto ParseNamespace() -> void {
            Advance();
            std::string name{};

            while ( At( TokenKind::eIdentifier ) || IsPunctuation( "::" ) ) {
                name += Current().mText == "inline" ? "" : Current().mText;
                Advance();
            }

            if ( !IsPunctuation( "{" ) ) {
                return;// a namespace alias
            }

            Advance();
            mScopes.push_back( name );
        }

        auto Qualify( const std::string &name ) const -> std::string {
            std::string qualified{};

            for ( const auto &scope: mScopes ) {
                qualified += scope.empty() ? "" : scope + "::";
            }

            return qualified + name;
        }

        // ( Key, Key = value, Key = ( value, value ) ): the marker's arguments.
        auto ParseSpecifiers() -> std::vector<Specifier> {
            Advance();
            Expect( "(" );
            std::vector<Specifier> specifiers{};

            while ( !IsPunctuation( ")" ) ) {
                if ( !At( TokenKind::eIdentifier ) ) {
                    throw HeaderError( Current().mLine, "expected a specifier name" );
                }

                Specifier specifier{ .mKey = Advance().mText, .mLine = Current().mLine };

                if ( IsPunctuation( "=" ) ) {
                    Advance();
                    const bool list{ IsPunctuation( "(" ) };

                    if ( list ) {
                        Advance();
                    }

                    while ( !At( TokenKind::eEnd ) ) {
                        if ( list && IsPunctuation( ")" ) ) {
                            Advance();
                            break;
                        }

                        // A sign joins its number.
                        auto value{ Advance() };

                        if ( value.mText == "-" && At( TokenKind::eNumber ) ) {
                            value = { TokenKind::eNumber, "-" + Advance().mText, value.mLine };
                        }

                        specifier.mValues.push_back( value );

                        if ( list && IsPunctuation( "," ) ) {
                            Advance();
                        }
                        else if ( !list ) {
                            break;
                        }
                    }
                }

                specifiers.push_back( std::move( specifier ) );

                if ( IsPunctuation( "," ) ) {
                    Advance();
                }
                else if ( !IsPunctuation( ")" ) ) {
                    throw HeaderError( Current().mLine, "expected ',' or ')' in the specifiers" );
                }
            }

            Advance();
            return specifiers;
        }

        // MKT_ENUM() enum class Name : type { A, B = 2, C };
        auto ParseEnum() -> void {
            const auto line{ Current().mLine };
            ( void )ParseSpecifiers();

            if ( !IsIdentifier( "enum" ) ) {
                throw HeaderError( line, "MKT_ENUM must come right before an enum" );
            }

            Advance();

            if ( IsIdentifier( "class" ) || IsIdentifier( "struct" ) ) {
                Advance();
            }

            EnumInfo info{ .mName = Qualify( Advance().mText ) };

            while ( !IsPunctuation( "{" ) && !At( TokenKind::eEnd ) ) {
                Advance();
            }

            Expect( "{" );

            // Enumerators: the identifiers that start each comma-separated entry.
            bool expectName{ true };
            int depth{};

            while ( !( depth == 0 && IsPunctuation( "}" ) ) && !At( TokenKind::eEnd ) ) {
                if ( IsPunctuation( "(" ) || IsPunctuation( "{" ) ) {
                    ++depth;
                }
                else if ( IsPunctuation( ")" ) || IsPunctuation( "}" ) ) {
                    --depth;
                }
                else if ( depth == 0 && IsPunctuation( "," ) ) {
                    expectName = true;
                }
                else if ( depth == 0 && expectName && At( TokenKind::eIdentifier ) ) {
                    info.mValues.push_back( Current().mText );
                    expectName = false;
                }

                Advance();
            }

            Expect( "}" );
            mContents.mEnums.push_back( std::move( info ) );
        }

        // MKT_CLASS( ... ) class Name final : public Base { ... };
        auto ParseClass() -> void {
            const auto line{ Current().mLine };
            ClassInfo info{ .mSpecifiers = ParseSpecifiers(), .mHeader = mHeader, .mLine = line };

            if ( !IsIdentifier( "class" ) && !IsIdentifier( "struct" ) ) {
                throw HeaderError( line, "MKT_CLASS must come right before a class" );
            }

            Advance();
            std::string name{};

            // The name is the last identifier before the base list or the body ( after
            // attributes and export macros ).
            while ( !IsPunctuation( ":" ) && !IsPunctuation( "{" ) && !At( TokenKind::eEnd ) ) {
                if ( At( TokenKind::eIdentifier ) && Current().mText != "final" ) {
                    name = Current().mText;
                }

                Advance();
            }

            if ( IsPunctuation( ":" ) ) {
                Advance();

                while ( IsIdentifier( "public" ) || IsIdentifier( "protected" ) || IsIdentifier( "private" ) || IsIdentifier( "virtual" ) ) {
                    Advance();
                }

                int angle{};

                while ( !At( TokenKind::eEnd ) && !( angle == 0 && ( IsPunctuation( "," ) || IsPunctuation( "{" ) ) ) ) {
                    angle += IsPunctuation( "<" ) ? 1 : IsPunctuation( ">" ) ? -1 : 0;
                    info.mBase += Advance().mText;
                }

                while ( !IsPunctuation( "{" ) && !At( TokenKind::eEnd ) ) {
                    Advance();
                }
            }

            info.mName = Qualify( name );
            Expect( "{" );
            ParseClassBody( info );
            mContents.mClasses.push_back( std::move( info ) );
        }

        auto ParseClassBody( ClassInfo &info ) -> void {
            bool generatedBody{};

            while ( !IsPunctuation( "}" ) && !At( TokenKind::eEnd ) ) {
                if ( IsIdentifier( kGeneratedBody ) ) {
                    generatedBody = true;
                    Advance();
                }
                else if ( IsIdentifier( kPropertyMarker ) ) {
                    ParseProperty( info );
                }
                else if ( IsIdentifier( kFunctionMarker ) ) {
                    auto specifiers{ ParseSpecifiers() };
                    info.mFunctions.push_back( { .mName = ReadFunctionName(), .mSpecifiers = std::move( specifiers ) } );
                }
                else if ( IsIdentifier( kClassMarker ) || IsIdentifier( kEnumMarker ) ) {
                    throw HeaderError( Current().mLine, "nested reflected types are not supported; declare them at namespace scope" );
                }
                else if ( IsPunctuation( "{" ) || IsPunctuation( "(" ) ) {
                    SkipBalanced();
                }
                else if ( At( TokenKind::eIdentifier ) ) {
                    MarkMessage( info );
                    Advance();
                }
                else {
                    Advance();
                }
            }

            Expect( "}" );

            if ( !generatedBody ) {
                throw HeaderError( info.mLine, info.mName + " needs MKT_GENERATED_BODY() in its body" );
            }
        }

        // A declaration of a message ( "auto Update() -> void override;" ) sets its bit.
        auto MarkMessage( ClassInfo &info ) const -> void {
            const auto &next{ mTokens[mPosition + 1] };

            if ( next.mKind != TokenKind::ePunctuation || next.mText != "(" ) {
                return;
            }

            for ( std::size_t index{}; index < std::size( scripting::abi::kBehaviourMessageNames ); ++index ) {
                if ( Current().mText == scripting::abi::kBehaviourMessageNames[index] ) {
                    info.mMessages |= std::uint64_t{ 1 } << index;
                }
            }
        }

        // Skips ( ... ) or { ... } with what they hold.
        auto SkipBalanced() -> void {
            int depth{};

            do {
                if ( IsPunctuation( "{" ) || IsPunctuation( "(" ) ) {
                    ++depth;
                }
                else if ( IsPunctuation( "}" ) || IsPunctuation( ")" ) ) {
                    --depth;
                }

                Advance();
            } while ( depth > 0 && !At( TokenKind::eEnd ) );
        }

        // MKT_PROPERTY( ... ) Type mName{ initializer };  The name is the last identifier
        // before the initializer, an array bound or the semicolon.
        auto ParseProperty( ClassInfo &info ) -> void {
            PropertyInfo property{ .mSpecifiers = ParseSpecifiers(), .mLine = Current().mLine };

            while ( !At( TokenKind::eEnd ) && !IsPunctuation( "{" ) && !IsPunctuation( "=" ) && !IsPunctuation( ";" ) && !IsPunctuation( "[" ) ) {
                if ( At( TokenKind::eIdentifier ) ) {
                    property.mName = Current().mText;
                }

                Advance();
            }

            while ( !At( TokenKind::eEnd ) && !IsPunctuation( ";" ) ) {
                if ( IsPunctuation( "{" ) || IsPunctuation( "(" ) ) {
                    SkipBalanced();
                }
                else {
                    Advance();
                }
            }

            if ( property.mName.empty() ) {
                throw HeaderError( property.mLine, "MKT_PROPERTY must come right before a field" );
            }

            info.mProperties.push_back( std::move( property ) );
        }

        // MKT_FUNCTION( ... ) auto Name( ... ) -> T;  The name is the identifier before '('.
        auto ReadFunctionName() -> std::string {
            std::string name{};

            while ( !At( TokenKind::eEnd ) && !IsPunctuation( "(" ) ) {
                name = At( TokenKind::eIdentifier ) ? Current().mText : name;
                Advance();
            }

            if ( name.empty() ) {
                throw HeaderError( Current().mLine, "MKT_FUNCTION must come right before a function" );
            }

            return name;
        }

    private:
        std::filesystem::path mHeader{};
        std::vector<Token> mTokens{};
        std::size_t mPosition{};

        // Each open brace: a namespace's name, or empty for any other block.
        std::vector<std::string> mScopes{};
        HeaderContents mContents{};
    };

    auto ParseHeader( const std::filesystem::path &header, std::string_view text ) -> HeaderContents {
        return Parser{ header, Tokenize( text ) }.Run();
    }

}// namespace mikoto::headertool
