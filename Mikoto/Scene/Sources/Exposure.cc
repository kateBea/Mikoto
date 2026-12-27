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

#include <glm/glm.hpp>

#include <Renderer/Core/LightUnits.hh>

#include <Scene/Exposure.hh>

namespace mikoto::scene {
    using namespace core;

    static constexpr float2 kEvBounds{ -24.0f, 32.0f };
    static constexpr float2 kCompensationBounds{ -20.0f, 20.0f };
    static constexpr float2 kSpeedBounds{ .01f, 20.0f };
    static constexpr float2 kShutterBounds{ 1.0f / 32'000.0f, 60.0f };
    static constexpr float2 kIsoBounds{ 1.0f, 204'800.0f };
    static constexpr f32 kSmallestPercentileRange{ .001f };

    // Middle grey comes out as middle grey when the meter's EV100 is used: a reflected-light meter
    // reads L = 2^EV × 12.5 / 100 nits ( ISO 2720 ). Matches Exposure_Helpers.slang.
    static constexpr f32 kMiddleGrey{ .18f };
    static constexpr f32 kMeterCalibration{ 12.5f };
    static constexpr f32 kIsoReference{ 100.0f };

    // The renderer's light times this is a neutral preview.
    static constexpr f32 kPreviewScale{ 2.3f };

    auto SanitizeExposure( ExposureSettings &settings ) -> void {
        const auto clamp{ []( f32 &value, const float2 &bounds ) {
            value = glm::clamp( value, bounds.x, bounds.y );
        } };

        settings.mMode = settings.mMode < ExposureMode::eCount ? settings.mMode : ExposureMode::eAutomatic;
        settings.mScope = settings.mScope < ExposureScope::eCount ? settings.mScope : ExposureScope::eGlobalLevel;

        clamp( settings.mCompensation, kCompensationBounds );
        clamp( settings.mManualEv, kEvBounds );
        clamp( settings.mShutterSeconds, kShutterBounds );
        clamp( settings.mIso, kIsoBounds );

        clamp( settings.mMinimumEv, kEvBounds );
        clamp( settings.mMaximumEv, { settings.mMinimumEv, kEvBounds.y } );
        clamp( settings.mSpeedUp, kSpeedBounds );
        clamp( settings.mSpeedDown, kSpeedBounds );

        for ( auto &stops: settings.mNightAndDay ) {
            clamp( stops, kCompensationBounds );
        }

        clamp( settings.mLowPercentile, { 0.0f, 1.0f - kSmallestPercentileRange } );
        clamp( settings.mHighPercentile, { settings.mLowPercentile + kSmallestPercentileRange, 1.0f } );
        clamp( settings.mPerceivedLightness, { 0.0f, 1.0f } );
        clamp( settings.mLocalShadows, { 0.0f, 1.0f } );
        clamp( settings.mLocalHighlights, { 0.0f, 1.0f } );
    }

    auto SerializeExposure( const ExposureSettings &settings ) -> YAML::Node {
        YAML::Node node{};
        node["Mode"] = static_cast<u32>( settings.mMode );
        node["Compensation"] = settings.mCompensation;
        node["ManualEv"] = settings.mManualEv;
        node["ShutterSeconds"] = settings.mShutterSeconds;
        node["Iso"] = settings.mIso;
        node["MinimumEv"] = settings.mMinimumEv;
        node["MaximumEv"] = settings.mMaximumEv;
        node["SpeedUp"] = settings.mSpeedUp;
        node["SpeedDown"] = settings.mSpeedDown;

        for ( const auto stops: settings.mNightAndDay ) {
            node["NightAndDay"].push_back( stops );
        }

        node["LowPercentile"] = settings.mLowPercentile;
        node["HighPercentile"] = settings.mHighPercentile;
        node["PerceivedLightness"] = settings.mPerceivedLightness;
        node["CenterWeighted"] = settings.mCenterWeighted;
        node["LocalShadows"] = settings.mLocalShadows;
        node["LocalHighlights"] = settings.mLocalHighlights;
        node["Scope"] = static_cast<u32>( settings.mScope );
        node["VolumeEntityID"] = settings.mVolumeEntityID;
        return node;
    }

    auto DeserializeExposure( const YAML::Node &node ) -> ExposureSettings {
        ExposureSettings settings{};

        if ( !node || !node.IsMap() ) {
            return settings;
        }

        const auto read{ [&node]<typename Value>( const cstr key, Value &value ) {
            value = node[key].as<Value>( value );
        } };

        settings.mMode = static_cast<ExposureMode>( node["Mode"].as<u32>( 0 ) );
        read( "Compensation", settings.mCompensation );
        read( "ManualEv", settings.mManualEv );
        read( "ShutterSeconds", settings.mShutterSeconds );
        read( "Iso", settings.mIso );
        read( "MinimumEv", settings.mMinimumEv );
        read( "MaximumEv", settings.mMaximumEv );
        read( "SpeedUp", settings.mSpeedUp );
        read( "SpeedDown", settings.mSpeedDown );

        if ( const auto points{ node["NightAndDay"] }; points && points.IsSequence() && points.size() == kNightAndDayPoints ) {
            for ( usize index{}; index < kNightAndDayPoints; ++index ) {
                settings.mNightAndDay[index] = points[index].as<f32>( settings.mNightAndDay[index] );
            }
        }

        read( "LowPercentile", settings.mLowPercentile );
        read( "HighPercentile", settings.mHighPercentile );
        read( "PerceivedLightness", settings.mPerceivedLightness );
        read( "CenterWeighted", settings.mCenterWeighted );
        read( "LocalShadows", settings.mLocalShadows );
        read( "LocalHighlights", settings.mLocalHighlights );
        settings.mScope = static_cast<ExposureScope>( node["Scope"].as<u32>( static_cast<u32>( settings.mScope ) ) );
        read( "VolumeEntityID", settings.mVolumeEntityID );
        SanitizeExposure( settings );
        return settings;
    }

    auto GetCameraEv( const ExposureSettings &settings, const f32 aperture ) -> f32 {
        return std::log2( aperture * aperture / settings.mShutterSeconds * kIsoReference / settings.mIso );
    }

    auto GetDarkestEv( const ExposureSettings &settings, const f32 aperture ) -> f32 {
        switch ( settings.mMode ) {
            case ExposureMode::eManual:
                return settings.mManualEv - settings.mCompensation;
            case ExposureMode::eCamera:
                return GetCameraEv( settings, aperture ) - settings.mCompensation;
            default:
                return settings.mMinimumEv - settings.mCompensation;
        }
    }

    auto GetExposureScale( const f32 ev, const f32 compensation ) -> f32 {
        return kMiddleGrey * kIsoReference / kMeterCalibration * std::exp2( compensation - ev ) / renderer::kPhotometricScale;
    }

    auto GetExposureScale( const ExposureSettings &settings, const f32 aperture ) -> f32 {
        const auto ev{ settings.mMode == ExposureMode::eCamera ? GetCameraEv( settings, aperture ) : settings.mManualEv };
        return GetExposureScale( ev, settings.mCompensation );
    }

    auto MakePreviewExposure( const f32 brightness ) -> ExposureSettings {
        return ExposureSettings{
            .mMode = ExposureMode::eManual,
            .mManualEv = std::log2( GetExposureScale( 0.0f, 0.0f ) / ( kPreviewScale * glm::max( brightness, 1.0e-6f ) ) ),
        };
    }
}// namespace mikoto::scene
