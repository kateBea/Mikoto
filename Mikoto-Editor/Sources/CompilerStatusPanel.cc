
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


#include <slang.h>

#include <Text/LocalizationService.hh>

#include <Filesystem/Path.hh>

#include <Scripting/Behaviour/ScriptBuilder.hh>

#include <ImGui/Utility.hh>
#include <ImGui/ImGuiWidget.hh>

#include <Theme/PopupStyle.hh>

#include <Panels/CompilerStatusPanel.hh>

#include <Application/EditorState.hh>

#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/UserShaders/UserShader.hh>

#include <Scripting/Behaviour/ProjectScripts.hh>

namespace mikoto::editor {
    using ScriptBuilder = scripting::ScriptBuilder;

    // The order the panel lists them.
    static constexpr ScriptBuilder::Language kLanguages[]{ ScriptBuilder::Language::eCSharp, ScriptBuilder::Language::eNative, ScriptBuilder::Language::eLua };

    // How long a failed build's toast stays up.
    static constexpr double kFailedToastSeconds{ 8.0 };

    static constexpr ImVec2 kPanelSize{ 720.0f, 500.0f };
    static constexpr float kToastWidth{ 440.0f };
    static constexpr float kProgressHeight{ 7.0f };
    static constexpr float kProgressRounding{ 3.5f };

    // A build reports no percentage: a segment this share of the bar sweeps across it instead.
    static constexpr float kProgressSegment{ 0.28f };

    static auto GetLanguageName( ScriptBuilder::Language language ) -> eastl::string {
        switch ( language ) {
            case ScriptBuilder::Language::eCSharp:
                return MKT_LOC( "compiler_status_csharp_scripts" );
            case ScriptBuilder::Language::eNative:
                return MKT_LOC( "compiler_status_cpp_scripts" );
            default:
                return MKT_LOC( "compiler_status_lua_scripts" );
        }
    }

    CompilerStatusPanel::CompilerStatusPanel( const CompilerStatusPanelCreateInfo& info )
        : Panel{ "Compiler Status", "Compiler Status", info.mGroup, info.mIsToggleable },
          mState{ info.mState } {
        mPanelIsVisible = false;
    }

    auto CompilerStatusPanel::UpdateBuilds() -> void {
        for ( const auto language: kLanguages ) {
            ScriptBuilder::Get( language ).Update();
        }
    }

    auto CompilerStatusPanel::OnRender( core::f32 ) -> void {
        DrawBuildToast();

        if ( !mPanelIsVisible ) {
            return;
        }

        ImGui::SetNextWindowSize( kPanelSize, ImGuiCond_FirstUseEver );

        if ( !imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible ) ) {
            ImGui::End();
            return;
        }

        mPanelIsFocused = ImGui::IsWindowFocused();
        mPanelIsHovered = ImGui::IsWindowHovered();

        DrawBuilds();

        ImGui::SeparatorText( MKT_LOC( "compiler_status_shader_compiler" ).c_str() );
        ImGui::Text( "Slang: %s", spGetBuildTagString() );
        ImGui::TextWrapped( MKT_LOC( "compiler_status_runtime_shader_compilation_uses_slang_spir_v_reflection_uses_spirv" ).c_str() );
        DrawShaders();
        ImGui::End();
    }

    // The project's shaders that are in use; a mistake in one opens with its text.
    auto CompilerStatusPanel::DrawShaders() -> void {
        const auto* shaders{ renderer::RenderSystem::Get().GetUserShaders() };

        if ( !shaders || shaders->GetShaders().empty() ) {
            return;
        }

        ImGui::SeparatorText( MKT_LOC( "compiler_status_project_shaders" ).c_str() );

        for ( const auto& shader: shaders->GetShaders() ) {
            const auto name{ scripting::ProjectScripts::MakeRelative( shader->GetPath() ) };
            const auto& error{ shader->GetError() };

            if ( !mFilter.PassFilter( name.c_str() ) && !mFilter.PassFilter( error.c_str() ) ) {
                continue;
            }

            const auto* state{ shader->IsCompiling() ? "compiler_status_compiling" : error.empty() ? "compiler_status_succeeded" : "compiler_status_failed" };
            const auto flags{ error.empty() ? ImGuiTreeNodeFlags_Leaf : ImGuiTreeNodeFlags_DefaultOpen };
            ImGui::PushID( shader.get() );

            if ( ImGui::TreeNodeEx( "##Shader", flags, "%s: %s", name.c_str(), MKT_LOC( state ).c_str() ) ) {
                if ( !error.empty() ) {
                    if ( ImGui::Button( imgui::widget::LocalizedLabel( "shader_open", "OpenShader" ).c_str() ) ) {
                        mState->mOpen.mShader.Request( shader->GetPath() );
                    }

                    ImGui::SameLine();

                    if ( ImGui::Button( imgui::widget::LocalizedLabel( "compiler_status_copy_diagnostics", "Copy diagnostics" ).c_str() ) ) {
                        ImGui::SetClipboardText( error.c_str() );
                    }

                    ImGui::TextUnformatted( error.c_str() );
                }

                ImGui::TreePop();
            }

            ImGui::PopID();
        }
    }

    auto CompilerStatusPanel::DrawBuilds() -> void {
        ImGui::SeparatorText( MKT_LOC( "compiler_status_script_builds" ).c_str() );
        ImGui::TextWrapped( "%s", MKT_LOC( "compiler_status_script_builds_help" ).c_str() );

#if MIKOTO_ENABLE_DOTNET_SCRIPTING
        const filesystem::Path bridge{ "Resources/Scripting/Mikoto.ScriptCore.dll" };
        const filesystem::Path config{ "Resources/Scripting/Mikoto.ScriptCore.runtimeconfig.json" };
        ImGui::Text( MKT_LOC( "compiler_status_managed_bridge_runtime_configuration" ).c_str(), bridge.Exists() ? MKT_LOC( "compiler_status_found" ).c_str() : MKT_LOC( "compiler_status_missing" ).c_str(),
            config.Exists() ? MKT_LOC( "compiler_status_found" ).c_str() : MKT_LOC( "compiler_status_missing" ).c_str() );
#else
        ImGui::Text( MKT_LOC( "compiler_status_build_support" ).c_str(), MKT_LOC( "compiler_status_disabled_mikoto_enable_dotnet_scripting" ).c_str() );
#endif

        mFilter.Draw( MKT_LOC( "compiler_status_filter_source_or_diagnostics" ).c_str(), -1.0f );

        for ( const auto language: kLanguages ) {
            auto& builder{ ScriptBuilder::Get( language ) };
            const auto& result{ builder.GetLastResult() };
            const auto name{ GetLanguageName( language ) };

            ImGui::PushID( static_cast<int>( language ) );

            const char* state{ builder.IsBuilding() ? MKT_LOC( "compiler_status_compiling" ).c_str()
                    : !result                       ? MKT_LOC( "compiler_status_not_built" ).c_str()
                    : result->mSucceeded            ? MKT_LOC( "compiler_status_succeeded" ).c_str()
                                                    : MKT_LOC( "compiler_status_failed" ).c_str() };

            if ( ImGui::TreeNodeEx( "##Build", ImGuiTreeNodeFlags_DefaultOpen, "%s: %s", name.c_str(), state ) ) {
                ImGui::BeginDisabled( builder.IsBuilding() );

                if ( ImGui::Button( imgui::widget::LocalizedLabel( "compiler_status_build_now", "Build now" ).c_str() ) ) {
                    builder.RequestBuild();
                }

                ImGui::EndDisabled();

                if ( result ) {
                    ImGui::SameLine();

                    if ( ImGui::Button( imgui::widget::LocalizedLabel( "compiler_status_copy_diagnostics", "Copy diagnostics" ).c_str() ) ) {
                        ImGui::SetClipboardText( result->mOutput.c_str() );
                    }

                    ImGui::SameLine();
                    ImGui::TextDisabled( MKT_LOC( "compiler_status_build_seconds" ).c_str(), result->mSeconds );

                    const bool shown{ mFilter.PassFilter( result->mOutput.c_str() ) };
                    ImGui::TextWrapped( "%s", result->mOutput.empty() || !shown ? MKT_LOC( "compiler_status_no_diagnostics" ).c_str() : result->mOutput.c_str() );
                }

                ImGui::TreePop();
            }

            ImGui::PopID();
        }
    }

    // A build in progress shows a toast; a failed one keeps it up for a while. Successful builds
    // say so in the Console only, so Play never starts under a toast.
    auto CompilerStatusPanel::DrawBuildToast() -> void {
        const ScriptBuilder* shown{};
        core::usize shownIndex{};

        for ( core::usize index{}; index < kLanguageCount; ++index ) {
            const auto& builder{ ScriptBuilder::Get( kLanguages[index] ) };
            const auto& result{ builder.GetLastResult() };

            if ( builder.GetBuildCount() != mToastBuild[index] ) {
                mToastBuild[index] = builder.GetBuildCount();
                mToastUntil[index] = result && !result->mSucceeded ? ImGui::GetTime() + kFailedToastSeconds : 0.0;
            }

            if ( builder.IsBuilding() || ImGui::GetTime() < mToastUntil[index] ) {
                shown = &builder;
                shownIndex = index;
                break;
            }
        }

        if ( !shown ) {
            return;
        }

        const bool building{ shown->IsBuilding() };
        const auto name{ GetLanguageName( kLanguages[shownIndex] ) };

        const auto* viewport{ ImGui::GetMainViewport() };
        ImGui::SetNextWindowViewport( viewport->ID );
        ImGui::SetNextWindowPos( viewport->GetWorkCenter(), ImGuiCond_Always, { 0.5f, 0.5f } );
        ImGui::SetNextWindowSize( { kToastWidth, 0.0f } );
        const PopupStyle popupStyle{};

        if ( imgui::BeginWindow( "##ScriptBuildToast", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking |
                     ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing ) ) {
            ImGui::Text( MKT_LOC( building ? "compiler_status_building_scripts" : "compiler_status_scripts_failed" ).c_str(), name.c_str() );

            const auto position{ ImGui::GetCursorScreenPos() };
            const float width{ ImGui::GetContentRegionAvail().x };
            auto* draw{ ImGui::GetWindowDrawList() };
            draw->AddRectFilled( position, { position.x + width, position.y + kProgressHeight }, ImGui::GetColorU32( ImGuiCol_FrameBg ), kProgressRounding );

            if ( building ) {
                const auto time{ ImGui::GetTime() };
                const float phase{ static_cast<float>( time - static_cast<double>( static_cast<core::i64>( time ) ) ) };
                const float offset{ phase * width * ( 1.0f - kProgressSegment ) };
                draw->AddRectFilled( { position.x + offset, position.y }, { position.x + offset + width * kProgressSegment, position.y + kProgressHeight },
                    ImGui::GetColorU32( ImGuiCol_PlotHistogram ), kProgressRounding );
            }
            else {
                draw->AddRectFilled( position, { position.x + width, position.y + kProgressHeight }, imgui::GetColorU32( imgui::ThemeColor::eError ), kProgressRounding );
            }

            ImGui::Dummy( { width, kProgressHeight * 2.0f } );
        }

        ImGui::End();
    }
}
