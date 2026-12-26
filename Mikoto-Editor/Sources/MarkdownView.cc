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
#include <cfloat>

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
#include <ImGui/Utility.hh>

#include <Application/MarkdownView.hh>

namespace mikoto::editor::markdown {

    // Heading sizes against the body text, from # to ###; deeper levels use the last.
    static constexpr eastl::array<core::f32, 3> kHeadingScales{ 1.4f, 1.2f, 1.05f };
    static constexpr core::usize kMaxHeadingLevel{ 6 };

    // Line height as a multiple of the font size: a little looser than ImGui's text, for prose.
    static constexpr core::f32 kLineSpacing{ 1.3f };
    static constexpr core::f32 kBlockSpacing{ 6.0f };

    static constexpr core::f32 kListIndent{ 16.0f };
    static constexpr core::f32 kListMarkerWidth{ 16.0f };
    static constexpr core::usize kListIndentSpaces{ 2 };
    static constexpr eastl::string_view kContinuation{ "  " };
    static constexpr core::f32 kBulletRadius{ 2.5f };
    // Where the bullet sits within the marker column.
    static constexpr core::f32 kBulletCenter{ 0.35f };

    static constexpr core::f32 kQuoteIndent{ 12.0f };
    static constexpr core::f32 kQuoteBarWidth{ 3.0f };

    static constexpr core::f32 kCodePadding{ 8.0f };
    static constexpr core::f32 kCodeRounding{ 6.0f };
    static constexpr ImVec2 kInlineCodePadding{ 3.0f, 1.0f };
    static constexpr core::f32 kInlineCodeRounding{ 3.0f };

    // Strong text is drawn twice, the copy this far to the right: no bold weight of the face is loaded.
    static constexpr core::f32 kStrongOffset{ 0.7f };
    static constexpr core::f32 kLinkUnderline{ 1.0f };
    static constexpr ImVec4 kLinkColor{ 0.45f, 0.68f, 1.0f, 1.0f };
    static constexpr ImVec4 kDoneColor{ 0.35f, 0.82f, 0.46f, 1.0f };

    static constexpr eastl::string_view kFence{ "```" };
    static constexpr eastl::string_view kSpaces{ " \t" };
    static constexpr eastl::string_view kRuleMarks{ "-*_" };
    static constexpr eastl::string_view kBulletMarks{ "-*+" };
    static constexpr eastl::string_view kTableEdge{ "|" };
    static constexpr eastl::string_view kTableAlignment{ "-: " };
    static constexpr core::usize kRuleLength{ 3 };

    static constexpr eastl::string_view kTaskOpen{ "[ ] " };
    static constexpr eastl::string_view kTaskDone{ "[x] " };
    static constexpr eastl::string_view kTaskDoneUpper{ "[X] " };
    static constexpr eastl::string_view kTaskActive{ "[~] " };

    static constexpr eastl::string_view kHttp{ "http://" };
    static constexpr eastl::string_view kHttps{ "https://" };

    // Inline styles; they combine.
    static constexpr core::u8 kPlain{ 0 };
    static constexpr core::u8 kStrong{ 1 << 0 };
    static constexpr core::u8 kEmphasis{ 1 << 1 };
    static constexpr core::u8 kCode{ 1 << 2 };
    static constexpr core::u8 kLink{ 1 << 3 };

    struct Run {
        eastl::string_view mText{};
        core::u8 mStyle{};
        eastl::string_view mUrl{};
    };

    // The faces one Draw call writes with.
    struct Fonts {
        ImFont* mText{};
        core::f32 mTextSize{};
        ImFont* mCode{};
        core::f32 mCodeSize{};
    };

    enum class Block : core::u8 {
        eNone,
        eParagraph,
        eHeading,
        eList,
        eQuote,
        eRule,
        eCode,
        eTable,
    };

    static auto Trim( const eastl::string_view text ) -> eastl::string_view {
        const auto first{ text.find_first_not_of( kSpaces ) };

        if ( first == eastl::string_view::npos ) {
            return {};
        }

        return text.substr( first, text.find_last_not_of( kSpaces ) - first + 1 );
    }

    static auto SplitLines( const eastl::string_view text ) -> eastl::vector<eastl::string_view> {
        eastl::vector<eastl::string_view> lines{};

        for ( core::usize start{}; start <= text.size(); ) {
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

    static auto GetFonts() -> Fonts {
        Fonts fonts{ .mText = ImGui::GetFont(), .mTextSize = ImGui::GetFontSize() };

        {
            auto code{ imgui::ImGuiService::Get()->PushCodeFont() };
            fonts.mCode = ImGui::GetFont();
            fonts.mCodeSize = ImGui::GetFontSize();
        }

        return fonts;
    }

    // An empty view may hold no pointer, and ImGui reads a null end as "until the terminator".
    static auto MeasureText( ImFont* font, const core::f32 size, const eastl::string_view text ) -> core::f32 {
        return text.empty() ? 0.0f : font->CalcTextSizeA( size, FLT_MAX, 0.0f, text.data(), text.data() + text.size() ).x;
    }

    // Only web links open: an agent's text decides the target.
    static auto OpenLink( const eastl::string_view url ) -> void {
        if ( url.starts_with( kHttp ) || url.starts_with( kHttps ) ) {
            ( void )SDL_OpenURL( eastl::string{ url }.c_str() );
        }
    }

    // Splits a line into styled runs. A marker only opens when the text also closes it later.
    static auto ParseInline( const eastl::string_view text, const core::u8 base ) -> eastl::vector<Run> {
        eastl::vector<Run> runs{};
        core::u8 style{ base };
        core::usize start{};

        const auto flush = [&]( const core::usize end ) {
            if ( end > start ) {
                runs.push_back( { .mText = text.substr( start, end - start ), .mStyle = style } );
            }
        };

        for ( core::usize index{}; index < text.size(); ) {
            const char character{ text[index] };
            const auto pair{ text.substr( index, 2 ) };

            // Code spans keep what they hold as written.
            if ( character == '`' ) {
                if ( const auto close{ text.find( '`', index + 1 ) }; close != eastl::string_view::npos ) {
                    flush( index );
                    runs.push_back( { .mText = text.substr( index + 1, close - index - 1 ), .mStyle = static_cast<core::u8>( style | kCode ) } );
                    index = start = close + 1;
                    continue;
                }
            }
            else if ( pair == "**" || pair == "__" ) {
                if ( ( style & kStrong ) != 0 || text.find( pair, index + 2 ) != eastl::string_view::npos ) {
                    flush( index );
                    style ^= kStrong;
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
                        .mStyle = static_cast<core::u8>( style | kLink ),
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

    // Lays the runs out word by word from indent, breaking before a word that would pass the right edge.
    static auto DrawInline( const Fonts& fonts, const eastl::string_view text, const core::f32 indent, const core::f32 scale, const core::u8 base, const ImU32 color ) -> void {
        auto* drawList{ ImGui::GetWindowDrawList() };
        const ImVec2 cursor{ ImGui::GetCursorScreenPos() };
        const ImVec2 origin{ cursor.x + indent, cursor.y };
        const core::f32 width{ eastl::max( 1.0f, ImGui::GetContentRegionAvail().x - indent ) };
        const core::f32 textSize{ fonts.mTextSize * scale };
        const core::f32 codeSize{ fonts.mCodeSize * scale };
        const core::f32 lineHeight{ eastl::max( textSize, codeSize ) * kLineSpacing };
        const ImU32 linkColor{ ImGui::GetColorU32( kLinkColor ) };
        const ImU32 codeBackground{ ImGui::GetColorU32( ImGuiCol_FrameBg ) };
        const bool hovered{ ImGui::IsWindowHovered() };

        core::f32 x{};
        core::f32 y{};

        for ( const auto& run: ParseInline( text, base ) ) {
            const bool code{ ( run.mStyle & kCode ) != 0 };
            const bool strong{ ( run.mStyle & kStrong ) != 0 };
            const bool link{ ( run.mStyle & kLink ) != 0 };
            ImFont* font{ code ? fonts.mCode : fonts.mText };
            const core::f32 size{ code ? codeSize : textSize };
            const core::f32 padding{ code ? kInlineCodePadding.x : 0.0f };
            const core::f32 spaceWidth{ MeasureText( font, size, " " ) };
            const ImU32 runColor{ link ? linkColor : color };

            // A word keeps the spaces after it: lines break between words, never inside one.
            for ( core::usize begin{}; begin < run.mText.size(); ) {
                auto wordEnd{ run.mText.find( ' ', begin ) };
                wordEnd = wordEnd == eastl::string_view::npos ? run.mText.size() : wordEnd;

                auto next{ run.mText.find_first_not_of( ' ', wordEnd ) };
                next = next == eastl::string_view::npos ? run.mText.size() : next;

                const auto word{ run.mText.substr( begin, wordEnd - begin ) };
                const core::f32 wordWidth{ word.empty() ? 0.0f : MeasureText( font, size, word ) + padding * 2.0f };

                if ( x > 0.0f && x + wordWidth > width ) {
                    x = 0.0f;
                    y += lineHeight;
                }

                const ImVec2 position{ origin.x + x + padding, origin.y + y + ( lineHeight - size ) * 0.5f };

                if ( !word.empty() ) {
                    if ( code ) {
                        drawList->AddRectFilled( { position.x - padding, position.y - kInlineCodePadding.y },
                            { position.x + wordWidth - padding, position.y + size + kInlineCodePadding.y }, codeBackground, kInlineCodeRounding );
                    }

                    drawList->AddText( font, size, position, runColor, word.data(), word.data() + word.size() );

                    if ( strong ) {
                        drawList->AddText( font, size, { position.x + kStrongOffset, position.y }, runColor, word.data(), word.data() + word.size() );
                    }

                    const ImVec2 end{ position.x + wordWidth - padding * 2.0f, position.y + size };

                    if ( link && hovered && ImGui::IsMouseHoveringRect( position, end ) ) {
                        drawList->AddLine( { position.x, end.y }, end, runColor, kLinkUnderline );
                        ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
                        ImGui::SetTooltip( "%.*s", static_cast<int>( run.mUrl.size() ), run.mUrl.data() );

                        if ( ImGui::IsMouseClicked( ImGuiMouseButton_Left ) ) {
                            OpenLink( run.mUrl );
                        }
                    }
                }

                x += wordWidth + static_cast<core::f32>( next - wordEnd ) * spaceWidth;
                begin = next;
            }
        }

        ImGui::Dummy( { width + indent, y + lineHeight } );
    }

    static auto DrawCodeLines( const Fonts& fonts, const eastl::vector<eastl::string_view>& lines, const core::usize id ) -> void {
        auto* drawList{ ImGui::GetWindowDrawList() };
        const ImVec2 origin{ ImGui::GetCursorScreenPos() };
        const core::f32 width{ ImGui::GetContentRegionAvail().x };
        const core::f32 lineHeight{ fonts.mCodeSize * kLineSpacing };
        const core::f32 height{ static_cast<core::f32>( lines.size() ) * lineHeight + kCodePadding * 2.0f };
        const ImVec2 end{ origin.x + width, origin.y + height };
        const ImU32 color{ ImGui::GetColorU32( ImGuiCol_Text ) };

        drawList->AddRectFilled( origin, end, ImGui::GetColorU32( ImGuiCol_FrameBg ), kCodeRounding );

        // Long lines are cut at the panel's edge rather than wrapped: code keeps its shape.
        drawList->PushClipRect( origin, end, true );

        for ( core::usize index{}; index < lines.size(); ++index ) {
            const auto& line{ lines[index] };

            if ( line.empty() ) {
                continue;
            }

            const ImVec2 position{ origin.x + kCodePadding, origin.y + kCodePadding + static_cast<core::f32>( index ) * lineHeight + ( lineHeight - fonts.mCodeSize ) * 0.5f };
            drawList->AddText( fonts.mCode, fonts.mCodeSize, position, color, line.data(), line.data() + line.size() );
        }

        drawList->PopClipRect();

        if ( ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect( origin, end ) ) {
            const core::f32 buttonSize{ ImGui::GetFrameHeight() };
            ImGui::SetCursorScreenPos( { end.x - buttonSize - kCodePadding * 0.5f, origin.y + kCodePadding * 0.5f } );
            ImGui::PushID( static_cast<int>( id ) );
            imgui::ImGuiScopedColor button{ ImGuiCol_Button, ImVec4{} };

            if ( ImGui::Button( ICON_MD_CONTENT_COPY, { buttonSize, buttonSize } ) ) {
                eastl::string text{};

                for ( const auto& line: lines ) {
                    text.append( line.data(), line.size() );
                    text += '\n';
                }

                ImGui::SetClipboardText( text.c_str() );
            }

            ImGui::PopID();
            ImGui::SetCursorScreenPos( origin );
        }

        ImGui::Dummy( { width, height } );
    }

    // One table row's cells: the outer pipes dropped, each cell trimmed.
    static auto SplitRow( eastl::string_view row ) -> eastl::vector<eastl::string_view> {
        row = Trim( row );
        row.remove_prefix( row.starts_with( kTableEdge ) ? kTableEdge.size() : 0 );
        row.remove_suffix( row.ends_with( kTableEdge ) ? kTableEdge.size() : 0 );

        eastl::vector<eastl::string_view> cells{};

        for ( core::usize start{}; start <= row.size(); ) {
            auto end{ row.find( '|', start ) };
            end = end == eastl::string_view::npos ? row.size() : end;
            cells.push_back( Trim( row.substr( start, end - start ) ) );
            start = end + 1;
        }

        return cells;
    }

    // The | --- | :-: | row under a table's header.
    static auto IsAlignmentRow( const eastl::string_view row ) -> bool {
        const auto cells{ SplitRow( row ) };
        return eastl::all_of( cells.begin(), cells.end(), []( const eastl::string_view cell ) {
            return !cell.empty() && cell.find_first_not_of( kTableAlignment ) == eastl::string_view::npos;
        } );
    }

    static auto DrawTable( const Fonts& fonts, const eastl::vector<eastl::string_view>& rows, const core::usize id, const ImU32 color ) -> void {
        eastl::vector<eastl::vector<eastl::string_view>> cells{};
        core::usize columns{};

        for ( const auto& row: rows ) {
            if ( !IsAlignmentRow( row ) ) {
                cells.push_back( SplitRow( row ) );
                columns = eastl::max( columns, cells.back().size() );
            }
        }

        constexpr ImGuiTableFlags kFlags{ ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp };
        ImGui::PushID( static_cast<int>( id ) );

        if ( columns > 0 && ImGui::BeginTable( "##Table", static_cast<int>( columns ), kFlags ) ) {
            for ( core::usize row{}; row < cells.size(); ++row ) {
                ImGui::TableNextRow( row == 0 ? ImGuiTableRowFlags_Headers : ImGuiTableRowFlags_None );

                for ( core::usize column{}; column < columns; ++column ) {
                    ImGui::TableNextColumn();

                    if ( column < cells[row].size() ) {
                        DrawInline( fonts, cells[row][column], 0.0f, 1.0f, row == 0 ? kStrong : kPlain, color );
                    }
                }
            }

            ImGui::EndTable();
        }

        ImGui::PopID();
    }

    static auto DrawListItem( const Fonts& fonts, const core::f32 indent, eastl::string_view marker, eastl::string_view text, const ImU32 color ) -> void {
        auto* drawList{ ImGui::GetWindowDrawList() };
        const ImVec2 cursor{ ImGui::GetCursorScreenPos() };
        const core::f32 lineHeight{ fonts.mTextSize * kLineSpacing };
        const core::f32 textY{ cursor.y + ( lineHeight - fonts.mTextSize ) * 0.5f };

        // A task's box replaces its bullet.
        if ( text.starts_with( kTaskOpen ) || text.starts_with( kTaskDone ) || text.starts_with( kTaskDoneUpper ) || text.starts_with( kTaskActive ) ) {
            const bool done{ text.starts_with( kTaskDone ) || text.starts_with( kTaskDoneUpper ) };
            const bool active{ text.starts_with( kTaskActive ) };
            marker = done ? ICON_MD_CHECK_BOX : active ? ICON_MD_INDETERMINATE_CHECK_BOX : ICON_MD_CHECK_BOX_OUTLINE_BLANK;
            text.remove_prefix( kTaskOpen.size() );
            drawList->AddText( fonts.mText, fonts.mTextSize, { cursor.x + indent, textY }, done ? ImGui::GetColorU32( kDoneColor ) : color, marker.data(), marker.data() + marker.size() );
        }
        else if ( marker.empty() ) {
            drawList->AddCircleFilled( { cursor.x + indent + kListMarkerWidth * kBulletCenter, cursor.y + lineHeight * 0.5f }, kBulletRadius, color );
        }
        else {
            drawList->AddText( fonts.mText, fonts.mTextSize, { cursor.x + indent, textY }, color, marker.data(), marker.data() + marker.size() );
        }

        const core::f32 markerWidth{ eastl::max( kListMarkerWidth, MeasureText( fonts.mText, fonts.mTextSize, marker ) + MeasureText( fonts.mText, fonts.mTextSize, " " ) ) };
        DrawInline( fonts, text, indent + markerWidth, 1.0f, kPlain, color );
    }

    static auto IsRule( const eastl::string_view line ) -> bool {
        return line.size() >= kRuleLength && kRuleMarks.find( line.front() ) != eastl::string_view::npos &&
               line.find_first_not_of( line.front() ) == eastl::string_view::npos;
    }

    // The level of a "## heading" line, or 0.
    static auto GetHeadingLevel( const eastl::string_view line ) -> core::usize {
        const auto level{ line.find_first_not_of( '#' ) };
        return level > 0 && level <= kMaxHeadingLevel && level < line.size() && line[level] == ' ' ? level : 0;
    }

    // The marker of a list line ( "" for bullets, "3." for numbers ) and where its text starts; npos when it is no item.
    static auto ParseListItem( const eastl::string_view line, eastl::string_view& marker ) -> core::usize {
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

    auto Draw( const eastl::string_view text ) -> void {
        const auto fonts{ GetFonts() };
        const ImU32 color{ ImGui::GetColorU32( ImGuiCol_Text ) };
        const ImU32 muted{ ImGui::GetColorU32( ImGuiCol_TextDisabled ) };

        const auto lines{ SplitLines( text ) };
        Block last{ Block::eNone };
        core::usize blockId{};
        eastl::string paragraph{};

        // Blocks are set apart; the items of one list are not.
        const auto begin = [&]( const Block block ) {
            if ( last != Block::eNone && !( block == Block::eList && last == Block::eList ) ) {
                ImGui::Dummy( { 0.0f, kBlockSpacing } );
            }

            last = block;
        };

        const auto flushParagraph = [&]() {
            if ( !paragraph.empty() ) {
                begin( Block::eParagraph );
                DrawInline( fonts, eastl::string_view{ paragraph.data(), paragraph.size() }, 0.0f, 1.0f, kPlain, color );
                paragraph.clear();
            }
        };

        for ( core::usize index{}; index < lines.size(); ++index ) {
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
                DrawCodeLines( fonts, code, blockId++ );
            }
            else if ( trimmed.empty() ) {
                flushParagraph();

                // A blank line ends a list: the next one stands apart.
                last = last == Block::eList ? Block::eParagraph : last;
            }
            else if ( const auto level{ GetHeadingLevel( trimmed ) }; level > 0 ) {
                flushParagraph();
                begin( Block::eHeading );
                DrawInline( fonts, Trim( trimmed.substr( level ) ), 0.0f, kHeadingScales[eastl::min( level, kHeadingScales.size() ) - 1], kStrong, color );
            }
            else if ( IsRule( trimmed ) ) {
                flushParagraph();
                begin( Block::eRule );
                ImGui::Separator();
            }
            else if ( trimmed.starts_with( '>' ) ) {
                flushParagraph();
                begin( Block::eQuote );

                const ImVec2 top{ ImGui::GetCursorScreenPos() };
                DrawInline( fonts, Trim( trimmed.substr( 1 ) ), kQuoteIndent, 1.0f, kPlain, muted );
                const core::f32 bottom{ ImGui::GetCursorScreenPos().y - ImGui::GetStyle().ItemSpacing.y };
                ImGui::GetWindowDrawList()->AddRectFilled( top, { top.x + kQuoteBarWidth, bottom }, muted );
            }
            else if ( trimmed.starts_with( kTableEdge ) ) {
                flushParagraph();
                eastl::vector<eastl::string_view> rows{ trimmed };

                while ( index + 1 < lines.size() && Trim( lines[index + 1] ).starts_with( kTableEdge ) ) {
                    rows.push_back( Trim( lines[++index] ) );
                }

                begin( Block::eTable );
                DrawTable( fonts, rows, blockId++, color );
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

                DrawListItem( fonts, static_cast<core::f32>( depth ) * kListIndent, marker, item, color );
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

    auto DrawCode( const eastl::string_view code ) -> void {
        DrawCodeLines( GetFonts(), SplitLines( code ), 0 );
    }
}// namespace mikoto::editor::markdown
