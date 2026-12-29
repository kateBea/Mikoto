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

#include <Application/SettingsForm.hh>
#include <Application/VideoMaterialProperties.hh>

namespace mikoto::editor {

    using namespace mikoto::core;
    using namespace mikoto::material;

    static constexpr SettingRange kStopsRange{ .mMinimum = -6.0f, .mMaximum = 6.0f, .mFormat = "%.2f EV" };
    static constexpr SettingRange kLuminanceRange{ .mMaximum = 10000.0f, .mFormat = "%.0f nits", .mFlags = ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic };
    static constexpr SettingRange kFactorRange{ .mMaximum = 3.0f };
    static constexpr SettingRange kCurvatureRange{ .mMaximum = 0.5f };
    static constexpr SettingRange kFadeRange{ .mMaximum = 5.0f, .mFormat = "%.2f s" };
    static constexpr SettingRange kAspectRange{ .mMinimum = 0.25f, .mMaximum = 4.0f };

    static auto DrawColorRow( SettingsForm &form, const cstr key, float3 &value, const float3 &standard, const cstr helpKey = nullptr ) -> void {
        ( void )form.Row( key, value == standard, helpKey, [&] { return ImGui::ColorEdit3( "##Value", glm::value_ptr( value ), ImGuiColorEditFlags_Float ); }, [&] { value = standard; } );
    }

    template<typename Enum, usize Count>
    static auto DrawEnumRow( SettingsForm &form, const cstr key, Enum &value, const Enum standard, const cstr ( &names )[Count] ) -> void {
        static_assert( Count == static_cast<usize>( Enum::eCount ) );
        eastl::array<SettingOption, Count> options{};

        for ( usize index{}; index < Count; ++index ) {
            options[index].mKey = names[index];
        }

        ( void )form.Choice( key, value, standard, options );
    }

    static auto DrawScreenLook( VideoMaterialDescription &value, const VideoMaterialDescription &standard ) -> bool {
        SettingsForm form{};
        form.BeginPage( "video_material_display" );
        DrawEnumRow( form, "video_material_look", value.mLook, standard.mLook, { "video_material_look_none", "video_material_look_lcd", "video_material_look_led", "video_material_look_crt" } );

        if ( value.mLook != VideoDisplayLook::eNone ) {
            ( void )form.Slider( "video_material_look_strength", value.mLookStrength, standard.mLookStrength, {} );
        }

        if ( value.mLook == VideoDisplayLook::eCrt ) {
            ( void )form.Slider( "video_material_curvature", value.mCurvature, standard.mCurvature, kCurvatureRange );
            ( void )form.Slider( "video_material_vignette", value.mVignette, standard.mVignette, {} );
        }

        ( void )form.Slider( "video_material_view_angle", value.mViewAngleFalloff, standard.mViewAngleFalloff, {} );
        return form.HasChanged();
    }

    // What the graph sets shows, but screens don't use the value from here.
    static auto DrawLightAndPicture( const VideoMaterial &material, VideoMaterialDescription &value, const VideoMaterialDescription &standard ) -> bool {
        const auto findHelp{ []( const bool isFromGraph ) -> cstr { return isFromGraph ? "video_material_set_by_graph" : nullptr; } };
        bool isEdited{};

        if ( imgui::widget::Section( "video_material_output", true ) ) {
            const bool isFromGraph{ material.IsSetByGraph( VideoGraphSetting::eLuminance ) };
            SettingsForm form{};
            form.BeginPage( "video_material_output" );
            DrawEnumRow( form, "video_material_mode", value.mMode, standard.mMode, { "video_material_mode_emissive", "video_material_mode_base_color", "video_material_mode_both" } );

            const SettingsForm::Enabled isOwn{ form, !isFromGraph };
            ( void )form.Slider( "video_material_luminance", value.mLuminance, standard.mLuminance, kLuminanceRange, findHelp( isFromGraph ) );
            isEdited |= form.HasChanged();
        }

        if ( imgui::widget::Section( "video_material_picture" ) ) {
            const bool isFromGraph{ material.IsSetByGraph( VideoGraphSetting::eTint ) };
            SettingsForm form{};
            form.BeginPage( "video_material_picture" );
            ( void )form.Slider( "video_material_exposure", value.mExposure, standard.mExposure, kStopsRange );
            ( void )form.Slider( "video_material_contrast", value.mContrast, standard.mContrast, kFactorRange );
            ( void )form.Slider( "video_material_saturation", value.mSaturation, standard.mSaturation, kFactorRange );

            const SettingsForm::Enabled isOwn{ form, !isFromGraph };
            DrawColorRow( form, "video_material_tint", value.mTint, standard.mTint, findHelp( isFromGraph ) );
            isEdited |= form.HasChanged();
        }

        return isEdited;
    }

    static auto DrawFit( VideoMaterialDescription &value, const VideoMaterialDescription &standard ) -> bool {
        SettingsForm form{};
        form.BeginPage( "video_material_mapping" );
        DrawEnumRow( form, "video_material_fit", value.mFit, standard.mFit, { "video_material_fit_stretch", "video_material_fit_fit", "video_material_fit_fill" } );
        DrawEnumRow( form, "video_material_rotation", value.mRotation, standard.mRotation, { "video_material_rotation_0", "video_material_rotation_90", "video_material_rotation_180", "video_material_rotation_270" } );
        ( void )form.Slider( "video_material_screen_aspect", value.mScreenAspect, standard.mScreenAspect, kAspectRange );
        ( void )form.Row( "video_material_crop", value.mCrop == standard.mCrop, nullptr,
            [&] { return ImGui::DragFloat4( "##Value", glm::value_ptr( value.mCrop ), 0.005f, 0.0f, 1.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp ); }, [&] { value.mCrop = standard.mCrop; } );
        ( void )form.Switch( "video_material_flip_x", value.mFlipX, standard.mFlipX );
        ( void )form.Switch( "video_material_flip_y", value.mFlipY, standard.mFlipY );
        ( void )form.Switch( "video_material_mipmaps", value.mMipmaps, standard.mMipmaps );
        DrawColorRow( form, "video_material_border", value.mBorderColor, standard.mBorderColor );
        return form.HasChanged();
    }

    static auto DrawOffState( VideoMaterialDescription &value, const VideoMaterialDescription &standard ) -> bool {
        SettingsForm form{};
        form.BeginPage( "video_material_off_state" );
        DrawEnumRow( form, "video_material_when_stopped", value.mOffState, standard.mOffState, { "video_material_off_color", "video_material_poster_frame", "video_material_last_frame" } );
        ( void )form.Slider( "video_material_fade", value.mFadeSeconds, standard.mFadeSeconds, kFadeRange );
        DrawColorRow( form, "video_material_off_color", value.mOffColor, standard.mOffColor );
        return form.HasChanged();
    }

    auto DrawVideoMaterialProperties( VideoMaterial &material ) -> bool {
        const VideoMaterialDescription standard{};
        auto value{ material.GetAuthored() };
        bool isEdited{};

        if ( imgui::widget::Section( "video_material_display", true ) ) {
            isEdited |= DrawScreenLook( value, standard );
        }

        isEdited |= DrawLightAndPicture( material, value, standard );

        if ( imgui::widget::Section( "video_material_mapping" ) ) {
            isEdited |= DrawFit( value, standard );
        }

        if ( imgui::widget::Section( "video_material_off_state" ) ) {
            isEdited |= DrawOffState( value, standard );
        }

        if ( isEdited ) {
            material.SetAuthored( value );
        }

        return isEdited;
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
