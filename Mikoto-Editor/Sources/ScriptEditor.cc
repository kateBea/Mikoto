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

#include <exception>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/optional.h>
#include <EASTL/utility.h>

#include <fmt/format.h>

#include <glm/common.hpp>

#include <imgui.h>

#include <Application/CodeSymbols.hh>
#include <Application/CodeView.hh>
#include <Application/EditorRestart.hh>
#include <Application/EditorState.hh>
#include <Application/ScriptEditor.hh>
#include <Application/ShaderProperties.hh>
#include <Application/Toolbar.hh>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Engine/RuntimeConsole.hh>

#include <Filesystem/FileService.hh>
#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/IconsMaterialDesignIcons.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Graphics/Core/RenderSystem.hh>
#include <Graphics/Modules/Surfaces/UserShaderWorld.hh>

#include <Scripting/Behaviour/ProjectScripts.hh>
#include <Scripting/Behaviour/ScriptBuilder.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    using imgui::TextLanguage;
    using imgui::widget::LocalizedLabel;

    // Sizes at the default font size.
    static constexpr f32 kDefaultFontSize{ 17.0f };
    static constexpr ImVec2 kWindowSize{ 940.0f, 660.0f };
    static constexpr f32 kSymbolsWidth{ 320.0f };
    static constexpr f32 kOptionsWidth{ 250.0f };
    static constexpr f32 kPromptButtonWidth{ 110.0f };

    // In letters, for a breakpoint and the arrow where a script stands.
    static constexpr u32 kMarginWidth{ 4 };

    // How strong a notice's color is behind its text.
    static constexpr f32 kNoticeOpacity{ 0.16f };

    static constexpr core::cstr kProblemsPopup{ "##Problems" };

    // In one spelling, to compare it with the ones compilers print.
    MKT_NODISCARD static auto NormalizePath( const eastl::string_view path ) -> eastl::string {
        eastl::string normalized{ path };
        normalized.make_lower();
        eastl::replace( normalized.begin(), normalized.end(), '\\', '/' );
        return normalized;
    }

    MKT_NODISCARD static auto GetBuilder( const TextLanguage language ) -> scripting::ScriptBuilder & {
        using Language = scripting::ScriptBuilder::Language;

        switch ( language ) {
            case TextLanguage::eLua:
                return scripting::ScriptBuilder::Get( Language::eLua );

            case TextLanguage::eCSharp:
                return scripting::ScriptBuilder::Get( Language::eCSharp );

            default:
                return scripting::ScriptBuilder::Get( Language::eNative );
        }
    }

    MKT_NODISCARD static auto WithShortcut( const core::cstr key, const core::cstr shortcut ) -> eastl::string {
        return string::Format( "{} ({})", MKT_LOC( key ).c_str(), shortcut );
    }

    // What stands before a member of a Luau value.
    static constexpr const char *kMemberTriggers{ ".:" };

    ScriptEditor::ScriptEditor( EditorState &state )
        : mState{ MKT_ADDRESSOF( state ) } {
    }

    auto ScriptEditor::SetVisible( const bool isVisible ) -> void {
        mIsOpen = isVisible;
    }

    auto ScriptEditor::IsVisible() const -> bool {
        return mIsOpen;
    }

    auto ScriptEditor::Open( const filesystem::Path &path ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mState->mOpensScriptWorkspace && mState->mCommands.mShowScriptWorkspace ) {
            mState->mCommands.mShowScriptWorkspace();
        }

        mIsOpen = true;
        mTakesFocus = true;

        if ( auto *document{ Find( path ) } ) {
            mSelectNext = document;
            return;
        }

        auto document{ eastl::make_unique<Document>() };
        document->mPath = path;
        document->mText.SetLanguage( GetLanguage( path ) );
        document->mText.SetShowWhitespaces( false );
        document->mText.SetCompletion( true );
        document->mText.SetFindLabels( {
            .mFind = MKT_LOC( "script_editor_find_button" ),
            .mFindAll = MKT_LOC( "script_editor_find_all_button" ),
            .mReplace = MKT_LOC( "script_editor_replace_button" ),
            .mReplaceAll = MKT_LOC( "script_editor_replace_all_button" ),
        } );

        // The document stays where it is while other tabs come and go.
        document->mText.SetContextMenu( [this, opened = document.get()] {
            DrawTextMenu( *opened );
        } );

        if ( document->mText.GetLanguage() == TextLanguage::eLua ) {
            document->mText.SetMargin( kMarginWidth, [this, opened = document.get()]( const imgui::TextMarginLine &line ) {
                DrawMargin( *opened, line );
            } );

            document->mText.SetCompletionSource( [this, opened = document.get()]( const imgui::TextCoordinates &place ) {
                const auto text{ opened->mText.GetText() };
                return mLuaCompletion.Complete( opened->mPath.GetPathTyped<std::filesystem::path>(), { text.data(), text.size() }, static_cast<u32>( place.mLine ), static_cast<u32>( place.mColumn ) );
            }, kMemberTriggers );
        }

        RefreshFile( *document );
        document->mText.Focus();

        mSelectNext = document.get();
        mDocuments.push_back( eastl::move( document ) );
    }

    auto ScriptEditor::ShowLine( const filesystem::Path &path, const i32 line ) -> void {
        Open( path );

        if ( auto *document{ Find( path ) } ) {
            document->mText.GoToLine( line - 1 );
        }
    }

    auto ScriptEditor::Draw() -> void {
        MKT_BEGIN_PROFILER();
        DrawSavePrompt();

        if ( !mClosing.empty() ) {
            RequestClose( eastl::exchange( mClosing, {} ) );
        }

        if ( !mIsOpen ) {
            return;
        }

        const f32 scale{ ImGui::GetFontSize() / kDefaultFontSize };
        ImGui::SetNextWindowSize( { kWindowSize.x * scale, kWindowSize.y * scale }, ImGuiCond_FirstUseEver );

        if ( eastl::exchange( mTakesFocus, false ) ) {
            ImGui::SetNextWindowFocus();
        }

        bool staysOpen{ true };

        if ( imgui::BeginWindow( LocalizedLabel( "hierarchy_script_editor_hierarchyscripteditor", "Script editor###HierarchyScriptEditor" ).c_str(), &staysOpen ) ) {
            DrawTabs();

            if ( mActive ) {
                ImGui::PushID( mActive->mPath.GetC_Str() );
                RefreshFile( *mActive );
                RefreshProblems( *mActive );
                ApplySettings( *mActive );
                HandleShortcuts( *mActive );

                DrawTools( *mActive );
                DrawNotice( *mActive );

                const bool isLuau{ mActive->mText.GetLanguage() == TextLanguage::eLua };

                if ( isLuau ) {
                    DrawDebugging( *mActive );
                }

                const f32 statusHeight{ ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y };
                mActive->mText.Draw( "##Source", { ImGui::GetContentRegionAvail().x, glm::max( ImGui::GetContentRegionAvail().y - statusHeight, 1.0f ) } );
                RefreshText( *mActive );

                if ( isLuau ) {
                    KeepBreakpoints( *mActive );
                }

                DrawStatus( *mActive );
                ImGui::PopID();
            }
            else {
                ImGui::TextDisabled( "%s", MKT_LOC( "script_editor_empty" ).c_str() );
            }
        }

        ImGui::End();

        if ( !staysOpen && !AskToSave( [this] { CloseAll(); } ) ) {
            CloseAll();
        }
    }

    auto ScriptEditor::FollowRename( const FileRename &rename ) -> void {
        for ( const auto &document: mDocuments ) {
            auto path{ rename.Follow( document->mPath ) };

            if ( path == document->mPath ) {
                continue;
            }

            document->mPath = eastl::move( path );
            document->mText.SetLanguage( GetLanguage( document->mPath ) );

            // Its tab is a new one for ImGui.
            mSelectNext = document.get() == mActive ? mActive : mSelectNext;
        }
    }

    auto ScriptEditor::CloseAll() -> void {
        mActive = nullptr;
        mSelectNext = nullptr;
        mDocuments.clear();
        mIsOpen = false;

        mClosing.clear();
        mAsked.clear();
        mAfterAsking = {};
    }

    auto ScriptEditor::AskToSave( eastl::function<void()> next ) -> bool {
        eastl::vector<filesystem::Path> paths{};

        for ( const auto &document: mDocuments ) {
            paths.push_back( document->mPath );
        }

        return Ask( paths, eastl::move( next ) );
    }

    auto ScriptEditor::IsShowing( const filesystem::Path &path ) const -> bool {
        return mIsOpen && mActive && mActive->mPath.GetAbsolute() == path.GetAbsolute();
    }

    auto ScriptEditor::GetLanguage( const filesystem::Path &path ) -> TextLanguage {
        const auto &extension{ path.GetNormalizedExtension() };

        if ( scripting::ProjectScripts::IsLuaExtension( extension ) ) {
            return TextLanguage::eLua;
        }

        if ( extension == "slang" ) {
            return TextLanguage::eHlsl;
        }

        return extension == "cs" ? TextLanguage::eCSharp : TextLanguage::eCpp;
    }

    auto ScriptEditor::DrawTabs() -> void {
        if ( mDocuments.empty() || !imgui::widget::BeginFileTabs( "##Scripts" ) ) {
            return;
        }

        const auto *selected{ eastl::exchange( mSelectNext, nullptr ) };

        for ( const auto &document: mDocuments ) {
            // Its own dot marks unsaved changes, and it then waits for our answer to close.
            const ImGuiTabItemFlags unsaved{ document->mIsUnsaved ? ImGuiTabItemFlags_UnsavedDocument : ImGuiTabItemFlags_None };
            const ImGuiTabItemFlags select{ document.get() == selected ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None };
            const auto label{ string::Format( "{}###{}", eastl::string{ document->mPath.GetFilename() }.c_str(), document->mPath.GetC_Str() ) };

            bool staysOpen{ true };
            const bool isActive{ ImGui::BeginTabItem( label.c_str(), &staysOpen, unsaved | select ) };

            imgui::widget::ItemTooltip( "%s", document->mPath.GetC_Str() );
            DrawTabMenu( *document );

            if ( isActive ) {
                mActive = document.get();
                ImGui::EndTabItem();
            }

            if ( !staysOpen ) {
                mClosing.push_back( document->mPath );
            }
        }

        imgui::widget::EndFileTabs();
    }

    auto ScriptEditor::DrawTabMenu( const Document &document ) -> void {
        if ( !ImGui::BeginPopupContextItem() ) {
            return;
        }

        if ( ImGui::MenuItem( LocalizedLabel( "script_editor_close" ).c_str(), "Ctrl+W" ) ) {
            mClosing.push_back( document.mPath );
        }

        if ( ImGui::MenuItem( LocalizedLabel( "script_editor_close_others" ).c_str(), nullptr, false, mDocuments.size() > 1 ) ) {
            for ( const auto &other: mDocuments ) {
                if ( other.get() != MKT_ADDRESSOF( document ) ) {
                    mClosing.push_back( other->mPath );
                }
            }
        }

        ImGui::Separator();

        if ( ImGui::MenuItem( LocalizedLabel( "content_browser_copy_path" ).c_str() ) ) {
            ImGui::SetClipboardText( document.mPath.GetC_Str() );
        }

        if ( ImGui::MenuItem( LocalizedLabel( "content_browser_show_in_explorer" ).c_str() ) ) {
            filesystem::OpenInExplorer( document.mPath );
        }

        ImGui::EndPopup();

    }

    auto ScriptEditor::DrawTools( Document &document ) -> void {
        auto &text{ document.mText };
        const bool canEdit{ !text.IsReadOnly() };

        Toolbar edit{};
        edit.Add( {
            .mId = "Save",
            .mIcon = ICON_MD_SAVE,
            .mTooltip = WithShortcut( "hierarchy_save", "Ctrl+S" ),
            .mClick = [this, &document] { ( void )Save( document ); },
            .mIsEnabled = document.mIsUnsaved,
        } );
        edit.Add( {
            .mId = "Undo",
            .mIcon = ICON_MD_UNDO,
            .mTooltip = WithShortcut( "hierarchy_undo", "Ctrl+Z" ),
            .mClick = [&text] { text.Undo(); },
            .mIsEnabled = text.CanUndo(),
        } );
        edit.Add( {
            .mId = "Redo",
            .mIcon = ICON_MD_REDO,
            .mTooltip = WithShortcut( "hierarchy_redo", "Ctrl+Y" ),
            .mClick = [&text] { text.Redo(); },
            .mIsEnabled = text.CanRedo(),
        } );
        edit.AddDivider();
        edit.Add( {
            .mId = "Find",
            .mIcon = ICON_MD_SEARCH,
            .mTooltip = WithShortcut( "script_editor_find", "Ctrl+F" ),
            .mClick = [&text] { text.OpenFind(); },
        } );
        edit.Add( {
            .mId = "Comment",
            .mIcon = ICON_MDI_COMMENT_TEXT_OUTLINE,
            .mTooltip = WithShortcut( "script_editor_toggle_comment", "Ctrl+/" ),
            .mClick = [&text] { text.ToggleComments(); },
            .mIsEnabled = canEdit,
        } );
        edit.AddDivider();

        // Where the cursor is, and the way to every other function.
        const auto isAbove{ [line = text.GetCursorLine()]( const CodeSymbol &symbol ) {
            return symbol.mLine <= line;
        } };
        const auto after{ eastl::find_if_not( document.mSymbols.begin(), document.mSymbols.end(), isAbove ) };

        edit.Add( {
            .mId = "Symbols",
            .mIcon = ICON_MD_DATA_OBJECT,
            .mLabel = after == document.mSymbols.begin() ? MKT_LOC( "script_editor_functions" ) : eastl::prev( after )->mName,
            .mTooltip = MKT_LOC( "script_editor_functions_help" ),
            .mMenu = [&document] { DrawCodeSymbols( document.mSymbols, document.mText ); },
            .mMenuWidth = kSymbolsWidth,
            .mIsEnabled = !document.mSymbols.empty(),
        } );

        Toolbar view{};
        view.Add( {
            .mId = "Options",
            .mIcon = ICON_MD_TUNE,
            .mTooltip = MKT_LOC( "script_editor_options" ),
            .mMenu = [this] { DrawCodeOptions( mState->mScriptEditorSettings ); },
            .mMenuWidth = kOptionsWidth,
        } );
        view.Add( {
            .mId = "ShowInExplorer",
            .mIcon = ICON_MD_FOLDER_OPEN,
            .mTooltip = MKT_LOC( "content_browser_show_in_explorer" ),
            .mClick = [&document] { filesystem::OpenInExplorer( document.mPath ); },
        } );
        view.Add( {
            .mId = "OpenExternally",
            .mIcon = ICON_MD_OPEN_IN_NEW,
            .mTooltip = MKT_LOC( "script_editor_open_externally" ),
            .mClick = [this, &document] {
                if ( !filesystem::OpenInTextEditor( document.mPath, mState->mExternalEditor ) ) {
                    engine::RuntimeConsole::Get()->Error( MKT_LOC( "inspector_could_not_open_the_editor_choose_its_executable_in_editor" ).c_str() );
                }
            },
        } );

        const auto minimum{ ImGui::GetCursorScreenPos() };
        const f32 width{ ImGui::GetContentRegionAvail().x };
        const auto viewSize{ view.GetSize( true ) };
        const bool compact{ edit.GetSize( false ).x + viewSize.x > width };

        ( void )edit.Draw( minimum, compact );
        ( void )view.Draw( { minimum.x + glm::max( width - viewSize.x, edit.GetSize( compact ).x ), minimum.y }, true );

        ImGui::SetCursorScreenPos( minimum );
        ImGui::Dummy( { width, viewSize.y } );
    }

    auto ScriptEditor::DrawNotice( Document &document ) -> void {
        if ( !document.mIsMissing && !document.mChangedOnDisk ) {
            return;
        }

        const auto minimum{ ImGui::GetCursorScreenPos() };
        const auto padding{ ImGui::GetStyle().FramePadding };
        const ImVec2 maximum{ minimum.x + ImGui::GetContentRegionAvail().x, minimum.y + ImGui::GetFrameHeight() + 2.0f * padding.y };
        ImGui::GetWindowDrawList()->AddRectFilled( minimum, maximum, imgui::GetColorU32( imgui::ThemeColor::eWarning, kNoticeOpacity ), ImGui::GetStyle().FrameRounding );

        ImGui::SetCursorScreenPos( { minimum.x + padding.x, minimum.y + padding.y } );
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( MKT_LOC( document.mIsMissing ? "hierarchy_cannot_read_the_selected_script" : "script_editor_changed_on_disk" ).c_str() );

        if ( document.mChangedOnDisk ) {
            ImGui::SameLine();

            if ( ImGui::Button( LocalizedLabel( "script_editor_reload" ).c_str() ) ) {
                SetContents( document, document.mFileContents );
            }

            ImGui::SameLine();

            if ( ImGui::Button( LocalizedLabel( "script_editor_keep_mine" ).c_str() ) ) {
                document.mChangedOnDisk = false;
            }
        }

        ImGui::SetCursorScreenPos( minimum );
        ImGui::Dummy( { maximum.x - minimum.x, maximum.y - minimum.y } );
    }

    auto ScriptEditor::DrawTextMenu( Document &document ) -> void {
        auto &text{ document.mText };
        const bool canEdit{ !text.IsReadOnly() };

        // The menu belongs to the text, which has the code font.
        const imgui::ImGuiScopedTextFont font{ ImGui::GetDefaultFont(), kDefaultFontSize };

        if ( ImGui::MenuItem( LocalizedLabel( "hierarchy_cut" ).c_str(), "Ctrl+X", false, canEdit && text.HasSelection() ) ) {
            text.Cut();
        }

        if ( ImGui::MenuItem( LocalizedLabel( "hierarchy_copy" ).c_str(), "Ctrl+C", false, text.HasSelection() ) ) {
            text.Copy();
        }

        if ( ImGui::MenuItem( LocalizedLabel( "hierarchy_paste" ).c_str(), "Ctrl+V", false, canEdit ) ) {
            text.Paste();
        }

        if ( ImGui::MenuItem( LocalizedLabel( "hierarchy_select_all" ).c_str(), "Ctrl+A" ) ) {
            text.SelectAll();
        }

        ImGui::Separator();

        if ( ImGui::MenuItem( LocalizedLabel( "script_editor_find" ).c_str(), "Ctrl+F" ) ) {
            text.OpenFind();
        }

        if ( ImGui::MenuItem( LocalizedLabel( "script_editor_go_to_line" ).c_str(), "Ctrl+G" ) ) {
            mGoToLine.Open();
        }

        if ( ImGui::MenuItem( LocalizedLabel( "script_editor_toggle_comment" ).c_str(), "Ctrl+/", false, canEdit ) ) {
            text.ToggleComments();
        }
    }

    auto ScriptEditor::DrawStatus( Document &document ) -> void {
        const auto &text{ document.mText };
        const auto isError{ []( const Problem &problem ) {
            return problem.mIsError;
        } };

        const auto errors{ eastl::count_if( document.mProblems.begin(), document.mProblems.end(), isError ) };
        const auto warnings{ static_cast<i32>( document.mProblems.size() ) - static_cast<i32>( errors ) };
        bool opensProblems{};

        // In color only when there are some.
        const auto drawCount{ [&opensProblems]( const core::cstr id, const core::cstr icon, const i32 count, const imgui::ThemeColor color ) {
            const imgui::ImGuiScopedColor scoped{ ImGuiCol_Text, count ? imgui::GetColor( color ) : ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) };
            const auto label{ string::Format( "{} {}", icon, count ) };
            opensProblems |= imgui::widget::ToolbarButton( id, label.c_str(), MKT_LOC( "script_editor_problems_help" ).c_str() );
        } };

        const auto corner{ ImGui::GetCursorScreenPos() };
        drawCount( "Errors", ICON_MD_ERROR, static_cast<i32>( errors ), imgui::ThemeColor::eError );
        ImGui::SameLine();
        drawCount( "Warnings", ICON_MD_WARNING, warnings, imgui::ThemeColor::eWarning );

        if ( opensProblems && !document.mProblems.empty() ) {
            ImGui::OpenPopup( kProblemsPopup );
        }

        // Over the counts, which are at the window's bottom edge.
        if ( ImGui::IsPopupOpen( kProblemsPopup ) ) {
            ImGui::SetNextWindowPos( corner, ImGuiCond_Always, { 0.0f, 1.0f } );
        }

        DrawProblems( document );

        if ( !IsShaderFile( document.mPath ) && GetBuilder( text.GetLanguage() ).IsBuilding() ) {
            ImGui::SameLine();
            ImGui::TextDisabled( "%s", MKT_LOC( "script_editor_building" ).c_str() );
        }

        const auto position{ string::Format( fmt::runtime( MKT_LOC( "script_editor_position" ).c_str() ), text.GetCursorLine() + 1, text.GetCursorColumn() + 1 ) };
        const auto details{ string::Format( "{}    {}    {}", MKT_LOC( document.mUsesSpaces ? "script_editor_spaces" : "script_editor_tabs" ).c_str(),
            document.mHasCarriageReturns ? "CRLF" : "LF", imgui::TextEditor::GetLanguageName( text.GetLanguage() ) ) };

        // At the right edge.
        const auto &style{ ImGui::GetStyle() };
        const f32 width{ ImGui::CalcTextSize( position.c_str() ).x + 2.0f * style.FramePadding.x + style.ItemSpacing.x + ImGui::CalcTextSize( details.c_str() ).x };
        ImGui::SameLine();
        ImGui::SetCursorPosX( glm::max( ImGui::GetCursorPosX(), ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - width ) );

        if ( imgui::widget::ToolbarButton( "Position", position.c_str(), WithShortcut( "script_editor_go_to_line", "Ctrl+G" ).c_str() ) ) {
            mGoToLine.Open();
        }

        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled( "%s", details.c_str() );

        mGoToLine.Draw( document.mText );
    }

    auto ScriptEditor::DrawProblems( Document &document ) -> void {
        if ( !ImGui::BeginPopup( kProblemsPopup ) ) {
            return;
        }

        for ( usize index{}; index < document.mProblems.size(); ++index ) {
            const auto &problem{ document.mProblems[index] };
            const auto label{ string::Format( "{}  {}   {}", problem.mIsError ? ICON_MD_ERROR : ICON_MD_WARNING, problem.mLine + 1, problem.mMessage.c_str() ) };
            const imgui::ImGuiScopedColor color{ ImGuiCol_Text, imgui::GetColor( problem.mIsError ? imgui::ThemeColor::eError : imgui::ThemeColor::eWarning ) };

            ImGui::PushID( static_cast<int>( index ) );

            if ( ImGui::Selectable( label.c_str() ) ) {
                document.mText.GoToLine( problem.mLine );
            }

            ImGui::PopID();
        }

        ImGui::EndPopup();
    }

    auto ScriptEditor::DrawSavePrompt() -> void {
        if ( mAsked.empty() ) {
            return;
        }

        const auto title{ LocalizedLabel( "script_editor_save_title" ) };

        if ( !ImGui::IsPopupOpen( title.c_str() ) ) {
            ImGui::OpenPopup( title.c_str() );
        }

        const auto *viewport{ ImGui::GetMainViewport() };
        ImGui::SetNextWindowViewport( viewport->ID );
        ImGui::SetNextWindowPos( viewport->GetWorkCenter(), ImGuiCond_Always, { 0.5f, 0.5f } );
        constexpr ImGuiWindowFlags kFlags{ ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking };

        if ( !imgui::widget::BeginDialog( title.c_str(), nullptr, kFlags ) ) {
            return;
        }

        ImGui::TextUnformatted( MKT_LOC( "script_editor_save_question" ).c_str() );

        for ( const auto &path: mAsked ) {
            ImGui::BulletText( "%s", eastl::string{ path.GetFilename() }.c_str() );
        }

        ImGui::Spacing();

        const ImVec2 button{ kPromptButtonWidth * ImGui::GetFontSize() / kDefaultFontSize, 0.0f };
        bool isAnswered{};
        bool goesOn{};

        if ( imgui::widget::AccentButton( LocalizedLabel( "hierarchy_save" ).c_str(), button ) ) {
            isAnswered = true;
            goesOn = true;

            for ( const auto &path: mAsked ) {
                if ( auto *document{ Find( path ) } ) {
                    goesOn &= Save( *document );
                }
            }
        }

        ImGui::SameLine();

        if ( imgui::widget::DangerButton( LocalizedLabel( "editor_layer_discard" ).c_str(), button ) ) {
            isAnswered = true;
            goesOn = true;

            for ( const auto &path: mAsked ) {
                if ( auto *document{ Find( path ) } ) {
                    SetContents( *document, document->mFileContents );
                }
            }
        }

        ImGui::SameLine();
        isAnswered |= ImGui::Button( LocalizedLabel( "editor_layer_cancel" ).c_str(), button );

        if ( isAnswered ) {
            ImGui::CloseCurrentPopup();
        }

        imgui::widget::EndDialog();

        if ( isAnswered ) {
            mAsked.clear();
            const auto next{ eastl::exchange( mAfterAsking, {} ) };

            if ( goesOn && next ) {
                next();
            }
            else {
                CancelRestart();
            }
        }
    }

    auto ScriptEditor::HandleShortcuts( Document &document ) -> void {
        if ( !ImGui::IsWindowFocused( ImGuiFocusedFlags_RootAndChildWindows ) ) {
            return;
        }

        if ( ImGui::Shortcut( ImGuiMod_Ctrl | ImGuiKey_S ) ) {
            ( void )Save( document );
        }

        if ( ImGui::Shortcut( ImGuiMod_Ctrl | ImGuiKey_W ) ) {
            mClosing.push_back( document.mPath );
        }

        if ( ImGui::Shortcut( ImGuiKey_F3 ) ) {
            document.mText.FindNext();
        }

        // The text would take this one for the next match, which is on F3.
        if ( ImGui::Shortcut( ImGuiMod_Ctrl | ImGuiKey_G, ImGuiInputFlags_RouteGlobal | ImGuiInputFlags_RouteOverFocused ) ) {
            mGoToLine.Open();
        }

        ScaleCodeByWheel( mState->mScriptEditorSettings );
    }

    auto ScriptEditor::ApplySettings( Document &document ) -> void {
        // The scene viewer changes no files.
        document.mText.SetReadOnly( mState->mViewerMode );
        ApplyCodeSettings( mState->mScriptEditorSettings, document.mText );
    }

    auto ScriptEditor::RefreshFile( Document &document ) -> void {
        // Every frame: loading a file that is gone would fill the Console.
        document.mIsMissing = !document.mPath.IsFile();

        if ( document.mIsMissing ) {
            return;
        }

        try {
            // FileService reads it again when the watcher sees that another program saved it.
            const auto file{ filesystem::FileService::Get()->LoadFile( document.mPath ) };
            document.mIsMissing = file.IsEmpty();

            if ( document.mIsMissing || file->GetContentsString() == document.mFileContents ) {
                return;
            }

            document.mFileContents = file->GetContentsString();

            if ( document.mIsUnsaved ) {
                document.mChangedOnDisk = true;
            }
            else {
                SetContents( document, document.mFileContents );
            }
        } catch ( const std::exception & ) {
            document.mIsMissing = true;
        }
    }

    auto ScriptEditor::RefreshText( Document &document ) -> void {
        const auto revision{ document.mText.GetRevision() };

        if ( document.mRevision == revision ) {
            return;
        }

        document.mRevision = revision;

        const auto text{ document.mText.GetText() };
        document.mIsUnsaved = text != document.mSavedText;
        document.mSymbols = FindCodeSymbols( text, document.mText.GetLanguage() );
    }

    // What the compiler says about a shader, which compiles whenever it is saved.
    auto ScriptEditor::RefreshShaderProblems( Document &document ) -> void {
        auto *shaders{ graphics::RenderSystem::Get().GetUserShaders() };

        if ( !shaders ) {
            return;
        }

        const auto shader{ shaders->Load( document.mPath ) };
        const auto &error{ shader->GetError() };
        const u64 build{ eastl::hash<eastl::string>{}( error ) };

        if ( document.mBuild == build ) {
            return;
        }

        document.mBuild = build;
        document.mProblems.clear();

        for ( const auto &problem: FindShaderProblems( error ) ) {
            if ( NormalizePath( filesystem::Path{ problem.mFile.c_str() }.GetAbsolute() ) == NormalizePath( document.mPath.GetAbsolute() ) ) {
                document.mProblems.push_back( {
                    .mMessage = problem.mMessage,
                    .mLine = problem.mLine,
                    .mIsError = true,
                } );
            }
        }

        ShowProblems( document );
    }

    auto ScriptEditor::RefreshProblems( Document &document ) -> void {
        if ( IsShaderFile( document.mPath ) ) {
            RefreshShaderProblems( document );
            return;
        }

        const auto &builder{ GetBuilder( document.mText.GetLanguage() ) };

        if ( document.mBuild == builder.GetBuildCount() ) {
            return;
        }

        document.mBuild = builder.GetBuildCount();
        document.mProblems.clear();

        if ( const auto &result{ builder.GetLastResult() } ) {
            document.mProblems = FindProblems( result->mOutput, document.mPath, result->mSucceeded );
        }

        ShowProblems( document );
    }

    auto ScriptEditor::ShowProblems( Document &document ) -> void {
        document.mText.ClearMarkers();

        for ( const auto &problem: document.mProblems ) {
            document.mText.AddMarker( problem.mLine, imgui::GetColor( problem.mIsError ? imgui::ThemeColor::eError : imgui::ThemeColor::eWarning ), problem.mMessage );
        }
    }

    auto ScriptEditor::SetContents( Document &document, const eastl::string &contents ) -> void {
        auto &text{ document.mText };
        const auto cursor{ text.GetCursorPosition() };

        document.mHasCarriageReturns = contents.find( "\r\n" ) != eastl::string::npos;
        document.mUsesSpaces = contents.find( "\n\t" ) == eastl::string::npos;

        text.SetText( contents );
        text.SetSelection( cursor, cursor );
        text.SetInsertSpaces( document.mUsesSpaces );

        document.mSavedText = text.GetText();
        document.mIsUnsaved = false;
        document.mChangedOnDisk = false;
        document.mBreakpoints.clear();

        // The new text has no functions yet, and lost its markers.
        document.mRevision = eastl::numeric_limits<u64>::max();
        document.mBuild = eastl::numeric_limits<u64>::max();
    }

    auto ScriptEditor::Save( Document &document ) -> bool {
        MKT_BEGIN_PROFILER();
        RefreshFile( document );

        // The notice over the text asks which of the two versions stays.
        if ( document.mChangedOnDisk ) {
            mSelectNext = MKT_ADDRESSOF( document );
            return false;
        }

        const auto text{ document.mText.GetText() };
        eastl::string contents{};
        contents.reserve( text.size() );

        // The text has bare line feeds; the file keeps its own line ends.
        for ( const char letter: text ) {
            if ( letter == '\n' && document.mHasCarriageReturns ) {
                contents += '\r';
            }

            contents += letter;
        }

        try {
            auto file{ filesystem::FileService::Get()->CreateNewFile( document.mPath ) };

            if ( file.IsEmpty() ) {
                MKT_THROW_RUNTIME_ERROR( "Cannot open the script for writing." );
            }

            file->Write( contents );
        } catch ( const std::exception &error ) {
            engine::RuntimeConsole::Get()->Error( string::Format( "{}: {}", document.mPath.GetC_Str(), error.what() ) );
            return false;
        }

        document.mFileContents = contents;
        document.mSavedText = text;
        document.mIsUnsaved = false;
        return true;
    }

    auto ScriptEditor::RequestClose( const eastl::vector<filesystem::Path> &paths ) -> void {
        if ( !Ask( paths, [this, paths] { Close( paths ); } ) ) {
            Close( paths );
        }
    }

    auto ScriptEditor::Close( const eastl::vector<filesystem::Path> &paths ) -> void {
        for ( const auto &path: paths ) {
            const auto *document{ Find( path ) };

            const auto isClosed{ [document]( const eastl::unique_ptr<Document> &other ) {
                return other.get() == document;
            } };

            if ( mActive == document ) {
                mActive = nullptr;
            }

            if ( mSelectNext == document ) {
                mSelectNext = nullptr;
            }

            mDocuments.erase( eastl::remove_if( mDocuments.begin(), mDocuments.end(), isClosed ), mDocuments.end() );
        }
    }

    auto ScriptEditor::Ask( const eastl::vector<filesystem::Path> &paths, eastl::function<void()> next ) -> bool {
        mAsked.clear();

        for ( const auto &path: paths ) {
            if ( const auto *document{ Find( path ) }; document && document->mIsUnsaved ) {
                mAsked.push_back( path );
            }
        }

        mAfterAsking = eastl::move( next );
        return !mAsked.empty();
    }

    auto ScriptEditor::Find( const filesystem::Path &path ) const -> Document * {
        const auto absolute{ path.GetAbsolute() };

        const auto found{ eastl::find_if( mDocuments.begin(), mDocuments.end(), [&absolute]( const eastl::unique_ptr<Document> &document ) {
            return document->mPath.GetAbsolute() == absolute;
        } ) };

        return found == mDocuments.end() ? nullptr : found->get();
    }

    auto ScriptEditor::FindProblems( const eastl::string_view output, const filesystem::Path &path, const bool succeeded ) -> eastl::vector<Problem> {
        eastl::vector<Problem> problems{};
        const auto script{ NormalizePath( path.GetAbsolute() ) };

        // `File.cs(12,5): error CS1002: ; expected [Game.csproj]`, and `File.lua(12): message` from the Lua check.
        ForEachLine( output, [&]( const eastl::string_view line, i32 ) {
            constexpr eastl::string_view kEnd{ "): " };

            const auto close{ line.find( kEnd ) };
            const auto open{ close == eastl::string_view::npos ? close : line.substr( 0, close ).rfind( '(' ) };

            if ( open == eastl::string_view::npos ) {
                return;
            }

            const auto file{ NormalizePath( TrimSpaces( line.substr( 0, open ) ) ) };
            i32 number{};

            for ( auto digit{ open + 1 }; line[digit] >= '0' && line[digit] <= '9'; ++digit ) {
                number = number * 10 + ( line[digit] - '0' );
            }

            // Lua's are relative to the folder of its scripts.
            const bool isThisScript{ !file.empty() && ( script == file || eastl::string_view{ script }.ends_with( eastl::string_view{ "/" + file } ) ) };

            if ( !isThisScript || number == 0 ) {
                return;
            }

            auto message{ TrimSpaces( line.substr( close + kEnd.size() ) ) };

            if ( const auto project{ message.rfind( " [" ) }; message.ends_with( ']' ) && project != eastl::string_view::npos ) {
                message = message.substr( 0, project );
            }

            const bool isWarning{ message.starts_with( "warning" ) || ( succeeded && !message.starts_with( "error" ) ) };
            const Problem problem{
                .mMessage = eastl::string{ message },
                .mLine = number - 1,
                .mIsError = !isWarning,
            };

            // dotnet prints each of them again in its summary.
            const auto isSame{ [&problem]( const Problem &other ) {
                return other.mLine == problem.mLine && other.mMessage == problem.mMessage;
            } };

            if ( eastl::none_of( problems.begin(), problems.end(), isSame ) ) {
                problems.push_back( problem );
            }
        } );

        return problems;
    }
}// namespace mikoto::editor
