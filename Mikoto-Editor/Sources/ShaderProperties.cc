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


#include <cfloat>
#include <cstdlib>

#include <EASTL/array.h>

#include <glm/common.hpp>

#include <imgui.h>

#include <Application/EditorState.hh>
#include <Application/PropertyWidgets.hh>
#include <Application/ShaderProperties.hh>
#include <Application/TextureSlot.hh>

#include <Assets/AssetRegistryService.hh>
#include <Assets/AssetTexture.hh>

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

    // Buffers, pictures that the shader writes, and matrices.
    static auto IsOfScripts( const shaders::ShaderParameter &parameter ) -> bool {
        return parameter.mType == ShaderValueType::eMatrix || ( parameter.IsResource() && parameter.mType != ShaderValueType::eTexture );
    }

    auto DrawShaderParameters( const shaders::ShaderParameterLayout &layout, material::ScreenEffectSettings &settings ) -> bool {
        if ( layout.mParameters.empty() || !BeginPropertyTable( "##ShaderParameters" ) ) {
            return false;
        }

        bool changed{};

        for ( const auto &parameter: layout.mParameters ) {
            NextProperty( parameter.mName, shaders::GetTypeName( parameter ) );
            ImGui::PushID( parameter.mName.c_str() );

            if ( IsOfScripts( parameter ) ) {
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

    // At the right end of the line, before @p trailing pixels.
    static auto PlaceAtEnd( const core::f32 width, const core::f32 trailing ) -> void {
        ImGui::SameLine( glm::max( ImGui::GetContentRegionMax().x - width - trailing, 0.0f ) );
    }

    static auto DrawImageParameter( const shaders::ShaderParameter &parameter, material::ScreenEffectSettings &settings ) -> bool {
        const auto *known{ settings.FindValue( parameter.mName ) };
        const auto path{ known ? known->mTexture : filesystem::Path{} };
        rhi::TextureHandle texture{};

        if ( !path.IsEmpty() ) {
            const auto image{ asset::AssetRegistryService::Get()->Load<asset::Texture>( asset::TextureLoadDescription{
                .mPath = path,
                .mKind = asset::TextureKind::eColor,
            } ).GetIfReady() };
            texture = image ? rhi::TextureHandle{ image->GetResource() } : texture;
        }

        const auto edit{ DrawTextureSlot( {
            .mName = parameter.mName,
            .mTexture = texture,
            .mPath = path,
        } ) };

        if ( edit.mIsRemoved ) {
            settings.RemoveValue( parameter.mName );
        }
        else if ( !edit.mPicked.IsEmpty() ) {
            settings.SetValue( material::ScreenEffectValue{
                .mName = parameter.mName,
                .mTexture = edit.mPicked,
            } );
        }

        return edit.mIsRemoved || !edit.mPicked.IsEmpty();
    }

    // The whole width in the color; a click opens the picker with its numbers.
    static auto DrawColorField( const shaders::ShaderParameter &parameter, core::float4 &color ) -> bool {
        static constexpr core::cstr kPicker{ "Picker" };
        const bool hasAlpha{ parameter.mComponents > 3 };
        const auto flags{ ImGuiColorEditFlags_HDR | ImGuiColorEditFlags_Float | ( hasAlpha ? ImGuiColorEditFlags_AlphaPreviewHalf : ImGuiColorEditFlags_NoAlpha ) };
        bool changed{};

        if ( ImGui::ColorButton( "##Color", { color.x, color.y, color.z, hasAlpha ? color.w : 1.0f }, flags, { ImGui::GetContentRegionAvail().x, ImGui::GetFrameHeight() } ) ) {
            ImGui::OpenPopup( kPicker );
        }

        if ( ImGui::BeginPopup( kPicker ) ) {
            changed = hasAlpha ? ImGui::ColorPicker4( "##Picker", &color.x, flags ) : ImGui::ColorPicker3( "##Picker", &color.x, flags );
            ImGui::EndPopup();
        }

        return changed;
    }

    // The value beside the name: a field to drag or to type in for a single number, the numbers of a color to read.
    static auto DrawValueAtEnd( const shaders::ShaderParameter &parameter, core::float4 &numbers, const core::f32 trailing ) -> bool {
        static constexpr core::f32 kFieldWidth{ 5.5f }; // In font sizes.
        static constexpr core::f32 kStepsInRange{ 400.0f };

        if ( parameter.mIsColor && parameter.mComponents >= 3 ) {
            const auto text{ string::Format( "{:.2f}  {:.2f}  {:.2f}", numbers.x, numbers.y, numbers.z ) };
            PlaceAtEnd( ImGui::CalcTextSize( text.c_str() ).x, trailing );
            ImGui::TextDisabled( "%s", text.c_str() );
            return false;
        }

        if ( parameter.mComponents != 1 || parameter.mType != ShaderValueType::eFloat ) {
            return false;
        }

        const auto width{ ImGui::GetFontSize() * kFieldWidth };
        const auto speed{ parameter.mHasRange ? ( parameter.mMax - parameter.mMin ) / kStepsInRange : kDragSpeed };
        PlaceAtEnd( width, trailing );
        ImGui::SetNextItemWidth( width );

        return ImGui::DragFloat( "##Number", &numbers.x, speed, parameter.mHasRange ? parameter.mMin : 0.0f, parameter.mHasRange ? parameter.mMax : 0.0f, "%.3f",
            parameter.mHasRange ? ImGuiSliderFlags_AlwaysClamp : ImGuiSliderFlags_None );
    }

    static auto DrawNumberParameter( const shaders::ShaderParameter &parameter, material::ScreenEffectSettings &settings ) -> bool {
        const auto *known{ settings.FindValue( parameter.mName ) };
        const bool isOwn{ known == nullptr };
        auto numbers{ known ? known->mNumbers : parameter.mDefault };
        const auto side{ ImGui::GetFrameHeight() };

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( parameter.mName.c_str() );
        imgui::widget::TooltipText( shaders::GetTypeName( parameter ) );
        bool changed{ DrawValueAtEnd( parameter, numbers, isOwn ? 0.0f : side + ImGui::GetStyle().ItemInnerSpacing.x ) };
        bool isReset{};

        if ( !isOwn ) {
            PlaceAtEnd( side, 0.0f );
            isReset = imgui::widget::IconButton( "##Reset", ICON_MD_UNDO, { side, side } );
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "shader_parameter_reset" ).c_str() );
        }

        if ( parameter.mIsColor && parameter.mComponents >= 3 ) {
            changed |= DrawColorField( parameter, numbers );
        }
        else if ( parameter.mComponents != 1 || parameter.mType != ShaderValueType::eFloat ) {
            ImGui::SetNextItemWidth( -FLT_MIN );
            changed |= DrawNumbers( parameter, numbers );
        }
        else if ( parameter.mHasRange ) {
            changed |= imgui::widget::CircleSlider( "##Slider", &numbers.x, parameter.mMin, parameter.mMax );
        }

        if ( isReset ) {
            settings.RemoveValue( parameter.mName );
        }
        else if ( changed ) {
            settings.SetValue( material::ScreenEffectValue{
                .mName = parameter.mName,
                .mNumbers = numbers,
            } );
        }

        return changed || isReset;
    }

    auto DrawShaderParameterPage( const shaders::ShaderParameterLayout &layout, material::ScreenEffectSettings &settings ) -> bool {
        bool changed{};

        for ( const auto &parameter: layout.mParameters ) {
            ImGui::PushID( parameter.mName.c_str() );
            ImGui::Spacing();

            if ( IsOfScripts( parameter ) ) {
                const auto &text{ MKT_LOC( "shader_parameter_of_scripts" ) };
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted( parameter.mName.c_str() );
                imgui::widget::TooltipText( shaders::GetTypeName( parameter ) );
                PlaceAtEnd( ImGui::CalcTextSize( text.c_str() ).x, 0.0f );
                ImGui::TextDisabled( "%s", text.c_str() );
            }
            else if ( parameter.mType == ShaderValueType::eTexture ) {
                changed |= DrawImageParameter( parameter, settings );
            }
            else {
                changed |= DrawNumberParameter( parameter, settings );
            }

            ImGui::PopID();
        }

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
