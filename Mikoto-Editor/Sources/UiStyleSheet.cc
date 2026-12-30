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

#include <filesystem>
#include <fstream>
#include <iterator>
#include <regex>
#include <string>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/sort.h>

#include <Application/UiDocumentInspector.hh>
#include <Application/UiStyleSheet.hh>

#include <Core/Profiler.hh>
#include <Core/String.hh>

namespace mikoto::editor {

    using namespace mikoto::core;

    static auto ReadText( const std::filesystem::path &path ) -> std::string {
        std::ifstream stream{ path, std::ios::binary };
        return { std::istreambuf_iterator<char>{ stream }, std::istreambuf_iterator<char>{} };
    }

    static auto AddOnce( eastl::vector<eastl::string> &texts, const std::string &text ) -> void {
        const eastl::string added{ text.data(), text.size() };

        if ( eastl::find( texts.begin(), texts.end(), added ) == texts.end() ) {
            texts.push_back( added );
        }
    }

    // By hand: a long comment is too much for some libraries' regular expressions.
    static auto RemoveComments( const std::string &text ) -> std::string {
        std::string kept{};
        usize from{};

        for ( auto start{ text.find( "/*" ) }; start != std::string::npos; start = text.find( "/*", from ) ) {
            kept += text.substr( from, start - from ) + " ";
            const auto end{ text.find( "*/", start + 2 ) };

            if ( end == std::string::npos ) {
                return kept;
            }

            from = end + 2;
        }

        return kept + text.substr( from );
    }

    auto ReadUiStyleSheet( const filesystem::Path &file ) -> UiStyleSheet {
        MKT_BEGIN_PROFILER();

        static const std::regex kColor{ R"re(#[0-9a-fA-F]{3,8}\b)re" };
        // An element or its classes alone, perhaps in a state.
        static const std::regex kSelector{ R"re(^\s*([a-z][a-z0-9]*(?:\.[\w-]+)*|(?:\.[\w-]+)+)(?::[\w-]+)*\s*$)re" };

        const auto text{ RemoveComments( ReadText( file.GetPathTyped<std::filesystem::path>() ) ) };
        UiStyleSheet sheet{};
        std::smatch match{};
        usize start{};

        for ( usize end{ text.find_first_of( "{}" ) }; end != std::string::npos; end = text.find_first_of( "{}", start ) ) {
            const auto part{ text.substr( start, end - start ) };
            const bool isStyles{ text[end] == '}' };
            start = end + 1;

            for ( auto color{ std::sregex_iterator{ part.begin(), part.end(), kColor } }; isStyles && color != std::sregex_iterator{}; ++color ) {
                AddOnce( sheet.mColors, color->str() );
            }

            for ( usize from{}; !isStyles && from <= part.size(); ) {
                const auto comma{ eastl::min( part.find( ',', from ), part.size() ) };
                const auto selector{ part.substr( from, comma - from ) };

                if ( std::regex_match( selector, match, kSelector ) ) {
                    AddOnce( sheet.mSelectors, match[1].str() );
                }

                from = comma + 1;
            }
        }

        return sheet;
    }

    // One line of the page: a control in the states it can be shown in.
    struct ControlRow {
        cstr mSelector{};
        cstr mStart{}; // Up to its attributes.
        cstr mEnd{};
        eastl::array<cstr, 3> mStates{}; // An empty one is the control as it is; null ends them.
        bool mIsNamed{};                 // It says which state it shows.
    };

    static constexpr cstr kOptions{ "><option value=\"high\" selected>High</option><option value=\"low\">Low</option></select>" };

    static constexpr ControlRow kRows[]{
        { "h1", "<h1", ">Heading</h1>", { "" } },
        { "h2", "<h2", ">Smaller heading</h2>", { "" } },
        { "h3", "<h3", ">Smallest heading</h3>", { "" } },
        { "p", "<p", ">Text in a paragraph.</p>", { "" } },
        { "a", "<a", ">Link</a>", { "", "hover" } },
        { "button", "<button", "</button>", { "", "hover", "active" }, true },
        { "input.text", "<input type=\"text\" value=\"Text\"", "/>", { "", "focus" } },
        { "input.password", "<input type=\"password\" value=\"Text\"", "/>", { "", "focus" } },
        { "input.range", "<input type=\"range\" min=\"0\" max=\"1\" step=\"0.05\" value=\"0.6\"", "/>", { "" } },
        { "input.checkbox", "<input type=\"checkbox\"", "/>", { "", "checked" } },
        { "input.radio", "<input type=\"radio\" name=\"radio\"", "/>", { "", "checked" } },
        { "select", "<select", kOptions, { "", "hover" } },
        { "textarea", "<textarea rows=\"2\"", ">Several lines of text.</textarea>", { "", "focus" } },
        { "progress", "<progress value=\"0.6\"", "/>", { "" } },
    };

    static auto GetStateName( const eastl::string_view state ) -> cstr {
        return state.empty() ? "Normal" : state == "hover" ? "Hover" : "Pressed";
    }

    // Its own layout comes first, so that the sheet can change everything but the names on the left.
    static constexpr cstr kPageStart{ R"(<rml>
<head>
    <title>Controls</title>
    <style>
        body { font-family: "Open Sans"; font-size: 20dp; color: #eef1f6; padding: 44dp 56dp; overflow: auto auto; }
        sheet-row { display: block; margin-bottom: 26dp; }
        sheet-name { display: inline-block; width: 300dp; font-size: 18dp; color: #9ba3b2; vertical-align: middle; }
        sheet-item { display: inline-block; margin-right: 16dp; vertical-align: middle; }
    </style>
    <link type="text/rcss" href="{}"/>
</head>
<body>
)" };
    static constexpr cstr kPageEnd{ "</body>\n</rml>\n" };
    static constexpr cstr kMark{ "{}" };

    static auto AddRow( UiControlPage &page, const eastl::string &name, const ControlRow &row, const eastl::string &classes ) -> void {
        page.mRml += "    <sheet-row><sheet-name>" + name + "</sheet-name>";

        for ( const auto state: row.mStates ) {
            if ( !state ) {
                break;
            }

            const auto id{ string::Format( "control-{}", page.mStates.size() ) };
            const eastl::string_view shown{ state };
            const bool isTicked{ shown == "checked" };
            page.mRml += string::Format( "<sheet-item>{} id=\"{}\" class=\"{}\"{}{}{}</sheet-item>", row.mStart, id.c_str(), classes.c_str(), isTicked ? " checked" : "",
                row.mIsNamed ? string::Format( ">{}", GetStateName( shown ) ).c_str() : "", row.mEnd );

            // The plain ones too, so that every control has an id of its own.
            page.mStates.emplace_back( id, isTicked ? "" : state );
        }

        page.mRml += "</sheet-row>\n";
    }

    auto MakeUiControlPage( const UiStyleSheet &sheet, const filesystem::Path &file ) -> UiControlPage {
        UiControlPage page{};
        const auto isStyled{ [&sheet]( const eastl::string_view selector ) {
            return eastl::find( sheet.mSelectors.begin(), sheet.mSelectors.end(), eastl::string{ selector } ) != sheet.mSelectors.end();
        } };

        for ( const auto &row: kRows ) {
            const eastl::string selector{ row.mSelector };
            const auto element{ selector.substr( 0, selector.find( '.' ) ) };

            // "input" alone is for all kinds of it.
            if ( !isStyled( selector ) && !isStyled( element ) ) {
                continue;
            }

            AddRow( page, selector, row, {} );

            // Other looks of the same control: button.secondary.
            for ( const auto &other: sheet.mSelectors ) {
                const auto start{ selector + "." };

                if ( other.size() > start.size() && other.compare( 0, start.size(), start ) == 0 ) {
                    auto classes{ other.substr( start.size() ) };
                    eastl::replace( classes.begin(), classes.end(), '.', ' ' );
                    AddRow( page, other, row, classes );
                }
            }
        }

        if ( page.mStates.empty() ) {
            return page;
        }

        eastl::string start{ kPageStart };
        const auto name{ file.GetFilename() };
        const eastl::string_view mark{ kMark };
        start.replace( start.find( kMark ), mark.size(), name.data(), name.size() );
        page.mRml = start + page.mRml + kPageEnd;
        return page;
    }

    static auto UsesSheet( const std::filesystem::path &page, const std::filesystem::path &sheet ) -> bool {
        static const std::regex kLink{ R"re(<link[^>]*\shref\s*=\s*"([^"]+)")re" };
        const auto text{ ReadText( page ) };
        std::error_code error{};

        return std::any_of( std::sregex_iterator{ text.begin(), text.end(), kLink }, std::sregex_iterator{}, [&]( const std::smatch &link ) {
            return std::filesystem::equivalent( page.parent_path() / std::filesystem::path{ link[1].str() }, sheet, error );
        } );
    }

    auto FindUiPages( const filesystem::Path &sheet, const eastl::vector<filesystem::Path> &folders ) -> eastl::vector<filesystem::Path> {
        MKT_BEGIN_PROFILER();

        const auto file{ sheet.GetPathTyped<std::filesystem::path>() };
        eastl::vector<filesystem::Path> pages{};

        for ( const auto &folder: folders ) {
            std::error_code error{};
            std::filesystem::recursive_directory_iterator entry{ folder.GetPathTyped<std::filesystem::path>(), std::filesystem::directory_options::skip_permission_denied, error };

            for ( ; !error && entry != std::filesystem::recursive_directory_iterator{}; entry.increment( error ) ) {
                const filesystem::Path page{ entry->path() };

                if ( page.IsExtension( kUiDocumentExtension ) && UsesSheet( entry->path(), file ) && eastl::find( pages.begin(), pages.end(), page ) == pages.end() ) {
                    pages.push_back( page );
                }
            }
        }

        eastl::sort( pages.begin(), pages.end(), []( const filesystem::Path &left, const filesystem::Path &right ) { return left.GetFilename() < right.GetFilename(); } );
        return pages;
    }
}// namespace mikoto::editor
