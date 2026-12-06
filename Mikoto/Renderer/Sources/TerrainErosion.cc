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

#include <EASTL/vector.h>

#include <Core/Exception.hh>
#include <Renderer/Core/TerrainErosion.hh>

namespace mikoto::renderer {

    static constexpr core::u32 kErosionNeighbors{ 8 };
    static constexpr core::u32 kDropletSpawnAttempts{ 16 };

    static auto CheckErosionPatch( const TerrainErosionPatch &patch ) -> void {
        if ( patch.mWidth < 2 || patch.mHeight < 2 || patch.mWidth > 8192 || patch.mHeight > 8192 ||
            patch.mSpacing.x <= 0.0f || patch.mSpacing.y <= 0.0f ||
            patch.mHeights.size() != core::usize{ patch.mWidth } * patch.mHeight || patch.mMask.size() != patch.mHeights.size() ) {
            MKT_THROW_INVALID_ARGUMENT( "Invalid terrain erosion patch dimensions or spacing." );
        }
    }

    auto SanitizeThermalErosion( ThermalErosionSettings &settings ) -> void {
        settings.mTalusAngle = std::clamp( settings.mTalusAngle, 0.0f, 89.0f );
        settings.mSurfaceThickness = std::clamp( settings.mSurfaceThickness, 0.0f, 1000.0f );
        settings.mIterations = std::clamp( settings.mIterations, 1u, 128u );
        settings.mRate = std::clamp( settings.mRate, 0.0f, 0.5f );
        settings.mNoiseStrength = std::clamp( settings.mNoiseStrength, 0.0f, 1.0f );
        settings.mNoiseScale = std::clamp( settings.mNoiseScale, 0.01f, 10000.0f );
        settings.mNoiseMode = core::as<ErosionNoiseMode>( std::min( core::as<core::u32>( settings.mNoiseMode ), 2u ) );
    }

    auto SanitizeHydraulicErosion( HydraulicErosionSettings &settings ) -> void {
        settings.mIterations = std::clamp( settings.mIterations, 1u, 128u );
        settings.mDropletsPerIteration = std::clamp( settings.mDropletsPerIteration, 1u, 256u );
        settings.mMaxDropletSteps = std::clamp( settings.mMaxDropletSteps, 1u, 256u );
        settings.mSurfaceThickness = std::clamp( settings.mSurfaceThickness, 0.0f, 1000.0f );
        settings.mRainAmount = std::clamp( settings.mRainAmount, 0.001f, 100.0f );
        settings.mSedimentCapacity = std::clamp( settings.mSedimentCapacity, 0.0f, 100.0f );
        settings.mMinimumSlope = std::clamp( settings.mMinimumSlope, 0.0f, 1.0f );
        settings.mInertia = std::clamp( settings.mInertia, 0.0f, 0.99f );
        settings.mErosionRate = std::clamp( settings.mErosionRate, 0.0f, 1.0f );
        settings.mDepositionRate = std::clamp( settings.mDepositionRate, 0.0f, 1.0f );
        settings.mEvaporation = std::clamp( settings.mEvaporation, 0.001f, 1.0f );
        settings.mGravity = std::clamp( settings.mGravity, 0.0f, 50.0f );
        settings.mInitialSpeed = std::clamp( settings.mInitialSpeed, 0.0f, 100.0f );
        settings.mErosionRadius = std::clamp( settings.mErosionRadius, 0.01f, 100.0f );
    }

    static auto ErosionHash( core::u32 value ) -> core::u32 {
        value ^= value >> 16;
        value *= 0x7feb352du;
        value ^= value >> 15;
        value *= 0x846ca68bu;
        return value ^ ( value >> 16 );
    }

    static auto GetErosionRandom( core::u32 &state ) -> core::f32 {
        state = ErosionHash( state + 0x9e3779b9u );
        return ( core::as<core::f32>( state >> 8 ) + 0.5f ) / 16777216.0f;
    }

    static auto GetErosionNoise( core::float2 position, core::u32 seed ) -> core::f32 {
        const auto x{ core::as<core::i32>( std::floor( position.x ) ) };
        const auto y{ core::as<core::i32>( std::floor( position.y ) ) };
        const auto blend{ glm::smoothstep( core::float2{}, core::float2{ 1.0f }, glm::fract( position ) ) };
        const auto value{ [seed]( core::i32 column, core::i32 row ) {
            return core::as<core::f32>( ErosionHash( core::as<core::u32>( column ) ^ ErosionHash( core::as<core::u32>( row ) ) ^ seed ) >> 8 ) / 16777216.0f;
        } };
        return glm::mix( glm::mix( value( x, y ), value( x + 1, y ), blend.x ),
            glm::mix( value( x, y + 1 ), value( x + 1, y + 1 ), blend.x ), blend.y );
    }

    struct ThermalNeighbor {
        core::i32 mX{};
        core::i32 mY{};
        core::f32 mDistance{};
    };

    auto ApplyThermalErosion( const TerrainErosionPatch &patch, ThermalErosionSettings settings, core::f32 strength ) -> bool {
        CheckErosionPatch( patch );
        SanitizeThermalErosion( settings );
        strength = std::clamp( strength, 0.0f, 1.0f );
        if ( strength == 0.0f || settings.mRate == 0.0f || settings.mSurfaceThickness == 0.0f ) {
            return false;
        }
        // Jako & Toth (2011), section 2.4, equations (17)-(18):
        // https://old.cescg.org/CESCG-2011/papers/TUBudapest-Jako-Balazs.pdf
        // Adaptation: a CPU-local brush patch replaces the full-grid GPU pipes.
        // Read old heights, accumulate outflow/inflow, then publish together.
        // Mask both endpoints so strokes cannot deposit outside their footprint.
        const eastl::vector<core::f32> initial( patch.mHeights.data(), patch.mHeights.data() + patch.mHeights.size() );
        eastl::vector<core::f32> delta( patch.mHeights.size(), 0.0f );
        eastl::vector<core::f32> mobility( patch.mHeights.size(), 0.0f );
        const auto threshold{ std::tan( settings.mTalusAngle * std::numbers::pi_v<core::f32> / 180.0f ) };
        // Grid spacing and the eight offsets do not change between iterations.
        // Precompute distances once instead of taking a square root per cell,
        // per neighbor, per iteration.
        std::array<ThermalNeighbor, kErosionNeighbors> offsets{};
        core::u32 offsetCount{};
        for ( core::i32 y{ -1 }; y <= 1; ++y ) {
            for ( core::i32 x{ -1 }; x <= 1; ++x ) {
                if ( x != 0 || y != 0 ) {
                    offsets[offsetCount++] = ThermalNeighbor{
                        .mX = x,
                        .mY = y,
                        .mDistance = glm::length( core::float2{ x, y } * patch.mSpacing ),
                    };
                }
            }
        }
        for ( core::u32 y{}; y < patch.mHeight; ++y ) {
            for ( core::u32 x{}; x < patch.mWidth; ++x ) {
                const auto noise{ GetErosionNoise( ( patch.mOrigin + core::float2{ x, y } * patch.mSpacing ) / settings.mNoiseScale, settings.mSeed ) };
                const auto variation{ settings.mNoiseMode == ErosionNoiseMode::eLower ? -noise :
                    settings.mNoiseMode == ErosionNoiseMode::eRaise ? noise : noise * 2.0f - 1.0f };
                mobility[core::usize{ y } * patch.mWidth + x] = std::clamp( 1.0f + variation * settings.mNoiseStrength, 0.0f, 2.0f );
            }
        }
        bool changed{};
        for ( core::u32 iteration{}; iteration < settings.mIterations; ++iteration ) {
            std::fill( delta.begin(), delta.end(), 0.0f );
            for ( core::u32 y{}; y < patch.mHeight; ++y ) {
                for ( core::u32 x{}; x < patch.mWidth; ++x ) {
                    const auto index{ core::usize{ y } * patch.mWidth + x };
                    if ( patch.mMask[index] == 0.0f ) {
                        continue;
                    }
                    core::usize neighbors[kErosionNeighbors]{};
                    core::f32 weights[kErosionNeighbors]{};
                    core::u32 count{};
                    core::f32 total{};
                    core::f32 maximum{};
                    for ( const auto &offset: offsets ) {
                        const auto nx{ core::as<core::i32>( x ) + offset.mX };
                        const auto ny{ core::as<core::i32>( y ) + offset.mY };
                        if ( nx < 0 || ny < 0 || nx >= core::as<core::i32>( patch.mWidth ) ||
                             ny >= core::as<core::i32>( patch.mHeight ) ) {
                            continue;
                        }
                        const auto neighbor{ core::usize{ core::as<core::u32>( ny ) } * patch.mWidth + nx };
                        const auto excess{ patch.mHeights[index] - patch.mHeights[neighbor] - threshold * offset.mDistance };
                        if ( excess > 0.0f && patch.mMask[neighbor] > 0.0f ) {
                            neighbors[count] = neighbor;
                            weights[count] = excess * std::min( patch.mMask[index], patch.mMask[neighbor] );
                            total += weights[count];
                            // Limit the flux itself by endpoint permeability. Merely
                            // normalizing masked neighbor weights cancels falloff
                            // when the only destination has a weak mask.
                            maximum = std::max( maximum, weights[count] );
                            ++count;
                        }
                    }
                    if ( total == 0.0f ) {
                        continue;
                    }
                    const auto available{ std::max( 0.0f, patch.mHeights[index] - initial[index] + settings.mSurfaceThickness ) };
                    const auto amount{ std::min( available, maximum * 0.5f * settings.mRate * strength * mobility[index] ) };
                    delta[index] -= amount;
                    for ( core::u32 neighbor{}; neighbor < count; ++neighbor ) {
                        delta[neighbors[neighbor]] += amount * weights[neighbor] / total;
                    }
                }
            }
            bool iterationChanged{};
            for ( core::usize index{}; index < patch.mHeights.size(); ++index ) {
                const auto previous{ patch.mHeights[index] };
                patch.mHeights[index] += delta[index];
                iterationChanged |= patch.mHeights[index] != previous;
            }
            changed |= iterationChanged;
            if ( !iterationChanged ) {
                break;
            }
        }
        return changed;
    }

    struct ErosionHeightSample {
        core::f32 mHeight{};
        core::float2 mGradient{};
        core::f32 mMask{};
        core::usize mIndices[4]{};
        core::f32 mWeights[4]{};
    };

    static auto GetErosionHeight( const TerrainErosionPatch &patch, core::float2 position ) -> ErosionHeightSample {
        const auto x{ core::as<core::u32>( std::floor( position.x ) ) };
        const auto y{ core::as<core::u32>( std::floor( position.y ) ) };
        const auto fraction{ glm::fract( position ) };
        ErosionHeightSample result{
            .mIndices = { core::usize{ y } * patch.mWidth + x, core::usize{ y } * patch.mWidth + x + 1,
                core::usize{ y + 1 } * patch.mWidth + x, core::usize{ y + 1 } * patch.mWidth + x + 1 },
            .mWeights = { ( 1 - fraction.x ) * ( 1 - fraction.y ), fraction.x * ( 1 - fraction.y ),
                ( 1 - fraction.x ) * fraction.y, fraction.x * fraction.y },
        };
        for ( core::u32 corner{}; corner < 4; ++corner ) {
            result.mHeight += patch.mHeights[result.mIndices[corner]] * result.mWeights[corner];
            result.mMask += patch.mMask[result.mIndices[corner]] * result.mWeights[corner];
        }
        result.mGradient.x = glm::mix( patch.mHeights[result.mIndices[1]] - patch.mHeights[result.mIndices[0]],
            patch.mHeights[result.mIndices[3]] - patch.mHeights[result.mIndices[2]], fraction.y ) / patch.mSpacing.x;
        result.mGradient.y = glm::mix( patch.mHeights[result.mIndices[2]] - patch.mHeights[result.mIndices[0]],
            patch.mHeights[result.mIndices[3]] - patch.mHeights[result.mIndices[1]], fraction.x ) / patch.mSpacing.y;
        return result;
    }

    MKT_NODISCARD static auto DepositErosionSediment( const TerrainErosionPatch &patch, const ErosionHeightSample &sample, core::f32 amount ) -> core::f32 {
        if ( sample.mMask <= 0.0f ) {
            return 0.0f;
        }
        for ( core::u32 corner{}; corner < 4; ++corner ) {
            patch.mHeights[sample.mIndices[corner]] += amount * sample.mWeights[corner] * patch.mMask[sample.mIndices[corner]];
        }
        // Keep unapplied sediment suspended. Dividing by the mask would turn
        // a soft brush edge into a full-strength deposit on fewer vertices.
        return amount * sample.mMask;
    }

    struct ErosionBrushCell {
        core::usize mIndex{};
        core::f32 mWeight{};
    };

    auto ApplyHydraulicErosion( const TerrainErosionPatch &patch, HydraulicErosionSettings settings, core::f32 strength ) -> bool {
        CheckErosionPatch( patch );
        SanitizeHydraulicErosion( settings );
        strength = std::clamp( strength, 0.0f, 1.0f );
        if ( strength == 0.0f || settings.mErosionRate == 0.0f || settings.mSurfaceThickness == 0.0f ) {
            return false;
        }
        // Independent droplet-model implementation following Beyer, Ranmantaru
        // and Seb Lague's bilinear height/gradient, capacity and erosion brush.
        // https://www.firespark.de/resources/downloads/implementation%20of%20a%20methode%20for%20hydraulic%20erosion.pdf
        // https://ranmantaru.com/blog/2011/10/08/water-erosion-on-heightmap-terrain/
        // https://github.com/SebLague/Hydraulic-Erosion/blob/master/Assets/Scripts/Erosion.cs
        // This is a brush-local CPU adaptation, not Jako's grid fluid solver.
        // Metre-based slope/kinetic energy makes behavior independent of vertical
        // heightmap normalization. Exiting drops carry suspended sediment out of the patch.
        const eastl::vector<core::f32> initial( patch.mHeights.data(), patch.mHeights.data() + patch.mHeights.size() );
        auto random{ settings.mSeed };
        const auto stepLength{ std::min( patch.mSpacing.x, patch.mSpacing.y ) };
        const auto radius{ std::max( settings.mErosionRadius, stepLength ) };
        const auto radiusX{ std::min( core::as<core::i32>( std::ceil( radius / patch.mSpacing.x ) ), core::as<core::i32>( patch.mWidth - 1 ) ) };
        const auto radiusY{ std::min( core::as<core::i32>( std::ceil( radius / patch.mSpacing.y ) ), core::as<core::i32>( patch.mHeight - 1 ) ) };
        // Reuse a single weighted stencil across steps/drops. The original
        // two scans repeated boundary tests and distance square roots twice.
        eastl::vector<ErosionBrushCell> brush{};
        brush.reserve( std::min( patch.mHeights.size(),
            core::usize{ core::as<core::u32>( 2 * radiusX + 1 ) } * ( 2 * radiusY + 1 ) ) );
        bool changed{};
        for ( core::u32 droplet{}; droplet < settings.mIterations * settings.mDropletsPerIteration; ++droplet ) {
            core::float2 position{};
            ErosionHeightSample sample{};
            bool accepted{};
            for ( core::u32 attempt{}; attempt < kDropletSpawnAttempts; ++attempt ) {
                position = core::float2{ GetErosionRandom( random ) * ( patch.mWidth - 1.001f ), GetErosionRandom( random ) * ( patch.mHeight - 1.001f ) };
                sample = GetErosionHeight( patch, position );
                if ( GetErosionRandom( random ) < sample.mMask ) {
                    accepted = true;
                    break;
                }
            }
            if ( !accepted ) {
                continue;// Exhausted rejection sampling must not force a drop into weak falloff.
            }
            core::float2 direction{};
            core::f32 speed{ settings.mInitialSpeed };
            core::f32 water{ settings.mRainAmount };
            core::f32 sediment{};
            for ( core::u32 step{}; step < settings.mMaxDropletSteps; ++step ) {
                sample = GetErosionHeight( patch, position );
                direction = direction * settings.mInertia - sample.mGradient * ( 1.0f - settings.mInertia );
                const auto length{ glm::length( direction ) };
                if ( length < 1e-8f || water < 0.001f ) {
                    break;
                }
                direction /= length;
                const auto next{ position + direction * stepLength / patch.mSpacing };
                if ( next.x < 0.0f || next.y < 0.0f || next.x >= patch.mWidth - 1 || next.y >= patch.mHeight - 1 ) {
                    break;
                }
                const auto destination{ GetErosionHeight( patch, next ) };
                if ( destination.mMask <= 0.0f ) {
                    break;
                }
                const auto difference{ destination.mHeight - sample.mHeight };
                const auto capacity{ std::max( -difference / stepLength, settings.mMinimumSlope ) * speed * water * settings.mSedimentCapacity };
                if ( difference > 0.0f || sediment > capacity ) {
                    const auto requested{ difference > 0.0f ? std::min( sediment, difference ) : ( sediment - capacity ) * settings.mDepositionRate };
                    const auto deposited{ DepositErosionSediment( patch, sample, requested ) };
                    sediment -= deposited;
                    if ( difference > 0.0f && deposited < difference ) {
                        break;
                    }
                }
                else {
                    // Clamp to the downstream height drop to avoid excavating a
                    // pit under the droplet. Spread excavation with a world-space
                    // bell brush. The mask also attenuates removal and the soil
                    // budget; normalizing stencil weights alone cancels falloff
                    // and cuts a full-depth trench against the protected apron.
                    const auto requested{ std::min( ( capacity - sediment ) * settings.mErosionRate * strength, -difference ) * sample.mMask };
                    if ( requested > 0.0f ) {
                        const auto x{ core::as<core::i32>( position.x ) };
                        const auto y{ core::as<core::i32>( position.y ) };
                        core::f32 total{};
                        brush.clear();
                        for ( core::i32 dy{ -radiusY }; dy <= radiusY; ++dy ) {
                            for ( core::i32 dx{ -radiusX }; dx <= radiusX; ++dx ) {
                                const auto nx{ x + dx };
                                const auto ny{ y + dy };
                                if ( nx < 0 || ny < 0 || nx >= core::as<core::i32>( patch.mWidth ) ||
                                     ny >= core::as<core::i32>( patch.mHeight ) ) {
                                    continue;
                                }
                                const auto index{ core::usize{ core::as<core::u32>( ny ) } * patch.mWidth + nx };
                                const auto distance{ glm::length( ( core::float2{ nx, ny } - position ) * patch.mSpacing ) };
                                const auto weight{ std::max( 0.0f, 1.0f - distance / radius ) * patch.mMask[index] };
                                if ( weight > 0.0f ) {
                                    total += weight;
                                    brush.push_back( ErosionBrushCell{ .mIndex = index, .mWeight = weight } );
                                }
                            }
                        }
                        for ( const auto &cell: brush ) {
                            const auto available{ std::max( 0.0f, patch.mHeights[cell.mIndex] - initial[cell.mIndex] + settings.mSurfaceThickness * patch.mMask[cell.mIndex] ) };
                            const auto eroded{ std::min( available, requested * ( cell.mWeight / total ) ) };
                            const auto before{ patch.mHeights[cell.mIndex] };
                            patch.mHeights[cell.mIndex] -= eroded;
                            const auto removed{ before - patch.mHeights[cell.mIndex] };
                            sediment += removed;
                            changed |= removed > 0.0f;
                        }
                    }
                }
                // Downhill height loss increases speed; use -2*g*deltaHeight,
                // rather than the sign-inverted update in the linked C# sample.
                speed = std::sqrt( std::max( 0.0f, speed * speed - 2.0f * settings.mGravity * difference ) );
                water *= 1.0f - settings.mEvaporation;
                position = next;
            }
            // Open boundary, as in the linked droplet implementation: suspended
            // sediment leaves with an exiting/expired drop. Dumping it into the
            // last four texels builds artificial walls along the brush falloff,
            // especially when the mask concentrates deposits onto one corner.
        }
        return changed;
    }

}// namespace mikoto::renderer
