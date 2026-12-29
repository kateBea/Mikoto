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

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <imgui.h>

#include <SDL3/SDL_misc.h>

#include <Core/Types.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Math/Math.hh>

#include <Text/LocalizationService.hh>

#include <Application/MarkdownView.hh>

namespace mikoto::editor::markdown {
    using namespace mikoto::core;

    // Everything below is in sizes of the text it belongs to, unless it says otherwise.

    // Prose is a little larger than the labels around it, with more room between its lines.
    static constexpr f32 kProseScale{ 1.05f };
    static constexpr f32 kLineSpacing{ 1.5f };
    static constexpr f32 kChipLineSpacing{ 1.95f }; /**< Of text that has names in it. */
    static constexpr f32 kBlockSpacing{ 0.75f };
    static constexpr f32 kItemSpacing{ 0.3f };

    // Heading sizes against the text, from # to ###; deeper levels use the last.
    static constexpr eastl::array<f32, 3> kHeadingScales{ 1.4f, 1.2f, 1.1f };
    static constexpr usize kMaxHeadingLevel{ 6 };

    static constexpr f32 kListIndent{ 1.4f };
    static constexpr usize kListIndentSpaces{ 2 };
    static constexpr eastl::string_view kContinuation{ "  " };
    static constexpr f32 kBulletRadius{ 0.15f };
    static constexpr f32 kBulletCenter{ 0.45f };

    static constexpr f32 kQuoteIndent{ 0.9f };
    static constexpr f32 kQuoteBarWidth{ 0.18f };

    static constexpr f32 kCodeScale{ 0.95f };
    static constexpr f32 kCodeLineSpacing{ 1.5f };
    static constexpr f32 kCodePadding{ 0.8f };
    static constexpr f32 kCodeRounding{ 0.4f };

    // A name in the text.
    static constexpr f32 kChipScale{ 0.94f };
    static constexpr f32 kChipHeight{ 1.5f };
    static constexpr f32 kChipPadding{ 0.42f };
    static constexpr f32 kChipRounding{ 0.35f };
    static constexpr f32 kChipIconScale{ 0.92f };
    static constexpr f32 kChipArrowScale{ 0.75f };
    static constexpr f32 kChipGap{ 0.35f };
    static constexpr f32 kQuietChipAlpha{ 0.3f };

    // Tables.
    static constexpr f32 kCellPadding{ 0.55f };
    static constexpr f32 kColumnGap{ 1.3f };
    static constexpr f32 kLongestNumber{ 9.0f };
    static constexpr f32 kStackedNameWidth{ 0.34f }; /**< Of the width, at most. */

    // Strong text without a face of its own is drawn twice, the copy this far to the right.
    static constexpr f32 kStrongOffset{ 0.045f };

    static constexpr eastl::string_view kFence{ "```" };
    static constexpr eastl::string_view kSpaces{ " \t" };
    static constexpr eastl::string_view kRuleMarks{ "-*_" };
    static constexpr eastl::string_view kBulletMarks{ "-*+" };
    static constexpr eastl::string_view kTableEdge{ "|" };
    static constexpr eastl::string_view kTableAlignment{ "-: " };
    static constexpr eastl::string_view kNameBreaks{ "_/\\.:-" }; /**< Where a name may go on in the next line. */
    static constexpr usize kRuleLength{ 3 };

    static constexpr eastl::string_view kTaskOpen{ "[ ] " };
    static constexpr eastl::string_view kTaskDone{ "[x] " };
    static constexpr eastl::string_view kTaskDoneUpper{ "[X] " };
    static constexpr eastl::string_view kTaskActive{ "[~] " };

    static constexpr eastl::string_view kHttp{ "http://" };
    static constexpr eastl::string_view kHttps{ "https://" };

    // Inline styles; they combine.
    static constexpr u8 kPlain{ 0 };
    static constexpr u8 kStrong{ 1 << 0 };
    static constexpr u8 kEmphasis{ 1 << 1 };
    static constexpr u8 kCode{ 1 << 2 };
    static constexpr u8 kLink{ 1 << 3 };

    /** Text of one style. */
    struct Run {
        eastl::string_view mText{};
        u8 mStyle{};
        eastl::string_view mUrl{};
        eastl::optional<Target> mTarget{};
    };

    /** The faces that one text is written with. */
    struct Fonts {
        ImFont *mText{};
        ImFont *mStrong{}; /**< Null when the interface font has no such weight. */
        ImFont *mCode{};
        f32 mSize{};
    };

    /** What stays the same in the whole document. */
    struct Document {
        Fonts mFonts{};
        const TargetFinder *mFinder{};
        ImU32 mColor{};
        ImU32 mQuiet{};
        i32 mNextId{};
    };

    /** A word, or as much of a name as fits on one line. */
    struct Piece {
        eastl::string_view mText{};
        u32 mRun{};
        u32 mLine{};
        f32 mPosition{};
        f32 mWidth{};
        bool mStartsName{};
        bool mEndsName{};
    };

    /** Where the words of a text go. */
    struct Layout {
        eastl::vector<Run> mRuns{};
        eastl::vector<Piece> mPieces{};
        eastl::vector<f32> mLineWidths{};
        f32 mSize{};
        f32 mLineHeight{};

        MKT_NODISCARD auto GetHeight() const -> f32 {
            return static_cast<f32>( mLineWidths.size() ) * mLineHeight;
        }

        MKT_NODISCARD auto GetWidth() const -> f32 {
            return *eastl::max_element( mLineWidths.begin(), mLineWidths.end() );
        }
    };

    enum class Block : u8 {
        eNone,
        eParagraph,
        eHeading,
        eList,
        eQuote,
        eRule,
        eCode,
        eTable,
    };

    // =================================================
    // Reading

    static auto Trim( const eastl::string_view text ) -> eastl::string_view {
        const auto first{ text.find_first_not_of( kSpaces ) };

        if ( first == eastl::string_view::npos ) {
            return {};
        }

        return text.substr( first, text.find_last_not_of( kSpaces ) - first + 1 );
    }

    static auto SplitLines( const eastl::string_view text ) -> eastl::vector<eastl::string_view> {
        eastl::vector<eastl::string_view> lines{};

        for ( usize start{}; start <= text.size(); ) {
            auto end{ text.find( '\n', start ) };
            end = end == eastl::string_view::npos ? text.size() : end;
            auto line{ text.substr( start, end - start ) };
            line.remove_suffix( line.ends_with( '\r' ) ? 1 : 0 );
            lines.push_back( line );
            start = end + 1;
        }

        return lines;
    }

    static auto IsWordCharacter( const char character ) -> bool {
        return std::isalnum( static_cast<unsigned char>( character ) ) != 0;
    }

    // Splits a line into styled runs. A marker only opens when the text also closes it later.
    static auto ParseInline( const eastl::string_view text, const u8 base ) -> eastl::vector<Run> {
        eastl::vector<Run> runs{};
        u8 style{ base };
        usize start{};

        const auto flush{ [&]( const usize end ) {
            if ( end > start ) {
                runs.push_back( { .mText = text.substr( start, end - start ), .mStyle = style } );
            }
        } };

        for ( usize index{}; index < text.size(); ) {
            const char character{ text[index] };
            const auto pair{ text.substr( index, 2 ) };

            // Code spans keep what they hold as written.
            if ( character == '`' ) {
                if ( const auto close{ text.find( '`', index + 1 ) }; close != eastl::string_view::npos ) {
                    flush( index );
                    runs.push_back( { .mText = text.substr( index + 1, close - index - 1 ), .mStyle = static_cast<u8>( style | kCode ) } );
                    index = start = close + 1;
                    continue;
                }
            }
            else if ( pair == "**" || pair == "__" ) {
                if ( ( style & kStrong & ~base ) != 0 || text.find( pair, index + 2 ) != eastl::string_view::npos ) {
                    flush( index );
                    style = static_cast<u8>( ( style ^ kStrong ) | base );
                    index = start = index + pair.size();
                    continue;
                }
            }
            else if ( character == '*' || character == '_' ) {
                // Emphasis hugs a word on both ends, so snake_case and "a * b" stay as written.
                const bool opening{ ( style & kEmphasis ) == 0 && ( index == 0 || !IsWordCharacter( text[index - 1] ) ) &&
                                    index + 1 < text.size() && text[index + 1] != ' ' && text.find( character, index + 1 ) != eastl::string_view::npos };
                const bool closing{ ( style & kEmphasis ) != 0 && index > 0 && text[index - 1] != ' ' &&
                                    ( index + 1 == text.size() || !IsWordCharacter( text[index + 1] ) ) };

                if ( opening || closing ) {
                    flush( index );
                    style ^= kEmphasis;
                    index = start = index + 1;
                    continue;
                }
            }
            else if ( character == '[' ) {
                const auto middle{ text.find( "](", index + 1 ) };
                const auto close{ middle == eastl::string_view::npos ? eastl::string_view::npos : text.find( ')', middle + 2 ) };

                if ( close != eastl::string_view::npos ) {
                    flush( index );
                    runs.push_back( {
                        .mText = text.substr( index + 1, middle - index - 1 ),
                        .mStyle = static_cast<u8>( style | kLink ),
                        .mUrl = text.substr( middle + 2, close - middle - 2 ),
                    } );
                    index = start = close + 1;
                    continue;
                }
            }

            ++index;
        }

        flush( text.size() );
        return runs;
    }

    // =================================================
    // Text

    static auto GetFonts() -> Fonts {
        auto *service{ imgui::ImGuiService::GetPtr() };
        Fonts fonts{
            .mText = ImGui::GetFont(),
            .mStrong = service->GetStrongFont(),
            .mSize = ImGui::GetFontSize() * kProseScale,
        };

        const auto code{ service->PushCodeFont() };
        fonts.mCode = ImGui::GetFont();
        return fonts;
    }

    // An empty view may hold no pointer, and ImGui reads a null end as "until the terminator".
    static auto MeasureText( ImFont *font, const f32 size, const eastl::string_view text ) -> f32 {
        return text.empty() ? 0.0f : font->CalcTextSizeA( size, FLT_MAX, 0.0f, text.data(), text.data() + text.size() ).x;
    }

    static auto WriteText( ImFont *font, const f32 size, const ImVec2 &position, const ImU32 color, const eastl::string_view text ) -> void {
        if ( !text.empty() ) {
            ImGui::GetWindowDrawList()->AddText( font, size, position, color, text.data(), text.data() + text.size() );
        }
    }

    // Only web links open: an agent's text decides the target.
    static auto OpenLink( const eastl::string_view url ) -> void {
        if ( url.starts_with( kHttp ) || url.starts_with( kHttps ) ) {
            ( void )SDL_OpenURL( eastl::string{ url }.c_str() );
        }
    }

    static auto GetFont( const Fonts &fonts, const u8 style ) -> ImFont * {
        return ( style & kStrong ) != 0 && ( style & kCode ) == 0 && fonts.mStrong ? fonts.mStrong : fonts.mText;
    }

    // What a name needs beside its text: before it, and after it.
    static auto GetNameStart( const Run &run, const Fonts &fonts, const f32 size ) -> f32 {
        return size * kChipPadding + ( run.mTarget ? MeasureText( fonts.mText, size * kChipIconScale, run.mTarget->mIcon ) + size * kChipGap : 0.0f );
    }

    static auto GetNameEnd( const Run &run, const Fonts &fonts, const f32 size ) -> f32 {
        return size * kChipPadding + ( run.mTarget ? MeasureText( fonts.mText, size * kChipArrowScale, ICON_MD_OPEN_IN_NEW ) + size * kChipGap : 0.0f );
    }

    // Puts a name on the current line, or as a whole on the next. Only one that is wider than a line is broken.
    static auto PlaceName( Layout &layout, const Fonts &fonts, const u32 index, const f32 width, f32 &position ) -> void {
        const auto &run{ layout.mRuns[index] };
        const auto size{ layout.mSize * kChipScale };
        const auto start{ GetNameStart( run, fonts, size ) };
        const auto end{ GetNameEnd( run, fonts, size ) };
        auto rest{ run.mText };
        bool isStart{ true };

        while ( true ) {
            const auto whole{ ( isStart ? start : size * kChipPadding ) + MeasureText( fonts.mText, size, rest ) + end };

            if ( position > 0.0f && position + whole > width ) {
                layout.mLineWidths.push_back( 0.0f );
                auto *last{ isStart && !layout.mPieces.empty() ? MKT_ADDRESSOF( layout.mPieces.back() ) : nullptr };

                // An opening bracket goes along with the name in it.
                if ( last && last->mPosition > 0.0f && last->mPosition + last->mWidth >= position && last->mText.size() == 1 && !IsWordCharacter( last->mText.front() ) ) {
                    layout.mLineWidths[last->mLine] = last->mPosition;
                    last->mPosition = 0.0f;
                    ++last->mLine;
                    position = last->mWidth;
                }
                else {
                    position = 0.0f;
                }
            }

            auto length{ rest.size() };

            for ( auto used{ whole }; used > width && length > 1; ) {
                const auto before{ rest.substr( 0, length - 1 ).find_last_of( kNameBreaks ) };
                length = before == eastl::string_view::npos || before == 0 ? length - 1 : before + 1;
                used = ( isStart ? start : size * kChipPadding ) + MeasureText( fonts.mText, size, rest.substr( 0, length ) ) + size * kChipPadding;
            }

            const bool isEnd{ length == rest.size() };
            const auto text{ rest.substr( 0, length ) };
            const auto pieceWidth{ ( isStart ? start : size * kChipPadding ) + MeasureText( fonts.mText, size, text ) + ( isEnd ? end : size * kChipPadding ) };
            layout.mPieces.push_back( {
                .mText = text,
                .mRun = index,
                .mLine = static_cast<u32>( layout.mLineWidths.size() - 1 ),
                .mPosition = position,
                .mWidth = pieceWidth,
                .mStartsName = isStart,
                .mEndsName = isEnd,
            } );
            position += pieceWidth;
            layout.mLineWidths.back() = position;

            if ( isEnd ) {
                return;
            }

            rest.remove_prefix( length );
            isStart = false;
        }
    }

    // Lays a text out word by word, and breaks before a word that would pass the width.
    static auto LayOut( const Document &document, const eastl::string_view text, const f32 width, const f32 scale = 1.0f, const u8 base = kPlain ) -> Layout {
        const auto &fonts{ document.mFonts };
        Layout layout{ .mRuns = ParseInline( text, base ), .mSize = fonts.mSize * scale };
        layout.mLineWidths.push_back( 0.0f );
        bool hasNames{};

        for ( auto &run: layout.mRuns ) {
            if ( ( run.mStyle & kCode ) != 0 ) {
                run.mTarget = document.mFinder && *document.mFinder ? ( *document.mFinder )( run.mText ) : eastl::nullopt;
                hasNames = true;
            }
        }

        layout.mLineHeight = layout.mSize * ( hasNames ? kChipLineSpacing : kLineSpacing );
        f32 position{};

        for ( u32 index{}; index < layout.mRuns.size(); ++index ) {
            const auto &run{ layout.mRuns[index] };

            if ( ( run.mStyle & kCode ) != 0 ) {
                PlaceName( layout, fonts, index, width, position );
                continue;
            }

            auto *font{ GetFont( fonts, run.mStyle ) };
            const auto space{ MeasureText( font, layout.mSize, " " ) };

            for ( usize begin{}; begin < run.mText.size(); ) {
                auto wordEnd{ run.mText.find( ' ', begin ) };
                wordEnd = wordEnd == eastl::string_view::npos ? run.mText.size() : wordEnd;
                auto next{ run.mText.find_first_not_of( ' ', wordEnd ) };
                next = next == eastl::string_view::npos ? run.mText.size() : next;

                if ( const auto word{ run.mText.substr( begin, wordEnd - begin ) }; !word.empty() ) {
                    const auto wordWidth{ MeasureText( font, layout.mSize, word ) };

                    // A comma stays beside the word before it.
                    const bool isMark{ begin == 0 && index > 0 && !IsWordCharacter( word.front() ) && word.size() <= 2 };

                    if ( position > 0.0f && position + wordWidth > width && !isMark ) {
                        layout.mLineWidths.push_back( 0.0f );
                        position = 0.0f;
                    }

                    layout.mPieces.push_back( {
                        .mText = word,
                        .mRun = index,
                        .mLine = static_cast<u32>( layout.mLineWidths.size() - 1 ),
                        .mPosition = position,
                        .mWidth = wordWidth,
                    } );
                    position += wordWidth;
                    layout.mLineWidths.back() = position;
                }

                position += static_cast<f32>( next - wordEnd ) * space;
                begin = next;
            }
        }

        return layout;
    }

    static auto DrawName( const Fonts &fonts, const Run &run, const Piece &piece, const f32 size, const ImVec2 &minimum, const ImU32 color, const bool isHovered ) -> void {
        auto *draw{ ImGui::GetWindowDrawList() };
        const ImVec2 maximum{ minimum.x + piece.mWidth, minimum.y + size * kChipHeight };
        const auto flags{ ( piece.mStartsName ? ImDrawFlags_RoundCornersLeft : 0 ) | ( piece.mEndsName ? ImDrawFlags_RoundCornersRight : 0 ) };
        const auto corners{ flags == 0 ? ImDrawFlags_RoundCornersNone : flags };
        const auto rounding{ size * kChipRounding };

        if ( run.mTarget ) {
            draw->AddRectFilled( minimum, maximum, ImGui::GetColorU32( isHovered ? ImGuiCol_ButtonHovered : ImGuiCol_Button ), rounding, corners );
        }
        else {
            // It can't be opened: an outline instead of a button.
            draw->AddRectFilled( minimum, maximum, ImGui::GetColorU32( ImGuiCol_Button, kQuietChipAlpha ), rounding, corners );
            draw->AddRect( minimum, maximum, ImGui::GetColorU32( ImGuiCol_Button ), rounding, 1.0f, corners );
        }

        const auto center{ ( minimum.y + maximum.y ) * 0.5f };
        const auto start{ piece.mStartsName ? GetNameStart( run, fonts, size ) : size * kChipPadding };

        if ( run.mTarget && piece.mStartsName ) {
            const auto iconSize{ size * kChipIconScale };
            WriteText( fonts.mText, iconSize, { minimum.x + size * kChipPadding, center - iconSize * 0.5f }, color, run.mTarget->mIcon );
        }

        WriteText( fonts.mText, size, { minimum.x + start, center - size * 0.5f }, color, piece.mText );

        if ( run.mTarget && piece.mEndsName ) {
            const auto arrowSize{ size * kChipArrowScale };
            const auto arrowWidth{ MeasureText( fonts.mText, arrowSize, ICON_MD_OPEN_IN_NEW ) };
            WriteText( fonts.mText, arrowSize, { maximum.x - size * kChipPadding - arrowWidth, center - arrowSize * 0.5f }, ImGui::GetColorU32( imgui::widget::GetQuietTextColor() ), ICON_MD_OPEN_IN_NEW );
        }
    }

    // Draws at a place on the screen, without moving the cursor.
    static auto DrawLayout( const Document &document, const Layout &layout, const ImVec2 &origin, const ImU32 color ) -> void {
        const auto &fonts{ document.mFonts };
        const auto nameSize{ layout.mSize * kChipScale };
        const auto linkColor{ ImGui::GetColorU32( ImGuiCol_TextLink ) };
        const bool isWindowHovered{ ImGui::IsWindowHovered() };
        const auto getMinimum{ [&]( const Piece &piece ) -> ImVec2 {
            const auto isName{ ( layout.mRuns[piece.mRun].mStyle & kCode ) != 0 };
            const auto height{ isName ? nameSize * kChipHeight : layout.mSize };
            return { origin.x + piece.mPosition, origin.y + static_cast<f32>( piece.mLine ) * layout.mLineHeight + ( layout.mLineHeight - height ) * 0.5f };
        } };

        // A name or a link reacts as a whole, also where it goes over two lines.
        eastl::optional<u32> hovered{};

        for ( const auto &piece: layout.mPieces ) {
            const auto &run{ layout.mRuns[piece.mRun] };

            if ( isWindowHovered && ( run.mTarget || !run.mUrl.empty() ) ) {
                const auto minimum{ getMinimum( piece ) };
                const auto height{ run.mTarget ? nameSize * kChipHeight : layout.mSize };

                if ( ImGui::IsMouseHoveringRect( minimum, { minimum.x + piece.mWidth, minimum.y + height } ) ) {
                    hovered = piece.mRun;
                }
            }
        }

        for ( const auto &piece: layout.mPieces ) {
            const auto &run{ layout.mRuns[piece.mRun] };
            const auto minimum{ getMinimum( piece ) };

            if ( ( run.mStyle & kCode ) != 0 ) {
                DrawName( fonts, run, piece, nameSize, minimum, color, hovered == piece.mRun );
                continue;
            }

            const auto textColor{ ( run.mStyle & kLink ) != 0 ? linkColor : color };
            WriteText( GetFont( fonts, run.mStyle ), layout.mSize, minimum, textColor, piece.mText );

            if ( ( run.mStyle & kStrong ) != 0 && !fonts.mStrong ) {
                WriteText( fonts.mText, layout.mSize, { minimum.x + layout.mSize * kStrongOffset, minimum.y }, textColor, piece.mText );
            }

            if ( hovered == piece.mRun ) {
                const auto bottom{ minimum.y + layout.mSize };
                ImGui::GetWindowDrawList()->AddLine( { minimum.x, bottom }, { minimum.x + piece.mWidth, bottom }, textColor );
            }
        }

        if ( !hovered ) {
            return;
        }

        const auto &run{ layout.mRuns[*hovered] };
        ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );

        if ( !run.mUrl.empty() ) {
            ImGui::SetTooltip( "%.*s", static_cast<i32>( run.mUrl.size() ), run.mUrl.data() );
        }

        if ( ImGui::IsMouseClicked( ImGuiMouseButton_Left ) ) {
            if ( run.mTarget ) {
                run.mTarget->mOpen();
            }
            else {
                OpenLink( run.mUrl );
            }
        }
    }

    // Draws at the cursor and moves it below.
    static auto DrawProse( const Document &document, const eastl::string_view text, const f32 indent, const f32 scale, const u8 base, const ImU32 color ) -> void {
        const auto cursor{ ImGui::GetCursorScreenPos() };
        const auto width{ glm::max( 1.0f, ImGui::GetContentRegionAvail().x - indent ) };
        const auto layout{ LayOut( document, text, width, scale, base ) };
        DrawLayout( document, layout, { cursor.x + indent, cursor.y }, color );
        ImGui::Dummy( { width + indent, layout.GetHeight() } );
    }

    // =================================================
    // Code

    /** What a part of a line of code is. */
    enum class CodePart : u8 {
        eOther,
        eKeyword,
        eCall,
        eText,
        eNumber,
        eComment,
    };

    static auto IsKeyword( const eastl::string_view word ) -> bool {
        static constexpr auto kKeywords{ eastl::to_array<eastl::string_view>( {
            "and", "auto", "bool", "break", "case", "class", "const", "constexpr", "continue", "def", "do", "double", "else", "elseif", "end", "enum",
            "false", "float", "for", "foreach", "from", "function", "if", "import", "in", "int", "let", "local", "namespace", "new", "nil", "not", "null",
            "nullptr", "or", "out", "override", "private", "protected", "public", "return", "static", "string", "struct", "switch", "template", "then",
            "this", "true", "typename", "uint", "using", "var", "virtual", "void", "while",
        } ) };
        return eastl::binary_search( kKeywords.begin(), kKeywords.end(), word );
    }

    // The part that starts at @p index, and its length. Good enough for the languages that agents answer in here.
    static auto ReadCodePart( const eastl::string_view line, const usize index, const bool hasHashComments ) -> eastl::pair<CodePart, usize> {
        const auto rest{ line.substr( index ) };
        const auto first{ rest.front() };

        if ( rest.starts_with( "//" ) || rest.starts_with( "--" ) || ( hasHashComments && first == '#' ) ) {
            return { CodePart::eComment, rest.size() };
        }

        if ( first == '"' || first == '\'' ) {
            const auto end{ rest.find( first, 1 ) };
            return { CodePart::eText, end == eastl::string_view::npos ? rest.size() : end + 1 };
        }

        if ( !IsWordCharacter( first ) && first != '_' ) {
            return { CodePart::eOther, 1 };
        }

        usize length{ 1 };

        while ( length < rest.size() && ( IsWordCharacter( rest[length] ) || rest[length] == '_' ) ) {
            ++length;
        }

        if ( std::isdigit( static_cast<unsigned char>( first ) ) ) {
            return { CodePart::eNumber, length };
        }

        return { IsKeyword( rest.substr( 0, length ) ) ? CodePart::eKeyword : length < rest.size() && rest[length] == '(' ? CodePart::eCall : CodePart::eOther, length };
    }

    static auto GetCodeColor( const CodePart part ) -> ImU32 {
        switch ( part ) {
            case CodePart::eKeyword: return imgui::GetColorU32( imgui::ThemeColor::ePinVector );
            case CodePart::eCall: return imgui::GetColorU32( imgui::ThemeColor::eInfo );
            case CodePart::eText: return imgui::GetColorU32( imgui::ThemeColor::ePrefab );
            case CodePart::eNumber: return imgui::GetColorU32( imgui::ThemeColor::eWarning );
            case CodePart::eComment: return ImGui::GetColorU32( ImGuiCol_TextDisabled );
            default: return ImGui::GetColorU32( ImGuiCol_Text );
        }
    }

    static auto DrawCodeLines( Document &document, const eastl::vector<eastl::string_view> &lines, const eastl::string_view language ) -> void {
        const auto size{ document.mFonts.mSize * kCodeScale };
        const auto padding{ size * kCodePadding };
        const auto lineHeight{ size * kCodeLineSpacing };
        const auto rounding{ size * kCodeRounding };
        const auto headHeight{ ImGui::GetFrameHeight() + ImGui::GetStyle().FramePadding.y };
        auto *font{ document.mFonts.mCode };
        f32 longest{};

        for ( const auto &line: lines ) {
            longest = glm::max( longest, MeasureText( font, size, line ) );
        }

        const auto start{ ImGui::GetCursorScreenPos() };
        const auto width{ ImGui::GetContentRegionAvail().x };
        const auto scrollbar{ longest + padding * 2.0f > width ? ImGui::GetStyle().ScrollbarSize : 0.0f };
        const auto bodyHeight{ static_cast<f32>( lines.size() ) * lineHeight + padding * 1.5f + scrollbar };
        const ImVec2 end{ start.x + width, start.y + headHeight + bodyHeight };
        auto *draw{ ImGui::GetWindowDrawList() };
        ImGui::PushID( document.mNextId++ );

        // The head: what language it is, and a button to copy it.
        draw->AddRectFilled( start, end, ImGui::GetColorU32( ImGuiCol_FrameBg ), rounding );
        draw->AddLine( { start.x, start.y + headHeight }, { end.x, start.y + headHeight }, ImGui::GetColorU32( ImGuiCol_WindowBg ) );
        WriteText( document.mFonts.mText, ImGui::GetFontSize(), { start.x + padding, start.y + ( headHeight - ImGui::GetFontSize() ) * 0.5f }, document.mQuiet, language );

        const auto buttonSize{ ImGui::GetFrameHeight() };
        ImGui::SetCursorScreenPos( { end.x - buttonSize - ImGui::GetStyle().FramePadding.y, start.y + ( headHeight - buttonSize ) * 0.5f } );

        {
            const imgui::ImGuiScopedColor button{ ImGuiCol_Button, ImVec4{} };

            if ( imgui::widget::IconButton( "##Copy", ICON_MD_CONTENT_COPY, { buttonSize, buttonSize } ) ) {
                eastl::string text{};

                for ( const auto &line: lines ) {
                    text.append( line.data(), line.size() );
                    text += '\n';
                }

                ImGui::SetClipboardText( text.c_str() );
            }
        }

        imgui::widget::TooltipText( MKT_LOC( "assistant_panel_copy_code" ) );

        // The lines keep their shape: long ones are scrolled to.
        ImGui::SetCursorScreenPos( { start.x, start.y + headHeight } );

        if ( ImGui::BeginChild( "Lines", { width, bodyHeight }, ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoScrollWithMouse ) ) {
            const auto origin{ ImGui::GetCursorScreenPos() };
            const bool hasHashComments{ language == "python" || language == "py" || language == "yaml" || language == "toml" || language == "sh" || language == "bash" };

            for ( usize row{}; row < lines.size(); ++row ) {
                ImVec2 position{ origin.x + padding, origin.y + padding * 0.75f + static_cast<f32>( row ) * lineHeight + ( lineHeight - size ) * 0.5f };

                for ( usize index{}; index < lines[row].size(); ) {
                    const auto [part, length]{ ReadCodePart( lines[row], index, hasHashComments ) };
                    const auto text{ lines[row].substr( index, length ) };
                    WriteText( font, size, position, GetCodeColor( part ), text );
                    position.x += MeasureText( font, size, text );
                    index += length;
                }
            }

            ImGui::Dummy( { longest + padding * 2.0f, static_cast<f32>( lines.size() ) * lineHeight } );
        }

        ImGui::EndChild();
        ImGui::PopID();
        ImGui::SetCursorScreenPos( start );
        ImGui::Dummy( { width, end.y - start.y } );
    }

    // =================================================
    // Tables

    /** A table as it was written. */
    struct Table {
        eastl::vector<eastl::vector<eastl::string_view>> mRows{}; /**< The first one is the head. */
        eastl::vector<bool> mIsRight{};                           /**< By column: numbers line up on the right. */
        usize mColumnCount{};
    };

    // One table row's cells: the outer pipes dropped, each cell trimmed.
    static auto SplitRow( eastl::string_view row ) -> eastl::vector<eastl::string_view> {
        row = Trim( row );
        row.remove_prefix( row.starts_with( kTableEdge ) ? kTableEdge.size() : 0 );
        row.remove_suffix( row.ends_with( kTableEdge ) ? kTableEdge.size() : 0 );

        eastl::vector<eastl::string_view> cells{};
        bool isCode{};
        usize start{};

        for ( usize index{}; index <= row.size(); ++index ) {
            const bool isEnd{ index == row.size() };
            isCode ^= !isEnd && row[index] == '`';

            if ( isEnd || ( row[index] == '|' && !isCode ) ) {
                cells.push_back( Trim( row.substr( start, index - start ) ) );
                start = index + 1;
            }
        }

        return cells;
    }

    // The | --- | :-: | row under a table's head.
    static auto IsAlignmentRow( const eastl::vector<eastl::string_view> &cells ) -> bool {
        return eastl::all_of( cells.begin(), cells.end(), []( const eastl::string_view cell ) {
            return !cell.empty() && cell.find_first_not_of( kTableAlignment ) == eastl::string_view::npos;
        } );
    }

    static auto StartsWithNumber( eastl::string_view text ) -> bool {
        text = text.substr( glm::min( text.find_first_not_of( "+-~<>$*" ), text.size() ) );
        return !text.empty() && std::isdigit( static_cast<unsigned char>( text.front() ) );
    }

    static auto ReadTable( const eastl::vector<eastl::string_view> &lines ) -> Table {
        Table table{};
        eastl::vector<eastl::string_view> alignment{};

        for ( const auto &line: lines ) {
            auto cells{ SplitRow( line ) };

            if ( IsAlignmentRow( cells ) ) {
                alignment = eastl::move( cells );
                continue;
            }

            table.mColumnCount = glm::max( table.mColumnCount, cells.size() );
            table.mRows.push_back( eastl::move( cells ) );
        }

        for ( usize column{}; column < table.mColumnCount; ++column ) {
            const bool isAsked{ column < alignment.size() && alignment[column].ends_with( ':' ) && !alignment[column].starts_with( ':' ) };
            const bool hasNumbers{ table.mRows.size() > 1 && eastl::all_of( table.mRows.begin() + 1, table.mRows.end(), [&]( const auto &row ) {
                return column >= row.size() || row[column].empty() || StartsWithNumber( row[column] );
            } ) };
            table.mIsRight.push_back( isAsked || hasNumbers );
        }

        return table;
    }

    /** The texts of one cell, below each other. */
    struct Cell {
        eastl::vector<Layout> mParts{};
        f32 mWidth{};
        f32 mHeight{};
    };

    // Names separated only by commas get a line each.
    static auto SplitNames( const eastl::string_view text ) -> eastl::vector<eastl::string_view> {
        eastl::vector<eastl::string_view> names{};

        for ( usize index{}; index < text.size(); ) {
            const auto close{ text[index] == '`' ? text.find( '`', index + 1 ) : eastl::string_view::npos };

            if ( close == eastl::string_view::npos ) {
                return { text };
            }

            names.push_back( text.substr( index, close + 1 - index ) );
            index = text.find_first_not_of( ", ", close + 1 );
        }

        return names.empty() ? eastl::vector{ text } : names;
    }

    static auto LayOutCell( const Document &document, const eastl::string_view text, const f32 width, const u8 base ) -> Cell {
        Cell cell{};

        for ( const auto &part: SplitNames( text ) ) {
            const auto &layout{ cell.mParts.emplace_back( LayOut( document, part, width, 1.0f, base ) ) };
            cell.mWidth = glm::max( cell.mWidth, layout.GetWidth() );
            cell.mHeight += layout.GetHeight();
        }

        return cell;
    }

    static auto DrawCell( const Document &document, const Cell &cell, const ImVec2 &origin, const f32 width, const bool isRight, const ImU32 color ) -> void {
        auto y{ origin.y };

        for ( const auto &part: cell.mParts ) {
            DrawLayout( document, part, { origin.x + ( isRight ? width - part.GetWidth() : 0.0f ), y }, color );
            y += part.GetHeight();
        }
    }

    // The narrowest a cell can be without breaking a word or a name.
    static auto GetLeastWidth( const Cell &cell ) -> f32 {
        f32 width{};

        for ( const auto &part: cell.mParts ) {
            for ( const auto &piece: part.mPieces ) {
                width = glm::max( width, piece.mWidth );
            }
        }

        return width;
    }

    // Too narrow for columns: every row becomes a few lines with the column's name before each.
    static auto DrawStackedTable( const Document &document, const Table &table, const f32 width ) -> void {
        const auto size{ document.mFonts.mSize };
        const auto line{ ImGui::GetColorU32( ImGuiCol_TableBorderLight ) };
        const auto &names{ table.mRows.front() };
        auto *draw{ ImGui::GetWindowDrawList() };
        const auto start{ ImGui::GetCursorScreenPos() };
        auto y{ start.y };
        f32 nameWidth{};

        for ( const auto &name: names ) {
            nameWidth = glm::max( nameWidth, LayOut( document, name, width * kStackedNameWidth ).GetWidth() );
        }

        draw->AddLine( { start.x, y }, { start.x + width, y }, line );

        for ( usize row{ 1 }; row < table.mRows.size(); ++row ) {
            y += size * kCellPadding;

            for ( usize column{}; column < table.mRows[row].size(); ++column ) {
                const auto left{ nameWidth + size * kColumnGap * 0.7f };
                const auto name{ LayOutCell( document, column < names.size() ? names[column] : eastl::string_view{}, nameWidth, kPlain ) };
                const auto cell{ LayOutCell( document, table.mRows[row][column], glm::max( width - left, 1.0f ), kPlain ) };

                // On one height with the first line of the cell, which may be a taller one with a name.
                const auto drop{ ( cell.mParts.front().mLineHeight - name.mParts.front().mLineHeight ) * 0.5f };
                DrawCell( document, name, { start.x, y + drop }, nameWidth, false, document.mQuiet );
                DrawCell( document, cell, { start.x + left, y }, width - left, false, document.mColor );
                y += glm::max( name.mHeight, cell.mHeight );
            }

            y += size * kCellPadding;
            draw->AddLine( { start.x, y }, { start.x + width, y }, line );
        }

        ImGui::Dummy( { width, y - start.y } );
    }

    static auto DrawTable( const Document &document, const eastl::vector<eastl::string_view> &lines ) -> void {
        const auto table{ ReadTable( lines ) };

        if ( table.mColumnCount == 0 ) {
            return;
        }

        const auto size{ document.mFonts.mSize };
        const auto width{ ImGui::GetContentRegionAvail().x };
        const auto gap{ size * kColumnGap };
        const auto room{ width - gap * static_cast<f32>( table.mColumnCount - 1 ) };
        const auto getCell{ [&]( const usize row, const usize column, const f32 cellWidth ) {
            const auto &cells{ table.mRows[row] };
            return LayOutCell( document, column < cells.size() ? cells[column] : eastl::string_view{}, cellWidth, row == 0 ? kStrong : kPlain );
        } };

        // What the columns want, and the least they need.
        eastl::vector<f32> wanted( table.mColumnCount );
        eastl::vector<f32> least( table.mColumnCount );
        f32 wantedTotal{};
        f32 leastTotal{};

        for ( usize column{}; column < table.mColumnCount; ++column ) {
            for ( usize row{}; row < table.mRows.size(); ++row ) {
                const auto cell{ getCell( row, column, FLT_MAX ) };
                wanted[column] = glm::max( wanted[column], cell.mWidth );

                // A number and its unit belong on one line.
                const bool isNumber{ row > 0 && table.mIsRight[column] && cell.mWidth < size * kLongestNumber };
                least[column] = glm::max( least[column], isNumber ? cell.mWidth : GetLeastWidth( cell ) );
            }

            wantedTotal += wanted[column];
            leastTotal += least[column];
        }

        if ( leastTotal > room && table.mRows.size() > 1 ) {
            DrawStackedTable( document, table, width );
            return;
        }

        // Room that is left goes to the wide columns, and what is missing is taken from them.
        eastl::vector<f32> widths( table.mColumnCount );

        for ( usize column{}; column < table.mColumnCount; ++column ) {
            const auto share{ wantedTotal > leastTotal ? ( wanted[column] - least[column] ) / ( wantedTotal - leastTotal ) : 0.0f };
            widths[column] = wantedTotal <= room
                ? wanted[column] + ( room - wantedTotal ) * wanted[column] / glm::max( wantedTotal, 1.0f )
                : least[column] + glm::max( room - leastTotal, 0.0f ) * share;

            // Numbers stay near their column's name instead of drifting off to the far side.
            if ( table.mIsRight[column] && wantedTotal <= room ) {
                widths[column] = wanted[column] + ( widths[column] - wanted[column] ) * 0.25f;
            }
        }

        const auto start{ ImGui::GetCursorScreenPos() };
        const auto padding{ size * kCellPadding };
        const auto line{ ImGui::GetColorU32( ImGuiCol_TableBorderLight ) };
        auto *draw{ ImGui::GetWindowDrawList() };
        auto y{ start.y };

        for ( usize row{}; row < table.mRows.size(); ++row ) {
            eastl::vector<Cell> cells{};
            f32 height{};
            f32 firstLine{};

            for ( usize column{}; column < table.mColumnCount; ++column ) {
                const auto &cell{ cells.emplace_back( getCell( row, column, widths[column] + 0.5f ) ) };
                height = glm::max( height, cell.mHeight );
                firstLine = glm::max( firstLine, cell.mParts.front().mLineHeight );
            }

            auto x{ start.x };

            for ( usize column{}; column < table.mColumnCount; ++column ) {
                // Cells with and without names share the height of their first line.
                const auto drop{ ( firstLine - cells[column].mParts.front().mLineHeight ) * 0.5f };
                DrawCell( document, cells[column], { x, y + padding + drop }, widths[column], table.mIsRight[column], row == 0 ? document.mQuiet : document.mColor );
                height = glm::max( height, cells[column].mHeight + drop );
                x += widths[column] + gap;
            }

            y += height + padding * 2.0f;
            draw->AddLine( { start.x, y }, { start.x + width, y }, line );
        }

        ImGui::Dummy( { width, y - start.y } );
    }

    // =================================================
    // The document

    static auto DrawListItem( const Document &document, const f32 indent, eastl::string_view marker, eastl::string_view text ) -> void {
        const auto &fonts{ document.mFonts };
        const auto size{ fonts.mSize };
        const auto cursor{ ImGui::GetCursorScreenPos() };
        const bool isDone{ text.starts_with( kTaskDone ) || text.starts_with( kTaskDoneUpper ) };
        const bool isActive{ text.starts_with( kTaskActive ) };
        const bool isTask{ isDone || isActive || text.starts_with( kTaskOpen ) };

        // A task's box replaces its bullet.
        if ( isTask ) {
            marker = isDone ? ICON_MD_CHECK_BOX : isActive ? ICON_MD_INDETERMINATE_CHECK_BOX : ICON_MD_CHECK_BOX_OUTLINE_BLANK;
            text.remove_prefix( kTaskOpen.size() );
        }

        const auto markerWidth{ glm::max( size * kListIndent, MeasureText( fonts.mText, size, marker ) + size * 0.4f ) };
        const auto width{ glm::max( 1.0f, ImGui::GetContentRegionAvail().x - indent - markerWidth ) };
        const auto layout{ LayOut( document, text, width ) };
        const auto center{ cursor.y + layout.mLineHeight * 0.5f };

        if ( marker.empty() ) {
            ImGui::GetWindowDrawList()->AddCircleFilled( { cursor.x + indent + size * kBulletCenter, center }, size * kBulletRadius, document.mColor );
        }
        else {
            WriteText( fonts.mText, size, { cursor.x + indent, center - size * 0.5f }, isDone ? imgui::GetColorU32( imgui::ThemeColor::eSuccess ) : document.mColor, marker );
        }

        DrawLayout( document, layout, { cursor.x + indent + markerWidth, cursor.y }, document.mColor );
        ImGui::Dummy( { width + indent + markerWidth, layout.GetHeight() } );
    }

    static auto IsRule( const eastl::string_view line ) -> bool {
        return line.size() >= kRuleLength && kRuleMarks.find( line.front() ) != eastl::string_view::npos &&
               line.find_first_not_of( line.front() ) == eastl::string_view::npos;
    }

    // The level of a "## heading" line, or 0.
    static auto GetHeadingLevel( const eastl::string_view line ) -> usize {
        const auto level{ line.find_first_not_of( '#' ) };
        return level > 0 && level <= kMaxHeadingLevel && level < line.size() && line[level] == ' ' ? level : 0;
    }

    // The marker of a list line ( "" for bullets, "3." for numbers ) and where its text starts; npos when it is no item.
    static auto ParseListItem( const eastl::string_view line, eastl::string_view &marker ) -> usize {
        if ( line.size() > 1 && kBulletMarks.find( line[0] ) != eastl::string_view::npos && line[1] == ' ' ) {
            marker = {};
            return 2;
        }

        const auto digits{ line.find_first_not_of( "0123456789" ) };

        if ( digits > 0 && digits != eastl::string_view::npos && digits + 1 < line.size() && ( line[digits] == '.' || line[digits] == ')' ) && line[digits + 1] == ' ' ) {
            marker = line.substr( 0, digits + 1 );
            return digits + 2;
        }

        return eastl::string_view::npos;
    }

    static auto MakeDocument( const TargetFinder &finder ) -> Document {
        return {
            .mFonts = GetFonts(),
            .mFinder = MKT_ADDRESSOF( finder ),
            .mColor = ImGui::GetColorU32( ImGuiCol_Text ),
            .mQuiet = ImGui::GetColorU32( imgui::widget::GetQuietTextColor() ),
        };
    }

    auto Draw( const eastl::string_view text, const TargetFinder &finder ) -> void {
        auto document{ MakeDocument( finder ) };
        const auto size{ document.mFonts.mSize };
        const auto lines{ SplitLines( text ) };
        Block last{ Block::eNone };
        eastl::string paragraph{};

        // The blocks bring their own distances.
        const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ ImGui::GetStyle().ItemSpacing.x, 0.0f } };

        const auto begin{ [&]( const Block block ) {
            if ( last != Block::eNone ) {
                ImGui::Dummy( { 0.0f, size * ( block == Block::eList && last == Block::eList ? kItemSpacing : kBlockSpacing ) } );
            }

            last = block;
        } };

        const auto flushParagraph{ [&] {
            if ( !paragraph.empty() ) {
                begin( Block::eParagraph );
                DrawProse( document, paragraph, 0.0f, 1.0f, kPlain, document.mColor );
                paragraph.clear();
            }
        } };

        for ( usize index{}; index < lines.size(); ++index ) {
            const auto line{ lines[index] };
            const auto trimmed{ Trim( line ) };
            eastl::string_view marker{};

            if ( trimmed.starts_with( kFence ) ) {
                flushParagraph();
                eastl::vector<eastl::string_view> code{};

                for ( ++index; index < lines.size() && !Trim( lines[index] ).starts_with( kFence ); ++index ) {
                    code.push_back( lines[index] );
                }

                begin( Block::eCode );
                DrawCodeLines( document, code, Trim( trimmed.substr( kFence.size() ) ) );
            }
            else if ( trimmed.empty() ) {
                flushParagraph();
            }
            else if ( const auto level{ GetHeadingLevel( trimmed ) }; level > 0 ) {
                flushParagraph();
                begin( Block::eHeading );
                DrawProse( document, Trim( trimmed.substr( level ) ), 0.0f, kHeadingScales[glm::min( level, kHeadingScales.size() ) - 1], kStrong, document.mColor );
            }
            else if ( IsRule( trimmed ) ) {
                flushParagraph();
                begin( Block::eRule );
                ImGui::Separator();
            }
            else if ( trimmed.starts_with( '>' ) ) {
                flushParagraph();
                begin( Block::eQuote );
                const auto top{ ImGui::GetCursorScreenPos() };
                DrawProse( document, Trim( trimmed.substr( 1 ) ), size * kQuoteIndent, 1.0f, kPlain, document.mQuiet );
                ImGui::GetWindowDrawList()->AddRectFilled( top, { top.x + size * kQuoteBarWidth, ImGui::GetCursorScreenPos().y }, ImGui::GetColorU32( ImGuiCol_Button ) );
            }
            else if ( trimmed.starts_with( kTableEdge ) ) {
                flushParagraph();
                eastl::vector<eastl::string_view> rows{ trimmed };

                while ( index + 1 < lines.size() && Trim( lines[index + 1] ).starts_with( kTableEdge ) ) {
                    rows.push_back( Trim( lines[++index] ) );
                }

                begin( Block::eTable );
                DrawTable( document, rows );
            }
            else if ( const auto textStart{ ParseListItem( trimmed, marker ) }; textStart != eastl::string_view::npos ) {
                flushParagraph();
                begin( Block::eList );

                const auto depth{ line.find_first_not_of( kSpaces ) / kListIndentSpaces };
                eastl::string item{ trimmed.substr( textStart ) };

                // Indented lines below go on with it, up to the next item or block.
                while ( index + 1 < lines.size() ) {
                    const auto next{ lines[index + 1] };
                    const auto nextTrimmed{ Trim( next ) };
                    eastl::string_view nextMarker{};

                    if ( nextTrimmed.empty() || !next.starts_with( kContinuation ) || nextTrimmed.starts_with( kFence ) || nextTrimmed.starts_with( kTableEdge ) ||
                         ParseListItem( nextTrimmed, nextMarker ) != eastl::string_view::npos ) {
                        break;
                    }

                    item += ' ';
                    item.append( nextTrimmed.data(), nextTrimmed.size() );
                    ++index;
                }

                DrawListItem( document, static_cast<f32>( depth ) * size * kListIndent, marker, item );
            }
            else {
                // Lines of one paragraph join; Markdown breaks them where the width ends.
                if ( !paragraph.empty() ) {
                    paragraph += ' ';
                }

                paragraph.append( trimmed.data(), trimmed.size() );
            }
        }

        flushParagraph();
    }

    auto DrawCode( const eastl::string_view code, const eastl::string_view language ) -> void {
        static const TargetFinder kNoFinder{};
        auto document{ MakeDocument( kNoFinder ) };
        DrawCodeLines( document, SplitLines( code ), language );
    }
}// namespace mikoto::editor::markdown
