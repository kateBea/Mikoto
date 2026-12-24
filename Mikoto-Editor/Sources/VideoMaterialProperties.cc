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

#include <initializer_list>

#include <EASTL/string.h>

#include <glm/gtc/type_ptr.hpp>

#include <Assets/AssetRegistryService.hh>

#include <Core/String.hh>

#include <Filesystem/FileSystem.hh>

#include <Logging/Logger.hh>

#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>

#include <Text/LocalizationService.hh>

#include <Application/PropertyWidgets.hh>
#include <Application/VideoMaterialProperties.hh>

namespace mikoto::editor {

    using namespace mikoto::core;
    using namespace mikoto::material;

    // Localized names of a video material enum's values, "\0"-separated for ImGui::Combo.
    static auto MakeComboItems( std::initializer_list<cstr> keys ) -> eastl::string {
        eastl::string items{};

        for ( const auto key: keys ) {
            items += MKT_LOC( key );
            items.push_back( '\0' );
        }

        return items;
    }

    template<typename Enum>
    static auto DrawVideoEnum( cstr label, Enum &value, const eastl::string &items ) -> bool {
        auto index{ static_cast<int>( value ) };

        if ( DrawComboProperty( MKT_LOC( label ), &index, items.c_str() ) ) {
            value = static_cast<Enum>( index );
            return true;
        }

        return false;
    }

    static auto DrawVideoColor( cstr label, float3 &value ) -> bool {
        return DrawColorProperty( MKT_LOC( label ), glm::value_ptr( value ) );
    }

    // A setting the graph sets: shown, but its authored value is not what screens use.
    static auto BeginGraphDriven( const bool driven ) -> void {
        ImGui::BeginDisabled( driven );
    }

    static auto EndGraphDriven( const bool driven ) -> void {
        ImGui::EndDisabled();

        if ( driven && ImGui::IsItemHovered( ImGuiHoveredFlags_AllowWhenDisabled ) ) {
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "video_material_set_by_graph" ).c_str() );
        }
    }

    auto DrawVideoMaterialProperties( VideoMaterial &material ) -> bool {
        auto value{ material.GetAuthored() };
        const bool tintFromGraph{ material.IsSetByGraph( VideoGraphSetting::eTint ) };
        const bool luminanceFromGraph{ material.IsSetByGraph( VideoGraphSetting::eLuminance ) };
        bool changed{};

        if ( ImGui::CollapsingHeader( string::Format( "{}###VideoMaterialOutput", MKT_LOC( "video_material_output" ) ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
            changed |= DrawVideoEnum( "video_material_mode", value.mMode,
                MakeComboItems( { "video_material_mode_emissive", "video_material_mode_base_color", "video_material_mode_both" } ) );

            BeginGraphDriven( luminanceFromGraph );
            changed |= DrawFloatProperty( MKT_LOC( "video_material_luminance" ), &value.mLuminance, { 0.0f, 10000.0f }, "%.0f nits" );
            EndGraphDriven( luminanceFromGraph );

            changed |= DrawFloatProperty( MKT_LOC( "video_material_exposure" ), &value.mExposure, { -6.0f, 6.0f }, "%.2f EV" );
            changed |= DrawFloatProperty( MKT_LOC( "video_material_contrast" ), &value.mContrast, { 0.0f, 3.0f }, "%.2f" );
            changed |= DrawFloatProperty( MKT_LOC( "video_material_saturation" ), &value.mSaturation, { 0.0f, 3.0f }, "%.2f" );

            BeginGraphDriven( tintFromGraph );
            changed |= DrawVideoColor( "video_material_tint", value.mTint );
            EndGraphDriven( tintFromGraph );
        }

        if ( ImGui::CollapsingHeader( string::Format( "{}###VideoMaterialMapping", MKT_LOC( "video_material_mapping" ) ).c_str() ) ) {
            changed |= DrawVideoEnum( "video_material_fit", value.mFit,
                MakeComboItems( { "video_material_fit_stretch", "video_material_fit_fit", "video_material_fit_fill" } ) );
            changed |= DrawVideoEnum( "video_material_rotation", value.mRotation, MakeComboItems( { "video_material_rotation_0", "video_material_rotation_90",
                                                                                                    "video_material_rotation_180", "video_material_rotation_270" } ) );
            changed |= DrawFloatProperty( MKT_LOC( "video_material_screen_aspect" ), &value.mScreenAspect, { 0.25f, 4.0f }, "%.3f" );
            changed |= DrawFloatVectorProperty( MKT_LOC( "video_material_crop" ), &value.mCrop.x, 4, { 0.0f, 1.0f } );
            changed |= imgui::widget::ToggleSwitch( MKT_LOC( "video_material_flip_x" ).c_str(), value.mFlipX );
            changed |= imgui::widget::ToggleSwitch( MKT_LOC( "video_material_flip_y" ).c_str(), value.mFlipY );
            changed |= imgui::widget::ToggleSwitch( MKT_LOC( "video_material_mipmaps" ).c_str(), value.mMipmaps );
            changed |= DrawVideoColor( "video_material_border", value.mBorderColor );
        }

        if ( ImGui::CollapsingHeader( string::Format( "{}###VideoMaterialOffState", MKT_LOC( "video_material_off_state" ) ).c_str() ) ) {
            changed |= DrawVideoEnum( "video_material_when_stopped", value.mOffState,
                MakeComboItems( { "video_material_off_color", "video_material_poster_frame", "video_material_last_frame" } ) );
            changed |= DrawFloatProperty( MKT_LOC( "video_material_fade" ), &value.mFadeSeconds, { 0.0f, 5.0f }, "%.2f s" );
            changed |= DrawVideoColor( "video_material_off_color", value.mOffColor );
        }

        if ( ImGui::CollapsingHeader( string::Format( "{}###VideoMaterialDisplay", MKT_LOC( "video_material_display" ) ).c_str() ) ) {
            changed |= DrawVideoEnum( "video_material_look", value.mLook,
                MakeComboItems( { "video_material_look_none", "video_material_look_lcd", "video_material_look_led", "video_material_look_crt" } ) );
            changed |= DrawFloatProperty( MKT_LOC( "video_material_look_strength" ), &value.mLookStrength, { 0.0f, 1.0f }, "%.2f" );

            if ( value.mLook == VideoDisplayLook::eCrt ) {
                changed |= DrawFloatProperty( MKT_LOC( "video_material_curvature" ), &value.mCurvature, { 0.0f, 0.5f }, "%.2f" );
                changed |= DrawFloatProperty( MKT_LOC( "video_material_vignette" ), &value.mVignette, { 0.0f, 1.0f }, "%.2f" );
            }

            changed |= DrawFloatProperty( MKT_LOC( "video_material_view_angle" ), &value.mViewAngleFalloff, { 0.0f, 1.0f }, "%.2f" );
        }

        if ( changed ) {
            material.SetAuthored( value );
        }

        return changed;
    }

    auto IsVideoMaterialFile( const filesystem::Path &path ) -> bool {
        const auto material{ asset::AssetRegistryService::Get()->LoadNow<asset::Material>( path ).GetResource() };
        return dynamic_cast<const VideoMaterial *>( material.GetPtr() ) != nullptr;
    }

    auto SaveVideoMaterial( const VideoMaterial &material ) -> bool {
        try {
            material.Serialize( material.GetSourcePath() );
            return true;
        } catch ( const std::exception &error ) {
            MKT_CORE_LOGGER_ERROR( "Cannot save video material '{}': {}", material.GetSourcePath().GetC_Str(), error.what() );
            return false;
        }
    }

    auto SaveVideoMaterialAs( VideoMaterial &material ) -> filesystem::Path {
        const auto file{ filesystem::SaveFileDialog( "Video.mktmtl", { { MKT_LOC( "video_material" ).c_str(), "mktmtl" } } ) };

        if ( file.IsEmpty() ) {
            return {};
        }

        material.SetName( file.GetStem() );

        try {
            material.Serialize( file );
            return file;
        } catch ( const std::exception &error ) {
            MKT_CORE_LOGGER_ERROR( "Cannot save video material '{}': {}", file.GetC_Str(), error.what() );
            return {};
        }
    }
}// namespace mikoto::editor
