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

#ifndef MIKOTO_RENDERER_CLOUDS_CLOUD_SHADOW_MAP_HH
#define MIKOTO_RENDERER_CLOUDS_CLOUD_SHADOW_MAP_HH

#include <Renderer/Clouds/CloudLighting.hh>

/**
 * The cloud shadow map ( 38a ): sun-space cascades of optical depth through the clouds, read by
 * every surface, fog and water receiver. A shared cloud shadow for surfaces and fog follows
 * Hillaire, "Physically Based Sky, Atmosphere and Cloud Rendering in Frostbite", SIGGRAPH 2016
 * Physically Based Shading course.
 * https://media.contentapi.ea.com/content/dam/eacom/frostbite/files/s2016_pbs_frostbite_sky_clouds.pdf
 */
namespace mikoto::renderer {

    // Each cascade covers four times the half extent of the one before.
    inline constexpr core::f32 kCloudShadowCascadeScale{ 4.0f };

    // A cascade re-centres once the camera is a quarter of its half extent away.
    inline constexpr core::f32 kCloudShadowRecentre{ 0.25f };

    /** The sun-space axes: mToSun towards the sun, mRight and mUp across it. */
    inline auto BuildCloudShadowBasis( core::float3 toSun ) -> CloudShadowRecord {
        using namespace core;

        toSun = glm::normalize( toSun );
        const float3 right{ glm::normalize( glm::cross( GetCloudLightUp( toSun ), toSun ) ) };
        const float3 up{ glm::cross( toSun, right ) };

        return CloudShadowRecord{
            .mRight = float4{ right, 0 },
            .mUp = float4{ up, 0 },
            .mToSun = float4{ toSun, 0 },
        };
    }

    inline auto GetCloudShadowHalfExtent( core::f32 range, core::u32 cascade ) -> core::f32 {
        return glm::max( range, 1.0f ) * glm::pow( kCloudShadowCascadeScale, core::as<core::f32>( cascade ) );
    }

    /** A cascade centre at a point, snapped to whole texels in the sun's plane so shadows do not
     * shimmer as it moves. Along the sun direction the position does not move the texels.
     */
    inline auto SnapCloudShadowCenter( const CloudShadowRecord &basis, const core::float3 &point, core::f32 halfExtent, core::u32 resolution ) -> core::float3 {
        using namespace core;

        const float3 right{ basis.mRight };
        const float3 up{ basis.mUp };
        const float3 toSun{ basis.mToSun };
        const f32 texel{ 2 * halfExtent / f32( glm::max( resolution, 1u ) ) };
        const float2 planar{ glm::round( float2{ glm::dot( point, right ), glm::dot( point, up ) } / texel ) * texel };

        return right * planar.x + up * planar.y + toSun * glm::dot( point, toSun );
    }

}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CLOUDS_CLOUD_SHADOW_MAP_HH
