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
#include <string>
#include <string_view>
#include <vector>

#include <EASTL/algorithm.h>

#include <glm/common.hpp>

#include <imgui.h>

#include <Application/EditorState.hh>
#include <Application/ScriptEditor.hh>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Scripting/Behaviour/LuaDebugger.hh>

#include <Text/LocalizationService.hh>

// What the script editor shows of the debugger.
namespace mikoto::editor {
    using namespace mikoto::core;

    using scripting::LuaBreakpoint;
    using scripting::LuaDebugger;
    using scripting::LuaStopReason;

    // How strong a color is behind text.
    static constexpr f32 kBarOpacity{ 0.18f };
    static constexpr f32 kLineOpacity{ 0.14f };
    static constexpr f32 kHintOpacity{ 0.35f };
    static constexpr f32 kWaitingOpacity{ 0.55f };

    // Times the height of a line.
    static constexpr f32 kDotRadius{ 0.3f };
    static constexpr f32 kArrowSize{ 0.62f };
    static constexpr f32 kValueGap{ 1.5f };

    // Values further up than this belong to something else.
    static constexpr i32 kMostLinesWithValues{ 200 };
    static constexpr usize kLongestValue{ 48 };

    MKT_NODISCARD static auto GetFile( const filesystem::Path &path ) -> std::string {
        return LuaDebugger::NormalizeFile( path.GetAbsolute().c_str() );
    }

    MKT_NODISCARD static auto GetFileName( const std::string &file ) -> std::string {
        return file.substr( file.rfind( '/' ) + 1 );
    }

    // The call that the Debugger panel shows, if it is in this file.
    MKT_NODISCARD static auto FindCall( const EditorState &state, const std::string &file ) -> const scripting::LuaFrame * {
        const auto *stop{ LuaDebugger::Get().GetStop() };

        if ( !stop || state.mDebuggedCall >= stop->mFrames.size() ) {
            return nullptr;
        }

        const auto &call{ stop->mFrames[state.mDebuggedCall] };
        return call.mFile == file ? &call : nullptr;
    }

    // ---------------------------------------------------------------- The bar

    auto ScriptEditor::DrawDebugging( Document &document ) -> void {
        auto &debugger{ LuaDebugger::Get() };
        RefreshBreakpoints( document );
        RefreshValues( document );

        if ( !mState->mRuntimeActive || !debugger.IsArmed() ) {
            return;
        }

        const auto *stop{ debugger.GetStop() };
        const auto &style{ ImGui::GetStyle() };
        const bool isError{ stop && stop->mReason == LuaStopReason::eError };
        eastl::string title{ MKT_LOC( "script_editor_game_runs" ) };
        eastl::string hint{ MKT_LOC( "script_editor_game_runs_hint" ) };
        const scripting::LuaFrame *place{};

        if ( stop ) {
            place = FindCall( *mState, GetFile( document.mPath ) );
            const auto *shown{ mState->mDebuggedCall < stop->mFrames.size() ? &stop->mFrames[mState->mDebuggedCall] : nullptr };
            hint = stop->mWhere.c_str();

            if ( place ) {
                title = string::Format( fmt::runtime( MKT_LOC( isError ? "script_editor_stopped_error" : "script_editor_stopped" ).c_str() ), place->mLine );
            }
            else if ( shown ) {
                title = string::Format( fmt::runtime( MKT_LOC( "script_editor_stopped_elsewhere" ).c_str() ), GetFileName( shown->mFile ), shown->mLine );
            }
        }

        const auto minimum{ ImGui::GetCursorScreenPos() };
        const auto padding{ imgui::widget::GetFieldPadding() };
        const f32 width{ ImGui::GetContentRegionAvail().x };
        const f32 wrap{ width - 2.0f * padding.x };
        const auto message{ isError ? stop->mMessage : std::string{} };
        const f32 messageHeight{ message.empty() ? 0.0f : ImGui::CalcTextSize( message.c_str(), nullptr, false, wrap ).y + style.ItemInnerSpacing.y };
        const ImVec2 size{ width, ImGui::GetTextLineHeight() + 2.0f * padding.y + messageHeight };
        auto *draw{ ImGui::GetWindowDrawList() };

        // Another script is a click away.
        const bool isElsewhere{ stop && !place };
        ImGui::BeginDisabled( !isElsewhere );
        ImGui::PushStyleVar( ImGuiStyleVar_DisabledAlpha, 1.0f );
        ImGui::InvisibleButton( "##Debugging", size );
        ImGui::PopStyleVar();
        ImGui::EndDisabled();

        if ( isElsewhere ) {
            imgui::SetCursorHandOnLastItemHovered();

            if ( const auto &call{ stop->mFrames[mState->mDebuggedCall] }; ImGui::IsItemClicked() && !call.mFile.empty() ) {
                mState->mOpen.mScriptLine.Request( { .mScript = filesystem::Path{ call.mFile.c_str() }, .mLine = call.mLine } );
            }
        }

        const auto background{ !stop ? ImGui::GetColorU32( ImGuiCol_FrameBg ) : imgui::GetColorU32( isError ? imgui::ThemeColor::eError : imgui::ThemeColor::eAccent, kBarOpacity ) };
        draw->AddRectFilled( minimum, { minimum.x + size.x, minimum.y + size.y }, background, style.FrameRounding );
        draw->AddText( { minimum.x + padding.x, minimum.y + padding.y }, ImGui::GetColorU32( ImGuiCol_Text ), title.c_str() );

        const f32 titleEnd{ minimum.x + padding.x + ImGui::CalcTextSize( title.c_str() ).x + style.ItemSpacing.x };
        const f32 hintStart{ minimum.x + size.x - padding.x - ImGui::CalcTextSize( hint.c_str() ).x };

        if ( hintStart > titleEnd ) {
            draw->AddText( { hintStart, minimum.y + padding.y }, ImGui::GetColorU32( imgui::widget::GetQuietTextColor() ), hint.c_str() );
        }

        if ( !message.empty() ) {
            const ImVec2 corner{ minimum.x + padding.x, minimum.y + padding.y + ImGui::GetTextLineHeight() + style.ItemInnerSpacing.y };
            draw->AddText( nullptr, 0.0f, corner, ImGui::GetColorU32( ImGuiCol_Text ), message.c_str(), nullptr, wrap );
        }
    }

    // ---------------------------------------------------------------- Beside the text

    auto ScriptEditor::DrawMargin( const Document &document, const imgui::TextMarginLine &line ) -> void {
        auto &debugger{ LuaDebugger::Get() };
        const auto file{ GetFile( document.mPath ) };
        const auto number{ line.mLine + 1 };

        // It stops at the next line with code, which the debugger knows once the script is loaded.
        const auto getLine{ [&document]( const LuaBreakpoint &breakpoint ) {
            return breakpoint.mPlace > 0 && !document.mIsUnsaved ? breakpoint.mPlace : breakpoint.mLine;
        } };
        const auto &breakpoints{ debugger.GetBreakpoints( file ) };
        const auto found{ std::find_if( breakpoints.begin(), breakpoints.end(), [&]( const LuaBreakpoint &breakpoint ) { return getLine( breakpoint ) == number; } ) };
        const bool hasBreakpoint{ found != breakpoints.end() };
        const bool isWaiting{ hasBreakpoint && found->mPlace == 0 && mState->mRuntimeActive };

        const bool isPressed{ ImGui::InvisibleButton( "##Breakpoint", line.mSize ) };
        const bool isHovered{ ImGui::IsItemHovered() };
        auto *draw{ ImGui::GetWindowDrawList() };
        const f32 height{ line.mSize.y };
        const ImVec2 dot{ line.mPosition.x + 0.5f * height, line.mPosition.y + 0.5f * height };

        if ( hasBreakpoint || isHovered ) {
            const f32 opacity{ !hasBreakpoint ? kHintOpacity : isWaiting ? kWaitingOpacity : 1.0f };
            draw->AddCircleFilled( dot, kDotRadius * height, imgui::GetColorU32( imgui::ThemeColor::eError, opacity ) );
        }

        if ( const auto *call{ FindCall( *mState, file ) }; call && call->mLine == number ) {
            const bool isError{ debugger.GetStop()->mReason == LuaStopReason::eError };
            const auto color{ isError ? imgui::ThemeColor::eError : imgui::ThemeColor::eAccent };
            const auto corner{ ImGui::GetWindowPos() };
            draw->AddRectFilled( { corner.x, line.mPosition.y }, { corner.x + ImGui::GetWindowWidth(), line.mPosition.y + height }, imgui::GetColorU32( color, kLineOpacity ) );

            // An arrow that points at the text.
            const f32 size{ kArrowSize * height };
            const ImVec2 tip{ line.mPosition.x + line.mSize.x, dot.y };
            const f32 middle{ tip.x - 0.5f * size };
            const f32 half{ 0.5f * size };
            draw->AddRectFilled( { tip.x - size, tip.y - 0.3f * half }, { middle, tip.y + 0.3f * half }, imgui::GetColorU32( color ) );
            draw->AddTriangleFilled( { middle, tip.y - half }, tip, { middle, tip.y + half }, imgui::GetColorU32( color ) );
        }

        for ( const auto &value: document.mValues ) {
            if ( value.mLine == line.mLine ) {
                const auto end{ document.mText.GetTextEnd( line ) };
                draw->AddText( { end.x + kValueGap * height, end.y }, imgui::GetColorU32( imgui::ThemeColor::eAccent, 0.7f ), value.mText.c_str() );
            }
        }

        if ( isPressed ) {
            debugger.ToggleBreakpoint( file, hasBreakpoint ? found->mLine : number );
        }
    }

    // ---------------------------------------------------------------- Breakpoints

    // Somebody else can change them, such as the Debugger panel, or a program that is connected.
    auto ScriptEditor::RefreshBreakpoints( Document &document ) -> void {
        eastl::vector<i32> lines{};

        for ( const auto &breakpoint: LuaDebugger::Get().GetBreakpoints( GetFile( document.mPath ) ) ) {
            lines.push_back( breakpoint.mLine - 1 );
        }

        if ( lines != document.mBreakpoints ) {
            document.mText.SetMarkedLines( lines );
            document.mBreakpoints = eastl::move( lines );
        }
    }

    // They move with the text they are beside.
    auto ScriptEditor::KeepBreakpoints( Document &document ) -> void {
        auto marked{ document.mText.GetMarkedLines() };

        if ( marked == document.mBreakpoints ) {
            return;
        }

        std::vector<i32> lines{};

        for ( const auto line: marked ) {
            lines.push_back( line + 1 );
        }

        document.mBreakpoints = eastl::move( marked );
        LuaDebugger::Get().SetBreakpoints( GetFile( document.mPath ), lines );
    }

    // ---------------------------------------------------------------- Values behind the lines

    MKT_NODISCARD static auto IsNameLetter( const char letter ) -> bool {
        return ( letter >= 'a' && letter <= 'z' ) || ( letter >= 'A' && letter <= 'Z' ) || ( letter >= '0' && letter <= '9' ) || letter == '_' || letter == '.';
    }

    // What a line sets: "left" in `local left: number = 5`, "self.Health" in `self.Health -= 7`. Empty for any other line.
    MKT_NODISCARD static auto FindName( std::string_view line ) -> std::string_view {
        static constexpr std::string_view kSpaces{ " \t" };
        static constexpr std::string_view kLocal{ "local " };
        static constexpr std::string_view kSigns{ "+-*/%^." };

        const auto skipSpaces{ [&line] { line.remove_prefix( std::min( line.find_first_not_of( kSpaces ), line.size() ) ); } };
        skipSpaces();

        if ( line.starts_with( kLocal ) ) {
            line.remove_prefix( kLocal.size() );
            skipSpaces();
        }

        usize length{};

        while ( length < line.size() && IsNameLetter( line[length] ) ) {
            ++length;
        }

        const auto name{ line.substr( 0, length ) };
        line.remove_prefix( length );
        skipSpaces();

        // Its type.
        if ( line.starts_with( ':' ) ) {
            line.remove_prefix( std::min( line.find( '=' ), line.size() ) );
        }

        while ( !line.empty() && kSigns.find( line.front() ) != std::string_view::npos ) {
            line.remove_prefix( 1 );
        }

        return line.starts_with( '=' ) && !line.starts_with( "==" ) ? name : std::string_view{};
    }

    auto ScriptEditor::RefreshValues( Document &document ) -> void {
        auto &debugger{ LuaDebugger::Get() };
        const auto *call{ FindCall( *mState, GetFile( document.mPath ) ) };

        // What is written there has to be what runs.
        if ( !call || document.mIsUnsaved ) {
            document.mValues.clear();
            document.mValuesStop = 0;
            return;
        }

        if ( document.mValuesStop == debugger.GetStopCount() && document.mValuesCall == mState->mDebuggedCall ) {
            return;
        }

        MKT_BEGIN_PROFILER();
        document.mValuesStop = debugger.GetStopCount();
        document.mValuesCall = mState->mDebuggedCall;
        document.mValues.clear();

        const auto variables{ debugger.GetVariables( mState->mDebuggedCall ) };
        eastl::vector<eastl::string> seen{};

        // Upwards to where the function begins. Of two lines that set the same, the later one counts.
        for ( i32 line{ call->mLine - 2 }; line >= glm::max( call->mLine - kMostLinesWithValues, 0 ); --line ) {
            const auto text{ document.mText.GetLineText( line ) };

            if ( text.find( "function" ) != eastl::string::npos ) {
                break;
            }

            const auto name{ FindName( { text.data(), text.size() } ) };
            const eastl::string key{ name.data(), name.size() };

            if ( name.empty() || eastl::find( seen.begin(), seen.end(), key ) != seen.end() ) {
                continue;
            }

            seen.push_back( key );
            const auto variable{ std::find_if( variables.begin(), variables.end(), [name]( const scripting::LuaVariable &other ) { return other.mName == name; } ) };
            const bool isMember{ name.find( '.' ) != std::string_view::npos };

            if ( variable == variables.end() && !isMember ) {
                continue;
            }

            const auto value{ variable != variables.end() ? *variable : debugger.Evaluate( mState->mDebuggedCall, std::string{ name } ) };

            if ( value.mType.empty() ) {
                continue;
            }

            const auto shown{ value.mValue.size() > kLongestValue ? value.mValue.substr( 0, kLongestValue ) + "..." : value.mValue };
            const auto shortName{ name.substr( name.rfind( '.' ) + 1 ) };
            document.mValues.push_back( {
                .mLine = line,
                .mText = string::Format( "{} = {}", shortName, shown ),
            } );
        }
    }
}// namespace mikoto::editor
