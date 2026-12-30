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
#include <EASTL/utility.h>

#include <fmt/format.h>

#include <glm/common.hpp>

#include <Application/CodeView.hh>
#include <Application/PropertyWidgets.hh>
#include <Application/ScriptEditor.hh>
#include <Application/Toolbar.hh>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Engine/RuntimeConsole.hh>

#include <Filesystem/FileService.hh>
#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    using imgui::TextEditorPalette;
    using imgui::widget::LocalizedLabel;

    // At the default font size.
    static constexpr f32 kSymbolsWidth{ 320.0f };
    static constexpr f32 kOptionsWidth{ 250.0f };

    static constexpr f32 kDefaultFontSize{ 17.0f };
    static constexpr f32 kTextScaleStep{ 0.1f }; /**< a notch of the wheel */
    static constexpr f64 kLookInterval{ 1.0 };   /**< between looks at the file, in seconds */
    static constexpr cstr kGoToLinePopup{ "##GoToLine" };

    // =================================================
    // Shared with the script editor

    auto DrawCodeSymbols( const eastl::span<const CodeSymbol> symbols, imgui::TextEditor &text ) -> void {
        for ( usize index{}; index < symbols.size(); ++index ) {
            const auto &symbol{ symbols[index] };
            const auto line{ string::Format( "{}", symbol.mLine + 1 ) };

            ImGui::PushID( static_cast<int>( index ) );

            // The line's number at the right edge.
            if ( ImGui::MenuItem( symbol.mName.c_str(), line.c_str() ) ) {
                text.GoToLine( symbol.mLine );
            }

            ImGui::PopID();
        }
    }

    auto DrawCodeOptions( CodeSettings &settings ) -> void {
        if ( ImGui::BeginTable( "##Switches", 2, ImGuiTableFlags_SizingFixedFit ) ) {
            ( void )DrawSwitchRow( "script_editor_word_wrap", settings.mWordWrap );
            ( void )DrawSwitchRow( "script_editor_minimap", settings.mMinimap );
            ( void )DrawSwitchRow( "script_editor_folding", settings.mLineFolding );
            ( void )DrawSwitchRow( "script_editor_whitespace", settings.mWhitespace );
            ImGui::EndTable();
        }

        ImGui::Separator();

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( MKT_LOC( "script_editor_text_size" ).c_str() );
        ImGui::SameLine();
        ImGui::SetNextItemWidth( -1.0f );

        f32 percent{ settings.mTextScale * 100.0f };

        if ( ImGui::SliderFloat( "##TextSize", &percent, CodeSettings::kMinimumTextScale * 100.0f, CodeSettings::kMaximumTextScale * 100.0f, "%.0f%%", ImGuiSliderFlags_AlwaysClamp ) ) {
            settings.mTextScale = percent / 100.0f;
        }

        ImGui::Separator();

        constexpr eastl::array<eastl::pair<TextEditorPalette, core::cstr>, 4> kPalettes{ {
            { TextEditorPalette::eTheme, "script_editor_theme_palette" },
            { TextEditorPalette::eDark, "hierarchy_dark_palette" },
            { TextEditorPalette::eLight, "hierarchy_light_palette" },
            { TextEditorPalette::eRetroBlue, "hierarchy_retro_blue_palette" },
        } };

        for ( const auto &[palette, key]: kPalettes ) {
            if ( ImGui::RadioButton( LocalizedLabel( key ).c_str(), settings.mPalette == palette ) ) {
                settings.mPalette = palette;
            }
        }
    }

    auto ApplyCodeSettings( const CodeSettings &settings, imgui::TextEditor &text ) -> void {
        text.SetWordWrap( settings.mWordWrap );
        text.SetShowMinimap( settings.mMinimap );
        text.SetLineFolding( settings.mLineFolding );
        text.SetShowWhitespaces( settings.mWhitespace );
        text.SetTextScale( settings.mTextScale );

        if ( text.GetPalette() != settings.mPalette ) {
            text.SetPalette( settings.mPalette );
        }
    }

    auto ScaleCodeByWheel( CodeSettings &settings ) -> void {
        const auto &io{ ImGui::GetIO() };

        if ( io.KeyCtrl && io.MouseWheel != 0.0f && ImGui::IsWindowHovered( ImGuiHoveredFlags_ChildWindows ) ) {
            settings.mTextScale = glm::clamp( settings.mTextScale + io.MouseWheel * kTextScaleStep, CodeSettings::kMinimumTextScale, CodeSettings::kMaximumTextScale );
        }
    }

    auto GoToLinePrompt::Open() -> void {
        mOpens = true;
    }

    auto GoToLinePrompt::Draw( imgui::TextEditor &text ) -> void {
        if ( eastl::exchange( mOpens, false ) ) {
            mLine = text.GetCursorLine() + 1;
            ImGui::OpenPopup( kGoToLinePopup );
        }

        if ( !ImGui::IsPopupOpen( kGoToLinePopup ) ) {
            return;
        }

        // Over the button, which is at the window's bottom edge.
        const auto window{ ImGui::GetWindowPos() };
        const auto size{ ImGui::GetWindowSize() };
        const auto padding{ ImGui::GetStyle().WindowPadding };
        ImGui::SetNextWindowPos( { window.x + size.x - padding.x, window.y + size.y - ImGui::GetFrameHeight() - 2.0f * padding.y }, ImGuiCond_Always, { 1.0f, 1.0f } );

        if ( !ImGui::BeginPopup( kGoToLinePopup ) ) {
            return;
        }

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( MKT_LOC( "script_editor_go_to_line" ).c_str() );
        ImGui::SameLine();
        ImGui::SetNextItemWidth( ImGui::GetFontSize() * 5.0f );

        if ( ImGui::IsWindowAppearing() ) {
            ImGui::SetKeyboardFocusHere();
        }

        if ( ImGui::InputInt( "##Line", &mLine, 0, 0, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll ) ) {
            text.GoToLine( glm::clamp( mLine, 1, text.GetTotalLines() ) - 1 );
            ImGui::CloseCurrentPopup();
        }

        ImGui::EndPopup();
    }

    // =================================================
    // The view

    CodeView::CodeView() {
        mText.SetReadOnly( true );
        mText.SetFindLabels( {
            .mFind = MKT_LOC( "script_editor_find_button" ),
            .mFindAll = MKT_LOC( "script_editor_find_all_button" ),
        } );
        mText.SetContextMenu( [this] { DrawTextMenu(); } );
    }

    auto CodeView::Show( const filesystem::Path &path, const CodePlace &place ) -> void {
        const bool isSameFile{ mPath == path };

        if ( isSameFile && mPlace == place ) {
            return;
        }

        mPath = path;
        mPlace = place;

        if ( !isSameFile ) {
            Read();
        }

        Mark();
    }

    auto CodeView::Read() -> void {
        std::error_code error{};
        mWritten = std::filesystem::last_write_time( mPath.GetPathTyped<std::filesystem::path>(), error );
        mNextLook = ImGui::GetTime() + kLookInterval;

        const auto file{ mPath.Exists() ? filesystem::FileService::Get()->ReadFile( mPath ) : filesystem::FileHandle{} };
        const auto text{ file.IsEmpty() ? eastl::string{} : eastl::string{ file->GetContentsString() } };
        mIsMissing = file.IsEmpty();
        mText.SetLanguage( ScriptEditor::GetLanguage( mPath ) );
        mText.SetText( text );
        mSymbols = FindCodeSymbols( text, mText.GetLanguage() );
    }

    auto CodeView::Mark() -> void {
        mMarkedLine = mPlace.mLine;

        if ( mMarkedLine == 0 && !mPlace.mFunction.empty() ) {
            const auto declaration{ string::Format( " {}(", mPlace.mFunction.c_str() ) };
            const auto text{ mText.GetText() };

            ForEachLine( text, [&]( const eastl::string_view line, const i32 number ) {
                if ( mMarkedLine == 0 && line.find( declaration ) != eastl::string_view::npos ) {
                    mMarkedLine = static_cast<u32>( number ) + 1;
                }
            } );
        }

        mText.ClearMarkers();

        if ( mMarkedLine != 0 ) {
            const auto line{ static_cast<i32>( mMarkedLine ) - 1 };
            mText.AddMarker( line, imgui::GetColor( imgui::ThemeColor::eAccent ), {} );
            mText.ShowLine( line );
        }
    }

    // A file that was saved again keeps the place where somebody reads.
    auto CodeView::Refresh() -> void {
        if ( ImGui::GetTime() < mNextLook ) {
            return;
        }

        mNextLook = ImGui::GetTime() + kLookInterval;
        std::error_code error{};
        const auto written{ std::filesystem::last_write_time( mPath.GetPathTyped<std::filesystem::path>(), error ) };

        if ( error || written == mWritten ) {
            return;
        }

        const auto line{ mText.GetCursorLine() };
        Read();
        Mark();
        mText.ShowLine( line );
    }

    auto CodeView::Draw( EditorState &state ) -> void {
        MKT_BEGIN_PROFILER();
        Refresh();

        if ( mIsMissing ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "code_view_missing" ).c_str() );
            return;
        }

        ApplyCodeSettings( state.mScriptEditorSettings, mText );
        HandleShortcuts( state );
        DrawTools( state );

        const auto statusHeight{ ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y };
        mText.Draw( "##Code", { ImGui::GetContentRegionAvail().x, glm::max( ImGui::GetContentRegionAvail().y - statusHeight, 1.0f ) } );
        DrawStatus();
    }

    auto CodeView::DrawTools( EditorState &state ) -> void {
        Toolbar places{};
        places.Add( {
            .mId = "Find",
            .mIcon = ICON_MD_SEARCH,
            .mTooltip = string::Format( "{} (Ctrl+F)", MKT_LOC( "script_editor_find_button" ).c_str() ),
            .mClick = [this] { mText.OpenFind(); },
        } );
        places.Add( {
            .mId = "Marked",
            .mIcon = ICON_MD_MY_LOCATION,
            .mTooltip = MKT_LOC( "code_view_marked" ),
            .mClick = [this] { mText.GoToLine( static_cast<i32>( mMarkedLine ) - 1 ); },
            .mIsEnabled = mMarkedLine != 0,
        } );
        places.AddDivider();

        // Where the cursor is, and the way to every other function.
        const auto isAbove{ [line = mText.GetCursorLine()]( const CodeSymbol &symbol ) { return symbol.mLine <= line; } };
        const auto after{ eastl::find_if_not( mSymbols.begin(), mSymbols.end(), isAbove ) };
        places.Add( {
            .mId = "Symbols",
            .mIcon = ICON_MD_DATA_OBJECT,
            .mLabel = after == mSymbols.begin() ? MKT_LOC( "script_editor_functions" ) : eastl::prev( after )->mName,
            .mTooltip = MKT_LOC( "script_editor_functions_help" ),
            .mMenu = [this] { DrawCodeSymbols( mSymbols, mText ); },
            .mMenuWidth = kSymbolsWidth,
            .mIsEnabled = !mSymbols.empty(),
        } );

        Toolbar view{};
        view.Add( {
            .mId = "Options",
            .mIcon = ICON_MD_TUNE,
            .mTooltip = MKT_LOC( "script_editor_options" ),
            .mMenu = [&state] { DrawCodeOptions( state.mScriptEditorSettings ); },
            .mMenuWidth = kOptionsWidth,
        } );
        view.Add( {
            .mId = "ShowInExplorer",
            .mIcon = ICON_MD_FOLDER_OPEN,
            .mTooltip = MKT_LOC( "content_browser_show_in_explorer" ),
            .mClick = [this] { filesystem::OpenInExplorer( mPath ); },
        } );
        view.Add( {
            .mId = "OpenExternally",
            .mIcon = ICON_MD_OPEN_IN_NEW,
            .mTooltip = MKT_LOC( "script_editor_open_externally" ),
            .mClick = [this, &state] {
                if ( !filesystem::OpenInTextEditor( mPath, state.mExternalEditor ) ) {
                    engine::RuntimeConsole::Get()->Error( MKT_LOC( "inspector_could_not_open_the_editor_choose_its_executable_in_editor" ).c_str() );
                }
            },
        } );

        const auto minimum{ ImGui::GetCursorScreenPos() };
        const auto width{ ImGui::GetContentRegionAvail().x };
        const auto viewSize{ view.GetSize( true ) };
        const bool isCompact{ places.GetSize( false ).x + viewSize.x > width };
        ( void )places.Draw( minimum, isCompact );
        ( void )view.Draw( { minimum.x + glm::max( width - viewSize.x, places.GetSize( isCompact ).x ), minimum.y }, true );
        ImGui::SetCursorScreenPos( minimum );
        ImGui::Dummy( { width, viewSize.y } );
    }

    auto CodeView::DrawStatus() -> void {
        const auto position{ string::Format( fmt::runtime( MKT_LOC( "script_editor_position" ).c_str() ), mText.GetCursorLine() + 1, mText.GetCursorColumn() + 1 ) };
        const auto lock{ string::Format( ICON_MD_LOCK "  {}", MKT_LOC( "code_view_read_only" ).c_str() ) };
        const auto language{ imgui::TextEditor::GetLanguageName( mText.GetLanguage() ) };
        const auto &style{ ImGui::GetStyle() };

        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled( "%s", lock.c_str() );

        // At the right edge.
        const auto width{ ImGui::CalcTextSize( position.c_str() ).x + 2.0f * style.FramePadding.x + style.ItemSpacing.x + ImGui::CalcTextSize( language ).x };
        ImGui::SameLine();
        ImGui::SetCursorPosX( glm::max( ImGui::GetCursorPosX(), ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - width ) );

        if ( imgui::widget::ToolbarButton( "Position", position.c_str(), string::Format( "{} (Ctrl+G)", MKT_LOC( "script_editor_go_to_line" ).c_str() ).c_str() ) ) {
            mGoToLine.Open();
        }

        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled( "%s", language );
        mGoToLine.Draw( mText );
    }

    auto CodeView::DrawTextMenu() -> void {
        // The menu belongs to the text, which has the code font.
        const imgui::ImGuiScopedTextFont font{ ImGui::GetDefaultFont(), kDefaultFontSize };

        if ( ImGui::MenuItem( LocalizedLabel( "hierarchy_copy" ).c_str(), "Ctrl+C", false, mText.HasSelection() ) ) {
            mText.Copy();
        }

        if ( ImGui::MenuItem( LocalizedLabel( "hierarchy_select_all" ).c_str(), "Ctrl+A" ) ) {
            mText.SelectAll();
        }

        ImGui::Separator();

        if ( ImGui::MenuItem( LocalizedLabel( "script_editor_find_button" ).c_str(), "Ctrl+F" ) ) {
            mText.OpenFind();
        }

        if ( ImGui::MenuItem( LocalizedLabel( "script_editor_go_to_line" ).c_str(), "Ctrl+G" ) ) {
            mGoToLine.Open();
        }
    }

    auto CodeView::HandleShortcuts( EditorState &state ) -> void {
        ScaleCodeByWheel( state.mScriptEditorSettings );

        if ( !ImGui::IsWindowFocused( ImGuiFocusedFlags_ChildWindows ) ) {
            return;
        }

        if ( ImGui::Shortcut( ImGuiKey_F3 ) ) {
            mText.FindNext();
        }

        // The text would take this one for the next match, which is on F3.
        if ( ImGui::Shortcut( ImGuiMod_Ctrl | ImGuiKey_G, ImGuiInputFlags_RouteGlobal | ImGuiInputFlags_RouteOverFocused ) ) {
            mGoToLine.Open();
        }
    }

}// namespace mikoto::editor
