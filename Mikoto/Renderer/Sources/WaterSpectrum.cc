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
#include <array>
#include <cmath>
#include <numbers>
#include <random>

#include <Renderer/ForwardRenderer/WaterSpectrum.hh>
#include <Renderer/Terrain/TerrainParallel.hh>

namespace mikoto::renderer {

    static constexpr double kOceanGravity{ 9.81 };
    static constexpr double kOceanTau{ 2.0 * std::numbers::pi };
    static constexpr double kJonswapDecay{ 1.25 };

    // How closely swell keeps to its direction ( a cosine power ), and fully elongated.
    static constexpr double kSwellConcentration{ 16.0 };
    static constexpr double kLongestSwellConcentration{ 64.0 };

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

    // Donelan and Banner's spreading, D = beta / ( 2 tanh( beta pi ) ) sech^2( beta theta ), whose
    // beta depends on how the wave's frequency compares with the peak: waves near it run closest
    // together. Elongated swell narrows the longest waves further ( Horvath 2015, sections 5.3 and 6 ).
    // https://github.com/blackencino/EncinoWaves/blob/master/src/EncinoWaves/DirectionalSpreading.h
    class DonelanBannerSpreading {
    public:
        explicit DonelanBannerSpreading( const double elongation )
            : mElongation{ elongation } {
            if ( elongation <= 0.0 ) {
                return;
            }

            // The product of the two shapes has no closed integral: one per ratio, by the midpoint rule.
            for ( int entry{}; entry < kEntryCount; ++entry ) {
                const double ratio{ std::exp2( kLowestRatio + ( kHighestRatio - kLowestRatio ) * entry / ( kEntryCount - 1 ) ) };
                double integral{};

                for ( int step{}; step < kIntegrationSteps; ++step ) {
                    integral += GetShape( ratio, std::numbers::pi * ( step + .5 ) / kIntegrationSteps );
                }

                mScale[static_cast<core::usize>( entry )] = kIntegrationSteps / ( kOceanTau * integral );
            }
        }

        MKT_NODISCARD auto Evaluate( const double ratio, const double cosine ) const -> double {
            const double shape{ GetShape( ratio, std::acos( std::clamp( cosine, -1.0, 1.0 ) ) ) };

            if ( mElongation <= 0.0 ) {
                return shape;
            }

            const double entry{ std::clamp( ( std::log2( ratio ) - kLowestRatio ) / ( kHighestRatio - kLowestRatio ), 0.0, 1.0 ) * ( kEntryCount - 1 ) };
            const auto low{ static_cast<core::usize>( entry ) };
            const auto high{ std::min<core::usize>( low + 1, kEntryCount - 1 ) };
            return shape * std::lerp( mScale[low], mScale[high], entry - static_cast<double>( low ) );
        }

    private:
        static constexpr int kEntryCount{ 128 };
        static constexpr int kIntegrationSteps{ 256 };
        // Powers of two of omega / peak.
        static constexpr double kLowestRatio{ -4.0 };
        static constexpr double kHighestRatio{ 7.0 };

        MKT_NODISCARD static auto GetBeta( const double ratio ) -> double {
            if ( ratio < .95 ) {
                return 2.61 * std::pow( std::max( ratio, .56 ), 1.3 );
            }

            if ( ratio < 1.6 ) {
                return 2.28 * std::pow( ratio, -1.3 );
            }

            return std::pow( 10.0, -.4 + .8393 * std::exp( -.567 * std::log( ratio * ratio ) ) );
        }

        MKT_NODISCARD auto GetShape( const double ratio, const double angle ) const -> double {
            const double beta{ GetBeta( ratio ) };
            const double hyperbolic{ 1.0 / std::cosh( beta * angle ) };
            const double spreading{ beta / ( 2.0 * std::tanh( beta * std::numbers::pi ) ) * hyperbolic * hyperbolic };

            if ( mElongation <= 0.0 ) {
                return spreading;
            }

            const double power{ 16.0 * std::tanh( 1.0 / ratio ) * mElongation * mElongation };
            return spreading * std::pow( std::abs( std::cos( .5 * angle ) ), 2.0 * power );
        }

        double mElongation{};
        std::array<double, kEntryCount> mScale{};
    };

    MKT_NODISCARD static auto GetOceanSpectralDensity( const scene::WaterSimulationComponent::FftSettings &settings,
        const DonelanBannerSpreading &spreading, double waveNumber, const core::float2 &direction ) -> double {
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
            density = GetJonswapDensity( omega, peak, alpha, settings.mPeakEnhancement );

            if ( settings.mSpreading == scene::WaterSpreading::eDonelanBanner ) {
                density *= spreading.Evaluate( ratio, alignment );
            }
            else {
                const double concentration{ std::clamp( settings.mDirectionalSpread *
                    std::pow( ratio, ratio <= 1.0 ? 5.0 : -2.5 ), .1, 64.0 ) };
                density *= GetCosinePowerSpreading( alignment, concentration );
            }
        }

        if ( settings.mSwellHeight > 0.0f ) {
            const double peak{ kOceanTau / settings.mSwellPeriod };
            const double swellAngle{ settings.mSwellDirection * std::numbers::pi / 180.0 };
            const double swellAlignment{ direction.x * std::cos( swellAngle ) + direction.y * std::sin( swellAngle ) };
            // Gamma=1 gives a PM-shaped swell with integral Hs^2/16 before
            // finite-depth attenuation and the representable cascade cutoffs.
            const double alpha{ 5.0 / 16.0 * settings.mSwellHeight * settings.mSwellHeight *
                std::pow( peak, 4.0 ) / ( kOceanGravity * kOceanGravity ) };
            const double concentration{ settings.mSpreading == scene::WaterSpreading::eDonelanBanner ?
                std::lerp( kSwellConcentration, kLongestSwellConcentration, static_cast<double>( settings.mSwellElongation ) ) : kSwellConcentration };
            density += GetJonswapDensity( omega, peak, alpha, 1.0 ) * GetCosinePowerSpreading( swellAlignment, concentration );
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

        // The random numbers come first and in one order, so two spectra of one seed differ only in
        // how high each wave is: a blend between them keeps every wave's phase.
        const auto visit{ [&]( const core::u32 first, const core::u32 end, const auto &work ) {
            static constexpr auto kNyquist{ kWaterSpectrumResolution / 2 };

            for ( core::u32 row{ first }; row < end; ++row ) {
                for ( core::u32 column{}; column < kWaterSpectrumResolution; ++column ) {
                    if ( ( row == 0 && column == 0 ) || row == kNyquist || column == kNyquist ) {
                        continue;
                    }

                    const int x{ static_cast<int>( column ) - ( column > kNyquist ? static_cast<int>( kWaterSpectrumResolution ) : 0 ) };
                    const int z{ static_cast<int>( row ) - ( row > kNyquist ? static_cast<int>( kWaterSpectrumResolution ) : 0 ) };
                    const double magnitude{ std::sqrt( static_cast<double>( x ) * x + static_cast<double>( z ) * z ) };
                    const double waveNumber{ magnitude * step };

                    if ( waveNumber >= band.mMinimumWaveNumber && waveNumber < band.mMaximumWaveNumber ) {
                        work( spectrum[row * kWaterSpectrumResolution + column], waveNumber, core::float2{ static_cast<float>( x / magnitude ), static_cast<float>( z / magnitude ) } );
                    }
                }
            }
        } };

        visit( 0, kWaterSpectrumResolution, [&]( core::float2 &sample, double, const core::float2 & ) {
            sample = { gaussian( random ), gaussian( random ) };
        } );

        const DonelanBannerSpreading spreading{ settings.mSpreading == scene::WaterSpreading::eDonelanBanner ? settings.mSwellElongation : 0.0 };
        // Independent h0(k) and h0(-k) both enter the real evolved field. The quarter factor
        // preserves the physical variance of JONSWAP; the historical Phillips amplitude convention
        // is kept separately.
        const double normalization{ settings.mSpectrum == scene::WaterSpectrumType::ePhillips ? .5 : .25 };

        ForRows( kWaterSpectrumResolution, [&]( const core::u32 first, const core::u32 end ) {
            visit( first, end, [&]( core::float2 &sample, const double waveNumber, const core::float2 &direction ) {
                const double power{ GetOceanSpectralDensity( settings, spreading, waveNumber, direction ) };
                sample *= static_cast<float>( settings.mAmplitude * step * std::sqrt( normalization * power ) );
            } );
        } );
    }

}// namespace mikoto::renderer
