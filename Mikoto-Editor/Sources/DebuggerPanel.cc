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

#include <glm/common.hpp>

#include <imgui.h>

#include <Application/EditorState.hh>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Filesystem/FileService.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Panels/DebuggerPanel.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    using imgui::ThemeColor;
    using imgui::widget::LocalizedLabel;
    using scripting::LuaResume;
    using scripting::LuaStopReason;

    static constexpr ImVec2 kWindowSize{ 420.0f, 620.0f };
    static constexpr f32 kButtonHeight{ 8.0f }; // more than a field
    static constexpr f32 kNameShare{ 0.4f };
    static constexpr f32 kDotRadius{ 0.3f }; // times the text's height
    static constexpr double kTextSeconds{ 1.0 }; // until the scripts' lines are read again

    DebuggerPanel::DebuggerPanel( const DebuggerPanelCreateInfo &info )
        : Panel{ "Debugger", "Debugger", info.mGroup, info.mIsToggleable },
          mState{ info.mState },
          mDebugger{ scripting::LuaDebugger::Get() } {
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MD_BUG_REPORT, mPanelName );
        mPanelIsVisible = false;
    }

    auto DebuggerPanel::OnRender( f32 ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        if ( !mPanelIsVisible ) {
            return;
        }

        if ( std::exchange( mTakesFocus, false ) ) {
            ImGui::SetNextWindowFocus();
        }

        ImGui::SetNextWindowSize( kWindowSize, ImGuiCond_FirstUseEver );

        if ( imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible ) ) {
            Refresh();
            DrawControls();

            if ( ImGui::BeginChild( "##Debugger" ) ) {
                DrawVariables();
                DrawCalls();
                DrawBreakpoints();
            }

            ImGui::EndChild();
        }

        ImGui::End();
    }

    // ---------------------------------------------------------------- Going on

    auto DebuggerPanel::DrawControls() -> void {
        struct Move {
            cstr mId{};
            cstr mNameKey{};
            cstr mHelpKey{};
            cstr mShortcut{};
            LuaResume mHow{};
        };

        static constexpr Move kMoves[]{
            { .mId = "Over", .mNameKey = "debugger_step_over", .mHelpKey = "debugger_step_over_help", .mShortcut = "F10", .mHow = LuaResume::eStepOver },
            { .mId = "Into", .mNameKey = "debugger_step_into", .mHelpKey = "debugger_step_into_help", .mShortcut = "F11", .mHow = LuaResume::eStepInto },
            { .mId = "Out", .mNameKey = "debugger_step_out", .mHelpKey = "debugger_step_out_help", .mShortcut = "Shift+F11", .mHow = LuaResume::eStepOut },
        };

        const bool isStopped{ mDebugger.IsStopped() };
        const f32 height{ ImGui::GetFrameHeight() + kButtonHeight };
        const auto addHelp{ []( const cstr key, const eastl::string_view shortcut ) {
            const auto &help{ MKT_LOC( key ) };
            imgui::widget::TooltipText( shortcut.empty() ? help : string::Format( "{} ({})", help.c_str(), shortcut ) );
        } };

        ImGui::BeginDisabled( !mState->mRuntimeActive );
        const auto *icon{ isStopped ? ICON_MD_PLAY_ARROW : ICON_MD_PAUSE };

        if ( imgui::widget::IconLabelButton( "##Continue", icon, MKT_LOC( isStopped ? "debugger_continue" : "debugger_pause" ), false, { 0.0f, height }, imgui::GetColor( ThemeColor::eSuccess ) ) ) {
            if ( isStopped ) {
                mDebugger.Resume( LuaResume::eContinue );
            }
            else {
                mDebugger.Pause();
            }
        }

        addHelp( isStopped ? "debugger_continue_help" : "debugger_pause_help", isStopped ? "F5" : "" );
        ImGui::EndDisabled();
        ImGui::BeginDisabled( !isStopped );

        for ( const auto &[id, nameKey, helpKey, shortcut, how]: kMoves ) {
            const auto &name{ MKT_LOC( nameKey ) };
            const f32 width{ ImGui::CalcTextSize( name.c_str() ).x + 2.0f * imgui::widget::GetFieldPadding().x };
            ImGui::SameLine();

            // A narrow panel takes two rows.
            if ( ImGui::GetContentRegionAvail().x < width ) {
                ImGui::NewLine();
            }

            if ( ImGui::Button( string::Format( "{}###{}", name.c_str(), id ).c_str(), { width, height } ) ) {
                mDebugger.Resume( how );
            }

            addHelp( helpKey, shortcut );
        }

        ImGui::EndDisabled();
        ImGui::Spacing();
    }

    // ---------------------------------------------------------------- Variables

    auto DebuggerPanel::Refresh() -> void {
        const auto *stop{ mDebugger.GetStop() };

        if ( !stop ) {
            mRows.clear();
            mStopCount = 0;
            return;
        }

        if ( mStopCount == mDebugger.GetStopCount() && mCall == mState->mDebuggedCall ) {
            return;
        }

        MKT_BEGIN_PROFILER();
        mStopCount = mDebugger.GetStopCount();
        mCall = mState->mDebuggedCall;

        // Only the same function has something to compare with.
        const auto function{ mCall < stop->mFrames.size() ? stop->mFrames[mCall].mFile + ":" + stop->mFrames[mCall].mFunction : std::string{} };
        mOldValues = std::exchange( mFunction, function ) == function ? std::move( mValues ) : std::map<std::string, std::string>{};
        mValues.clear();
        mRows = MakeRows( mDebugger.GetVariables( mCall ), {} );
    }

    auto DebuggerPanel::MakeRows( std::vector<scripting::LuaVariable> variables, const std::string &path ) -> std::vector<Row> {
        std::vector<Row> rows{};

        for ( auto &variable: variables ) {
            auto &row{ rows.emplace_back() };
            row.mPath = path + "/" + variable.mName;
            row.mVariable = std::move( variable );

            const auto old{ mOldValues.find( row.mPath ) };
            row.mHasChanged = old != mOldValues.end() && old->second != row.mVariable.mValue;
            mValues[row.mPath] = row.mVariable.mValue;

            if ( row.mVariable.mChildren != 0 && mOpen.contains( row.mPath ) ) {
                row.mRows = MakeRows( mDebugger.GetChildren( row.mVariable.mChildren ), row.mPath );
            }
        }

        return rows;
    }

    auto DebuggerPanel::DrawVariables() -> void {
        if ( !imgui::widget::Section( "debugger_variables", true ) ) {
            return;
        }

        if ( !mDebugger.IsStopped() ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "debugger_variables_hint" ).c_str() );
            return;
        }

        if ( !ImGui::BeginTable( "##Variables", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_NoSavedSettings ) ) {
            return;
        }

        ImGui::TableSetupColumn( "##Name", ImGuiTableColumnFlags_WidthStretch, kNameShare );
        ImGui::TableSetupColumn( "##Value", ImGuiTableColumnFlags_WidthStretch, 1.0f - kNameShare );

        for ( auto &row: mRows ) {
            DrawRow( row );
        }

        ImGui::EndTable();
    }

    auto DebuggerPanel::DrawRow( Row &row ) -> void {
        const auto &variable{ row.mVariable };
        const bool canOpen{ variable.mChildren != 0 };
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::PushID( row.mPath.c_str() );

        ImGuiTreeNodeFlags flags{ ImGuiTreeNodeFlags_SpanAllColumns | ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick };
        flags |= canOpen ? ImGuiTreeNodeFlags_None : ImGuiTreeNodeFlags_Leaf;
        ImGui::SetNextItemOpen( canOpen && mOpen.contains( row.mPath ) );
        const bool isOpen{ ImGui::TreeNodeEx( "##Row", flags, "%s", variable.mName.c_str() ) };

        if ( canOpen && ImGui::IsItemToggledOpen() ) {
            if ( isOpen ) {
                mOpen.insert( row.mPath );
                row.mRows = MakeRows( mDebugger.GetChildren( variable.mChildren ), row.mPath );
            }
            else {
                mOpen.erase( row.mPath );
            }
        }

        // The whole of a long text, and what kind of value it is.
        imgui::widget::ItemTooltip( "%s\n%s", variable.mValue.c_str(), variable.mType.c_str() );

        const bool isMissing{ variable.mType == "nil" };
        const bool isError{ mDebugger.GetStop() && mDebugger.GetStop()->mReason == LuaStopReason::eError };
        const auto color{ isMissing && isError ? imgui::GetColor( ThemeColor::eError )
            : row.mHasChanged                  ? imgui::GetColor( ThemeColor::eAccent )
            : isMissing                        ? ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled )
                                               : imgui::widget::GetQuietTextColor() };
        ImGui::TableNextColumn();
        ImGui::PushStyleColor( ImGuiCol_Text, color );
        imgui::widget::FittedText( variable.mValue.c_str() );
        ImGui::PopStyleColor();

        if ( isOpen ) {
            for ( auto &child: row.mRows ) {
                DrawRow( child );
            }

            ImGui::TreePop();
        }

        ImGui::PopID();
    }

    // ---------------------------------------------------------------- Calls

    // A name on the left, and the place at the right edge.
    static auto DrawPlace( const std::string &file, const i32 line, const f32 right ) -> void {
        const auto place{ string::Format( "{}, {}", file.substr( file.rfind( '/' ) + 1 ), line ) };
        const f32 start{ right - ImGui::CalcTextSize( place.c_str() ).x };
        ImGui::SameLine();
        ImGui::SetCursorPosX( glm::max( ImGui::GetCursorPosX(), start ) );
        ImGui::PushStyleColor( ImGuiCol_Text, imgui::widget::GetQuietTextColor() );
        ImGui::TextUnformatted( place.c_str() );
        ImGui::PopStyleColor();
    }

    auto DebuggerPanel::DrawCalls() -> void {
        const auto *stop{ mDebugger.GetStop() };

        if ( !stop || !imgui::widget::Section( "debugger_called_from", true ) ) {
            return;
        }

        for ( usize index{}; index < stop->mFrames.size(); ++index ) {
            const auto &call{ stop->mFrames[index] };
            const f32 right{ ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemInnerSpacing.x };
            const auto name{ call.mFunction.empty() ? MKT_LOC( "debugger_script_itself" ) : eastl::string{ call.mFunction.c_str() } };
            const bool hasScript{ !call.mFile.empty() };
            ImGui::PushID( static_cast<int>( index ) );
            ImGui::BeginDisabled( !hasScript );

            if ( ImGui::Selectable( name.c_str(), index == mState->mDebuggedCall, ImGuiSelectableFlags_AllowOverlap ) ) {
                mState->mDebuggedCall = index;
                mState->mOpen.mScriptLine.Request( { .mScript = filesystem::Path{ call.mFile.c_str() }, .mLine = call.mLine } );
            }

            if ( hasScript ) {
                DrawPlace( call.mFile, call.mLine, right );
            }

            ImGui::EndDisabled();
            ImGui::PopID();
        }
    }

    // ---------------------------------------------------------------- Breakpoints

    auto DebuggerPanel::GetLineText( const std::string &file, const i32 line ) -> const std::string & {
        if ( ImGui::GetTime() >= mNextTexts ) {
            mNextTexts = ImGui::GetTime() + kTextSeconds;
            mLineTexts.clear();
        }

        const auto [found, isNew]{ mLineTexts.try_emplace( { file, line } ) };

        if ( !isNew ) {
            return found->second;
        }

        try {
            const auto source{ filesystem::FileService::Get()->LoadFile( filesystem::Path{ file.c_str() } ) };

            if ( !source.IsEmpty() ) {
                const auto &contents{ source->GetContentsString() };
                usize start{};

                for ( i32 number{ 1 }; number < line && start != eastl::string::npos; ++number ) {
                    const auto end{ contents.find( '\n', start ) };
                    start = end == eastl::string::npos ? end : end + 1;
                }

                if ( start != eastl::string::npos ) {
                    const auto text{ contents.substr( start, contents.find_first_of( "\r\n", start ) - start ) };
                    const auto first{ text.find_first_not_of( " \t" ) };
                    found->second = first == eastl::string::npos ? "" : text.c_str() + first;
                }
            }
        } catch ( const std::exception & ) {
            // The script is gone; its name still says what it was.
        }

        return found->second;
    }

    auto DebuggerPanel::DrawBreakpoints() -> void {
        if ( !imgui::widget::Section( "debugger_breakpoints", true ) ) {
            return;
        }

        {
            const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, imgui::widget::GetTickPadding() };
            imgui::widget::CheckBox( "##Errors", mState->mDebuggerSettings.mStopsAtErrors );
            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted( MKT_LOC( "debugger_stop_at_errors" ).c_str() );
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "debugger_stop_at_errors_help" ).c_str() );
        }

        // A copy, as one of them may go.
        const auto files{ mDebugger.GetBreakpoints() };

        for ( const auto &[file, breakpoints]: files ) {
            for ( const auto &breakpoint: breakpoints ) {
                ImGui::PushID( file.c_str() );
                ImGui::PushID( breakpoint.mLine );

                const f32 height{ ImGui::GetFrameHeight() };
                const auto start{ ImGui::GetCursorScreenPos() };
                const f32 right{ ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - height - ImGui::GetStyle().ItemInnerSpacing.x };
                const auto line{ breakpoint.mPlace > 0 ? breakpoint.mPlace : breakpoint.mLine };

                if ( ImGui::Selectable( "##Show", false, ImGuiSelectableFlags_AllowOverlap, { 0.0f, height } ) ) {
                    mState->mOpen.mScriptLine.Request( { .mScript = filesystem::Path{ file.c_str() }, .mLine = line } );
                }

                ImGui::SameLine( 0.0f, 0.0f );
                ImGui::SetCursorScreenPos( { start.x + height, start.y } );
                ImGui::GetWindowDrawList()->AddCircleFilled( { start.x + 0.5f * height, start.y + 0.5f * height }, kDotRadius * ImGui::GetTextLineHeight(), imgui::GetColorU32( ThemeColor::eError ) );
                ImGui::AlignTextToFramePadding();

                // The text ends where the place begins.
                const auto place{ string::Format( "{}, {}", file.substr( file.rfind( '/' ) + 1 ), line ) };
                const f32 textWidth{ right - ImGui::GetCursorPosX() - ImGui::CalcTextSize( place.c_str() ).x - ImGui::GetStyle().ItemSpacing.x };
                const auto corner{ ImGui::GetCursorScreenPos() };
                ImGui::PushClipRect( corner, { corner.x + glm::max( textWidth, 0.0f ), corner.y + height }, true );
                ImGui::TextUnformatted( GetLineText( file, line ).c_str() );
                ImGui::PopClipRect();
                DrawPlace( file, line, right );
                ImGui::SameLine();
                ImGui::SetCursorPosX( right + ImGui::GetStyle().ItemInnerSpacing.x );

                if ( imgui::widget::IconButton( "##Remove", ICON_MD_CLOSE, { height, height } ) ) {
                    mDebugger.ToggleBreakpoint( file, breakpoint.mLine );
                }

                imgui::widget::ItemTooltip( "%s", MKT_LOC( "debugger_remove_breakpoint" ).c_str() );
                ImGui::PopID();
                ImGui::PopID();
            }
        }

        if ( files.empty() ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "debugger_breakpoints_hint" ).c_str() );
        }
    }
}// namespace mikoto::editor
