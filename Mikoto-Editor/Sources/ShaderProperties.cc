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


#include <cstdlib>

#include <EASTL/array.h>

#include <imgui.h>

#include <Application/EditorState.hh>
#include <Application/PropertyWidgets.hh>
#include <Application/ShaderProperties.hh>

#include <Core/String.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Graphics/Core/RenderSystem.hh>
#include <Graphics/Modules/Surfaces/UserShaderWorld.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    using namespace mikoto::core;
    using shaders::ShaderValueType;

    static constexpr core::cstr kImageDragPayload{ "CONTENT_BROWSER_TEXT_IMAGE" };

    // How far a number without a range moves for each pixel the mouse is dragged.
    static constexpr f32 kDragSpeed{ 0.01f };

    auto IsShaderFile( const filesystem::Path &path ) -> bool {
        return path.GetNormalizedExtension() == "slang";
    }

    // Slang writes the kind of error, then where, then the line itself with the message under it:
    //
    //     error[E30015]: undefined identifier
    //       --> C:/Game/Assets/Shaders/Flock.slang:21:44
    //        |
    //     21 |     bird.position += flock.sped;
    //        |                            ^^^^ undefined identifier 'sped'.
    auto FindShaderProblems( eastl::string_view error ) -> eastl::vector<ShaderProblem> {
        constexpr eastl::string_view kArrow{ "--> " };
        constexpr eastl::string_view kMark{ "^ " };

        eastl::vector<ShaderProblem> problems{};
        eastl::string title{};
        bool isDescribed{ true };

        while ( !error.empty() ) {
            const auto end{ error.find( '\n' ) };
            const auto line{ error.substr( 0, end ) };
            error = end == eastl::string_view::npos ? eastl::string_view{} : error.substr( end + 1 );

            if ( const auto start{ line.find( "error[" ) }; start != eastl::string_view::npos ) {
                const auto text{ line.find( ": ", start ) };
                title = text == eastl::string_view::npos ? line : line.substr( text + 2 );
                continue;
            }

            if ( const auto arrow{ line.find( kArrow ) }; arrow != eastl::string_view::npos && !title.empty() ) {
                const auto place{ line.substr( arrow + kArrow.size() ) };
                const auto column{ place.rfind( ':' ) };
                const auto row{ column == eastl::string_view::npos || column == 0 ? eastl::string_view::npos : place.rfind( ':', column - 1 ) };

                if ( row != eastl::string_view::npos ) {
                    problems.push_back( ShaderProblem{
                        .mFile = eastl::string{ place.substr( 0, row ) },
                        .mLine = std::atoi( eastl::string{ place.substr( row + 1, column - row - 1 ) }.c_str() ) - 1,
                        .mMessage = title,
                    } );
                    isDescribed = false;
                }

                continue;
            }

            // The first message under the line says more than the title.
            if ( const auto mark{ line.rfind( kMark ) }; mark != eastl::string_view::npos && !isDescribed ) {
                problems.back().mMessage = eastl::string{ line.substr( mark + kMark.size() ) };
                isDescribed = true;
            }
        }

        return problems;
    }

    static auto DrawNumbers( const shaders::ShaderParameter &parameter, float4 &numbers ) -> bool {
        const auto count{ static_cast<int>( parameter.mComponents ) };

        if ( parameter.mIsColor && count >= 3 ) {
            constexpr ImGuiColorEditFlags kFlags{ ImGuiColorEditFlags_HDR | ImGuiColorEditFlags_Float };
            return count == 3 ? ImGui::ColorEdit3( "##Value", &numbers.x, kFlags ) : ImGui::ColorEdit4( "##Value", &numbers.x, kFlags );
        }

        const bool isWhole{ parameter.mType != ShaderValueType::eFloat };
        const f32 minimum{ parameter.mHasRange ? parameter.mMin : 0.0f };
        const f32 maximum{ parameter.mHasRange ? parameter.mMax : 0.0f };

        if ( isWhole ) {
            eastl::array<int, 4> whole{ static_cast<int>( numbers.x ), static_cast<int>( numbers.y ), static_cast<int>( numbers.z ), static_cast<int>( numbers.w ) };
            const bool changed{ parameter.mHasRange ? ImGui::SliderScalarN( "##Value", ImGuiDataType_S32, whole.data(), count, eastl::array{ static_cast<int>( minimum ) }.data(), eastl::array{ static_cast<int>( maximum ) }.data() )
                                                    : ImGui::DragScalarN( "##Value", ImGuiDataType_S32, whole.data(), count ) };

            if ( changed ) {
                for ( glm::length_t component{}; component < 4; ++component ) {
                    const auto value{ whole[static_cast<usize>( component )] };
                    numbers[component] = static_cast<f32>( parameter.mType == ShaderValueType::eUint ? glm::max( value, 0 ) : value );
                }
            }

            return changed;
        }

        return parameter.mHasRange ? ImGui::SliderScalarN( "##Value", ImGuiDataType_Float, &numbers.x, count, &minimum, &maximum, "%.3f" )
                                   : ImGui::DragScalarN( "##Value", ImGuiDataType_Float, &numbers.x, count, kDragSpeed, nullptr, nullptr, "%.3f" );
    }

    // The file's name; dropping an image fills it.
    static auto DrawImageField( filesystem::Path &path ) -> bool {
        const auto name{ path.IsEmpty() ? MKT_LOC( "shader_drop_image" ) : eastl::string{ path.GetFilename() } };
        ( void )ImGui::Button( ( name + "##Image" ).c_str(), { ImGui::GetContentRegionAvail().x, 0.0f } );
        bool changed{};

        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( kImageDragPayload ) } ) {
                path = filesystem::Path{ static_cast<const char *>( payload->Data ) };
                changed = true;
            }

            ImGui::EndDragDropTarget();
        }

        return changed;
    }

    static auto DrawParameter( const shaders::ShaderParameter &parameter, material::ScreenEffectSettings &settings ) -> bool {
        const auto *known{ settings.FindValue( parameter.mName ) };
        const ImVec2 button{ ImGui::GetFrameHeight(), ImGui::GetFrameHeight() };

        material::ScreenEffectValue value{ known ? *known : material::ScreenEffectValue{
            .mName = parameter.mName,
            .mNumbers = parameter.mDefault,
        } };

        bool changed{};
        ImGui::SetNextItemWidth( -button.x - ImGui::GetStyle().ItemInnerSpacing.x );

        if ( parameter.mType == ShaderValueType::eTexture ) {
            ImGui::BeginChild( "##Field", { -button.x - ImGui::GetStyle().ItemInnerSpacing.x, button.y } );
            changed = DrawImageField( value.mTexture );
            ImGui::EndChild();
        }
        else {
            changed = DrawNumbers( parameter, value.mNumbers );
        }

        if ( changed ) {
            settings.SetValue( value );
        }

        // Back to the shader's own value.
        ImGui::SameLine( 0.0f, ImGui::GetStyle().ItemInnerSpacing.x );
        ImGui::BeginDisabled( known == nullptr );

        if ( imgui::widget::IconButton( "##Reset", ICON_MD_UNDO, button ) ) {
            settings.RemoveValue( parameter.mName );
            changed = true;
        }

        ImGui::EndDisabled();
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "shader_parameter_reset" ).c_str() );

        return changed;
    }

    auto DrawShaderParameters( const shaders::ShaderParameterLayout &layout, material::ScreenEffectSettings &settings ) -> bool {
        if ( layout.mParameters.empty() || !BeginPropertyTable( "##ShaderParameters" ) ) {
            return false;
        }

        bool changed{};

        for ( const auto &parameter: layout.mParameters ) {
            NextProperty( parameter.mName, shaders::GetTypeName( parameter ) );
            ImGui::PushID( parameter.mName.c_str() );

            const bool isOfScripts{ parameter.mType == ShaderValueType::eMatrix || ( parameter.IsResource() && parameter.mType != ShaderValueType::eTexture ) };

            if ( isOfScripts ) {
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled( "%s", MKT_LOC( "shader_parameter_of_scripts" ).c_str() );
            }
            else {
                changed |= DrawParameter( parameter, settings );
            }

            ImGui::PopID();
        }

        ImGui::EndTable();

        return changed;
    }

    static auto DrawShaderFile( material::ScreenEffectSettings &settings, EditorState &state ) -> bool {
        const ImVec2 button{ ImGui::GetFrameHeight(), ImGui::GetFrameHeight() };
        const f32 spacing{ ImGui::GetStyle().ItemInnerSpacing.x };
        const auto name{ settings.mShader.IsEmpty() ? MKT_LOC( "shader_drop_file" ) : eastl::string{ settings.mShader.GetFilename() } };
        const auto label{ PropertyLabel( imgui::widget::LocalizedLabel( "shader_file", "ScreenEffectShader" ), 2.0f * ( button.x + spacing ) ) };
        bool changed{};

        ( void )ImGui::Button( ( name + label ).c_str(), { ImGui::CalcItemWidth(), 0.0f } );

        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( kShaderDragPayload ) } ) {
                settings = material::ScreenEffectSettings{ .mShader = filesystem::Path{ static_cast<const char *>( payload->Data ) } };
                changed = true;
            }

            ImGui::EndDragDropTarget();
        }

        imgui::widget::ItemTooltip( "%s", settings.mShader.IsEmpty() ? MKT_LOC( "shader_file_help" ).c_str() : settings.mShader.GetC_Str() );
        ImGui::BeginDisabled( settings.mShader.IsEmpty() );
        ImGui::SameLine( 0.0f, spacing );

        if ( imgui::widget::IconButton( "##OpenShader", ICON_MD_OPEN_IN_NEW, button ) ) {
            state.mOpen.mShader.Request( settings.mShader );
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "shader_open" ).c_str() );
        ImGui::SameLine( 0.0f, spacing );

        if ( imgui::widget::IconButton( "##ClearShader", ICON_MD_CLOSE, button ) ) {
            settings = {};
            changed = true;
        }

        ImGui::EndDisabled();
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "shader_clear" ).c_str() );

        return changed;
    }

    static auto DrawEffectChoice( const shaders::ShaderReflection &reflection, material::ScreenEffectSettings &settings ) -> bool {
        const auto &shown{ settings.mEffect.empty() ? reflection.mEffects.front().mStruct : settings.mEffect };
        bool changed{};

        if ( ImGui::BeginCombo( PropertyLabel( imgui::widget::LocalizedLabel( "shader_effect", "ScreenEffect" ) ).c_str(), shown.c_str() ) ) {
            for ( const auto &effect: reflection.mEffects ) {
                if ( ImGui::Selectable( effect.mStruct.c_str(), effect.mStruct == shown ) ) {
                    settings.mEffect = effect.mStruct;
                    changed = true;
                }
            }

            ImGui::EndCombo();
        }

        return changed;
    }

    static auto DrawScreenEffect( material::PostProcessMaterial &material, EditorState &state ) -> bool {
        auto *shaders{ graphics::RenderSystem::Get().GetUserShaders() };

        if ( !shaders ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "shader_not_with_this_graphics_api" ).c_str() );
            return false;
        }

        auto settings{ material.GetScreenEffect() };
        bool changed{ DrawShaderFile( settings, state ) };

        if ( !settings.mShader.IsEmpty() ) {
            const auto shader{ shaders->Load( settings.mShader ) };
            const auto &reflection{ shader->GetReflection() };

            if ( shader->GetState() == graphics::UserShaderState::eCompiling ) {
                ImGui::TextDisabled( "%s", MKT_LOC( "shader_compiling" ).c_str() );
            }
            else if ( shader->GetState() == graphics::UserShaderState::eFailed ) {
                const imgui::ImGuiScopedColor color{ ImGuiCol_Text, imgui::GetColor( imgui::ThemeColor::eError ) };
                ImGui::TextWrapped( "%s", MKT_LOC( "shader_has_errors" ).c_str() );
            }
            else if ( reflection.mEffects.empty() ) {
                const imgui::ImGuiScopedColor color{ ImGuiCol_Text, imgui::GetColor( imgui::ThemeColor::eWarning ) };
                ImGui::TextWrapped( "%s", MKT_LOC( "shader_has_no_effect" ).c_str() );
            }

            if ( !reflection.mEffects.empty() ) {
                changed |= DrawEffectChoice( reflection, settings );
                const auto *layout{ settings.mEffect.empty() ? &reflection.mEffects.front() : reflection.FindEffect( settings.mEffect ) };

                if ( layout ) {
                    changed |= DrawShaderParameters( *layout, settings );
                }
            }
        }

        if ( changed ) {
            material.SetScreenEffect( settings );
        }

        return changed;
    }

    auto DrawPostProcessKind( material::PostProcessMaterial &material, EditorState &state ) -> bool {
        using material::PostProcessMaterialCategory;
        using material::PostProcessStage;

        bool changed{};
        auto category{ static_cast<int>( material.GetCategory() ) };
        const core::cstr categories[]{ MKT_LOC( "post_process_category_built_in" ).c_str(), MKT_LOC( "post_process_category_custom" ).c_str() };

        if ( ImGui::Combo( PropertyLabel( imgui::widget::LocalizedLabel( "post_process_category", "Category" ) ).c_str(), &category, categories, IM_ARRAYSIZE( categories ) ) ) {
            material.SetCategory( static_cast<PostProcessMaterialCategory>( category ) );
            changed = true;
        }

        auto stage{ static_cast<int>( material.GetStage() ) };
        const core::cstr stages[]{ MKT_LOC( "post_process_before_tone_mapping" ).c_str(), MKT_LOC( "post_process_after_tone_mapping" ).c_str() };

        if ( ImGui::Combo( PropertyLabel( imgui::widget::LocalizedLabel( "post_process_stage", "Stage" ) ).c_str(), &stage, stages, IM_ARRAYSIZE( stages ) ) ) {
            material.SetStage( static_cast<PostProcessStage>( stage ) );
            changed = true;
        }

        if ( material.GetCategory() == PostProcessMaterialCategory::eCustom ) {
            changed |= DrawScreenEffect( material, state );
        }

        return changed;
    }
}// namespace mikoto::editor
