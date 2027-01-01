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

#ifndef MIKOTO_GRAPHICS_QUALITY_DESCRIPTION_HH
#define MIKOTO_GRAPHICS_QUALITY_DESCRIPTION_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Graphics/Modules/Lighting/ShadowMappingModule.hh>
#include <Graphics/Modules/PostProcessing/DepthOfFieldModule.hh>
#include <Graphics/Modules/PostProcessing/EffectSettings.hh>
#include <Graphics/Modules/RayTracing/RayTracing.hh>

#include <Rhi/Types.hh>

namespace mikoto::graphics {

    // =================================================
    // Steps of quality
    // =================================================

    /** How much is spent on the picture. Saved by number and known to scripts in this order: new ones go at the end. */
    enum class RenderQuality : core::u8 {
        eLow,
        eMedium,
        eHigh,
        eUltra,
        eCustom, /**< the settings match none of the others */
    };

    // =================================================
    // The description
    // =================================================

    /**
     * How a view spends the GPU Device's time. How an effect looks is no part of it: that is
     * the same for everyone. A new one is the Medium preset.
     */
    struct QualityDescription {
        // Picture.
        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };
        AntiAliasing mAntiAliasing{ AntiAliasing::eTemporal };
        rhi::Multisampling mMultisampling{ rhi::Multisampling::eMsaaX4 }; /**< used with AntiAliasing::eMsaa ( GetSceneMultisampling ) */

        // Shadows.
        bool mCascadedShadowsEnabled{ true };
        ShadowMapQuality mShadowQuality{ ShadowMapQuality::eMedium };
        bool mRayTracedShadows{};

        // Light.
        AmbientOcclusionMethod mAmbientOcclusion{ AmbientOcclusionMethod::eCortao };
        IndirectLightingQuality mIndirectQuality{ IndirectLightingQuality::eBalanced }; /**< of ray-traced light, whether there is any is the project's choice */

        // Effects.
        bool mBloom{ true };
        DepthOfFieldQuality mDepthOfField{ DepthOfFieldQuality::eHigh };

        /**
         * How far a simplified mesh may be off on screen, in pixels, before a finer level of detail
         * takes over. Zero always draws full meshes, and so does path tracing.
         */
        core::f32 mLodError{ 1.0f };

        auto SetResolution( rhi::RenderResolution resolution ) -> QualityDescription &;
        auto SetAntiAliasing( AntiAliasing antiAliasing ) -> QualityDescription &;

        /** For AntiAliasing::eMsaa, which it doesn't choose. */
        auto SetMultisampling( rhi::Multisampling multisampling ) -> QualityDescription &;

        auto SetCascadedShadows( bool isEnabled ) -> QualityDescription &;
        auto SetShadowQuality( ShadowMapQuality quality ) -> QualityDescription &;
        auto SetRayTracedShadows( bool isEnabled ) -> QualityDescription &;
        auto SetAmbientOcclusion( AmbientOcclusionMethod method ) -> QualityDescription &;
        auto SetIndirectQuality( IndirectLightingQuality quality ) -> QualityDescription &;
        auto SetBloom( bool isEnabled ) -> QualityDescription &;
        auto SetDepthOfField( DepthOfFieldQuality quality ) -> QualityDescription &;
        auto SetLodError( core::f32 pixels ) -> QualityDescription &;

        /** What a preset stands for. Custom gives the defaults. */
        MKT_NODISCARD static auto GetPresetDescription( RenderQuality quality = RenderQuality::eMedium ) -> QualityDescription;

        /**
         * The preset this is, or Custom.
         *
         * @param canTraceRays Without it, shadows that a preset would trace don't count.
         */
        MKT_NODISCARD auto GetPreset( bool canTraceRays ) const -> RenderQuality;

        /** The samples meshes are drawn with: one, unless MSAA is chosen. */
        MKT_NODISCARD auto GetSceneMultisampling() const -> rhi::Multisampling;

        auto Sanitize() -> void;

        MKT_NODISCARD auto operator==( const QualityDescription & ) const -> bool = default;
    };

    /** The largest QualityDescription::mLodError, in pixels. */
    inline constexpr core::f32 kMaximumLodError{ 8.0f };

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_QUALITY_DESCRIPTION_HH
