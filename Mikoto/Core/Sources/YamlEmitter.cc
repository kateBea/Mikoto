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

#include <algorithm>
#include <iterator>

#include <Core/Profiler.hh>
#include <Core/YamlParser.hh>

// How a document is written: two spaces for each level, and quotes only around text that needs them.
//
// The rules follow yaml-cpp's emitter ( Jesse Beder, MIT ), so that files it wrote keep their bytes.
// https://github.com/jbeder/yaml-cpp/blob/yaml-cpp-0.9.0/src/emitter.cpp

namespace mikoto::yaml {
    using namespace core;

    static constexpr usize kIndent{ 2 };
    static constexpr u32 kReplacement{ 0xFFFD }; /**< for bytes that aren't UTF-8 */

    static auto IsOneOf( const char letter, const std::string_view letters ) -> bool {
        return letters.find( letter ) != std::string_view::npos;
    }

    /** Whether text can stand without quotes, and is still read as this text. */
    static auto IsPlain( const std::string_view text, const bool isInFlow ) -> bool {
        static constexpr std::string_view kSpaces{ " \t\n\r" };

        if ( text.empty() || text == "~" || text == "null" || text == "Null" || text == "NULL" || text.back() == ' ' ) {
            return false;
        }

        const auto isLast{ [&]( const usize place ) { return place + 1 == text.size(); } };
        const auto isSpaceAt{ [&]( const usize place ) { return place < text.size() && IsOneOf( text[place], kSpaces ); } };

        if ( IsOneOf( text.front(), " \t\n\r,[]{}#&*!|>'\"%@`" ) ) {
            return false;
        }

        // These begin a list, a key or a value when nothing follows them directly.
        if ( IsOneOf( text.front(), isInFlow ? "-:" : "-?:" ) && ( isLast( 0 ) || isSpaceAt( 1 ) ) ) {
            return false;
        }

        for ( usize place{}; place < text.size(); ++place ) {
            const auto letter{ text[place] };
            const auto byte{ static_cast<unsigned char>( letter ) };
            const auto next{ static_cast<unsigned char>( isLast( place ) ? 0 : text[place + 1] ) };

            // Control characters, also those of two bytes, but for the one that breaks a line.
            if ( byte < 0x20 || byte == 0x7F || ( byte == 0xC2 && next >= 0x80 && next <= 0x9F && next != 0x85 ) ) {
                return false;
            }

            if ( letter == '&' || text.substr( place ).starts_with( "\xEF\xBB\xBF" ) || ( letter == ' ' && next == '#' ) ) {
                return false;
            }

            if ( letter == ':' && ( isLast( place ) || isSpaceAt( place + 1 ) || ( isInFlow && IsOneOf( text[place + 1], ",]}" ) ) ) ) {
                return false;
            }

            if ( isInFlow && IsOneOf( letter, ",?[]{}" ) ) {
                return false;
            }
        }

        return true;
    }

    /** Takes the first character off a text in UTF-8. */
    static auto TakeCharacter( std::string_view &text ) -> u32 {
        const auto first{ static_cast<unsigned char>( text.front() ) };
        text.remove_prefix( 1 );

        if ( first < 0x80 ) {
            return first;
        }

        if ( first < 0xC0 ) {
            return kReplacement;
        }

        // The number of ones at its start tells how many bytes there are.
        const usize following{ first < 0xE0 ? 1u : first < 0xF0 ? 2u : 3u };
        u32 character{ first & ( 0x3Fu >> following ) };

        for ( usize byte{}; byte < following; ++byte ) {
            if ( text.empty() || ( static_cast<unsigned char>( text.front() ) & 0xC0 ) != 0x80 ) {
                return kReplacement;
            }

            character = character << 6 | ( static_cast<unsigned char>( text.front() ) & 0x3Fu );
            text.remove_prefix( 1 );
        }

        const bool isAllowed{ character <= 0x10FFFF && ( character < 0xD800 || character > 0xDFFF ) && ( character & 0xFFFE ) != 0xFFFE &&
                              ( character < 0xFDD0 || character > 0xFDEF ) };
        return isAllowed ? character : kReplacement;
    }

    static auto AppendCharacter( std::string &text, const u32 character ) -> void {
        const auto append{ [&]( const u32 byte ) { text += static_cast<char>( byte ); } };

        if ( character < 0x80 ) {
            append( character );
        }
        else if ( character < 0x800 ) {
            append( 0xC0 | character >> 6 );
            append( 0x80 | ( character & 0x3F ) );
        }
        else if ( character < 0x10000 ) {
            append( 0xE0 | character >> 12 );
            append( 0x80 | ( character >> 6 & 0x3F ) );
            append( 0x80 | ( character & 0x3F ) );
        }
        else {
            append( 0xF0 | character >> 18 );
            append( 0x80 | ( character >> 12 & 0x3F ) );
            append( 0x80 | ( character >> 6 & 0x3F ) );
            append( 0x80 | ( character & 0x3F ) );
        }
    }

    static auto AppendNumbered( std::string &text, const u32 character ) -> void {
        static constexpr std::string_view kDigits{ "0123456789abcdef" };
        const bool isShort{ character < 0xFF };
        text += isShort ? "\\x" : "\\u";

        for ( int shift{ isShort ? 4 : 12 }; shift >= 0; shift -= 4 ) {
            text += kDigits[character >> shift & 0xF];
        }
    }

    static auto Quote( std::string_view text ) -> std::string {
        static constexpr std::string_view kSpecial{ "\"\\\n\t\r\b\f" };
        static constexpr std::string_view kNames{ "\"\\ntrbf" };

        std::string quoted{ "\"" };
        quoted.reserve( text.size() + 2 );

        while ( !text.empty() ) {
            const auto character{ TakeCharacter( text ) };

            if ( const auto place{ character < 0x80 ? kSpecial.find( static_cast<char>( character ) ) : std::string_view::npos }; place != std::string_view::npos ) {
                quoted += '\\';
                quoted += kNames[place];
            }
            else if ( character < 0x20 || ( character >= 0x80 && character <= 0xA0 ) || character == 0xFEFF ) {
                AppendNumbered( quoted, character );
            }
            else {
                AppendCharacter( quoted, character );
            }
        }

        return quoted + '"';
    }

    auto Emitter::c_str() const -> const char * {
        return mText.c_str();
    }

    auto Emitter::size() const -> usize {
        return mText.size();
    }

    auto Emitter::good() const -> bool {
        return mError.empty();
    }

    auto Emitter::GetLastError() const -> const std::string & {
        return mError;
    }

    auto Emitter::GetColumn() const -> usize {
        return mText.size() - mLineStart;
    }

    auto Emitter::IsInFlow() const -> bool {
        return !mGroups.empty() && mGroups.back().mIsFlow;
    }

    auto Emitter::GetIndent( const usize levelsUp ) const -> usize {
        return mGroups.size() > levelsUp ? ( mGroups.size() - levelsUp ) * kIndent : 0;
    }

    auto Emitter::BreakLine() -> void {
        mText += '\n';
        mLineStart = mText.size();
    }

    auto Emitter::IndentTo( const usize column ) -> void {
        if ( GetColumn() < column ) {
            mText.append( column - GetColumn(), ' ' );
        }
    }

    auto Emitter::SpaceOrIndentTo( const bool needsSpace, const usize column ) -> void {
        if ( needsSpace && GetColumn() > 0 ) {
            mText += ' ';
        }

        IndentTo( column );
    }

    auto Emitter::PrepareInFlow() -> void {
        const auto &group{ mGroups.back() };
        const auto indent{ GetIndent( 2 ) };

        if ( !mHasTag ) {
            IndentTo( indent );
            mText += group.mIsMap && group.mCount % 2 == 1 ? ':' : group.mCount > 0 ? ',' : group.mIsMap ? '{' : '[';
        }

        SpaceOrIndentTo( mHasTag || group.mCount > 0, indent );
    }

    auto Emitter::PrepareInSequence( const Kind kind ) -> void {
        if ( !mHasTag ) {
            if ( mGroups.back().mCount > 0 ) {
                BreakLine();
            }

            IndentTo( GetIndent( 1 ) );
            mText += '-';
        }

        // A map begins on the line of its dash.
        if ( kind == Kind::eInline ) {
            SpaceOrIndentTo( mHasTag, GetIndent( 0 ) );
        }
        else if ( kind == Kind::eBlockSequence || mHasTag ) {
            BreakLine();
        }
    }

    auto Emitter::PrepareInMap( const Kind kind ) -> void {
        const auto count{ mGroups.back().mCount };

        if ( count % 2 == 0 ) {
            if ( !mHasTag && count > 0 ) {
                BreakLine();
            }

            SpaceOrIndentTo( mHasTag, GetIndent( 1 ) );
            return;
        }

        if ( !mHasTag ) {
            mText += ':';
        }

        if ( kind == Kind::eInline ) {
            SpaceOrIndentTo( true, GetIndent( 0 ) );
        }
        else {
            BreakLine();
        }
    }

    auto Emitter::Prepare( const Kind kind ) -> void {
        if ( IsInFlow() ) {
            PrepareInFlow();
        }
        else if ( !mGroups.empty() && mGroups.back().mIsMap ) {
            PrepareInMap( kind );
        }
        else if ( !mGroups.empty() ) {
            PrepareInSequence( kind );
        }
        else {
            // Another document follows the first.
            if ( mDocumentCount > 0 && GetColumn() > 0 ) {
                BreakLine();
                mText += "---";
                BreakLine();
            }

            if ( kind == Kind::eInline ) {
                SpaceOrIndentTo( mHasTag, 0 );
            }
            else if ( mHasTag ) {
                BreakLine();
            }
        }
    }

    auto Emitter::FinishValue() -> void {
        ++( mGroups.empty() ? mDocumentCount : mGroups.back().mCount );
        mHasTag = false;
    }

    auto Emitter::Begin( const bool isMap ) -> void {
        const bool isFlow{ mIsFlowAsked || IsInFlow() };
        Prepare( isFlow ? Kind::eInline : isMap ? Kind::eBlockMap : Kind::eBlockSequence );
        FinishValue();
        mIsFlowAsked = false;
        mGroups.push_back( Group{
            .mIsMap = isMap,
            .mIsFlow = isFlow,
        } );
    }

    auto Emitter::End( const bool isMap ) -> void {
        if ( mGroups.empty() || mGroups.back().mIsMap != isMap ) {
            mError = isMap ? "A map ends that wasn't begun." : "A sequence ends that wasn't begun.";
            return;
        }

        const auto &group{ mGroups.back() };
        const bool isEmpty{ group.mCount == 0 };

        // Without anything in it, it is in brackets anyway.
        if ( group.mIsFlow || isEmpty ) {
            if ( isMap || !group.mIsFlow ) {
                IndentTo( GetIndent( 1 ) );
            }

            mText += isEmpty ? isMap ? "{" : "[" : "";
            mText += isMap ? '}' : ']';
        }

        mGroups.pop_back();
        mIsFlowAsked = false;
    }

    auto Emitter::Write( const Token token ) -> Emitter & {
        if ( !good() ) {
            return *this;
        }

        switch ( token ) {
            case Token::eBeginMap:
            case Token::eBeginSequence:
                Begin( token == Token::eBeginMap );
                break;
            case Token::eEndMap:
            case Token::eEndSequence:
                End( token == Token::eEndMap );
                break;
            case Token::eNull:
                WritePlain( "~" );
                break;
            case Token::eFlow:
                mIsFlowAsked = true;
                break;
            case Token::eDoubleQuoted:
                mIsQuoteAsked = true;
                break;
            case Token::eKey:
            case Token::eValue:
                break;
        }

        return *this;
    }

    auto Emitter::WritePlain( const std::string_view text ) -> Emitter & {
        if ( good() ) {
            Prepare( Kind::eInline );
            mText += text;
            FinishValue();
            mIsFlowAsked = false;
            mIsQuoteAsked = false;
        }

        return *this;
    }

    auto Emitter::Write( const std::string_view text ) -> Emitter & {
        return !mIsQuoteAsked && IsPlain( text, IsInFlow() ) ? WritePlain( text ) : WritePlain( Quote( text ) );
    }

    auto Emitter::Write( const Binary &binary ) -> Emitter & {
        WriteTag( "!!binary" );
        return WritePlain( '"' + EncodeBase64( binary.data(), binary.size() ) + '"' );
    }

    auto Emitter::WriteTag( const std::string_view tag ) -> void {
        if ( good() ) {
            Prepare( Kind::eInline );
            mText += tag.starts_with( '!' ) ? std::string{ tag } : "!<" + std::string{ tag } + ">";
            mHasTag = true;
        }
    }
}// namespace mikoto::yaml
