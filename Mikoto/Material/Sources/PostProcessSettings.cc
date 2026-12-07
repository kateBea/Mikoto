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

#include <algorithm>

#include <glm/common.hpp>

#include <Core/Exception.hh>
#include <Material/PostProcessSettings.hh>

namespace mikoto::material {

    auto SanitizeColorCorrection( ColorCorrectionSettings &settings ) -> void {
        settings.mExposure = std::clamp( settings.mExposure, -20.0f, 20.0f );
        settings.mTemperature = std::clamp( settings.mTemperature, -1.0f, 1.0f );
        settings.mTint = std::clamp( settings.mTint, -1.0f, 1.0f );
        settings.mRed = glm::clamp( settings.mRed, core::float3{ -2.0f }, core::float3{ 2.0f } );
        settings.mGreen = glm::clamp( settings.mGreen, core::float3{ -2.0f }, core::float3{ 2.0f } );
        settings.mBlue = glm::clamp( settings.mBlue, core::float3{ -2.0f }, core::float3{ 2.0f } );
    }

    auto SanitizeColorGrading( ColorGradingSettings &settings ) -> void {
        settings.mSlope = glm::max( settings.mSlope, core::float3{ 0.001f } );
        settings.mPower = glm::max( settings.mPower, core::float3{ 0.001f } );
        settings.mShadows = glm::max( settings.mShadows, core::float3{} );
        settings.mMidtones = glm::max( settings.mMidtones, core::float3{} );
        settings.mHighlights = glm::max( settings.mHighlights, core::float3{} );
        settings.mContrast = std::clamp( settings.mContrast, 0.0f, 2.0f );
        settings.mVibrance = std::clamp( settings.mVibrance, 0.0f, 2.0f );
        settings.mSaturation = std::clamp( settings.mSaturation, 0.0f, 2.0f );
        settings.mRanges.x = std::clamp( settings.mRanges.x, 0.0f, 0.999f );
        settings.mRanges.w = std::clamp( settings.mRanges.w, settings.mRanges.x + 0.001f, 1.0f );
        settings.mRanges.y = std::clamp( settings.mRanges.y, settings.mRanges.x + 0.0001f, settings.mRanges.w - 0.0001f );
        settings.mRanges.z = std::clamp( settings.mRanges.z, settings.mRanges.y, settings.mRanges.w - 0.0001f );
    }

    auto SanitizeFilmGrain( FilmGrainSettings &settings ) -> void {
        settings.mAmount = std::clamp( settings.mAmount, 0.0f, 1.0f );
        settings.mRadius = std::clamp( settings.mRadius, 0.1f, 4.0f );
        settings.mRadiusVariation = std::clamp( settings.mRadiusVariation, 0.0f, 0.5f );
        settings.mFilterSigma = std::clamp( settings.mFilterSigma, 0.05f, 2.0f );
        settings.mChromaticity = std::clamp( settings.mChromaticity, 0.0f, 1.0f );
        settings.mFrameRate = std::clamp( settings.mFrameRate, 0.0f, 120.0f );
        settings.mSamples = std::clamp( settings.mSamples, 1u, 32u );
    }

    auto SanitizeLensDistortion( LensDistortionSettings &settings ) -> void {
        settings.mIntensity = glm::clamp( settings.mIntensity, -1.0f, 1.0f );
        settings.mAxisMultiplier = glm::clamp( settings.mAxisMultiplier, core::float2{}, core::float2{ 1.0f } );
        settings.mRadial = glm::clamp( settings.mRadial, core::float3{ -2.0f }, core::float3{ 2.0f } );
        settings.mTangential = glm::clamp( settings.mTangential, core::float2{ -0.5f }, core::float2{ 0.5f } );
        settings.mCenter = glm::clamp( settings.mCenter, core::float2{}, core::float2{ 1.0f } );
        settings.mFocalScale = glm::clamp( settings.mFocalScale, core::float2{ 0.1f }, core::float2{ 4.0f } );
        const auto minimumScale{ settings.mAutoCrop && !settings.mUseCalibration ? 1.0f : 0.1f };
        settings.mScale = glm::clamp( settings.mScale, minimumScale, 4.0f );
    }

    auto SerializeColorCorrection( const ColorCorrectionSettings &settings ) -> YAML::Node {
        YAML::Node node{};
        node["Enabled"] = settings.mEnabled;
        node["Exposure"] = settings.mExposure;
        node["Temperature"] = settings.mTemperature;
        node["Tint"] = settings.mTint;
        for ( core::u32 channel{}; channel < 3; ++channel ) {
            node["Red"].push_back( settings.mRed[channel] );
        }
        for ( core::u32 channel{}; channel < 3; ++channel ) {
            node["Green"].push_back( settings.mGreen[channel] );
        }
        for ( core::u32 channel{}; channel < 3; ++channel ) {
            node["Blue"].push_back( settings.mBlue[channel] );
        }
        return node;
    }

    auto DeserializeColorCorrection( const YAML::Node &node ) -> ColorCorrectionSettings {
        ColorCorrectionSettings settings{};
        if ( !node ) {
            return settings;
        }
        settings.mEnabled = node["Enabled"].as<bool>( settings.mEnabled );
        settings.mExposure = node["Exposure"].as<core::f32>( settings.mExposure );
        settings.mTemperature = node["Temperature"].as<core::f32>( settings.mTemperature );
        settings.mTint = node["Tint"].as<core::f32>( settings.mTint );
        if ( const auto value{ node["Red"] } ) {
            if ( !value.IsSequence() || value.size() != 3 ) {
                MKT_THROW_INVALID_ARGUMENT( "Invalid ColorCorrection Red vector." );
            }
            for ( core::u32 channel{}; channel < 3; ++channel ) {
                settings.mRed[channel] = value[channel].as<core::f32>();
            }
        }
        if ( const auto value{ node["Green"] } ) {
            if ( !value.IsSequence() || value.size() != 3 ) {
                MKT_THROW_INVALID_ARGUMENT( "Invalid ColorCorrection Green vector." );
            }
            for ( core::u32 channel{}; channel < 3; ++channel ) {
                settings.mGreen[channel] = value[channel].as<core::f32>();
            }
        }
        if ( const auto value{ node["Blue"] } ) {
            if ( !value.IsSequence() || value.size() != 3 ) {
                MKT_THROW_INVALID_ARGUMENT( "Invalid ColorCorrection Blue vector." );
            }
            for ( core::u32 channel{}; channel < 3; ++channel ) {
                settings.mBlue[channel] = value[channel].as<core::f32>();
            }
        }
        SanitizeColorCorrection( settings );
        return settings;
    }

    auto SerializeColorGrading( const ColorGradingSettings &settings ) -> YAML::Node {
        YAML::Node node{};
        node["Enabled"] = settings.mEnabled;
        for ( core::u32 channel{}; channel < 3; ++channel ) {
            node["Slope"].push_back( settings.mSlope[channel] );
        }
        for ( core::u32 channel{}; channel < 3; ++channel ) {
            node["Offset"].push_back( settings.mOffset[channel] );
        }
        for ( core::u32 channel{}; channel < 3; ++channel ) {
            node["Power"].push_back( settings.mPower[channel] );
        }
        for ( core::u32 channel{}; channel < 3; ++channel ) {
            node["Shadows"].push_back( settings.mShadows[channel] );
        }
        for ( core::u32 channel{}; channel < 3; ++channel ) {
            node["Midtones"].push_back( settings.mMidtones[channel] );
        }
        for ( core::u32 channel{}; channel < 3; ++channel ) {
            node["Highlights"].push_back( settings.mHighlights[channel] );
        }
        for ( core::u32 channel{}; channel < 4; ++channel ) {
            node["Ranges"].push_back( settings.mRanges[channel] );
        }
        node["Contrast"] = settings.mContrast;
        node["Vibrance"] = settings.mVibrance;
        node["Saturation"] = settings.mSaturation;
        return node;
    }

    auto DeserializeColorGrading( const YAML::Node &node ) -> ColorGradingSettings {
        ColorGradingSettings settings{};
        if ( !node ) {
            return settings;
        }
        settings.mEnabled = node["Enabled"].as<bool>( settings.mEnabled );
        if ( const auto value{ node["Slope"] } ) {
            if ( !value.IsSequence() || value.size() != 3 ) {
                MKT_THROW_INVALID_ARGUMENT( "Invalid ColorGrading Slope vector." );
            }
            for ( core::u32 channel{}; channel < 3; ++channel ) {
                settings.mSlope[channel] = value[channel].as<core::f32>();
            }
        }
        if ( const auto value{ node["Offset"] } ) {
            if ( !value.IsSequence() || value.size() != 3 ) {
                MKT_THROW_INVALID_ARGUMENT( "Invalid ColorGrading Offset vector." );
            }
            for ( core::u32 channel{}; channel < 3; ++channel ) {
                settings.mOffset[channel] = value[channel].as<core::f32>();
            }
        }
        if ( const auto value{ node["Power"] } ) {
            if ( !value.IsSequence() || value.size() != 3 ) {
                MKT_THROW_INVALID_ARGUMENT( "Invalid ColorGrading Power vector." );
            }
            for ( core::u32 channel{}; channel < 3; ++channel ) {
                settings.mPower[channel] = value[channel].as<core::f32>();
            }
        }
        if ( const auto value{ node["Shadows"] } ) {
            if ( !value.IsSequence() || value.size() != 3 ) {
                MKT_THROW_INVALID_ARGUMENT( "Invalid ColorGrading Shadows vector." );
            }
            for ( core::u32 channel{}; channel < 3; ++channel ) {
                settings.mShadows[channel] = value[channel].as<core::f32>();
            }
        }
        if ( const auto value{ node["Midtones"] } ) {
            if ( !value.IsSequence() || value.size() != 3 ) {
                MKT_THROW_INVALID_ARGUMENT( "Invalid ColorGrading Midtones vector." );
            }
            for ( core::u32 channel{}; channel < 3; ++channel ) {
                settings.mMidtones[channel] = value[channel].as<core::f32>();
            }
        }
        if ( const auto value{ node["Highlights"] } ) {
            if ( !value.IsSequence() || value.size() != 3 ) {
                MKT_THROW_INVALID_ARGUMENT( "Invalid ColorGrading Highlights vector." );
            }
            for ( core::u32 channel{}; channel < 3; ++channel ) {
                settings.mHighlights[channel] = value[channel].as<core::f32>();
            }
        }
        if ( const auto value{ node["Ranges"] } ) {
            if ( !value.IsSequence() || value.size() != 4 ) {
                MKT_THROW_INVALID_ARGUMENT( "Invalid ColorGrading Ranges vector." );
            }
            for ( core::u32 channel{}; channel < 4; ++channel ) {
                settings.mRanges[channel] = value[channel].as<core::f32>();
            }
        }
        settings.mContrast = node["Contrast"].as<core::f32>( settings.mContrast );
        settings.mVibrance = node["Vibrance"].as<core::f32>( settings.mVibrance );
        settings.mSaturation = node["Saturation"].as<core::f32>( settings.mSaturation );

        SanitizeColorGrading( settings );
        
        return settings;
    }

    auto SerializeFilmGrain( const FilmGrainSettings &settings ) -> YAML::Node {
        YAML::Node node{};
        node["Amount"] = settings.mAmount;
        node["Radius"] = settings.mRadius;
        node["RadiusVariation"] = settings.mRadiusVariation;
        node["FilterSigma"] = settings.mFilterSigma;
        node["Chromaticity"] = settings.mChromaticity;
        node["FrameRate"] = settings.mFrameRate;
        node["Samples"] = settings.mSamples;
        node["Seed"] = settings.mSeed;
        return node;
    }

    auto DeserializeFilmGrain( const YAML::Node &node ) -> FilmGrainSettings {
        FilmGrainSettings settings{};
        if ( !node ) {
            return settings;
        }
        settings.mAmount = node["Amount"].as<core::f32>( settings.mAmount );
        settings.mRadius = node["Radius"].as<core::f32>( settings.mRadius );
        settings.mRadiusVariation = node["RadiusVariation"].as<core::f32>( settings.mRadiusVariation );
        settings.mFilterSigma = node["FilterSigma"].as<core::f32>( settings.mFilterSigma );
        settings.mChromaticity = node["Chromaticity"].as<core::f32>( settings.mChromaticity );
        settings.mFrameRate = node["FrameRate"].as<core::f32>( settings.mFrameRate );
        settings.mSamples = node["Samples"].as<core::u32>( settings.mSamples );
        settings.mSeed = node["Seed"].as<core::u32>( settings.mSeed );

        SanitizeFilmGrain( settings );
        
        return settings;
    }

    auto SerializeLensDistortion( const LensDistortionSettings &settings ) -> YAML::Node {
        YAML::Node node{};
        node["Enabled"] = settings.mEnabled;
        node["UseCalibration"] = settings.mUseCalibration;
        node["AutoCrop"] = settings.mAutoCrop;
        node["Intensity"] = settings.mIntensity;
        node["AxisMultiplier"].push_back( settings.mAxisMultiplier.x );
        node["AxisMultiplier"].push_back( settings.mAxisMultiplier.y );
        for ( core::u32 channel{}; channel < 3; ++channel ) {
            node["Radial"].push_back( settings.mRadial[channel] );
        }

        for ( core::u32 channel{}; channel < 2; ++channel ) {
            node["Tangential"].push_back( settings.mTangential[channel] );
        }

        for ( core::u32 channel{}; channel < 2; ++channel ) {
            node["Center"].push_back( settings.mCenter[channel] );
        }

        for ( core::u32 channel{}; channel < 2; ++channel ) {
            node["FocalScale"].push_back( settings.mFocalScale[channel] );
        }

        node["Scale"] = settings.mScale;
        
        return node;
    }

    auto DeserializeLensDistortion( const YAML::Node &node ) -> LensDistortionSettings {
        LensDistortionSettings settings{};
        if ( !node ) {
            return settings;
        }

        settings.mEnabled = node["Enabled"].as<bool>( settings.mEnabled );
        // Assets saved before the artistic model contain calibrated coefficients.
        // Preserve their appearance; newly constructed settings use the artistic model.
        settings.mUseCalibration = node["UseCalibration"].as<bool>( true );
        settings.mAutoCrop = node["AutoCrop"].as<bool>( settings.mAutoCrop );
        settings.mIntensity = node["Intensity"].as<core::f32>( settings.mIntensity );
        if ( const auto value{ node["AxisMultiplier"] } ) {
            if ( !value.IsSequence() || value.size() != 2 ) {
                MKT_THROW_INVALID_ARGUMENT( "Invalid LensDistortion AxisMultiplier vector." );
            }
            settings.mAxisMultiplier.x = value[0].as<core::f32>();
            settings.mAxisMultiplier.y = value[1].as<core::f32>();
        }
        if ( const auto value{ node["Radial"] } ) {
            if ( !value.IsSequence() || value.size() != 3 ) {
                MKT_THROW_INVALID_ARGUMENT( "Invalid LensDistortion Radial vector." );
            }

            for ( core::u32 channel{}; channel < 3; ++channel ) {
                settings.mRadial[channel] = value[channel].as<core::f32>();
            }
        }

        if ( const auto value{ node["Tangential"] } ) {
            if ( !value.IsSequence() || value.size() != 2 ) {
                MKT_THROW_INVALID_ARGUMENT( "Invalid LensDistortion Tangential vector." );
            }

            for ( core::u32 channel{}; channel < 2; ++channel ) {
                settings.mTangential[channel] = value[channel].as<core::f32>();
            }
        }

        if ( const auto value{ node["Center"] } ) {
            if ( !value.IsSequence() || value.size() != 2 ) {
                MKT_THROW_INVALID_ARGUMENT( "Invalid LensDistortion Center vector." );
            }

            for ( core::u32 channel{}; channel < 2; ++channel ) {
                settings.mCenter[channel] = value[channel].as<core::f32>();
            }
        }

        if ( const auto value{ node["FocalScale"] } ) {
            if ( !value.IsSequence() || value.size() != 2 ) {
                MKT_THROW_INVALID_ARGUMENT( "Invalid LensDistortion FocalScale vector." );
            }
            for ( core::u32 channel{}; channel < 2; ++channel ) {
                settings.mFocalScale[channel] = value[channel].as<core::f32>();
            }
        }

        settings.mScale = node["Scale"].as<core::f32>( settings.mScale );

        SanitizeLensDistortion( settings );
        
        return settings;
    }

}// namespace mikoto::material
