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

#include <imgui.h>

#include <glm/gtc/type_ptr.hpp>

#include <Application/PropertyWidgets.hh>
#include <Application/TextInspector.hh>

#include <Assets/AssetMaterial.hh>
#include <Assets/AssetRegistryService.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/ImGuiWidget.hh>

#include <Logging/Logger.hh>

#include <Material/SurfaceMaterial.hh>

#include <Scene/Component.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    static constexpr const char *kMaterialPayload{ "CONTENT_BROWSER_TEXT_MATERIAL" };
    static constexpr const char *kEmFormat{ "%.3f em" };
    static constexpr const char *kMetreFormat{ "%.3f m" };

    // Sliders end here; the fields take more.
    static constexpr core::f32 kMaxSliderDepth{ 2.0f };
    static constexpr core::f32 kMaxSliderBevel{ 0.2f };

    static auto Label( const char *key ) -> eastl::string {
        return imgui::widget::LocalizedLabel( key, key );
    }

    static auto DrawColor( const char *key, core::float4 &color ) -> bool {
        return ImGui::ColorEdit4( PropertyLabel( Label( key ) ).c_str(), glm::value_ptr( color ), ImGuiColorEditFlags_AlphaBar );
    }

    static auto DrawLength( const char *key, core::f32 &length, core::f32 limit, const char *format ) -> bool {
        return DrawFloatProperty( Label( key ).c_str(), &length, { 0.0f, limit }, format, false );
    }

    auto TextInspector::DrawStyle( scene::TextComponent &text ) -> void {
        auto style{ text.GetStyle() };
        bool changed{ DrawColor( "inspector_color", style.mColor ) };

        changed |= DrawLength( "inspector_outline_width", style.mOutlineWidth, text::kMaxOutlineWidth, kEmFormat );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "inspector_outside_stroke_proportional_to_font_size_zero_disables_it_colour" ).c_str() );
        changed |= DrawColor( "inspector_outline_colour", style.mOutlineColor );

        changed |= DrawColor( "text_shadow_color", style.mShadowColor );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "text_effect_alpha_help" ).c_str() );

        if ( style.mShadowColor.a > 0.0f ) {
            changed |= DrawFloatVectorProperty( Label( "text_shadow_offset" ).c_str(), glm::value_ptr( style.mShadowOffset ), 2, { -text::kMaxShadowOffset, text::kMaxShadowOffset }, kEmFormat, true );
            changed |= DrawLength( "text_shadow_blur", style.mShadowBlur, text::kMaxShadowBlur, kEmFormat );
        }

        changed |= DrawColor( "text_glow_color", style.mGlowColor );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "text_effect_alpha_help" ).c_str() );

        if ( style.mGlowColor.a > 0.0f ) {
            changed |= DrawLength( "text_glow_radius", style.mGlowRadius, text::kMaxGlowRadius, kEmFormat );
        }

        if ( changed ) {
            text.SetStyle( style );
        }
    }

    // A surface material's name with buttons to choose and clear it; a material can also be dropped on it.
    static auto DrawSurface( const char *key, const material::MaterialHandle &current ) -> eastl::optional<material::MaterialHandle> {
        eastl::optional<material::MaterialHandle> chosen{};
        filesystem::Path path{};

        ImGui::PushID( key );
        imgui::widget::ReadOnlyField( PropertyLabel( MKT_LOC( key ) ).c_str(), current ? eastl::string_view{ current->GetName() } : eastl::string_view{}, MKT_LOC( "text_letter_material_default" ).c_str() );

        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( kMaterialPayload ) }; payload && payload->DataSize > 0 && static_cast<const char *>( payload->Data )[payload->DataSize - 1] == '\0' ) {
                path = filesystem::Path{ static_cast<const char *>( payload->Data ) };
            }

            ImGui::EndDragDropTarget();
        }

        if ( ImGui::Button( Label( "text_choose_letter_material" ).c_str() ) ) {
            const std::initializer_list<filesystem::FileDialogPair> filters{ { MKT_LOC( "inspector_mikoto_material" ).c_str(), "mktmtl" } };
            path = filesystem::OpenFileDialog( filters );
        }

        ImGui::SameLine();

        if ( ImGui::Button( Label( "inspector_clear_material" ).c_str() ) ) {
            chosen = material::MaterialHandle{};
        }

        if ( !path.IsEmpty() ) {
            try {
                const auto asset{ asset::AssetRegistryService::Get()->LoadNow<asset::Material>( path ).Get() };
                const auto material{ asset ? asset->GetResource() : material::MaterialHandle{} };

                if ( dynamic_cast<const material::SurfaceMaterial *>( material.GetPtr() ) ) {
                    chosen = material;
                }
                else {
                    MKT_CORE_LOGGER_WARN( "{} is not a surface material.", path.GetC_Str() );
                }
            } catch ( const std::exception &error ) {
                MKT_CORE_LOGGER_ERROR( "Cannot load the material {}: {}", path.GetC_Str(), error.what() );
            }
        }

        ImGui::PopID();
        return chosen;
    }

    auto TextInspector::DrawLetters( scene::TextComponent &text ) -> void {
        ImGui::SeparatorText( MKT_LOC( "text_letters" ).c_str() );

        bool castsShadows{ text.IsCastingShadows() };

        if ( DrawSwitchProperty( Label( "text_cast_shadows" ), castsShadows ) ) {
            text.SetCastShadows( castsShadows );
        }

        auto depth{ text.GetDepth() };

        if ( DrawLength( "text_depth", depth, kMaxSliderDepth, kMetreFormat ) ) {
            text.SetDepth( depth );
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "text_depth_help" ).c_str() );

        if ( !text.IsExtruded() ) {
            return;
        }

        auto bevel{ text.GetBevel() };

        if ( DrawLength( "text_bevel", bevel, kMaxSliderBevel, kMetreFormat ) ) {
            text.SetBevel( bevel );
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "text_bevel_help" ).c_str() );

        if ( auto material{ DrawSurface( "text_front_material", text.GetFrontMaterial() ) } ) {
            text.SetFrontMaterial( eastl::move( *material ) );
        }

        if ( auto material{ DrawSurface( "text_side_material", text.GetSideMaterial() ) } ) {
            text.SetSideMaterial( eastl::move( *material ) );
        }
    }
}// namespace mikoto::editor
