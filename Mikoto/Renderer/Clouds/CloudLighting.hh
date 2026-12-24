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

#ifndef MIKOTO_RENDERER_CLOUDS_CLOUD_LIGHTING_HH
#define MIKOTO_RENDERER_CLOUDS_CLOUD_LIGHTING_HH

#include <limits>

#include <EASTL/array.h>
#include <EASTL/vector.h>

#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>

#include <Renderer/Clouds/Clouds.hh>

namespace mikoto::renderer {

    /**
     * Mesh shadow maps for the clouds: one 1024-square map per cloud for the sun, six 256-square
     * faces per point light and one per spot light. At eight clouds and lights that is about
     * 44 MiB of depth.
     */
    inline constexpr core::u32 kCloudSunMapSize{ 1024 };
    inline constexpr core::u32 kCloudLocalMapSize{ 256 };
    inline constexpr core::u32 kCloudCubeFaces{ 6 };

    /** The sun map keeps two texels of border, so filtering at the cloud's edge stays inside it. */
    inline constexpr core::u32 kCloudSunMapBorder{ 4 };

    /** Below this the sun is treated as straight up, and the light basis picks another up vector. */
    inline constexpr core::f32 kCloudVerticalCosine{ 0.99f };

    inline auto GetCloudLightUp( const core::float3 &forward ) -> core::float3 {
        return glm::abs( forward.y ) > kCloudVerticalCosine ? core::float3{ 0, 0, 1 } : core::float3{ 0, 1, 0 };
    }

    /** The eight corners of the unit box at ±0.5. */
    inline auto GetCloudBoxCorner( core::u32 corner ) -> core::float4 {
        return core::float4{ corner & 1 ? 0.5f : -0.5f, corner & 2 ? 0.5f : -0.5f, corner & 4 ? 0.5f : -0.5f, 1.0f };
    }

    /** An orthographic sun view around one cloud box, reaching upstream by upstreamDistance so
     * mesh casters off camera still shadow it. The centre snaps to whole texels, so the map does
     * not shimmer as the cloud drifts.
     */
    inline auto BuildCloudSunShadow( const core::float4x4 &cloud, core::float3 toSun, core::u32 resolution, core::f32 upstreamDistance ) -> core::float4x4 {
        using namespace core;

        toSun = glm::normalize( toSun );
        const auto view{ glm::lookAtRH( float3{}, -toSun, GetCloudLightUp( toSun ) ) * glm::translate( float4x4{ 1 }, -float3{ cloud[3] } ) };

        float3 minimum{ std::numeric_limits<f32>::max() };
        float3 maximum{ std::numeric_limits<f32>::lowest() };

        for ( u32 corner{}; corner < 8; ++corner ) {
            const float3 point{ view * cloud * GetCloudBoxCorner( corner ) };
            minimum = glm::min( minimum, point );
            maximum = glm::max( maximum, point );
        }

        const float2 span{ glm::max( float2{ maximum - minimum }, float2{ 1.0f } ) };
        const float2 texel{ span / f32( resolution - kCloudSunMapBorder ) };
        const float2 center{ glm::round( float2{ minimum + maximum } * 0.5f / texel ) * texel };
        const float2 half{ texel * f32( resolution ) * 0.5f };

        return glm::orthoRH_ZO( center.x - half.x, center.x + half.x, center.y - half.y, center.y + half.y,
                   -maximum.z - glm::max( upstreamDistance, 1.0f ), -minimum.z + 1.0f ) * view;
    }

    /** Local light maps cover range / 1000 to range: the near plane keeps depth precision. */
    inline constexpr core::f32 kCloudLocalNearFraction{ 0.001f };
    inline constexpr core::f32 kCloudMinimumLocalNear{ 0.001f };
    inline constexpr core::f32 kCloudMinimumLocalRange{ 0.02f };
    inline constexpr core::f32 kCloudMinimumConeCosine{ 0.001f };
    inline constexpr core::f32 kCloudMaximumConeCosine{ 0.99999f };

    /** One face of a point light's cube ( face 0..5 along ±x, ±y, ±z ), or a spot light's cone. */
    inline auto BuildCloudLocalShadow( core::float3 position, core::float3 direction, core::f32 range, core::f32 outerCosine,
        core::u32 face, bool point ) -> core::float4x4 {
        using namespace core;

        constexpr eastl::array<float3, kCloudCubeFaces> kDirections{ float3{ 1, 0, 0 }, float3{ -1, 0, 0 }, float3{ 0, 1, 0 },
            float3{ 0, -1, 0 }, float3{ 0, 0, 1 }, float3{ 0, 0, -1 } };
        constexpr eastl::array<float3, kCloudCubeFaces> kUps{ float3{ 0, -1, 0 }, float3{ 0, -1, 0 }, float3{ 0, 0, 1 },
            float3{ 0, 0, -1 }, float3{ 0, -1, 0 }, float3{ 0, -1, 0 } };

        const float3 forward{ point ? kDirections[face] : glm::normalize( direction ) };
        const float3 up{ point ? kUps[face] : GetCloudLightUp( forward ) };
        const f32 angle{ point ? glm::radians( 90.0f ) : 2.0f * glm::acos( glm::clamp( outerCosine, kCloudMinimumConeCosine, kCloudMaximumConeCosine ) ) };

        return glm::perspectiveRH_ZO( angle, 1.0f, glm::max( range * kCloudLocalNearFraction, kCloudMinimumLocalNear ), glm::max( range, kCloudMinimumLocalRange ) ) *
               glm::lookAtRH( float3{}, forward, up ) * glm::translate( float4x4{ 1 }, -position );
    }

    /**
     * Bolt shape: a 24-segment trunk falling one bolt length, then up to eight branches of eight
     * segments each, starting in its upper middle. Radiance follows the flash envelope only, so
     * the topology stays fixed within one flash.
     */
    inline constexpr core::u32 kCloudBoltTrunkSegments{ 24 };
    inline constexpr core::u32 kCloudBoltMaxBranches{ 8 };
    inline constexpr core::u32 kCloudBoltBranchSegments{ 8 };
    inline constexpr core::u32 kCloudBoltBranchFirstRoot{ 3 };
    inline constexpr core::u32 kCloudBoltBranchRootRange{ 15 };
    inline constexpr core::f32 kCloudBoltTrunkEnergy{ 40.0f };
    inline constexpr core::f32 kCloudBoltBranchEnergy{ 16.0f };
    inline constexpr core::f32 kCloudBoltTrunkTaper{ 0.45f };
    inline constexpr core::f32 kCloudBoltBranchWidth{ 0.45f };
    inline constexpr core::f32 kCloudBoltDrift{ 0.3f };
    inline constexpr core::f32 kCloudBoltJitter{ 0.035f };
    inline constexpr core::f32 kCloudBoltVerticalJitter{ 0.35f };
    inline constexpr core::f32 kCloudBoltBranchStep{ 0.025f };
    inline constexpr core::f32 kCloudBoltBranchJitter{ 0.012f };
    inline constexpr core::f32 kCloudBoltMinimumSegment{ 0.001f };
    inline constexpr core::float2 kCloudBoltLengthRange{ 1.0f, 10000.0f };
    inline constexpr core::float2 kCloudBoltWidthRange{ 0.01f, 20.0f };

    /** Seeded, branching ribbons for one flash. An artistic discharge model, not an electrical simulation. */
    inline auto BuildCloudBolt( const CloudLightningSettings &settings, const CloudLightningState &state, eastl::vector<CloudBoltSegment> &segments ) -> void {
        using namespace core;

        if ( !settings.mBoltsEnabled || state.mColorIntensity.w <= 0 || segments.size() >= kMaxCloudBoltSegments ) {
            return;
        }

        // lowbias32 over a golden-ratio Weyl sequence: a cheap, well-mixed random stream.
        u32 seed{ state.mBoltSeed };
        const auto random{ [&]() -> f32 {
            seed += 0x9e3779b9u;
            u32 x{ seed };
            x ^= x >> 16;
            x *= 0x7feb352du;
            x ^= x >> 15;
            x *= 0x846ca68bu;
            x ^= x >> 16;

            return f32( x >> 8 ) / 16777216.0f;
        } };

        const auto append{ [&]( float3 start, float3 end, f32 width, f32 energy ) {
            if ( segments.size() < kMaxCloudBoltSegments && glm::length( end - start ) > kCloudBoltMinimumSegment ) {
                segments.push_back( { float4{ start, width }, float4{ end, state.mColorIntensity.w * energy }, float4{ settings.mColor, 1 } } );
            }
        } };

        const f32 length{ glm::clamp( settings.mBoltLength, kCloudBoltLengthRange.x, kCloudBoltLengthRange.y ) };
        const f32 width{ glm::clamp( settings.mBoltWidth, kCloudBoltWidthRange.x, kCloudBoltWidthRange.y ) };
        const float3 origin{ state.mPositionRadius };
        const float3 drift{ random() - 0.5f, 0, random() - 0.5f };

        eastl::array<float3, kCloudBoltTrunkSegments + 1> trunk{};
        trunk[0] = origin;

        for ( u32 i{ 1 }; i <= kCloudBoltTrunkSegments; ++i ) {
            const f32 t{ f32( i ) / kCloudBoltTrunkSegments };
            const float3 jitter{ random() - 0.5f, ( random() - 0.5f ) * kCloudBoltVerticalJitter, random() - 0.5f };
            trunk[i] = origin + length * ( float3{ drift.x * t * kCloudBoltDrift, -t, drift.z * t * kCloudBoltDrift } + jitter * kCloudBoltJitter );
            append( trunk[i - 1], trunk[i], width * ( 1 - kCloudBoltTrunkTaper * t ), kCloudBoltTrunkEnergy );
        }

        for ( u32 branch{}; branch < glm::min( settings.mBoltBranches, kCloudBoltMaxBranches ); ++branch ) {
            float3 start{ trunk[kCloudBoltBranchFirstRoot + u32( random() * kCloudBoltBranchRootRange )] };
            const float3 forward{ glm::normalize( float3{ ( random() - 0.5f ) * 2, -0.5f - random(), ( random() - 0.5f ) * 2 } ) };

            for ( u32 i{}; i < kCloudBoltBranchSegments; ++i ) {
                const float3 jitter{ random() - 0.5f, random() - 0.5f, random() - 0.5f };
                const float3 end{ start + length * ( forward * kCloudBoltBranchStep + jitter * kCloudBoltBranchJitter ) };
                append( start, end, width * kCloudBoltBranchWidth * ( 1 - f32( i ) / ( kCloudBoltBranchSegments + 1 ) ), kCloudBoltBranchEnergy );
                start = end;
            }
        }
    }

}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CLOUDS_CLOUD_LIGHTING_HH
