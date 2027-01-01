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

#include <glm/common.hpp>

#include <Graphics/Core/QualityDescription.hh>

namespace mikoto::graphics {

    // In the Low preset, simpler meshes take over earlier.
    static constexpr core::f32 kLowPresetLodError{ 2.0f };

    auto QualityDescription::SetResolution( const rhi::RenderResolution resolution ) -> QualityDescription & {
        mResolution = resolution;
        return *this;
    }

    auto QualityDescription::SetAntiAliasing( const AntiAliasing antiAliasing ) -> QualityDescription & {
        mAntiAliasing = antiAliasing;
        return *this;
    }

    auto QualityDescription::SetMultisampling( const rhi::Multisampling multisampling ) -> QualityDescription & {
        mMultisampling = multisampling;
        return *this;
    }

    auto QualityDescription::SetCascadedShadows( const bool isEnabled ) -> QualityDescription & {
        mCascadedShadowsEnabled = isEnabled;
        return *this;
    }

    auto QualityDescription::SetShadowQuality( const ShadowMapQuality quality ) -> QualityDescription & {
        mShadowQuality = quality;
        return *this;
    }

    auto QualityDescription::SetRayTracedShadows( const bool isEnabled ) -> QualityDescription & {
        mRayTracedShadows = isEnabled;
        return *this;
    }

    auto QualityDescription::SetAmbientOcclusion( const AmbientOcclusionMethod method ) -> QualityDescription & {
        mAmbientOcclusion = method;
        return *this;
    }

    auto QualityDescription::SetIndirectQuality( const IndirectLightingQuality quality ) -> QualityDescription & {
        mIndirectQuality = quality;
        return *this;
    }

    auto QualityDescription::SetBloom( const bool isEnabled ) -> QualityDescription & {
        mBloom = isEnabled;
        return *this;
    }

    auto QualityDescription::SetDepthOfField( const DepthOfFieldQuality quality ) -> QualityDescription & {
        mDepthOfField = quality;
        return *this;
    }

    auto QualityDescription::SetLodError( const core::f32 pixels ) -> QualityDescription & {
        mLodError = pixels;
        return *this;
    }

    auto QualityDescription::GetPresetDescription( const RenderQuality quality ) -> QualityDescription {
        switch ( quality ) {
            case RenderQuality::eLow:
                return QualityDescription{}
                    .SetResolution( rhi::RenderResolution::e720P )
                    .SetAntiAliasing( AntiAliasing::eNone )
                    .SetShadowQuality( ShadowMapQuality::eLow )
                    .SetAmbientOcclusion( AmbientOcclusionMethod::eNone )
                    .SetIndirectQuality( IndirectLightingQuality::eFast )
                    .SetBloom( false )
                    .SetLodError( kLowPresetLodError );
            case RenderQuality::eHigh:
                return QualityDescription{}
                    .SetResolution( rhi::RenderResolution::e1440P )
                    .SetShadowQuality( ShadowMapQuality::eHigh );
            case RenderQuality::eUltra:
                return QualityDescription{}
                    .SetResolution( rhi::RenderResolution::e3120P )
                    .SetShadowQuality( ShadowMapQuality::eUltra )
                    .SetRayTracedShadows( true )
                    .SetIndirectQuality( IndirectLightingQuality::eBest );
            default:
                return QualityDescription{};
        }
    }

    auto QualityDescription::GetPreset( const bool canTraceRays ) const -> RenderQuality {
        for ( const auto quality: { RenderQuality::eLow, RenderQuality::eMedium, RenderQuality::eHigh, RenderQuality::eUltra } ) {
            auto preset{ GetPresetDescription( quality ) };

            // No preset has MSAA, so its samples say nothing about one.
            preset.mMultisampling = mMultisampling;
            preset.mRayTracedShadows = canTraceRays ? preset.mRayTracedShadows : mRayTracedShadows;

            if ( preset == *this ) {
                return quality;
            }
        }

        return RenderQuality::eCustom;
    }

    auto QualityDescription::GetSceneMultisampling() const -> rhi::Multisampling {
        return mAntiAliasing == AntiAliasing::eMsaa ? mMultisampling : rhi::Multisampling::eMsaaX1;
    }

    auto QualityDescription::Sanitize() -> void {
        const QualityDescription standard{};

        mResolution = mResolution > rhi::RenderResolution::eSquare512 ? standard.mResolution : mResolution;
        mAntiAliasing = mAntiAliasing >= AntiAliasing::eCount ? standard.mAntiAliasing : mAntiAliasing;
        mMultisampling = mMultisampling > rhi::Multisampling::eMsaaX16 ? rhi::Multisampling::eMsaaX1 : mMultisampling;
        mShadowQuality = mShadowQuality >= ShadowMapQuality::eCount ? standard.mShadowQuality : mShadowQuality;
        mAmbientOcclusion = static_cast<core::u32>( mAmbientOcclusion ) >= kAmbientOcclusionMethodCount ? standard.mAmbientOcclusion : mAmbientOcclusion;
        mDepthOfField = mDepthOfField > DepthOfFieldQuality::eCinematic ? standard.mDepthOfField : mDepthOfField;
        mLodError = glm::clamp( mLodError, 0.0f, kMaximumLodError );
    }

}// namespace mikoto::graphics
