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

#include <imgui.h>

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <EASTL/string_view.h>
#include <EASTL/utility.h>

#include <Application/PropertyWidgets.hh>

#include <Text/LocalizationService.hh>
#include <Core/Profiler.hh>
#include <Engine/RuntimeConsole.hh>
#include <Filesystem/File.hh>
#include <Filesystem/FileSystem.hh>
#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>
#include <Panels/RuntimeConsolePanel.hh>

namespace mikoto::editor {
    struct LogAppearance {
        core::cstr mIcon{};
        ImVec4 mColor{};
        core::cstr mLevelKey{};
        core::cstr mLevelName{};
    };

    static constexpr core::usize kCommandHistoryCapacity{ 100 };
    static constexpr float kLogRowPadding{ 8.0f };
    static constexpr float kToolbarIconsAfterSearch{ 4.0f };
    static constexpr float kCompactMetadataWidth{ 400.0f };
    static constexpr float kMinimalMetadataWidth{ 280.0f };
    static constexpr float kMessageDetailsWidth{ 680.0f };
    static constexpr float kMessageDetailsHeight{ 300.0f };
    static constexpr float kCommandPopupWidth{ 480.0f };
    static constexpr float kCommandPopupHeight{ 360.0f };

    static auto BeginCommandPopup( core::cstr id, const ImVec2& buttonMin, const ImVec2& buttonMax ) -> bool {
        if ( !ImGui::IsPopupOpen( id ) ) {
            return false;
        }
        const auto* viewport{ ImGui::GetWindowViewport() };
        const auto& style{ ImGui::GetStyle() };
        const ImVec2 minimum{ viewport->WorkPos.x + style.WindowPadding.x, viewport->WorkPos.y + style.WindowPadding.y };
        const ImVec2 maximum{ viewport->WorkPos.x + viewport->WorkSize.x - style.WindowPadding.x,
            viewport->WorkPos.y + viewport->WorkSize.y - style.WindowPadding.y };
        const ImVec2 size{
            eastl::min( kCommandPopupWidth, eastl::max( 1.0f, maximum.x - minimum.x ) ),
            eastl::min( kCommandPopupHeight, eastl::max( 1.0f, maximum.y - minimum.y ) ),
        };
        const float below{ buttonMax.y + style.ItemSpacing.y };
        const float above{ buttonMin.y - style.ItemSpacing.y - size.y };
        const ImVec2 position{
            eastl::max( minimum.x, eastl::min( buttonMin.x, maximum.x - size.x ) ),
            eastl::max( minimum.y, eastl::min( below + size.y <= maximum.y ? below : above, maximum.y - size.y ) ),
        };
        // These popups contain scrolling lists. A fixed viewport-clamped outer
        // size prevents their remaining-space children from driving auto-fit.
        ImGui::SetNextWindowSize( size );
        ImGui::SetNextWindowSizeConstraints( size, size );
        ImGui::SetNextWindowPos( position );
        return ImGui::BeginPopup( id, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize );
    }

    static auto DrawCommandOption( eastl::string_view name, eastl::string_view description ) -> bool {
        const auto& style{ ImGui::GetStyle() };
        const float width{ eastl::max( 1.0f, ImGui::GetContentRegionAvail().x - style.FramePadding.x * 2.0f ) };
        const float nameHeight{ ImGui::CalcTextSize( name.data(), name.data() + name.size(), false, width ).y };
        const float descriptionHeight{ description.empty() ? 0.0f :
            ImGui::CalcTextSize( description.data(), description.data() + description.size(), false, width ).y + style.ItemInnerSpacing.y };
        const ImVec2 position{ ImGui::GetCursorScreenPos() };
        const bool selected{ ImGui::Selectable( "##CommandOption", false, ImGuiSelectableFlags_None,
            { 0.0f, nameHeight + descriptionHeight + style.FramePadding.y * 2.0f } ) };
        auto* draw{ ImGui::GetWindowDrawList() };
        const ImVec2 textPosition{ position.x + style.FramePadding.x, position.y + style.FramePadding.y };
        // Draw unformatted text separately from the selectable ID: history can
        // contain literal ##/### sequences, which ImGui would treat as labels.
        draw->AddText( ImGui::GetFont(), ImGui::GetFontSize(), textPosition, ImGui::GetColorU32( ImGuiCol_Text ),
            name.data(), name.data() + name.size(), width );
        if ( !description.empty() ) {
            draw->AddText( ImGui::GetFont(), ImGui::GetFontSize(),
                { textPosition.x, textPosition.y + nameHeight + style.ItemInnerSpacing.y },
                ImGui::GetColorU32( ImGuiCol_TextDisabled ), description.data(), description.data() + description.size(), width );
        }
        return selected;
    }

    MKT_NODISCARD static auto GetLogAppearance( engine::ConsoleLogLevel level ) -> LogAppearance {
        switch ( level ) {
            case engine::ConsoleLogLevel::eError:
                return LogAppearance{
                    .mIcon = ICON_MD_ERROR,
                    .mColor = { 1.0f, 0.38f, 0.38f, 1.0f },
                    .mLevelKey = "runtime_console_error",
                    .mLevelName = "ERROR",
                };
            case engine::ConsoleLogLevel::eWarning:
                return LogAppearance{
                    .mIcon = ICON_MD_WARNING,
                    .mColor = { 1.0f, 0.8f, 0.3f, 1.0f },
                    .mLevelKey = "runtime_console_warn",
                    .mLevelName = "WARN",
                };
            case engine::ConsoleLogLevel::eDebug:
                return LogAppearance{
                    .mIcon = ICON_MD_BUG_REPORT,
                    .mColor = { 0.45f, 0.85f, 0.5f, 1.0f },
                    .mLevelKey = "runtime_console_debug",
                    .mLevelName = "DEBUG",
                };
            case engine::ConsoleLogLevel::eInfo:
                return LogAppearance{
                    .mIcon = ICON_MD_INFO,
                    .mColor = { 0.72f, 0.72f, 0.72f, 1.0f },
                    .mLevelKey = "runtime_console_info",
                    .mLevelName = "INFO",
                };
        }
        return {};
    }

    MKT_NODISCARD static auto GetLogText( const engine::ConsoleLogEntry& entry ) -> eastl::string {
        // Export and clipboard use whole messages, never visual wrap fragments.
        const auto body{ eastl::string_view{ entry.mText }.substr( entry.mMessageOffset ) };
        return string::Format( "[{}] [{}] [{}] [thread {}] [#{:06}] {}",
            entry.mTimestamp, entry.mCategory, GetLogAppearance( entry.mLevel ).mLevelName,
            entry.mThreadID, entry.mID, body );
    }

    static auto ConsoleIconButton( core::cstr id, core::cstr icon, core::cstr tooltipKey, bool active = false ) -> bool {
        if ( active ) {
            ImGui::PushStyleColor( ImGuiCol_Button, ImGui::GetStyleColorVec4( ImGuiCol_ButtonActive ) );
        }
        const float size{ ImGui::GetFrameHeight() };
        const bool clicked{ imgui::widget::IconButton( id, icon, { size, size } ) };
        if ( active ) {
            ImGui::PopStyleColor();
        }
        imgui::widget::ItemTooltip( MKT_LOC( tooltipKey ).c_str() );
        return clicked;
    }

    RuntimeConsolePanel::RuntimeConsolePanel( const RuntimeConsolePanelCreateInfo& info )
        : Panel{ "Console", "Panel", info.mGroup, info.mIsToggleable },
          mState{ info.mState } {
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MD_TERMINAL, mPanelName );
    }

    auto RuntimeConsolePanel::GetPrefixWidth() const -> core::f32 {
        float width{ ImGui::GetFontSize() + 12.0f };
        if ( mShowTimestamps && !mCompactMetadata ) {
            width += ImGui::CalcTextSize( "00:00:00.000" ).x + 16.0f;
        }
        if ( mShowSources && !mMinimalMetadata ) {
            width += ImGui::GetFontSize() * 5.5f + 12.0f;
        }
        if ( mShowThreadIDs && !mCompactMetadata ) {
            width += ImGui::CalcTextSize( "4294967295" ).x + 16.0f;
        }
        return width;
    }

    auto RuntimeConsolePanel::MeasureLog( CachedLog& log ) -> void {
        log.mLines.clear();
        log.mWidth = 0.0f;
        const auto& text{ log.mEntry.mText };
        core::usize offset{ log.mEntry.mMessageOffset };
        while ( offset <= text.size() ) {
            const auto newline{ text.find( '\n', offset ) };
            const auto end{ newline == eastl::string::npos ? text.size() : newline };
            auto length{ end - offset };
            if ( length && text[offset + length - 1] == '\r' ) {
                --length;
            }
            const char* cursor{ text.data() + offset };
            const char* lineEnd{ cursor + length };
            do {
                const char* wrapEnd{ mWrapText ? ImGui::GetFont()->CalcWordWrapPosition(
                    ImGui::GetFontSize(), cursor, lineEnd, mWrapWidth ) : lineEnd };
                if ( wrapEnd == cursor && cursor != lineEnd ) {
                    // A very narrow dock can be smaller than one glyph. Advance
                    // one complete UTF-8 code point instead of splitting its bytes.
                    ++wrapEnd;
                    while ( wrapEnd < lineEnd && ( static_cast<unsigned char>( *wrapEnd ) & 0xc0 ) == 0x80 ) {
                        ++wrapEnd;
                    }
                }
                log.mLines.push_back( MeasuredLine{
                    .mOffset = static_cast<core::usize>( cursor - text.data() ),
                    .mLength = static_cast<core::usize>( wrapEnd - cursor ),
                } );
                log.mWidth = eastl::max( log.mWidth, ImGui::CalcTextSize( cursor, wrapEnd ).x );
                cursor = wrapEnd;
                while ( cursor < lineEnd && ( *cursor == ' ' || *cursor == '\t' ) ) {
                    ++cursor;
                }
            } while ( cursor < lineEnd );
            if ( newline == eastl::string::npos ) {
                break;
            }
            offset = newline + 1;
        }
    }

    auto RuntimeConsolePanel::IsLogVisible( const CachedLog& log ) const -> bool {
        const auto source{ mSources.find( log.mEntry.mCategory ) };
        return mShowLevels[static_cast<core::usize>( log.mEntry.mLevel )] &&
            ( source == mSources.end() ? mNewSourcesEnabled : source->second.mEnabled ) &&
            mTextFilter.PassFilter( log.mCopyText.c_str() );
    }

    auto RuntimeConsolePanel::AppendDisplayLines( const CachedLog& log ) -> void {
        if ( !IsLogVisible( log ) ) {
            return;
        }
        ++mVisibleMessageCount;
        for ( const auto& line: log.mLines ) {
            mDisplayLines.push_back( DisplayLine{
                .mEntryID = log.mEntry.mID,
                .mOffset = line.mOffset,
                .mLength = line.mLength,
            } );
        }
        // Keep the longest retained visible line without scanning the entire
        // buffer each frame; expired candidates leave with their original entry.
        while ( !mWidthCandidates.empty() && mWidthCandidates.back().mWidth <= log.mWidth ) {
            mWidthCandidates.pop_back();
        }
        mWidthCandidates.push_back( WidthCandidate{
            .mEntryID = log.mEntry.mID,
            .mWidth = log.mWidth,
        } );
    }

    auto RuntimeConsolePanel::UpdateLogCache( bool rebuild ) -> void {
        MKT_BEGIN_PROFILER();
        const auto firstID{ mPaused ? ( mLogs.empty() ? mNextLogID : mLogs.front().mEntry.mID ) :
            engine::RuntimeConsole::Get()->ReadLogUpdates( mNextLogID, mIncomingLogs ) };
        while ( !mLogs.empty() && mLogs.front().mEntry.mID < firstID ) {
            --mLevelCounts[static_cast<core::usize>( mLogs.front().mEntry.mLevel )];
            const auto source{ mSources.find( mLogs.front().mEntry.mCategory ) };
            if ( --source->second.mCount == 0 && source->second.mEnabled == mNewSourcesEnabled ) {
                // Retain explicit user overrides, but not every one-off category
                // ever logged after its messages have left the bounded history.
                mSources.erase( source );
            }
            mLogs.pop_front();
        }
        while ( !mDisplayLines.empty() && mDisplayLines.front().mEntryID < firstID ) {
            const auto expiredID{ mDisplayLines.front().mEntryID };
            do {
                mDisplayLines.pop_front();
            } while ( !mDisplayLines.empty() && mDisplayLines.front().mEntryID == expiredID );
            --mVisibleMessageCount;
        }
        while ( !mWidthCandidates.empty() && mWidthCandidates.front().mEntryID < firstID ) {
            mWidthCandidates.pop_front();
        }
        if ( mLogFont != ImGui::GetFont() || mLogFontSize != ImGui::GetFontSize() ||
             mMeasuredWrapWidth != ( mWrapText ? mWrapWidth : 0.0f ) ) {
            mLogFont = ImGui::GetFont();
            mLogFontSize = ImGui::GetFontSize();
            mMeasuredWrapWidth = mWrapText ? mWrapWidth : 0.0f;
            for ( auto& log: mLogs ) {
                MeasureLog( log );
            }
            rebuild = true;
        }
        if ( rebuild ) {
            // ImGui's filter returns on the first matching include term. Put
            // exclusions first so "texture,-missing" cannot admit a message
            // merely because "texture" matched before "-missing" was checked.
            eastl::partition( mTextFilter.Filters.begin(), mTextFilter.Filters.end(), []( const auto& range ) {
                return !range.empty() && *range.b == '-';
            } );
            mDisplayLines.clear();
            mWidthCandidates.clear();
            mVisibleMessageCount = 0;
            for ( const auto& log: mLogs ) {
                AppendDisplayLines( log );
            }
        }
        for ( auto& entry: mIncomingLogs ) {
            auto source{ mSources.find( entry.mCategory ) };
            if ( source == mSources.end() ) {
                source = mSources.emplace( entry.mCategory, SourceFilter{
                    .mCount = 0,
                    .mEnabled = mNewSourcesEnabled,
                } ).first;
            }
            ++source->second.mCount;
            ++mLevelCounts[static_cast<core::usize>( entry.mLevel )];
            CachedLog log{
                .mEntry = eastl::move( entry ),
            };
            log.mCopyText = GetLogText( log.mEntry );
            log.mThreadText = string::Format( "{}", log.mEntry.mThreadID );
            MeasureLog( log );
            mLogs.push_back( eastl::move( log ) );
            AppendDisplayLines( mLogs.back() );
        }
        mIncomingLogs.clear();
        mContentWidth = mWidthCandidates.empty() ? 0.0f : mWidthCandidates.front().mWidth;
    }

    auto RuntimeConsolePanel::ClearConsole() -> void {
        engine::RuntimeConsole::Get()->ExecuteCommand( "clear" );
        mLogs.clear();
        mIncomingLogs.clear();
        mDisplayLines.clear();
        mWidthCandidates.clear();
        mLevelCounts.fill( 0 );
        for ( auto& [name, source]: mSources ) {
            source.mCount = 0;
        }
        mVisibleMessageCount = 0;
        mContentWidth = 0.0f;
        mSelectedEntry = {};
        mSelectedText.clear();
        mWasAtBottom = true;
    }

    auto RuntimeConsolePanel::ResetFilters() -> void {
        mTextFilter.Clear();
        mShowLevels.fill( true );
        mNewSourcesEnabled = true;
        for ( auto& [name, source]: mSources ) {
            source.mEnabled = true;
        }
        mFiltersDirty = true;
    }

    auto RuntimeConsolePanel::GetVisibleText() const -> eastl::string {
        eastl::string text{};
        for ( const auto& log: mLogs ) {
            if ( IsLogVisible( log ) ) {
                text += log.mCopyText;
                if ( text.back() != '\n' ) {
                    text += '\n';
                }
            }
        }
        return text;
    }

    auto RuntimeConsolePanel::ExportVisibleLogs() -> void {
        try {
            const auto label{ MKT_LOC( "runtime_console_log_files" ) };
            const auto path{ filesystem::SaveFileDialog( "Mikoto.log", { { label.c_str(), "log,txt" } } ) };
            if ( path.IsEmpty() ) {
                return;
            }
            filesystem::File output{ path, true };
            output.Write( GetVisibleText() );
        } catch ( const std::exception& error ) {
            engine::RuntimeConsole::Get()->Error( string::Format(
                fmt::runtime( MKT_LOC( "runtime_console_export_failed" ).c_str() ), error.what() ) );
        }
    }

    auto RuntimeConsolePanel::DrawToolbar() -> bool {
        bool changed{};
        const bool narrow{ ImGui::GetContentRegionAvail().x < 430.0f };
        // Inspired by UE's Output Log: source/verbosity filtering belongs in the
        // toolbar; display options must not change which messages are retained.
        // https://dev.epicgames.com/documentation/en-us/unreal-engine/API/Developer/OutputLog/UOutputLogSettings
        const auto filtersLabel{ string::Format( "{} {}###ConsoleFilters",
            ICON_MD_FILTER_ALT, MKT_LOC( "runtime_console_filters" ) ) };
        if ( ImGui::Button( filtersLabel.c_str() ) ) {
            ImGui::OpenPopup( "ConsoleFilters" );
        }
        if ( ImGui::BeginPopup( "ConsoleFilters" ) ) {
            ImGui::SeparatorText( MKT_LOC( "runtime_console_levels" ).c_str() );
            for ( core::usize index{}; index < mShowLevels.size(); ++index ) {
                const auto appearance{ GetLogAppearance( static_cast<engine::ConsoleLogLevel>( index ) ) };
                ImGui::PushID( static_cast<int>( index ) );
                changed |= imgui::widget::MenuItem( MKT_LOC( appearance.mLevelKey ).c_str(), nullptr, &mShowLevels[index] );
                ImGui::PopID();
            }
            ImGui::SeparatorText( MKT_LOC( "runtime_console_sources" ).c_str() );
            if ( imgui::widget::MenuItem( MKT_LOC( "runtime_console_all_sources" ).c_str() ) ) {
                mNewSourcesEnabled = true;
                for ( auto& [name, source]: mSources ) {
                    source.mEnabled = true;
                }
                changed = true;
            }
            if ( imgui::widget::MenuItem( MKT_LOC( "runtime_console_no_sources" ).c_str() ) ) {
                mNewSourcesEnabled = false;
                for ( auto& [name, source]: mSources ) {
                    source.mEnabled = false;
                }
                changed = true;
            }
            for ( auto& [name, source]: mSources ) {
                const auto label{ string::Format( "{} ({})", name, source.mCount ) };
                ImGui::PushID( name.c_str() );
                changed |= imgui::widget::MenuItem( label.c_str(), nullptr, &source.mEnabled );
                ImGui::PopID();
            }
            ImGui::Separator();
            if ( imgui::widget::MenuItem( MKT_LOC( "runtime_console_reset_filters" ).c_str() ) ) {
                ResetFilters();
            }
            ImGui::EndPopup();
        }
        if ( !narrow ) {
            ImGui::SameLine();
            const float reserved{ kToolbarIconsAfterSearch * ( ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x ) };
            if ( mFocusSearch ) {
                ImGui::SetKeyboardFocusHere();
                mFocusSearch = false;
            }
            changed |= imgui::widget::SearchFilter( "##ConsoleSearch", mTextFilter,
                MKT_LOC( "runtime_console_search_include_exclude" ),
                eastl::max( 60.0f, ImGui::GetContentRegionAvail().x - reserved ) );
        }
        ImGui::SameLine();
        if ( ConsoleIconButton( "ConsolePause", mPaused ? ICON_MD_PLAY_ARROW : ICON_MD_PAUSE,
                 mPaused ? "runtime_console_resume_display" : "runtime_console_pause_display", mPaused ) ) {
            mPaused = !mPaused;
        }
        ImGui::SameLine();
        ImGui::BeginDisabled( mVisibleMessageCount == 0 );
        mCopyVisibleRequested |= ConsoleIconButton( "ConsoleCopy", ICON_MD_CONTENT_COPY, "runtime_console_copy_visible" );
        ImGui::EndDisabled();
        ImGui::SameLine();
        if ( ConsoleIconButton( "ConsoleClear", ICON_MD_DELETE_SWEEP, "runtime_console_clear_shortcut" ) ) {
            ClearConsole();
        }
        ImGui::SameLine();
        if ( ConsoleIconButton( "ConsoleOptions", ICON_MD_MORE_VERT, "runtime_console_options" ) ) {
            ImGui::OpenPopup( "ConsoleOptions" );
        }
        if ( ImGui::BeginPopup( "ConsoleOptions" ) ) {
            imgui::widget::MenuItem( MKT_LOC( "runtime_console_wrap" ).c_str(), nullptr, &mWrapText );
            imgui::widget::MenuItem( MKT_LOC( "runtime_console_timestamps" ).c_str(), nullptr, &mShowTimestamps );
            imgui::widget::MenuItem( MKT_LOC( "runtime_console_show_sources" ).c_str(), nullptr, &mShowSources );
            imgui::widget::MenuItem( MKT_LOC( "runtime_console_thread_ids" ).c_str(), nullptr, &mShowThreadIDs );
            ImGui::Separator();
            mCopyVisibleRequested |= imgui::widget::MenuItem( MKT_LOC( "runtime_console_copy_visible" ).c_str(), nullptr, false, mVisibleMessageCount != 0 );
            mExportRequested |= imgui::widget::MenuItem( MKT_LOC( "runtime_console_export_visible" ).c_str(), nullptr, false, mVisibleMessageCount != 0 );
            if ( imgui::widget::MenuItem( MKT_LOC( "runtime_console_copy_selected" ).c_str(), "Ctrl+C", false, mSelectedEntry.mID != 0 ) ) {
                ImGui::SetClipboardText( mSelectedText.c_str() );
            }
            if ( imgui::widget::MenuItem( MKT_LOC( "runtime_console_details" ).c_str(), nullptr, false, mSelectedEntry.mID != 0 ) ) {
                mOpenMessageDetails = true;
            }
            ImGui::EndPopup();
        }
        if ( narrow ) {
            if ( mFocusSearch ) {
                ImGui::SetKeyboardFocusHere();
                mFocusSearch = false;
            }
            changed |= imgui::widget::SearchFilter( "##ConsoleSearch", mTextFilter,
                MKT_LOC( "runtime_console_search_include_exclude" ), -1.0f );
        }
        constexpr engine::ConsoleLogLevel levels[]{ engine::ConsoleLogLevel::eInfo,
            engine::ConsoleLogLevel::eWarning, engine::ConsoleLogLevel::eError, engine::ConsoleLogLevel::eDebug };
        const float rightEdge{ ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x };
        for ( const auto level: levels ) {
            const auto index{ static_cast<core::usize>( level ) };
            const auto appearance{ GetLogAppearance( level ) };
            const auto label{ string::Format( "{} {}", MKT_LOC( appearance.mLevelKey ), mLevelCounts[index] ) };
            const ImVec2 size{ imgui::widget::IconLabelButtonWidth( appearance.mIcon, label ), ImGui::GetFrameHeight() };
            if ( level != levels[0] && ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + size.x <= rightEdge ) {
                ImGui::SameLine();
            }
            ImGui::PushStyleColor( ImGuiCol_Text, mShowLevels[index] ? appearance.mColor : ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );

            if ( imgui::widget::IconLabelButton( appearance.mLevelName, appearance.mIcon, label, false, size ) ) {
                mShowLevels[index] = !mShowLevels[index];
                changed = true;
            }

            ImGui::PopStyleColor();
        }
        return changed;
    }

    auto RuntimeConsolePanel::DrawLogLine( const CachedLog& log, const DisplayLine& line ) -> void {
        const auto& entry{ log.mEntry };
        const auto appearance{ GetLogAppearance( entry.mLevel ) };
        const auto severityColor{ ImGui::GetColorU32( appearance.mColor ) };
        const auto mutedColor{ ImGui::GetColorU32( ImGuiCol_TextDisabled ) };
        ImGui::PushID( static_cast<int>( entry.mID >> 32 ) );
        ImGui::PushID( static_cast<int>( entry.mID ) );
        ImGui::PushID( static_cast<int>( line.mOffset ) );
        ImVec2 position{ ImGui::GetCursorScreenPos() };
        const float rowWidth{ eastl::max( ImGui::GetContentRegionAvail().x, GetPrefixWidth() + mContentWidth + 8.0f ) };
        const bool clicked{ ImGui::Selectable( "##ConsoleRow", mSelectedEntry.mID == entry.mID,
            ImGuiSelectableFlags_AllowDoubleClick, { rowWidth, ImGui::GetTextLineHeight() + kLogRowPadding } ) };
        if ( clicked || ImGui::IsItemClicked( ImGuiMouseButton_Right ) ) {
            // Own the selection so inspecting/copying it remains valid if the
            // producer evicts that message while the details popup is open.
            mSelectedEntry = entry;
            mSelectedText = log.mCopyText;
            mOpenMessageDetails |= clicked && ImGui::IsMouseDoubleClicked( ImGuiMouseButton_Left );
        }
        if ( ImGui::BeginPopupContextItem( "ConsoleRowActions" ) ) {
            if ( imgui::widget::MenuItem( MKT_LOC( "runtime_console_copy_full_message" ).c_str() ) ) {
                ImGui::SetClipboardText( log.mCopyText.c_str() );
            }
            if ( imgui::widget::MenuItem( MKT_LOC( "runtime_console_copy_message_id" ).c_str() ) ) {
                ImGui::SetClipboardText( string::Format( "#{:06}", entry.mID ).c_str() );
            }
            if ( imgui::widget::MenuItem( MKT_LOC( "runtime_console_details" ).c_str() ) ) {
                mOpenMessageDetails = true;
            }
            if ( imgui::widget::MenuItem( MKT_LOC( "runtime_console_only_source" ).c_str() ) ) {
                mNewSourcesEnabled = false;
                for ( auto& [name, source]: mSources ) {
                    source.mEnabled = name == entry.mCategory;
                }
                mFiltersDirty = true;
            }
            ImGui::EndPopup();
        }
        auto* draw{ ImGui::GetWindowDrawList() };
        position.y += kLogRowPadding * 0.5f;
        const bool firstLine{ line.mOffset == entry.mMessageOffset };
        if ( firstLine ) {
            // Icons stay in the merged editor font even when a separate console
            // font is selected in Preferences.
            draw->AddText( ImGui::GetIO().Fonts->Fonts[0], ImGui::GetFontSize(), position, severityColor, appearance.mIcon );
        }
        position.x += ImGui::GetFontSize() + 12.0f;
        if ( mShowTimestamps && !mCompactMetadata ) {
            if ( firstLine ) {
                draw->AddText( position, mutedColor, entry.mTimestamp.c_str() );
            }
            position.x += ImGui::CalcTextSize( "00:00:00.000" ).x + 16.0f;
        }
        if ( mShowSources && !mMinimalMetadata ) {
            const float width{ ImGui::GetFontSize() * 5.5f + 12.0f };
            if ( firstLine ) {
                draw->PushClipRect( position, { position.x + width - 8.0f, position.y + ImGui::GetTextLineHeight() }, true );
                draw->AddText( position, mutedColor, entry.mCategory.c_str() );
                draw->PopClipRect();
            }
            position.x += width;
        }
        if ( mShowThreadIDs && !mCompactMetadata ) {
            if ( firstLine ) {
                draw->AddText( position, mutedColor, log.mThreadText.c_str() );
            }
            position.x += ImGui::CalcTextSize( "4294967295" ).x + 16.0f;
        }
        const bool attention{ entry.mLevel == engine::ConsoleLogLevel::eWarning || entry.mLevel == engine::ConsoleLogLevel::eError };
        const auto* begin{ entry.mText.data() + line.mOffset };
        draw->AddText( position, attention ? severityColor : ImGui::GetColorU32( ImGuiCol_Text ), begin, begin + line.mLength );
        ImGui::PopID();
        ImGui::PopID();
        ImGui::PopID();
    }

    auto RuntimeConsolePanel::DrawLogBody( bool rebuild ) -> void {
        // Preserve the user's column preferences, but prioritize the message
        // body when a narrow dock cannot accommodate all of the metadata.
        const float viewportWidth{ ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ScrollbarSize };
        mCompactMetadata = viewportWidth < kCompactMetadataWidth;
        mMinimalMetadata = viewportWidth < kMinimalMetadataWidth;
        const float footerHeight{ ImGui::GetFrameHeightWithSpacing() *
            ( ImGui::GetContentRegionAvail().x < ( mPaused ? 600.0f : 420.0f ) ? 3.0f : 2.0f ) +
            ImGui::GetStyle().ItemSpacing.y * 2.0f };
        auto font{ imgui::ImGuiService::Get()->PushConsoleFont() };
        ImGui::SetNextWindowContentSize( { mWrapText ? 0.0f : mContentWidth + GetPrefixWidth() + 8.0f, 0.0f } );
        ImGui::PushStyleColor( ImGuiCol_ChildBg, ImGui::GetStyleColorVec4( ImGuiCol_FrameBg ) );
        const bool visible{ ImGui::BeginChild( "ConsoleScrollRegion", { 0.0f, -footerHeight }, ImGuiChildFlags_None,
            ImGuiWindowFlags_AlwaysVerticalScrollbar | ( mWrapText ? 0 : ImGuiWindowFlags_HorizontalScrollbar ) ) };
        mWrapWidth = eastl::max( 1.0f, ImGui::GetContentRegionAvail().x - GetPrefixWidth() - 8.0f );
        const auto previousNextID{ mNextLogID };
        UpdateLogCache( rebuild || mFiltersDirty );
        mFiltersDirty = false;
        mScrollToBottom |= mAutoScroll && mWasAtBottom && previousNextID != mNextLogID;
        if ( visible ) {
            if ( mDisplayLines.empty() ) {
                ImGui::TextDisabled( "%s", MKT_LOC( mLogs.empty() ? "runtime_console_empty" : "runtime_console_no_matches" ).c_str() );
                if ( !mLogs.empty() && ImGui::SmallButton( MKT_LOC( "runtime_console_reset_filters" ).c_str() ) ) {
                    ResetFilters();
                }
            }
            ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, { ImGui::GetStyle().ItemSpacing.x, 0.0f } );
            ImGuiListClipper clipper{};
            clipper.Begin( static_cast<int>( mDisplayLines.size() ), ImGui::GetTextLineHeight() + kLogRowPadding );
            while ( clipper.Step() ) {
                for ( int index{ clipper.DisplayStart }; index < clipper.DisplayEnd; ++index ) {
                    const auto& line{ mDisplayLines[index] };
                    const auto& log{ mLogs[static_cast<core::usize>( line.mEntryID - mLogs.front().mEntry.mID )] };
                    DrawLogLine( log, line );
                }
            }
            ImGui::PopStyleVar();
            if ( mScrollToBottom ) {
                // Scroll targets are resolved after this frame's content size
                // is known; last frame's ScrollMaxY misses newly appended rows.
                ImGui::SetScrollFromPosY( ImGui::GetCursorPosY(), 1.0f );
                mScrollToBottom = false;
                mWasAtBottom = true;
            } else {
                mWasAtBottom = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - ImGui::GetTextLineHeight();
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

    auto RuntimeConsolePanel::DrawStatusBar() -> void {
        const bool narrow{ ImGui::GetContentRegionAvail().x < ( mPaused ? 600.0f : 420.0f ) };
        const auto status{ string::Format( fmt::runtime( MKT_LOC( "runtime_console_visible_count" ).c_str() ),
            mVisibleMessageCount, mLogs.size() ) };
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled( "%s%s", status.c_str(), mPaused ? MKT_LOC( "runtime_console_display_paused" ).c_str() : "" );
        if ( !narrow ) {
            ImGui::SameLine();
        }
        DrawInlineSwitch( MKT_LOC( "runtime_console_auto_scroll" ), mAutoScroll );
        ImGui::SameLine();
        if ( ConsoleIconButton( "ConsoleLatest", ICON_MD_KEYBOARD_ARROW_DOWN, "runtime_console_latest" ) ) {
            mScrollToBottom = true;
        }
    }

    auto RuntimeConsolePanel::DrawCommandBar() -> void {
        ImGui::Separator();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( MKT_LOC( "runtime_console_command" ).c_str() );
        ImGui::SameLine();
        const auto runLabel{ MKT_LOC( "runtime_console_run" ) };
        const float runWidth{ ImGui::CalcTextSize( runLabel.c_str() ).x + ImGui::GetStyle().FramePadding.x * 2.0f };
        ImGui::SetNextItemWidth( eastl::max( 32.0f, ImGui::GetContentRegionAvail().x - runWidth -
            ImGui::GetFrameHeight() * 2.0f - 3.0f * ImGui::GetStyle().ItemSpacing.x ) );
        if ( mFocusCommandInput ) {
            ImGui::SetKeyboardFocusHere();
            mFocusCommandInput = false;
        }
        const bool submitted{ ImGui::InputTextWithHint( "##ConsoleInput",
            MKT_LOC( "runtime_console_command_help_tab_to_complete_up_down_for_history" ).c_str(),
            mCommandInput.data(), mCommandInput.size(),
            ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackHistory | ImGuiInputTextFlags_CallbackCompletion,
            []( ImGuiInputTextCallbackData* data ) {
                return static_cast<RuntimeConsolePanel*>( data->UserData )->CommandInputCallback( *data );
            }, this ) };
        ImGui::SameLine();
        if ( ConsoleIconButton( "ConsoleHistory", ICON_MD_HISTORY, "runtime_console_history" ) ) {
            ImGui::OpenPopup( "ConsoleCommandHistory" );
            mFocusHistoryFilter = true;
        }
        DrawCommandHistory( ImGui::GetItemRectMin(), ImGui::GetItemRectMax() );
        ImGui::SameLine();
        if ( ConsoleIconButton( "ConsoleCommands", ICON_MD_TERMINAL, "runtime_console_available_commands" ) ) {
            ImGui::OpenPopup( "ConsoleAvailableCommands" );
            mFocusCommandFilter = true;
        }
        DrawAvailableCommands( ImGui::GetItemRectMin(), ImGui::GetItemRectMax() );
        ImGui::SameLine();
        const bool run{ ImGui::Button( runLabel.c_str() ) };
        if ( submitted || run ) {
            eastl::string command{ mCommandInput.data() };
            command.trim();
            if ( !command.empty() ) {
                if ( mCommandHistory.empty() || mCommandHistory.back() != command ) {
                    if ( mCommandHistory.size() == kCommandHistoryCapacity ) {
                        mCommandHistory.erase( mCommandHistory.begin() );
                    }
                    mCommandHistory.push_back( command );
                }
                engine::RuntimeConsole::Get()->AddLog( engine::ConsoleLogLevel::eInfo, string::Format( "> {}", command ), "Console" );
                engine::RuntimeConsole::Get()->ExecuteCommand( command );
            }
            mHistoryPosition = -1;
            mCommandDraft.clear();
            mCommandInput[0] = '\0';
            mScrollToBottom = true;
            mFocusCommandInput = true;
        }
    }

    auto RuntimeConsolePanel::SetCommandInput( eastl::string_view command ) -> void {
        auto length{ eastl::min( command.size(), mCommandInput.size() - 1 ) };
        // Plugin commands and pasted history still share the bounded input
        // buffer; do not truncate in the middle of a UTF-8 code point.
        while ( length > 0 && length < command.size() &&
                ( static_cast<unsigned char>( command[length] ) & 0xc0 ) == 0x80 ) {
            --length;
        }
        eastl::copy_n( command.data(), length, mCommandInput.data() );
        mCommandInput[length] = '\0';
        mHistoryPosition = -1;
        mCommandDraft.clear();
        mFocusCommandInput = true;
    }

    auto RuntimeConsolePanel::DrawCommandHistory( const ImVec2& buttonMin, const ImVec2& buttonMax ) -> void {
        if ( !BeginCommandPopup( "ConsoleCommandHistory", buttonMin, buttonMax ) ) {
            return;
        }
        ImGui::SeparatorText( MKT_LOC( "runtime_console_history" ).c_str() );
        if ( mFocusHistoryFilter ) {
            ImGui::SetKeyboardFocusHere();
            mFocusHistoryFilter = false;
        }
        imgui::widget::SearchFilter( "##ConsoleHistorySearch", mHistoryFilter,
            MKT_LOC( "runtime_console_search_history" ), -1.0f );
        ImGui::BeginDisabled( mCommandHistory.empty() );
        if ( ImGui::SmallButton( MKT_LOC( "runtime_console_clear_history" ).c_str() ) ) {
            mCommandHistory.clear();
            mHistoryPosition = -1;
            mCommandDraft.clear();
        }
        ImGui::EndDisabled();
        ImGui::Separator();
        const float height{ eastl::max( 1.0f, ImGui::GetContentRegionAvail().y ) };
        if ( ImGui::BeginChild( "HistoryEntries", { 0.0f, height } ) ) {
            bool matched{};
            for ( core::usize index{ mCommandHistory.size() }; index > 0; --index ) {
                const auto& command{ mCommandHistory[index - 1] };
                if ( !mHistoryFilter.PassFilter( command.c_str() ) ) {
                    continue;
                }
                matched = true;
                ImGui::PushID( static_cast<int>( index ) );
                if ( DrawCommandOption( command, {} ) ) {
                    SetCommandInput( command );
                    ImGui::CloseCurrentPopup();
                }
                ImGui::PopID();
            }
            if ( !matched ) {
                ImGui::TextWrapped( "%s", MKT_LOC( mCommandHistory.empty() ?
                    "runtime_console_history_empty" : "runtime_console_no_matching_commands" ).c_str() );
            }
        }
        ImGui::EndChild();
        ImGui::EndPopup();
    }

    auto RuntimeConsolePanel::DrawAvailableCommands( const ImVec2& buttonMin, const ImVec2& buttonMax ) -> void {
        if ( !BeginCommandPopup( "ConsoleAvailableCommands", buttonMin, buttonMax ) ) {
            return;
        }
        ImGui::SeparatorText( MKT_LOC( "runtime_console_available_commands" ).c_str() );
        if ( mFocusCommandFilter ) {
            ImGui::SetKeyboardFocusHere();
            mFocusCommandFilter = false;
        }
        imgui::widget::SearchFilter( "##ConsoleCommandSearch", mCommandFilter,
            MKT_LOC( "runtime_console_search_commands" ), -1.0f );
        ImGui::TextWrapped( "%s", MKT_LOC( "runtime_console_insert_command" ).c_str() );
        ImGui::Separator();
        const float height{ eastl::max( 1.0f, ImGui::GetContentRegionAvail().y ) };
        if ( ImGui::BeginChild( "AvailableCommandEntries", { 0.0f, height } ) ) {
            bool matched{};
            // Read the registry instead of maintaining a second hard-coded
            // list, so commands registered by modules appear here as well.
            for ( const auto& command: engine::RuntimeConsole::Get()->GetCommands() ) {
                if ( command.mName == "/" ) {
                    continue;
                }
                const auto searchable{ string::Format( "{} {}", command.mName, command.mDescription ) };
                if ( !mCommandFilter.PassFilter( searchable.c_str() ) ) {
                    continue;
                }
                matched = true;
                ImGui::PushID( command.mName.c_str() );
                if ( DrawCommandOption( command.mName, command.mDescription ) ) {
                    SetCommandInput( command.mName + " " );
                    ImGui::CloseCurrentPopup();
                }
                ImGui::PopID();
            }
            if ( !matched ) {
                ImGui::TextWrapped( "%s", MKT_LOC( "runtime_console_no_matching_commands" ).c_str() );
            }
        }
        ImGui::EndChild();
        ImGui::EndPopup();
    }

    auto RuntimeConsolePanel::DrawMessageDetails() -> void {
        if ( mOpenMessageDetails ) {
            ImGui::OpenPopup( "ConsoleMessageDetails" );
            mOpenMessageDetails = false;
        }
        if ( !ImGui::IsPopupOpen( "ConsoleMessageDetails" ) ) {
            return;
        }

        const auto* viewport{ ImGui::GetWindowViewport() };
        const auto& padding{ ImGui::GetStyle().WindowPadding };
        const ImVec2 popupSize{
            eastl::min( kMessageDetailsWidth, eastl::max( 1.0f, viewport->WorkSize.x - padding.x * 2.0f ) ),
            eastl::min( kMessageDetailsHeight, eastl::max( 1.0f, viewport->WorkSize.y - padding.y * 2.0f ) ),
        };

        // BeginPopup auto-fits its contents. A fill-remaining-height editor
        // feeds that size back into auto-fit, stretching and repositioning the
        // popup each frame. Bound both its size and placement to this viewport.
        ImGui::SetNextWindowSize( popupSize );
        ImGui::SetNextWindowSizeConstraints( popupSize, popupSize );
        ImGui::SetNextWindowPos( viewport->GetWorkCenter(), ImGuiCond_Always, { 0.5f, 0.5f } );
        if ( ImGui::BeginPopup( "ConsoleMessageDetails", ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize ) ) {
            ImGui::SeparatorText( MKT_LOC( "runtime_console_details" ).c_str() );
            ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, imgui::widget::GetFieldPadding() );
            // Reserve the footer using the editor font before switching to the
            // independently scaled console font, so the buttons stay in view.
            const float editorHeight{ eastl::max( 1.0f,
                ImGui::GetContentRegionAvail().y - ImGui::GetFrameHeightWithSpacing() ) };
            {
                auto font{ imgui::ImGuiService::Get()->PushConsoleFont() };
                ImGui::InputTextMultiline( "##ConsoleMessageText", mSelectedText.data(), mSelectedText.size() + 1,
                    { -1.0f, editorHeight }, ImGuiInputTextFlags_ReadOnly );
            }
            if ( ImGui::Button( MKT_LOC( "runtime_console_copy_full_message" ).c_str() ) ) {
                ImGui::SetClipboardText( mSelectedText.c_str() );
            }
            ImGui::SameLine();
            if ( ImGui::Button( MKT_LOC( "runtime_console_close" ).c_str() ) ) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::PopStyleVar();
            ImGui::EndPopup();
        }
    }

    auto RuntimeConsolePanel::OnRender( float ) -> void {
        MKT_BEGIN_PROFILER_NAMED();
        if ( !mPanelIsVisible ) {
            return;
        }
        if ( mFocusCommandInput ) {
            ImGui::SetNextWindowFocus();
        }
        if ( !imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible, ImGuiWindowFlags_NoCollapse ) ) {
            ImGui::End();
            return;
        }
        mPanelIsFocused = ImGui::IsWindowFocused( ImGuiFocusedFlags_RootAndChildWindows );
        mPanelIsHovered = ImGui::IsWindowHovered( ImGuiHoveredFlags_RootAndChildWindows );
        if ( mPanelIsFocused && ImGui::GetIO().KeyCtrl ) {
            mFocusSearch |= ImGui::IsKeyPressed( ImGuiKey_F );
            if ( ImGui::IsKeyPressed( ImGuiKey_L ) ) {
                ClearConsole();
            }
            if ( ImGui::IsKeyPressed( ImGuiKey_C ) && !ImGui::IsAnyItemActive() && mSelectedEntry.mID != 0 ) {
                ImGui::SetClipboardText( mSelectedText.c_str() );
            }
        }
        const bool rebuild{ DrawToolbar() };
        ImGui::Separator();
        DrawLogBody( rebuild );
        DrawStatusBar();
        DrawCommandBar();
        DrawMessageDetails();
        if ( mCopyVisibleRequested ) {
            ImGui::SetClipboardText( GetVisibleText().c_str() );
            mCopyVisibleRequested = false;
        }
        if ( mExportRequested ) {
            ExportVisibleLogs();
            mExportRequested = false;
        }
        ImGui::End();
    }

    auto RuntimeConsolePanel::CommandInputCallback( ImGuiInputTextCallbackData& data ) -> int {
        if ( data.EventFlag == ImGuiInputTextFlags_CallbackHistory && !mCommandHistory.empty() ) {
            if ( data.EventKey == ImGuiKey_UpArrow ) {
                if ( mHistoryPosition < 0 ) {
                    mCommandDraft.assign( data.Buf, data.BufTextLen );
                    mHistoryPosition = static_cast<core::i32>( mCommandHistory.size() ) - 1;
                }
                else if ( mHistoryPosition > 0 ) {
                    --mHistoryPosition;
                }
            }
            else if ( data.EventKey == ImGuiKey_DownArrow && mHistoryPosition >= 0 ) {
                if ( ++mHistoryPosition == static_cast<core::i32>( mCommandHistory.size() ) ) {
                    mHistoryPosition = -1;
                }
            }
            else {
                return 0;
            }

            const auto& command{ mHistoryPosition < 0 ? mCommandDraft : mCommandHistory[mHistoryPosition] };
            data.DeleteChars( 0, data.BufTextLen );
            data.InsertChars( 0, command.c_str() );
        }
        else if ( data.EventFlag == ImGuiInputTextFlags_CallbackCompletion ) {
            // Complete only the command name; leave argument text untouched.
            const eastl::string prefix{ data.Buf, static_cast<core::usize>( data.CursorPos ) };

            if ( prefix.find_first_of( " \t" ) != eastl::string::npos ) {
                return 0;
            }

            eastl::vector<eastl::string> matches{};

            for ( const auto& command: engine::RuntimeConsole::Get()->GetCommands() ) {
                if ( command.mName.compare( 0, prefix.size(), prefix ) == 0 ) {
                    matches.push_back( command.mName );
                }
            }

            if ( matches.empty() ) {
                return 0;
            }

            eastl::string completion{ matches.front() };

            for ( const auto& match: matches ) {
                core::usize common{};

                while ( common < completion.size() && common < match.size() && completion[common] == match[common] ) {
                    ++common;
                }

                completion.resize( common );
            }

            data.DeleteChars( 0, data.CursorPos );
            data.InsertChars( 0, completion.c_str() );

            if ( matches.size() == 1 && data.BufTextLen == data.CursorPos ) {
                data.InsertChars( data.CursorPos, " " );
            }
            else if ( matches.size() > 1 ) {
                eastl::string message{ MKT_LOC( "runtime_console_commands" ).c_str() };

                for ( const auto& match: matches ) {
                    message += " " + match;
                }

                engine::RuntimeConsole::Get()->Info( message );
                mScrollToBottom = true;
            }
        }

        return 0;
    }

    auto RuntimeConsolePanel::FocusCommandInput() -> void {
        mPanelIsVisible = true;
        mFocusCommandInput = true;
    }
}
