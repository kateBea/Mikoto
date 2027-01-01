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

#include <cmath>

#include <imgui.h>

#include <glm/glm.hpp>

#include <Application/AnimeMaterials.hh>
#include <Application/LightSourceWidgets.hh>
#include <Application/OpenPbrProperties.hh>
#include <Application/PropertyWidgets.hh>

#include <ImGui/ImGuiWidget.hh>

#include <Material/OpenPbr.hh>

#include <Renderer/Core/LightUnits.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using material::MapType;
    using material::OpenPbrParameters;
    using material::SurfaceMaterial;
    using material::SurfaceModel;

    // Slider tracks. Values typed in may go past them where OpenPBR allows ( an IOR, a depth ).
    static constexpr float2 kUnit{ 0.0f, 1.0f };
    static constexpr float2 kThicknessRange{ 0.0f, 0.1f };
    static constexpr float2 kSignedUnit{ -1.0f, 1.0f };
    static constexpr float2 kIorRange{ 1.0f, 3.0f };
    static constexpr float2 kDepthRange{ 0.0f, 10.0f };
    static constexpr float2 kRadiusRange{ 0.0f, 1.0f };
    static constexpr float2 kAbbeRange{ 9.0f, 91.0f };
    static constexpr float2 kFilmThicknessRange{ 0.0f, 2.0f };
    static constexpr float2 kLuminanceRange{ 0.0f, 100000.0f };
    static constexpr float2 kBrightnessRange{ 0.0f, 10.0f };

    // What emission starts with, in nits, when it no longer follows the exposure: a screen's white.
    static constexpr f32 kScreenLuminance{ 100.0f };
    static constexpr float2 kNormalScaleRange{ 0.0f, 10.0f };
    static constexpr float2 kSpecularWeightRange{ 0.0f, 2.0f };
    static constexpr float2 kContourWidthRange{ 0.0f, 12.0f };
    static constexpr float2 kToonSoftnessRange{ 0.001f, 1.0f };
    static constexpr float2 kComplexEtaRange{ 0.0001f, 100.0f };
    static constexpr float2 kComplexKRange{ 0.0f, 100.0f };
    static constexpr i32 kMinimumCellBands{ 2 };
    static constexpr i32 kMaximumCellBands{ 16 };

    // Presets, in SurfaceMaterial's Apply*Preset order.
    static constexpr cstr kDielectricPresets[]{ "material_air", "material_water", "material_ice", "material_quartz", "material_glass",
        "material_sapphire", "material_diamond" };
    static constexpr cstr kConductorPresets[]{ "material_gold", "material_copper", "material_silver", "material_aluminum" };
    static constexpr cstr kSubsurfacePresets[]{ "material_skin1", "material_skin2", "material_marble", "material_milk" };

    // Whole materials: skin, eye.
    static constexpr cstr kSurfacePresets[]{ "material_skin", "material_eye" };
    static constexpr i32 kSkinPreset{ 0 };

    // Role names, in MapType order.
    static constexpr cstr kMapTypeLabels[material::kMapTypeCount]{
        "openpbr_role_base_color", "openpbr_role_metalness_roughness", "openpbr_role_metalness", "openpbr_role_roughness",
        "openpbr_role_specular_weight", "openpbr_role_specular_color", "openpbr_role_normal", "openpbr_role_coat_weight",
        "openpbr_role_coat_roughness", "openpbr_role_coat_normal", "openpbr_role_fuzz_color", "openpbr_role_fuzz_roughness",
        "openpbr_role_transmission_weight", "openpbr_role_thin_film_thickness", "openpbr_role_emission", "openpbr_role_occlusion",
        "openpbr_role_height", "openpbr_role_light_map", "openpbr_role_face_shadow",
    };

    auto GetMapTypeLabel( const MapType type ) -> cstr {
        const auto index{ static_cast<usize>( type ) };
        return index < material::kMapTypeCount ? kMapTypeLabels[index] : "inspector_mesh_unknown_map";
    }

    MKT_NODISCARD static auto Label( const cstr key ) -> eastl::string {
        return imgui::widget::LocalizedLabel( key );
    }

    // A preset combo whose preview names the material's choice; -1 until one is picked.
    template<usize Count>
    MKT_NODISCARD static auto PresetCombo( const cstr ( &keys )[Count] ) -> i32 {
        i32 result{ -1 };

        if ( ImGui::BeginCombo( PropertyLabel( Label( "material_preset" ) ).c_str(), MKT_LOC( "material_choose_preset" ).c_str() ) ) {
            for ( usize index{}; index < Count; ++index ) {
                if ( ImGui::Selectable( MKT_LOC( keys[index] ).c_str() ) ) {
                    result = as<i32>( index );
                }
            }

            ImGui::EndCombo();
        }

        return result;
    }

    // A group of parameters; open by default when the material uses it.
    MKT_NODISCARD static auto BeginGroup( const cstr key, const bool used ) -> bool {
        return ImGui::CollapsingHeader( Label( key ).c_str(), used ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None );
    }

    static auto DrawTexture( const MaterialTextureSlot &slot, const MapType type, const cstr key ) -> void {
        if ( slot ) {
            ImGui::PushID( static_cast<i32>( type ) );
            slot( type, MKT_LOC( key ).c_str() );
            ImGui::PopID();
        }
    }

    static auto DrawBase( SurfaceMaterial &material, OpenPbrParameters &p, const MaterialTextureSlot &slot ) -> bool {
        bool changed{};

        if ( !BeginGroup( "openpbr_base", true ) ) {
            return false;
        }

        ImGui::PushID( "Base" );
        changed |= DrawFloatProperty( Label( "openpbr_weight" ), &p.mBase.mWeight, kUnit, "%.3f", true );
        changed |= DrawColorProperty( Label( "openpbr_color" ), &p.mBase.mColor.x );
        DrawTexture( slot, MapType::eBaseColor, "openpbr_map_color" );
        changed |= DrawFloatProperty( Label( "openpbr_metalness" ), &p.mBase.mMetalness, kUnit, "%.3f", true );
        DrawTexture( slot, MapType::eMetalnessRoughness, "openpbr_map_metalness_roughness" );
        DrawTexture( slot, MapType::eMetalness, "openpbr_map_metalness" );
        changed |= DrawFloatProperty( Label( "openpbr_diffuse_roughness" ), &p.mBase.mDiffuseRoughness, kUnit, "%.3f", true );

        // A measured metal: exact conductor Fresnel in the path tracer.
        auto conductor{ material.GetConductor() };
        bool conductorChanged{ DrawSwitchProperty( Label( "openpbr_measured_conductor" ), conductor.mEnabled ) };

        if ( const auto preset{ PresetCombo( kConductorPresets ) }; preset >= 0 ) {
            material.SetOpenPbr( p );
            material.ApplyConductorPreset( as<u32>( preset ) );
            p = material.GetOpenPbr();
            conductor = material.GetConductor();
            changed = true;
        }

        ImGui::BeginDisabled( !conductor.mEnabled );
        conductorChanged |= DrawFloatVectorProperty( MKT_LOC( "material_complex_eta" ).c_str(), &conductor.mEta.x, 3, kComplexEtaRange, "%.3f", false );
        conductorChanged |= DrawFloatVectorProperty( MKT_LOC( "material_complex_k" ).c_str(), &conductor.mK.x, 3, kComplexKRange, "%.3f", false );
        ImGui::EndDisabled();
        ImGui::TextWrapped( "%s", MKT_LOC( "openpbr_measured_conductor_help" ).c_str() );

        if ( conductorChanged ) {
            material.SetConductor( conductor );
            changed = true;
        }

        ImGui::PopID();
        return changed;
    }

    static auto DrawSpecular( SurfaceMaterial &material, OpenPbrParameters &p, const MaterialTextureSlot &slot ) -> bool {
        bool changed{};

        if ( !BeginGroup( "openpbr_specular", true ) ) {
            return false;
        }

        ImGui::PushID( "Specular" );

        if ( const auto preset{ PresetCombo( kDielectricPresets ) }; preset >= 0 ) {
            material.SetOpenPbr( p );
            material.ApplyDielectricPreset( as<u32>( preset ) );
            p = material.GetOpenPbr();
            changed = true;
        }

        changed |= DrawFloatProperty( Label( "openpbr_weight" ), &p.mSpecular.mWeight, kSpecularWeightRange, "%.3f", false );
        DrawTexture( slot, MapType::eSpecularWeight, "openpbr_map_weight" );
        changed |= DrawColorProperty( Label( "openpbr_color" ), &p.mSpecular.mColor.x );
        DrawTexture( slot, MapType::eSpecularColor, "openpbr_map_color" );
        changed |= DrawFloatProperty( Label( "openpbr_roughness" ), &p.mSpecular.mRoughness, kUnit, "%.3f", true );
        DrawTexture( slot, MapType::eRoughness, "openpbr_map_roughness" );
        changed |= DrawFloatProperty( Label( "openpbr_anisotropy" ), &p.mSpecular.mRoughnessAnisotropy, kUnit, "%.3f", true );
        changed |= DrawFloatProperty( Label( "openpbr_rotation" ), &p.mSpecular.mAnisotropyRotation, kUnit, "%.3f", false );
        changed |= DrawFloatProperty( Label( "openpbr_ior" ), &p.mSpecular.mIor, kIorRange, "%.4f", false );
        ImGui::PopID();
        return changed;
    }

    static auto DrawTransmission( SurfaceMaterial &material, OpenPbrParameters &p, const MaterialTextureSlot &slot ) -> bool {
        bool changed{};

        if ( !BeginGroup( "openpbr_transmission", p.mTransmission.mWeight > 0.0f ) ) {
            return false;
        }

        ImGui::PushID( "Transmission" );
        changed |= DrawFloatProperty( Label( "openpbr_weight" ), &p.mTransmission.mWeight, kUnit, "%.3f", true );
        DrawTexture( slot, MapType::eTransmissionWeight, "openpbr_map_weight" );
        changed |= DrawColorProperty( Label( "openpbr_color" ), &p.mTransmission.mColor.x );

        ImGui::BeginDisabled( p.mTransmission.mDepth > 0.0f );
        bool isTinted{ material.IsTransmissionTinted() };

        if ( DrawSwitchProperty( Label( "openpbr_transmission_tinted" ), isTinted ) ) {
            material.SetTransmissionTinted( isTinted );
            changed = true;
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "openpbr_transmission_tinted_help" ).c_str() );
        ImGui::EndDisabled();

        changed |= DrawFloatProperty( Label( "openpbr_depth" ), &p.mTransmission.mDepth, kDepthRange, "%.3f", false );
        changed |= DrawColorProperty( Label( "openpbr_scatter" ), &p.mTransmission.mScatter.x );
        changed |= DrawFloatProperty( Label( "openpbr_scatter_anisotropy" ), &p.mTransmission.mScatterAnisotropy, kSignedUnit, "%.3f", true );
        changed |= DrawFloatProperty( Label( "openpbr_dispersion" ), &p.mTransmission.mDispersionScale, kUnit, "%.3f", true );
        changed |= DrawFloatProperty( Label( "openpbr_abbe_number" ), &p.mTransmission.mDispersionAbbeNumber, kAbbeRange, "%.1f", false );
        ImGui::PopID();
        return changed;
    }

    static auto DrawSubsurface( SurfaceMaterial &material, OpenPbrParameters &p ) -> bool {
        bool changed{};

        if ( !BeginGroup( "openpbr_subsurface", p.mSubsurface.mWeight > 0.0f ) ) {
            return false;
        }

        ImGui::PushID( "Subsurface" );

        if ( const auto preset{ PresetCombo( kSubsurfacePresets ) }; preset >= 0 ) {
            material.SetOpenPbr( p );
            material.ApplySubsurfacePreset( as<u32>( preset ) );
            p = material.GetOpenPbr();
            changed = true;
        }

        changed |= DrawFloatProperty( Label( "openpbr_weight" ), &p.mSubsurface.mWeight, kUnit, "%.3f", true );
        changed |= DrawColorProperty( Label( "openpbr_color" ), &p.mSubsurface.mColor.x );
        changed |= DrawSwitchProperty( Label( "openpbr_subsurface_textured" ), p.mSubsurface.mIsTextured );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "openpbr_subsurface_textured_help" ).c_str() );
        changed |= DrawFloatProperty( Label( "openpbr_radius" ), &p.mSubsurface.mRadius, kRadiusRange, "%.4f", false );
        changed |= DrawFloatVectorProperty( Label( "openpbr_radius_scale" ), &p.mSubsurface.mRadiusScale.x, 3, kUnit, "%.3f", true );
        changed |= DrawFloatProperty( Label( "openpbr_scatter_anisotropy" ), &p.mSubsurface.mScatterAnisotropy, kSignedUnit, "%.3f", true );
        ImGui::PopID();
        return changed;
    }

    static auto DrawCoat( SurfaceMaterial &material, OpenPbrParameters &p, const MaterialTextureSlot &slot ) -> bool {
        bool changed{};

        if ( !BeginGroup( "openpbr_coat", p.mCoat.mWeight > 0.0f ) ) {
            return false;
        }

        ImGui::PushID( "Coat" );
        changed |= DrawFloatProperty( Label( "openpbr_weight" ), &p.mCoat.mWeight, kUnit, "%.3f", true );
        DrawTexture( slot, MapType::eCoatWeight, "openpbr_map_weight" );
        changed |= DrawColorProperty( Label( "openpbr_color" ), &p.mCoat.mColor.x );
        changed |= DrawFloatProperty( Label( "openpbr_roughness" ), &p.mCoat.mRoughness, kUnit, "%.3f", true );
        DrawTexture( slot, MapType::eCoatRoughness, "openpbr_map_roughness" );
        changed |= DrawFloatProperty( Label( "openpbr_anisotropy" ), &p.mCoat.mRoughnessAnisotropy, kUnit, "%.3f", true );
        changed |= DrawFloatProperty( Label( "openpbr_rotation" ), &p.mCoat.mAnisotropyRotation, kUnit, "%.3f", false );
        changed |= DrawFloatProperty( Label( "openpbr_ior" ), &p.mCoat.mIor, kIorRange, "%.4f", false );
        changed |= DrawFloatProperty( Label( "openpbr_darkening" ), &p.mCoat.mDarkening, kUnit, "%.3f", true );

        auto normalScale{ material.GetCoatNormalScale() };

        if ( DrawFloatProperty( Label( "openpbr_normal_scale" ), &normalScale, kNormalScaleRange, "%.3f", false ) ) {
            material.SetCoatNormalScale( normalScale );
            changed = true;
        }

        DrawTexture( slot, MapType::eCoatNormal, "openpbr_map_normal" );
        ImGui::PopID();
        return changed;
    }

    static auto DrawFuzz( OpenPbrParameters &p, const MaterialTextureSlot &slot ) -> bool {
        bool changed{};

        if ( !BeginGroup( "openpbr_fuzz", p.mFuzz.mWeight > 0.0f ) ) {
            return false;
        }

        ImGui::PushID( "Fuzz" );
        changed |= DrawFloatProperty( Label( "openpbr_weight" ), &p.mFuzz.mWeight, kUnit, "%.3f", true );
        changed |= DrawColorProperty( Label( "openpbr_color" ), &p.mFuzz.mColor.x );
        DrawTexture( slot, MapType::eFuzzColor, "openpbr_map_color" );
        changed |= DrawFloatProperty( Label( "openpbr_roughness" ), &p.mFuzz.mRoughness, kUnit, "%.3f", true );
        DrawTexture( slot, MapType::eFuzzRoughness, "openpbr_map_roughness" );
        ImGui::PopID();
        return changed;
    }

    static auto DrawThinFilm( OpenPbrParameters &p, const MaterialTextureSlot &slot ) -> bool {
        bool changed{};

        if ( !BeginGroup( "openpbr_thin_film", p.mThinFilm.mWeight > 0.0f ) ) {
            return false;
        }

        ImGui::PushID( "ThinFilm" );
        changed |= DrawFloatProperty( Label( "openpbr_weight" ), &p.mThinFilm.mWeight, kUnit, "%.3f", true );
        changed |= DrawFloatProperty( Label( "openpbr_thickness" ), &p.mThinFilm.mThickness, kFilmThicknessRange, "%.3f", false );
        DrawTexture( slot, MapType::eThinFilmThickness, "openpbr_map_thickness" );
        changed |= DrawFloatProperty( Label( "openpbr_ior" ), &p.mThinFilm.mIor, kIorRange, "%.4f", false );
        ImGui::PopID();
        return changed;
    }

    static auto DrawEmission( SurfaceMaterial &material, OpenPbrParameters &p, const MaterialTextureSlot &slot ) -> bool {
        bool changed{};

        if ( !BeginGroup( "openpbr_emission", p.mEmission.mLuminance > 0.0f ) ) {
            return false;
        }

        ImGui::PushID( "Emission" );
        bool followsExposure{ material.DoesEmissionFollowExposure() };

        if ( DrawSwitchProperty( Label( "openpbr_follows_exposure" ), followsExposure ) ) {
            material.SetEmissionFollowsExposure( followsExposure );
            p.mEmission.mLuminance = followsExposure ? renderer::ShaderToLuminance( 1.0f ) : kScreenLuminance;
            changed = true;
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "openpbr_follows_exposure_help" ).c_str() );

        if ( followsExposure ) {
            auto brightness{ renderer::LuminanceToShader( p.mEmission.mLuminance ) };

            if ( DrawFloatProperty( Label( "openpbr_brightness" ), &brightness, kBrightnessRange, "%.2f", false ) ) {
                p.mEmission.mLuminance = renderer::ShaderToLuminance( brightness );
                changed = true;
            }
        }
        else {
            changed |= DrawFloatProperty( Label( "openpbr_luminance" ), &p.mEmission.mLuminance, kLuminanceRange, "%.1f", false );
            ( void )PropertyLabel( Label( "light_presets" ) );
            changed |= DrawLuminancePresets( "EmissionPresets", p.mEmission.mLuminance );
        }

        changed |= DrawColorProperty( Label( "openpbr_color" ), &p.mEmission.mColor.x );
        changed |= DrawColorTemperature( PropertyLabel( Label( "openpbr_color_temperature" ) ).c_str(), p.mEmission.mColor );
        DrawTexture( slot, MapType::eEmission, "openpbr_map_color" );

        bool bloom{ material.IsBloomy() };

        if ( DrawSwitchProperty( Label( "openpbr_bloom" ), bloom ) ) {
            material.EnableBloom( bloom );
            changed = true;
        }

        ImGui::PopID();
        return changed;
    }

    static auto DrawGeometry( SurfaceMaterial &material, OpenPbrParameters &p, const MaterialTextureSlot &slot ) -> bool {
        bool changed{};

        if ( !BeginGroup( "openpbr_geometry", true ) ) {
            return false;
        }

        ImGui::PushID( "Geometry" );
        changed |= DrawFloatProperty( Label( "openpbr_opacity" ), &p.mGeometry.mOpacity, kUnit, "%.3f", true );

        // The base colour map's alpha is coverage too ( glTF ); how coverage applies is the alpha mode.
        int mode{ as<int>( material.GetAlphaMode() ) };
        const eastl::string modes{ eastl::string{ MKT_LOC( "inspector_opaque" ) } + '\0' + MKT_LOC( "inspector_mask" ) + '\0' + MKT_LOC( "inspector_blend" ) + '\0' };

        if ( DrawComboProperty( Label( "openpbr_alpha_mode" ), &mode, modes.c_str() ) ) {
            material.SetAlphaMode( as<material::AlphaMode>( mode ) );
            changed = true;
        }

        auto cutoff{ material.GetAlphaCutoff() };
        ImGui::BeginDisabled( material.GetAlphaMode() != material::AlphaMode::eMask );

        if ( DrawFloatProperty( Label( "inspector_alpha_cut_off" ), &cutoff, kUnit, "%.3f", true ) ) {
            material.SetAlphaCutoff( cutoff );
            changed = true;
        }

        ImGui::EndDisabled();
        changed |= DrawSwitchProperty( Label( "openpbr_thin_walled" ), p.mGeometry.mThinWalled );

        bool doubleSided{ material.IsDoubleSided() };

        if ( DrawSwitchProperty( Label( "openpbr_double_sided" ), doubleSided ) ) {
            material.SetDoubleSided( doubleSided );
            changed = true;
        }

        bool hasHardPixels{ material.HasHardPixels() };

        if ( DrawSwitchProperty( Label( "openpbr_hard_pixels" ), hasHardPixels ) ) {
            material.SetHardPixels( hasHardPixels );
            changed = true;
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "openpbr_hard_pixels_help" ).c_str() );

        bool afterDepthOfField{ material.IsDrawnAfterDepthOfField() };
        ImGui::BeginDisabled( !material.IsTransparent() );

        if ( DrawSwitchProperty( Label( "draw_after_depth_of_field" ), afterDepthOfField ) ) {
            material.SetDrawnAfterDepthOfField( afterDepthOfField );
            changed = true;
        }

        mikoto::imgui::widget::ItemTooltip( "%s", MKT_LOC( "draw_after_depth_of_field_tooltip" ).c_str() );
        ImGui::EndDisabled();

        auto normalScale{ material.GetNormalScale() };

        if ( DrawFloatProperty( Label( "openpbr_normal_scale" ), &normalScale, kNormalScaleRange, "%.3f", false ) ) {
            material.SetNormalScale( normalScale );
            changed = true;
        }

        DrawTexture( slot, MapType::eNormal, "openpbr_map_normal" );

        auto occlusion{ material.GetOcclusionStrength() };

        if ( DrawFloatProperty( Label( "openpbr_occlusion_strength" ), &occlusion, kUnit, "%.3f", true ) ) {
            material.SetOcclusionStrength( occlusion );
            changed = true;
        }

        DrawTexture( slot, MapType::eOcclusion, "openpbr_map_occlusion" );
        ImGui::PopID();
        return changed;
    }

    auto DrawOpenPbrProperties( SurfaceMaterial &material, const MaterialTextureSlot &textureSlot, const eastl::function<void()> &paintFace ) -> bool {
        bool changed{};

        // A drawn character has settings of its own; only coverage and the normal map are the same.
        if ( material.GetModel() == SurfaceModel::eAnime ) {
            changed = DrawAnimeProperties( material, textureSlot, paintFace );
            auto parameters{ material.GetOpenPbr() };

            if ( DrawGeometry( material, parameters, textureSlot ) ) {
                material.SetOpenPbr( parameters );
                changed = true;
            }

            return changed;
        }

        if ( const auto preset{ PresetCombo( kSurfacePresets ) }; preset >= 0 ) {
            preset == kSkinPreset ? material.ApplySkinPreset() : material.ApplyEyePreset();
            changed = true;
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "material_surface_preset_help" ).c_str() );
        auto parameters{ material.GetOpenPbr() };

        // Each group edits the copy; settings outside OpenPBR's parameters apply as they change.
        bool edited{ DrawBase( material, parameters, textureSlot ) };
        edited |= DrawSpecular( material, parameters, textureSlot );
        edited |= DrawTransmission( material, parameters, textureSlot );
        edited |= DrawSubsurface( material, parameters );
        edited |= DrawCoat( material, parameters, textureSlot );
        edited |= DrawFuzz( parameters, textureSlot );
        edited |= DrawThinFilm( parameters, textureSlot );
        edited |= DrawEmission( material, parameters, textureSlot );
        edited |= DrawGeometry( material, parameters, textureSlot );

        if ( edited ) {
            material.SetOpenPbr( parameters );
            changed = true;
        }

        return changed;
    }

    auto DrawSurfaceModel( SurfaceMaterial &material ) -> bool {
        bool changed{};
        int model{ as<int>( material.GetModel() ) };
        const eastl::string models{ eastl::string{ MKT_LOC( "openpbr_model_openpbr" ) } + '\0' + MKT_LOC( "openpbr_model_toon" ) + '\0' +
                                    MKT_LOC( "openpbr_model_flat" ) + '\0' + MKT_LOC( "openpbr_model_cell" ) + '\0' + MKT_LOC( "openpbr_model_unlit" ) + '\0' +
                                    MKT_LOC( "openpbr_model_anime" ) + '\0' };

        if ( DrawComboProperty( Label( "inspector_shading_model" ), &model, models.c_str() ) ) {
            const auto chosen{ as<SurfaceModel>( model ) };
            chosen == SurfaceModel::eAnime && !material.HasAnimeSettings() ? material.MakeAnime() : material.SetModel( chosen );
            changed = true;
        }

        const auto current{ material.GetModel() };
        const bool stylized{ current == SurfaceModel::eToon || current == SurfaceModel::eCell };

        if ( current != SurfaceModel::eOpenPbr && current != SurfaceModel::eAnime && ImGui::CollapsingHeader( Label( "openpbr_raster_look" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
            auto shading{ material.GetShading() };
            bool edited{};

            if ( current == SurfaceModel::eToon ) {
                edited |= DrawFloatProperty( Label( "inspector_lighting_threshold" ), &shading.mToonThreshold, kUnit, "%.3f", true );
                edited |= DrawFloatProperty( Label( "inspector_threshold_softness" ), &shading.mToonSoftness, kToonSoftnessRange, "%.3f", true );
            }
            else if ( current == SurfaceModel::eCell ) {
                edited |= ImGui::SliderInt( PropertyLabel( Label( "inspector_lighting_bands" ) ).c_str(), &shading.mCellBands, kMinimumCellBands, kMaximumCellBands );
            }
            else if ( current == SurfaceModel::eFlat ) {
                ImGui::TextWrapped( "%s", MKT_LOC( "inspector_uses_triangle_normals_normal_maps_are_ignored" ).c_str() );
            }

            if ( stylized ) {
                edited |= DrawFloatProperty( Label( "inspector_contour_width_px" ), &shading.mContourWidth, kContourWidthRange, "%.3f", false );

                if ( ImGui::IsItemHovered() ) {
                    imgui::widget::ItemTooltip( "%s", MKT_LOC( "inspector_opaque_scene_silhouettes_zero_disables_contours_not_used_by_material" ).c_str() );
                }

                edited |= DrawColorProperty( Label( "inspector_contour_color" ), &shading.mContourColor.x );
            }

            ImGui::TextWrapped( "%s", MKT_LOC( "openpbr_raster_look_help" ).c_str() );

            if ( edited ) {
                material.SetShading( shading );
                changed = true;
            }
        }

        // Raster spreads light over the picture as far as OpenPBR's subsurface says; the path tracer traces it.
        if ( current == SurfaceModel::eOpenPbr && material.GetOpenPbr().mSubsurface.mWeight > 0.0f &&
             ImGui::CollapsingHeader( Label( "material_raster_diffusion" ).c_str() ) ) {
            auto settings{ material.GetSubsurface() };
            bool edited{ DrawFloatProperty( Label( "subsurface_strength" ), &settings.mStrength, kUnit, "%.2f", true ) };
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "subsurface_strength_help" ).c_str() );
            edited |= DrawFloatProperty( Label( "subsurface_light_through" ), &settings.mTranslucency, kUnit, "%.2f", true );
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "subsurface_light_through_help" ).c_str() );
            edited |= DrawFloatProperty( Label( "subsurface_thickness" ), &settings.mThickness, kThicknessRange, "%.4f m", true );
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "subsurface_thickness_help" ).c_str() );

            if ( edited ) {
                material.SetSubsurface( settings );
                changed = true;
            }
        }

        return changed;
    }
}
