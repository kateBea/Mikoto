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

#include <ImGui/ImGuiWidget.hh>

#include <Material/VolumeMaterial.hh>

#include <Text/LocalizationService.hh>

#include <Scene/Components/EnvironmentComponents.hh>

#include <Application/FogInspector.hh>
#include <Application/PropertyWidgets.hh>

namespace mikoto::editor {

    // Meteorological visibility: the distance at which a dark thing keeps 2 % of its contrast, -ln( 0.02 ) / extinction.
    // https://en.wikipedia.org/wiki/Visibility
    static constexpr core::f32 kVisibilityConstant{ 3.912f };
    static constexpr core::f32 kMinVisibility{ 0.1f };
    static constexpr core::f32 kMaxVisibility{ 100'000.0f };
    static constexpr core::f32 kVisibilitySpeed{ 0.01f };

    struct FogPreset {
        const char *mNameKey{};
        const char *mMaterialName{};
        scene::FogShape mShape{};
        core::float3 mDimensions{};
        material::VolumeSettings mSettings{};
    };

    static auto GetPresets() -> const eastl::array<FogPreset, 4> & {
        static const eastl::array<FogPreset, 4> kPresets{
            FogPreset{
                .mNameKey = "fog_preset_haze",
                .mMaterialName = "Haze",
                .mShape = scene::FogShape::eGlobal,
                .mDimensions = core::float3{ 100.0f },
                .mSettings = {
                    .mDensityModel = material::VolumeDensityModel::eExponentialHeight,
                    .mScattering = { 0.9f, 0.95f, 1.0f },
                    .mAnisotropy = 0.6f,
                    .mDensity = kVisibilityConstant / 5'000.0f,
                    .mHeightFalloff = 0.01f,
                },
            },
            FogPreset{
                .mNameKey = "fog_preset_mist",
                .mMaterialName = "Mist",
                .mShape = scene::FogShape::eGlobal,
                .mDimensions = core::float3{ 100.0f },
                .mSettings = {
                    .mDensityModel = material::VolumeDensityModel::eExponentialHeight,
                    .mScattering = core::float3{ 1.0f },
                    .mAnisotropy = 0.5f,
                    .mDensity = kVisibilityConstant / 150.0f,
                    .mHeightFalloff = 0.15f,
                },
            },
            FogPreset{
                .mNameKey = "fog_preset_smoke",
                .mMaterialName = "Smoke layer",
                .mShape = scene::FogShape::eBox,
                .mDimensions = { 20.0f, 2.0f, 20.0f },
                .mSettings = {
                    .mDensityModel = material::VolumeDensityModel::eProceduralCloud,
                    .mAbsorption = core::float3{ 0.3f },
                    .mScattering = core::float3{ 0.7f },
                    .mAnisotropy = 0.2f,
                    .mDensity = kVisibilityConstant / 8.0f,
                    .mNoiseScale = 0.15f,
                    .mErosionScale = 0.8f,
                    .mErosion = 0.4f,
                    .mCoverage = 0.8f,
                },
            },
            FogPreset{
                .mNameKey = "fog_preset_underwater",
                .mMaterialName = "Underwater",
                .mShape = scene::FogShape::eBox,
                .mDimensions = { 50.0f, 10.0f, 50.0f },
                .mSettings = {
                    .mDensityModel = material::VolumeDensityModel::eHomogeneous,
                    .mAbsorption = { 0.9f, 0.2f, 0.12f },
                    .mScattering = { 0.05f, 0.16f, 0.2f },
                    .mAnisotropy = 0.7f,
                    .mDensity = 0.2f,
                },
            },
        };
        return kPresets;
    }

    auto FogInspector::DrawPresets( scene::FogComponent &fog ) -> bool {
        bool isChosen{};

        if ( !ImGui::BeginCombo( PropertyLabel( MKT_LOC( "fog_preset" ) ).c_str(), MKT_LOC( "fog_preset_choose" ).c_str() ) ) {
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "fog_preset_help" ).c_str() );
            return false;
        }

        for ( const auto &preset: GetPresets() ) {
            if ( ImGui::Selectable( MKT_LOC( preset.mNameKey ).c_str() ) ) {
                auto material{ material::VolumeMaterialHandle::New( preset.mMaterialName ) };
                material->SetSettings( preset.mSettings );
                fog.SetMaterial( material );
                fog.SetShape( preset.mShape );
                fog.SetDimensions( preset.mDimensions );
                fog.SetDensityMultiplier( 1.0f );
                isChosen = true;
            }
        }

        ImGui::EndCombo();
        return isChosen;
    }

    auto FogInspector::DrawVisibility( scene::FogComponent &fog ) -> bool {
        const auto material{ fog.GetMaterial() };

        if ( !material ) {
            return false;
        }

        const auto &settings{ material->GetSettings() };
        const auto extinction{ settings.mAbsorption + settings.mScattering };
        const auto perMultiplier{ glm::max( extinction.x, glm::max( extinction.y, extinction.z ) ) * settings.mDensity };

        if ( perMultiplier <= 0.0f ) {
            return false;
        }

        auto visibility{ glm::min( kVisibilityConstant / glm::max( perMultiplier * fog.GetDensityMultiplier(), kVisibilityConstant / kMaxVisibility ), kMaxVisibility ) };
        const bool isChanged{ ImGui::DragFloat( PropertyLabel( MKT_LOC( "fog_visibility" ) ).c_str(), &visibility, glm::max( visibility * kVisibilitySpeed, 0.01f ),
            kMinVisibility, kMaxVisibility, "%.1f m", ImGuiSliderFlags_AlwaysClamp ) };
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "fog_visibility_help" ).c_str() );

        if ( isChanged ) {
            fog.SetDensityMultiplier( kVisibilityConstant / ( perMultiplier * visibility ) );
        }

        return isChanged;
    }
}// namespace mikoto::editor
