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

#include <filesystem>
#include <fstream>

#include <EASTL/array.h>

#include <Core/YamlParser.hh>

#include <Logging/Logger.hh>

#include <Scene/Components/SeaState.hh>

namespace mikoto::scene {
    using namespace mikoto::core;

    static constexpr i32 kSeaStateVersion{ 1 };

    // The numbers in a file, by key.
    struct SeaStateValue {
        const char *mKey{};
        f32 SeaState::*mValue{};
    };

    static constexpr SeaStateValue kValues[]{
        { "WindSpeed", &SeaState::mWindSpeed },
        { "Fetch", &SeaState::mFetch },
        { "Amplitude", &SeaState::mAmplitude },
        { "Choppiness", &SeaState::mChoppiness },
        { "SwellHeight", &SeaState::mSwellHeight },
        { "SwellPeriod", &SeaState::mSwellPeriod },
        { "SwellDirection", &SeaState::mSwellDirection },
        { "SwellElongation", &SeaState::mSwellElongation },
        { "FoamThreshold", &SeaState::mFoamThreshold },
        { "FoamGrowth", &SeaState::mFoamGrowth },
        { "FoamDecay", &SeaState::mFoamDecay },
        { "Spray", &SeaState::mSpray },
    };

    auto SeaState::Apply( const WaterSimulationComponent::FftSettings &settings ) const -> WaterSimulationComponent::FftSettings {
        auto result{ settings };

        // Phillips has neither fetch nor swell.
        if ( result.mSpectrum == WaterSpectrumType::ePhillips ) {
            result.mSpectrum = WaterSpectrumType::eJonswap;
        }

        result.mSpreading = WaterSpreading::eDonelanBanner;
        result.mWindSpeed = mWindSpeed;
        result.mWindFetch = mFetch;
        result.mAmplitude = mAmplitude;
        result.mChoppiness = mChoppiness;
        result.mSwellHeight = mSwellHeight;
        result.mSwellPeriod = mSwellPeriod;
        result.mSwellDirection = settings.mWindDirection + mSwellDirection;
        result.mSwellElongation = mSwellElongation;
        result.mFoamThreshold = mFoamThreshold;
        result.mFoamGrowth = mFoamGrowth;
        result.mFoamDecay = mFoamDecay;
        result.mSpray = mSpray;
        return result;
    }

    auto SeaState::From( const WaterSimulationComponent::FftSettings &settings ) -> SeaState {
        return {
            .mWindSpeed = settings.mWindSpeed,
            .mFetch = settings.mWindFetch,
            .mAmplitude = settings.mAmplitude,
            .mChoppiness = settings.mChoppiness,
            .mSwellHeight = settings.mSwellHeight,
            .mSwellPeriod = settings.mSwellPeriod,
            .mSwellDirection = settings.mSwellDirection - settings.mWindDirection,
            .mSwellElongation = settings.mSwellElongation,
            .mFoamThreshold = settings.mFoamThreshold,
            .mFoamGrowth = settings.mFoamGrowth,
            .mFoamDecay = settings.mFoamDecay,
            .mSpray = settings.mSpray,
        };
    }

    auto SeaState::GetPresets() -> eastl::span<const SeaState> {
        static const eastl::array<SeaState, 4> kPresets{
            SeaState{
                .mName = "Calm",
                .mWindSpeed = 3.0f,
                .mFetch = 20000.0f,
                .mChoppiness = .8f,
                .mSwellHeight = .25f,
                .mSwellPeriod = 7.0f,
                .mSwellElongation = .6f,
                .mFoamThreshold = .75f,
                .mFoamGrowth = 4.0f,
                .mFoamDecay = .6f,
                .mSpray = 0.0f,
            },
            SeaState{
                .mName = "Breeze",
            },
            SeaState{
                .mName = "Rough",
                .mWindSpeed = 15.0f,
                .mFetch = 200000.0f,
                .mChoppiness = 1.15f,
                .mSwellHeight = 2.2f,
                .mSwellPeriod = 11.0f,
                .mFoamThreshold = .78f,
                .mFoamDecay = .28f,
                .mSpray = .7f,
            },
            SeaState{
                .mName = "Storm",
                .mWindSpeed = 22.0f,
                .mFetch = 300000.0f,
                .mChoppiness = 1.3f,
                .mSwellHeight = 4.5f,
                .mSwellPeriod = 14.0f,
                .mSwellElongation = .3f,
                .mFoamThreshold = .77f,
                .mFoamDecay = .2f,
                .mSpray = 1.5f,
            },
        };

        return { kPresets.data(), kPresets.size() };
    }

    auto SeaState::Load( const filesystem::Path &path ) -> eastl::optional<SeaState> {
        const auto file{ path.GetPathTyped<std::filesystem::path>() };

        try {
            const auto document{ core::YamlParser::ParseFile( file.string() ) };

            if ( document["SeaState"].as<i32>( 0 ) != kSeaStateVersion ) {
                MKT_CORE_LOGGER_WARN( "Sea state '{}' has an unknown version.", path.GetC_Str() );
                return eastl::nullopt;
            }

            SeaState state{ .mName = file.stem().string().c_str() };

            for ( const auto &[key, value]: kValues ) {
                state.*value = document[key].as<f32>( state.*value );
            }

            return state;
        } catch ( const yaml::Exception &exception ) {
            MKT_CORE_LOGGER_WARN( "Sea state '{}' cannot be read: {}", path.GetC_Str(), exception.what() );
            return eastl::nullopt;
        }
    }

    auto SeaState::Save( const filesystem::Path &path, const SeaState &state ) -> bool {
        yaml::Emitter out{};
        out << yaml::kBeginMap << yaml::kKey << "SeaState" << yaml::kValue << kSeaStateVersion;

        for ( const auto &[key, value]: kValues ) {
            out << yaml::kKey << key << yaml::kValue << state.*value;
        }

        out << yaml::kEndMap;

        std::ofstream stream{ path.GetPathTyped<std::filesystem::path>(), std::ios::binary | std::ios::trunc };
        stream << out.c_str() << '\n';
        stream.close();
        return static_cast<bool>( stream );
    }

    auto SetNewWaterDefaults( WaterSimulationComponent &water ) -> void {
        static constexpr usize kBreeze{ 1 };
        water.SetSeaState( SeaState::GetPresets()[kBreeze] );
    }

    auto SetNewWaterDefaults( WaterRenderComponent &water ) -> void {
        auto appearance{ water.GetAppearance() };
        appearance.mCrestLight = 1.0f;
        appearance.mWaveCausticsEnabled = true;
        water.SetAppearance( appearance );
    }
}// namespace mikoto::scene
