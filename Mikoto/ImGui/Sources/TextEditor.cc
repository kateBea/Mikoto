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
#include <cctype>
#include <cstddef>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/utility.h>

#include <glm/common.hpp>

#include <ImGui/ImGuiService.hh>
#include <ImGui/TextEditor.hh>
#include <ImGui/Theme.hh>

namespace mikoto::imgui {
    using namespace mikoto::core;

    // How many words the completion offers.
    static constexpr usize kMaximumSuggestions{ 60 };

    // How much of the text's own color goes into the theme's, so that code stays calm to read.
    static constexpr f32 kSyntaxSoftness{ 0.35f };

    // @p color of the theme, softened with the color of plain text.
    static auto GetSyntaxColor( const ThemeColor color ) -> ImU32 {
        return ImGui::ColorConvertFloat4ToU32( ImLerp( GetColor( color ), ImGui::GetStyleColorVec4( ImGuiCol_Text ), kSyntaxSoftness ) );
    }

    static auto WithOpacity( ImVec4 color, const f32 opacity ) -> ImU32 {
        color.w *= opacity;
        return ImGui::ColorConvertFloat4ToU32( color );
    }

    static auto GetThemePalette() -> ::TextEditor::Palette {
        using Color = ::TextEditor::Color;

        ::TextEditor::Palette palette{};
        const auto set{ [&palette]( const Color color, const ImU32 value ) {
            palette[static_cast<usize>( color )] = value;
        } };

        const auto text{ ImGui::GetStyleColorVec4( ImGuiCol_Text ) };
        const auto accent{ GetColor( ThemeColor::eAccent ) };

        set( Color::text, WithOpacity( text, 1.0f ) );
        set( Color::identifier, WithOpacity( text, 1.0f ) );
        set( Color::punctuation, WithOpacity( text, 0.75f ) );
        set( Color::comment, WithOpacity( ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ), 1.0f ) );
        set( Color::keyword, WithOpacity( accent, 1.0f ) );
        set( Color::declaration, GetSyntaxColor( ThemeColor::eInfo ) );
        set( Color::knownIdentifier, GetSyntaxColor( ThemeColor::ePinInteger ) );
        set( Color::string, GetSyntaxColor( ThemeColor::eSuccess ) );
        set( Color::number, GetSyntaxColor( ThemeColor::ePinColor ) );
        set( Color::preprocessor, GetSyntaxColor( ThemeColor::eError ) );

        set( Color::background, WithOpacity( ImGui::GetStyleColorVec4( ImGuiCol_FrameBg ), 1.0f ) );
        set( Color::cursor, WithOpacity( accent, 1.0f ) );
        set( Color::selection, WithOpacity( accent, 0.28f ) );
        set( Color::whitespace, WithOpacity( text, 0.18f ) );
        set( Color::lineNumber, WithOpacity( text, 0.35f ) );
        set( Color::currentLineNumber, WithOpacity( accent, 1.0f ) );
        set( Color::currentLineHighlight, WithOpacity( text, 0.05f ) );
        set( Color::currentLineHighlightBorder, WithOpacity( text, 0.0f ) );

        set( Color::matchingBracketBackground, WithOpacity( accent, 0.22f ) );
        set( Color::matchingBracketActive, WithOpacity( accent, 1.0f ) );
        set( Color::matchingBracketLevel1, GetSyntaxColor( ThemeColor::eAccent ) );
        set( Color::matchingBracketLevel2, GetSyntaxColor( ThemeColor::eInfo ) );
        set( Color::matchingBracketLevel3, GetSyntaxColor( ThemeColor::ePinInteger ) );
        set( Color::matchingBracketError, WithOpacity( GetColor( ThemeColor::eError ), 1.0f ) );

        return palette;
    }

    static auto RetroBluePalette() -> const ::TextEditor::Palette& {
        static const auto palette = [] {
            auto result{ ::TextEditor::GetDarkPalette() };
            const auto set = [&]( ::TextEditor::Color color, ImU32 value ) {
                result[static_cast<usize>( color )] = value;
            };
            using Color = ::TextEditor::Color;

            // Keep syntax colours distinct from the selection and editing chrome below.
            set( Color::text, 0xff00ffff );
            set( Color::keyword, 0xffffff00 );
            set( Color::declaration, 0xffffff00 );
            set( Color::number, 0xff00ff00 );
            set( Color::string, 0xff808000 );
            set( Color::punctuation, 0xffffffff );
            set( Color::preprocessor, 0xff008000 );
            set( Color::identifier, 0xff00ffff );
            set( Color::knownIdentifier, 0xffffffff );
            set( Color::comment, 0xff808080 );

            set( Color::background, 0xff800000 );
            set( Color::cursor, 0xff0080ff );
            set( Color::selection, 0x80ffff00 );
            set( Color::lineNumber, 0xff808000 );
            set( Color::currentLineNumber, 0xff00ffff );

            return result;
        }();
        return palette;
    }

    // The scripting API's types and statics ( Scripting/Api/ScriptApi.yaml ), the same names in
    // every language. These are lexical hints, not symbol resolution or type inference.
    static constexpr const char* kScriptApiNames[]{
        "Actor", "Transform", "Component", "Behaviour", "ScriptableAsset", "Rigidbody", "Collider", "Light", "Camera",
        "AudioSource", "Animator", "CharacterController", "Vehicle", "Canvas", "ParticleSystem", "Input", "Key",
        "MouseButton", "Time", "Debug", "Physics", "Application", "Mathf", "Vector2", "Vector3", "Vector4",
        "Quaternion", "Color", "RaycastHit", "Collision", "Coroutine", "WaitForSeconds", "WaitUntil"
    };

    template<std::size_t Count>
    static auto MakeLanguage( const ::TextEditor::Language* base, const char* const ( &extras )[Count] ) -> ::TextEditor::Language {
        auto language{ *base };

        for ( const auto* name: kScriptApiNames ) {
            language.identifiers.insert( name );
        }

        for ( const auto* name: extras ) {
            language.identifiers.insert( name );
        }

        return language;
    }

    static auto MikotoCppLanguage() -> const ::TextEditor::Language& {
        static constexpr const char* kExtras[]{ "mikoto", "script", "MKT_CLASS", "MKT_PROPERTY", "MKT_FUNCTION", "MKT_ENUM", "MKT_GENERATED_BODY" };
        static const auto definition{ MakeLanguage( ::TextEditor::Language::Cpp(), kExtras ) };
        return definition;
    }

    static auto MikotoLuaLanguage() -> const ::TextEditor::Language& {
        static constexpr const char* kExtras[]{ "self", "Properties", "ExecutionOrder" };
        static const auto definition{ MakeLanguage( ::TextEditor::Language::Lua(), kExtras ) };
        return definition;
    }

    static auto MikotoCSharpLanguage() -> const ::TextEditor::Language& {
        static constexpr const char* kExtras[]{ "Mikoto", "SerializeField", "Header", "Tooltip", "Range", "HideInInspector", "RequireComponent" };
        static const auto definition{ MakeLanguage( ::TextEditor::Language::Cs(), kExtras ) };
        return definition;
    }

    TextEditor::TextEditor() {
        SetLanguage( TextLanguage::eCpp );
    }

    auto TextEditor::SetText( const eastl::string& text ) -> void {
        mEditor.SetText( std::string_view{ text.data(), text.size() } );
    }

    auto TextEditor::SetReadOnly( bool isReadOnly ) -> void {
        mEditor.SetReadOnlyEnabled( isReadOnly );
    }

    auto TextEditor::GetText() const -> eastl::string {
        const auto text{ mEditor.GetText() };
        return eastl::string{ text.data(), text.size() };
    }

    auto TextEditor::IsReadOnly() const -> bool {
        return mEditor.IsReadOnlyEnabled();
    }

    auto TextEditor::SetLanguage( TextLanguage language ) -> void {
        // Resetting the definition restarts incremental syntax coloring. The
        // inspector calls this every frame; let coloring finish when unchanged.
        if ( mLanguage == language ) {
            return;
        }

        mLanguage = language;

        switch ( language ) {
            case TextLanguage::eCpp:
                mEditor.SetLanguage( &MikotoCppLanguage() );
                break;

            case TextLanguage::eC:
                mEditor.SetLanguage( ::TextEditor::Language::C() );
                break;

            case TextLanguage::eHlsl:
                mEditor.SetLanguage( ::TextEditor::Language::Hlsl() );
                break;

            case TextLanguage::eGlsl:
                mEditor.SetLanguage( ::TextEditor::Language::Glsl() );
                break;

            case TextLanguage::eLua:
                mEditor.SetLanguage( &MikotoLuaLanguage() );
                break;

            case TextLanguage::eSql:
                mEditor.SetLanguage( ::TextEditor::Language::Sql() );
                break;

            case TextLanguage::eAngelScript:
                mEditor.SetLanguage( ::TextEditor::Language::AngelScript() );
                break;

            case TextLanguage::eCSharp:
                mEditor.SetLanguage( &MikotoCSharpLanguage() );
                break;

            case TextLanguage::eNone:
                mEditor.SetLanguage( nullptr );
                break;
            default:;
        }
    }

    auto TextEditor::SetShowWhitespaces( bool enable ) -> void {
        mEditor.SetShowWhitespacesEnabled( enable );
    }

    auto TextEditor::SetWordWrap( bool enable ) -> void {
        mEditor.SetWordWrapEnabled( enable );
    }

    auto TextEditor::SetShowMinimap( bool enable ) -> void {
        mEditor.SetShowMiniMapEnabled( enable );
    }

    auto TextEditor::SetLineFolding( bool enable ) -> void {
        // Folded lines would stay hidden without a way to open them.
        if ( !enable ) {
            mEditor.UnfoldAll();
        }

        mEditor.SetLineFoldingEnabled( enable );
    }

    auto TextEditor::SetTextScale( f32 scale ) -> void {
        mTextScale = scale;
    }

    auto TextEditor::SetInsertSpaces( bool enable ) -> void {
        mEditor.SetInsertSpacesOnTabs( enable );
    }

    auto TextEditor::SetCompletion( bool enable ) -> void {
        if ( !enable ) {
            mEditor.SetAutoCompleteConfig( nullptr );
            return;
        }

        ::TextEditor::AutoCompleteConfig config{};
        config.callback = [this]( ::TextEditor::AutoCompleteState& state ) {
            Complete( state );
        };
        config.triggerCharacters = mCompletionTriggers;

        mEditor.SetAutoCompleteConfig( &config );
    }

    auto TextEditor::SetFindLabels( const TextFindLabels& labels ) -> void {
        mEditor.SetFindButtonLabel( labels.mFind.c_str() );
        mEditor.SetFindAllButtonLabel( labels.mFindAll.c_str() );
        mEditor.SetReplaceButtonLabel( labels.mReplace.c_str() );
        mEditor.SetReplaceAllButtonLabel( labels.mReplaceAll.c_str() );
    }

    auto TextEditor::SetContextMenu( eastl::function<void()> drawItems ) -> void {
        mEditor.SetTextContextMenuCallback( [drawItems = eastl::move( drawItems )]( ::TextEditor::PopupData& ) {
            drawItems();
        } );
    }

    auto TextEditor::SetCompletionSource( TextCompletionSource source, const cstr triggers ) -> void {
        mCompletionSource = eastl::move( source );
        mCompletionTriggers = triggers;
        SetCompletion( true );
    }

    auto TextEditor::FindWords( const ::TextEditor::AutoCompleteState& state ) const -> std::vector<std::string> {
        std::set<std::string> words{};

        if ( state.language ) {
            for ( const auto* list: { &state.language->keywords, &state.language->declarations, &state.language->identifiers } ) {
                words.insert( list->begin(), list->end() );
            }
        }

        mEditor.IterateIdentifiers( [&words]( const std::string& word ) {
            words.insert( word );
        } );

        return { words.begin(), words.end() };
    }

    auto TextEditor::Complete( ::TextEditor::AutoCompleteState& state ) const -> void {
        const auto& term{ state.searchTerm };

        if ( mCompletionSource ) {
            // Columns of the editor are characters.
            const auto text{ mEditor.GetLineText( state.searchTermStart.line ) };
            const std::string_view line{ text };
            auto place{ line.begin() };

            for ( usize index{}; index < state.searchTermStart.index && place != line.end(); ++index ) {
                ImWchar character{};
                place = ::TextEditor::CodePoint::read( place, line.end(), &character );
            }

            const auto start{ static_cast<usize>( place - line.begin() ) };

            state.suggestions = mCompletionSource( {
                .mLine = static_cast<i32>( state.searchTermStart.line ),
                .mColumn = static_cast<i32>( start + term.size() ),
            } );

            // Of a value it knows nothing about, a member used elsewhere in the text is a good guess.
            if ( const bool isMember{ start > 0 && mCompletionTriggers.contains( line[start - 1] ) }; state.suggestions.empty() && isMember && !term.empty() ) {
                state.suggestions = FindWords( state );
            }
        }
        else {
            state.suggestions = FindWords( state );
        }

        const auto isSameLetter{ []( const unsigned char left, const unsigned char right ) {
            return std::tolower( left ) == std::tolower( right );
        } };

        // The word being typed is one of the text's own.
        std::erase_if( state.suggestions, [&term, &isSameLetter]( const std::string& word ) {
            return word.size() <= term.size() || !std::equal( term.begin(), term.end(), word.begin(), isSameLetter );
        } );

        // Those spelled as typed first.
        std::stable_partition( state.suggestions.begin(), state.suggestions.end(), [&term]( const std::string& word ) {
            return word.starts_with( term );
        } );

        if ( state.suggestions.size() > kMaximumSuggestions ) {
            state.suggestions.resize( kMaximumSuggestions );
        }
    }

    auto TextEditor::GetLanguage() const -> TextLanguage {
        return mLanguage;
    }

    auto TextEditor::Draw( core::cstr title, const ImVec2& size, bool showBorder ) -> void {
        // The editor draws a navigation outline whenever it has keyboard focus.
        // Suppress that decoration locally without disabling keyboard navigation
        // or changing the caller's optional child border.
        ImGui::PushStyleColor( ImGuiCol_NavCursor, ImVec4{} );

        // Behind the find box: the text has its palette's background.
        ImGui::PushStyleColor( ImGuiCol_ChildBg, ImGui::GetStyleColorVec4( ImGuiCol_PopupBg ) );

        // The theme can change at any time.
        if ( mPalette == TextEditorPalette::eTheme ) {
            if ( const auto palette{ GetThemePalette() }; palette != mEditor.GetPalette() ) {
                mEditor.SetPalette( palette );
            }
        }

        // Every code view in the editor shares the code face.
        ImGuiScopedTextFont codeFont{ ImGuiService::Get()->PushCodeFont( mTextScale ) };
        mEditor.Render( title, size, showBorder ? ImGuiChildFlags_Borders : ImGuiChildFlags_None );
        ImGui::PopStyleColor( 2 );
    }

    auto TextEditor::GetLanguageName( TextLanguage language ) -> core::cstr {
        switch ( language ) {
            case TextLanguage::eCpp:
                return "C++";

            case TextLanguage::eC:
                return "C";

            case TextLanguage::eHlsl:
                return "HLSL";

            case TextLanguage::eGlsl:
                return "GLSL";

            case TextLanguage::eLua:
                return "Lua";

            case TextLanguage::eSql:
                return "SQL";

            case TextLanguage::eAngelScript:
                return "AngelScript";

            case TextLanguage::eCSharp:
                return "C#";

            case TextLanguage::eNone:
            default:
                return "None";
        }
    }

    auto TextEditor::Undo() -> void {
        mEditor.Undo();
    }

    auto TextEditor::Redo() -> void {
        mEditor.Redo();
    }

    auto TextEditor::Copy() -> void {
        mEditor.Copy();
    }

    auto TextEditor::Cut() -> void {
        mEditor.Cut();
    }

    auto TextEditor::Delete() -> void {
        // Replacing selected text preserves the clipboard and participates in undo.
        if ( mEditor.AnyCursorHasSelection() ) {
            mEditor.ReplaceTextInAllCursors( "" );
        }
    }

    auto TextEditor::Paste() -> void {
        mEditor.Paste();
    }

    auto TextEditor::GetCursorPosition() const -> TextCoordinates {
        const auto position{ mEditor.GetCurrentCursorPosition() };
        const auto line{ mEditor.GetLineText( position.line ) };
        usize glyph{};
        i32 column{};

        // Public columns retain the old editor's tab-expanded positions.
        for ( const unsigned char byte: line ) {
            if ( ( byte & 0xc0 ) == 0x80 ) {
                continue;
            }

            if ( glyph++ == position.index ) {
                break;
            }

            column += byte == '\t' ? static_cast<i32>( mEditor.GetTabSize() ) - column % static_cast<i32>( mEditor.GetTabSize() ) : 1;
        }

        return TextCoordinates{ static_cast<i32>( position.line ), column };
    }

    auto TextEditor::SelectAll() -> void {
        mEditor.SelectAll();
    }

    auto TextEditor::GoToLine( i32 line ) -> void {
        ShowLine( line );
        Focus();
    }

    auto TextEditor::ShowLine( i32 line ) -> void {
        const auto target{ static_cast<usize>( glm::max( line, 0 ) ) };
        mEditor.SetCursor( { target, 0 } );
        mEditor.ScrollToLine( target );
    }

    auto TextEditor::OpenFind() -> void {
        mEditor.OpenFindReplaceWindow();
    }

    auto TextEditor::FindNext() -> void {
        if ( mEditor.HasFindString() ) {
            mEditor.FindNext();
        }
        else {
            mEditor.OpenFindReplaceWindow();
        }
    }

    auto TextEditor::ToggleComments() -> void {
        mEditor.ToggleComments();
    }

    auto TextEditor::AddMarker( i32 line, const ImVec4& color, eastl::string_view tooltip ) -> void {
        static constexpr f32 kLineOpacity{ 0.12f };
        static constexpr f32 kNumberOpacity{ 0.4f };

        const std::string_view text{ tooltip.data(), tooltip.size() };
        mEditor.AddMarker( static_cast<usize>( glm::max( line, 0 ) ), WithOpacity( color, kNumberOpacity ), WithOpacity( color, kLineOpacity ), text, text );
    }

    auto TextEditor::ClearMarkers() -> void {
        mEditor.ClearMarkers();
    }

    auto TextEditor::SetMargin( const u32 width, eastl::function<void( const TextMarginLine& )> draw ) -> void {
        mEditor.SetLineDecorator( width, [draw = eastl::move( draw )]( const ::TextEditor::Decorator& decorator ) {
            draw( {
                .mLine = static_cast<i32>( decorator.line ),
                .mPosition = ImGui::GetCursorScreenPos(),
                .mSize = ImVec2{ decorator.width, decorator.height },
            } );
        } );
    }

    auto TextEditor::SetMarkedLines( const eastl::span<const i32> lines ) -> void {
        for ( const auto line: GetMarkedLines() ) {
            mEditor.SetUserData( static_cast<usize>( line ), nullptr );
        }

        // Anything that isn't null.
        for ( const auto line: lines ) {
            if ( line >= 0 && line < GetTotalLines() ) {
                mEditor.SetUserData( static_cast<usize>( line ), this );
            }
        }
    }

    auto TextEditor::GetMarkedLines() const -> eastl::vector<i32> {
        eastl::vector<i32> lines{};
        mEditor.IterateUserData( [&lines]( const usize line, void* data ) {
            if ( data ) {
                lines.push_back( static_cast<i32>( line ) );
            }
        } );

        return lines;
    }

    auto TextEditor::GetLineText( const i32 line ) const -> eastl::string {
        return eastl::string{ mEditor.GetLineText( static_cast<usize>( glm::max( line, 0 ) ) ).c_str() };
    }

    auto TextEditor::GetTextEnd( const TextMarginLine& line ) const -> ImVec2 {
        const auto tab{ static_cast<i32>( mEditor.GetTabSize() ) };
        i32 columns{};

        for ( const char letter: GetLineText( line.mLine ) ) {
            const bool isInsideLetter{ ( static_cast<u8>( letter ) & 0xC0 ) == 0x80 };
            columns += letter == '\t' ? tab - columns % tab : isInsideLetter ? 0 : 1;
        }

        // The margin stays where it is when the text scrolls.
        const f32 letterWidth{ ImGui::CalcTextSize( "#" ).x };
        const auto letters{ static_cast<f32>( columns + static_cast<i32>( mEditor.GetTextLeftMargin() ) ) };
        return { line.mPosition.x + line.mSize.x + letters * letterWidth - ImGui::GetScrollX(), line.mPosition.y };
    }

    auto TextEditor::Focus() -> void {
        mEditor.SetFocus();
    }

    auto TextEditor::SetPalette( TextEditorPalette palette ) -> void {
        mPalette = palette;

        switch ( palette ) {
            case TextEditorPalette::eTheme:
                mEditor.SetPalette( GetThemePalette() );
                break;

            case TextEditorPalette::eDark:
                mEditor.SetPalette(
                    ::TextEditor::GetDarkPalette() );
                break;

            case TextEditorPalette::eLight:
                mEditor.SetPalette(
                    ::TextEditor::GetLightPalette() );
                break;

            case TextEditorPalette::eRetroBlue:
                mEditor.SetPalette(
                    RetroBluePalette() );
                break;
        }
    }

    auto TextEditor::ToDocumentPosition( const TextCoordinates& position ) const -> ::TextEditor::DocPos {
        const auto lineIndex{ static_cast<usize>( glm::max( position.mLine, 0 ) ) };

        if ( lineIndex >= mEditor.GetLineCount() ) {
            const auto lastLine{ mEditor.GetLineCount() - 1 };
            // The backend clamps an oversized glyph index to the line's end.
            return { lastLine, mEditor.GetLineText( lastLine ).size() };
        }

        const auto line{ mEditor.GetLineText( lineIndex ) };
        usize glyph{};
        i32 column{};

        for ( const unsigned char byte: line ) {
            if ( ( byte & 0xc0 ) == 0x80 ) {
                continue;
            }

            if ( column >= position.mColumn ) {
                break;
            }

            column += byte == '\t' ? static_cast<i32>( mEditor.GetTabSize() ) - column % static_cast<i32>( mEditor.GetTabSize() ) : 1;
            ++glyph;
        }

        return { lineIndex, glyph };
    }

    auto TextEditor::SetSelection( const TextCoordinates& start, const TextCoordinates& end,
        TextSelectionMode mode ) -> void {
        auto first{ ToDocumentPosition( start ) };
        auto last{ ToDocumentPosition( end ) };

        if ( last < first ) {
            const auto temporary{ first };
            first = last;
            last = temporary;
        }

        if ( mode == TextSelectionMode::eLine ) {
            mEditor.SelectLines( first.line, last.line );
        }
        else {
            if ( mode == TextSelectionMode::eWord ) {
                first = mEditor.FindWordStart( first, true );
                last = mEditor.FindWordEnd( last, true );
            }

            mEditor.SelectRegion( first, last );
        }
    }

    auto TextEditor::GetPalette() const -> TextEditorPalette {
        return mPalette;
    }

    auto TextEditor::GetRevision() const -> core::u64 {
        return mEditor.GetUndoIndex();
    }

    auto TextEditor::CanUndo() const -> bool {
        return mEditor.CanUndo();
    }

    auto TextEditor::CanRedo() const -> bool {
        return mEditor.CanRedo();
    }

    auto TextEditor::HasSelection() const -> bool {
        return mEditor.AnyCursorHasSelection();
    }

    auto TextEditor::IsOverwrite() const -> bool {
        return mEditor.IsOverwriteEnabled();
    }

    auto TextEditor::GetTotalLines() const -> core::i32 {
        return static_cast<i32>( mEditor.GetLineCount() );
    }

    auto TextEditor::GetCursorLine() const -> core::i32 {
        return GetCursorPosition().mLine;
    }

    auto TextEditor::GetCursorColumn() const -> core::i32 {
        return GetCursorPosition().mColumn;
    }
}// namespace mikoto::imgui
