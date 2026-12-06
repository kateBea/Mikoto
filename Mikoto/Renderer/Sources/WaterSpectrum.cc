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
#include <cmath>
#include <numbers>
#include <random>

#include <Renderer/ForwardRenderer/WaterSpectrum.hh>

namespace mikoto::renderer {

    static constexpr double kOceanGravity{ 9.81 };
    static constexpr double kOceanTau{ 2.0 * std::numbers::pi };
    static constexpr double kJonswapDecay{ 1.25 };

    auto GetWaterSpectrumBand( const scene::WaterSimulationComponent::FftSettings &settings,
        core::u32 cascade ) -> WaterSpectrumBand {
        const auto exponent{ settings.mCascadeCount == 1 ? 0 : 1 - static_cast<int>( cascade ) };
        const auto length{ settings.mPatchLength * std::pow( kWaterCascadeLengthRatio, static_cast<float>( exponent ) ) };
        const auto maximum{ static_cast<float>( kOceanTau ) * kWaterCascadeMaximumCycles / length };
        // Adjacent bands meet exactly and never count the same wave twice. Four
        // spatial samples per shortest wave keep finite-difference slopes useful.
        return WaterSpectrumBand{
            .mPatchLength = length,
            .mMinimumWaveNumber = cascade == 0 ? 0.0f : maximum / kWaterCascadeLengthRatio,
            .mMaximumWaveNumber = maximum,
        };
    }

    // Horvath's empirical spectra and dispersion are the formula references.
    // Mikoto uses metres for fetch and an explicit, deterministic gamma control.
    // https://github.com/blackencino/EncinoWaves/blob/master/src/EncinoWaves/Spectra.h
    // https://github.com/blackencino/EncinoWaves/blob/master/src/EncinoWaves/Dispersion.h
    MKT_NODISCARD static auto GetJonswapDensity( double omega, double peak, double alpha, double gamma ) -> double {
        const double sigma{ omega <= peak ? .07 : .09 };
        const double offset{ ( omega - peak ) / ( sigma * peak ) };
        const double peakWeight{ std::exp( -.5 * offset * offset ) };
        return alpha * kOceanGravity * kOceanGravity * std::pow( omega, -5.0 ) *
            std::exp( -kJonswapDecay * std::pow( peak / omega, 4.0 ) ) * std::pow( gamma, peakWeight );
    }

    MKT_NODISCARD static auto GetCosinePowerSpreading( double cosine, double concentration ) -> double {
        // Integral of cos(theta/2)^(2s) over [-pi,pi] is
        // 2 sqrt(pi) Gamma(s+1/2)/Gamma(s+1). Normalize before the polar Jacobian.
        // https://github.com/blackencino/EncinoWaves/blob/master/src/EncinoWaves/DirectionalSpreading.h
        const double normalization{ std::exp( std::lgamma( concentration + 1.0 ) - std::lgamma( concentration + .5 ) ) /
            ( 2.0 * std::sqrt( std::numbers::pi ) ) };
        return normalization * std::pow( std::clamp( .5 * ( 1.0 + cosine ), 0.0, 1.0 ), concentration );
    }

    MKT_NODISCARD static auto GetOceanSpectralDensity( const scene::WaterSimulationComponent::FftSettings &settings,
        double waveNumber, const core::float2 &direction ) -> double {
        const double windAngle{ settings.mWindDirection * std::numbers::pi / 180.0 };
        const double alignment{ direction.x * std::cos( windAngle ) + direction.y * std::sin( windAngle ) };
        const double squared{ waveNumber * waveNumber };

        if ( settings.mSpectrum == scene::WaterSpectrumType::ePhillips ) {
            if ( settings.mWindSpeed == 0.0f ) {
                return 0.0;
            }
            const double largest{ settings.mWindSpeed * settings.mWindSpeed / kOceanGravity };
            const double damping{ largest * .001 };
            return .008 * std::exp( -1.0 / ( squared * largest * largest ) - squared * damping * damping ) *
                alignment * alignment * ( alignment < 0.0 ? .07 : 1.0 ) / ( squared * squared );
        }

        const bool finiteDepth{ settings.mSpectrum == scene::WaterSpectrumType::eTma };
        const double kh{ finiteDepth ? waveNumber * settings.mWaterDepth : 0.0 };
        const double depthTerm{ finiteDepth ? std::tanh( kh ) : 1.0 };
        const double omega{ std::sqrt( kOceanGravity * waveNumber * depthTerm ) };
        const double derivative{ kOceanGravity * ( depthTerm + kh * ( 1.0 - depthTerm * depthTerm ) ) / ( 2.0 * omega ) };
        double density{};

        if ( settings.mWindSpeed > 0.0f ) {
            const double fetch{ kOceanGravity * settings.mWindFetch / ( settings.mWindSpeed * settings.mWindSpeed ) };
            const double peak{ kOceanTau * 3.5 * kOceanGravity / settings.mWindSpeed * std::pow( fetch, -.33 ) };
            const double alpha{ .076 * std::pow( fetch, -.22 ) };
            const double ratio{ omega / peak };
            const double concentration{ std::clamp( settings.mDirectionalSpread *
                std::pow( ratio, ratio <= 1.0 ? 5.0 : -2.5 ), .1, 64.0 ) };
            density = GetJonswapDensity( omega, peak, alpha, settings.mPeakEnhancement ) *
                GetCosinePowerSpreading( alignment, concentration );
        }

        if ( settings.mSwellHeight > 0.0f ) {
            const double peak{ kOceanTau / settings.mSwellPeriod };
            const double swellAngle{ settings.mSwellDirection * std::numbers::pi / 180.0 };
            const double swellAlignment{ direction.x * std::cos( swellAngle ) + direction.y * std::sin( swellAngle ) };
            // Gamma=1 gives a PM-shaped swell with integral Hs^2/16 before
            // finite-depth attenuation and the representable cascade cutoffs.
            const double alpha{ 5.0 / 16.0 * settings.mSwellHeight * settings.mSwellHeight *
                std::pow( peak, 4.0 ) / ( kOceanGravity * kOceanGravity ) };
            density += GetJonswapDensity( omega, peak, alpha, 1.0 ) * GetCosinePowerSpreading( swellAlignment, 16.0 );
        }

        if ( finiteDepth ) {
            const double scaledOmega{ omega * std::sqrt( settings.mWaterDepth / kOceanGravity ) };
            const double tma{ scaledOmega <= 1.0 ? .5 * scaledOmega * scaledOmega :
                scaledOmega < 2.0 ? 1.0 - .5 * ( 2.0 - scaledOmega ) * ( 2.0 - scaledOmega ) : 1.0 };
            density *= tma;
        }

        // S(omega,theta) dOmega dTheta -> P(kx,kz) dkx dkz. Omitting dOmega/dk
        // or the 1/k polar Jacobian changes energy when domain lengths change.
        return density * derivative / waveNumber;
    }

    auto GenerateWaterSpectrum( const scene::WaterSimulationComponent::FftSettings &settings,
        const WaterSpectrumBand &band, eastl::vector<core::float2> &spectrum ) -> void {
        const double step{ kOceanTau / band.mPatchLength };
        std::mt19937 random{ settings.mSeed };
        std::normal_distribution<float> gaussian{ 0.0f, 1.0f };
        spectrum.assign( kWaterSpectrumResolution * kWaterSpectrumResolution, core::float2{} );
        if ( settings.mAmplitude == 0.0f ) {
            return;
        }

        for ( core::u32 row{}; row < kWaterSpectrumResolution; ++row ) {
            for ( core::u32 column{}; column < kWaterSpectrumResolution; ++column ) {
                constexpr auto nyquist{ kWaterSpectrumResolution / 2 };
                if ( ( row == 0 && column == 0 ) || row == nyquist || column == nyquist ) {
                    continue;
                }
                const int x{ static_cast<int>( column ) - ( column > nyquist ? static_cast<int>( kWaterSpectrumResolution ) : 0 ) };
                const int z{ static_cast<int>( row ) - ( row > nyquist ? static_cast<int>( kWaterSpectrumResolution ) : 0 ) };
                const double magnitude{ std::sqrt( static_cast<double>( x ) * x + static_cast<double>( z ) * z ) };
                const double waveNumber{ magnitude * step };
                if ( waveNumber < band.mMinimumWaveNumber || waveNumber >= band.mMaximumWaveNumber ) {
                    continue;
                }
                const core::float2 direction{ static_cast<float>( x / magnitude ), static_cast<float>( z / magnitude ) };
                const double power{ GetOceanSpectralDensity( settings, waveNumber, direction ) };
                // Independent h0(k) and h0(-k) both enter the real evolved field.
                // The quarter factor preserves the physical variance of JONSWAP;
                // retain the historical Phillips amplitude convention separately.
                const double normalization{ settings.mSpectrum == scene::WaterSpectrumType::ePhillips ? .5 : .25 };
                const auto scale{ static_cast<float>( settings.mAmplitude * step * std::sqrt( normalization * power ) ) };
                spectrum[row * kWaterSpectrumResolution + column] = core::float2{ gaussian( random ), gaussian( random ) } * scale;
            }
        }
    }

}// namespace mikoto::renderer
