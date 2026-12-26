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

// Surface-lighting utilities: tangent normal maps, environment sampling and direct-light
// attenuation. Keep roughness and coordinate conventions aligned with the material BRDF.

#pragma once

#include "PunctualLighting_Helpers.slang"
#include "LightInfo.slang"
#include "Math_Helpers.slang"
#include "NormalMap_Helpers.slang"

// ============================================================================
// Structures
// ============================================================================
struct DirectionalShadowMapInfo {
    float4x4 mLightView;
    float4x4 mLightProjection;
    float4x4 mLightViewProjection;// For final shading pass shadow calculation

    uint mCasterMapID;
};

// ============================================================================
// Helpers
// ============================================================================

// Normal mapping without stored tangents: a cotangent frame from screen derivatives
// of position q and texture coordinate st,
//
//   T = normalize( dq/dx * dst/dy.y - dq/dy * dst/dx.y ),   B = -normalize( N x T )
//   n = normalize( [ T B N ] ( 2 tex - 1 ) )
//
// Ref: Schüler, "Normal Mapping Without Precomputed Tangents", http://www.thetenthplanet.de/archives/1180
float3 GetNormalFromMap( Sampler2D normalMap, float2 uv, float3 inNormal, float3 worldPos, float normalScale = 1.0 ) {
    float3 tangentNormal = UnpackNormal( normalMap.Sample( uv ).xy );

    float3 q1 = ddx( worldPos );
    float3 q2 = ddy( worldPos );
    float2 st1 = ddx( uv );
    float2 st2 = ddy( uv );

    float3 N = normalize( inNormal );
    float3 T = normalize( q1 * st2.y - q2 * st1.y );
    float3 B = -normalize( cross( N, T ) );
    float3x3 TBN = float3x3( T, B, N );

    return normalize( mul( tangentNormal, TBN ) );
}

float3 GetNormalFromMap( Texture2D normalMap, SamplerState normalMapSampler, float2 uv, float3 inNormal,
                         float3 worldPos, float normalScale = 1.0 ) {
    // Perturb normal, see http://www.thetenthplanet.de/archives/1180
    float3 tangentNormal = UnpackNormal( normalMap.Sample( normalMapSampler, uv ).xy );
    tangentNormal.xy *= normalScale;

    float3 q1 = ddx( worldPos );
    float3 q2 = ddy( worldPos );
    float2 st1 = ddx( uv );
    float2 st2 = ddy( uv );

    float3 N = normalize( inNormal );
    float3 T = normalize( q1 * st2.y - q2 * st1.y );
    float3 B = -normalize( cross( N, T ) );
    float3x3 TBN = float3x3( T, B, N );

    return normalize( mul( tangentNormal, TBN ) );
}

// GetNormalFromMap with explicit derivatives (SampleGrad and an analytic
// cotangent frame), for passes without helper lanes such as compute resolves.
// The anisotropic lobe's frame: t along dP/du of the texture coordinates, made perpendicular to n
// and turned by @p rotation turns around it; b = n x t. Without a UV gradient t is any tangent.
//
//   dP/du = ( dP/dx dv/dy - dP/dy dv/dx ) / ( du/dx dv/dy - du/dy dv/dx )
void GetAnisotropicFrame( float3 n, float3 dPdx, float3 dPdy, float2 uvDx, float2 uvDy, float rotation,
    out float3 tangent, out float3 bitangent ) {
    float determinant = uvDx.x * uvDy.y - uvDy.x * uvDx.y;
    tangent = abs( determinant ) > 1e-12 ? ( dPdx * uvDy.y - dPdy * uvDx.y ) / determinant : float3( 0.0 );
    tangent -= n * dot( n, tangent );

    if ( dot( tangent, tangent ) < 1e-12 ) {
        tangent = abs( n.y ) < 0.99 ? cross( float3( 0, 1, 0 ), n ) : cross( float3( 1, 0, 0 ), n );
    }

    tangent = normalize( tangent );
    float angle = 2.0 * PI_Value * rotation;
    tangent = cos( angle ) * tangent + sin( angle ) * cross( n, tangent );
    bitangent = cross( n, tangent );
}

float3 GetNormalFromMapGrad( Texture2D normalMap, SamplerState normalMapSampler, float2 uv, float2 uvDx, float2 uvDy,
                             float3 inNormal, float3 positionDx, float3 positionDy, float normalScale = 1.0 ) {
    float3 tangentNormal = UnpackNormal( normalMap.SampleGrad( normalMapSampler, uv, uvDx, uvDy ).xy );
    tangentNormal.xy *= normalScale;

    float3 N = normalize( inNormal );
    float3 T = normalize( positionDx * uvDy.y - positionDy * uvDx.y );
    float3 B = -normalize( cross( N, T ) );
    float3x3 TBN = float3x3( T, B, N );

    return normalize( mul( tangentNormal, TBN ) );
}

// Cotangent frame for the coat's own UV set, independent of the base normal.
// Degenerate UVs leave the geometric normal unchanged (also used by previews).
float3 GetClearCoatNormalFromMap( Texture2D normalMap, SamplerState mapSampler,
                                float2 uv, float3 inNormal, float3 worldPos, float scale ) {
    float3 n = normalize( inNormal );
    float3 dp1 = ddx( worldPos );
    float3 dp2 = ddy( worldPos );
    float2 duv1 = ddx( uv );
    float2 duv2 = ddy( uv );
    float3 dp2perp = cross( dp2, n );
    float3 dp1perp = cross( n, dp1 );
    float3 tangent = dp2perp * duv1.x + dp1perp * duv2.x;
    float3 bitangent = dp2perp * duv1.y + dp1perp * duv2.y;
    float lengthSquared = max( dot( tangent, tangent ), dot( bitangent, bitangent ) );
    float3 mapped = UnpackNormal( normalMap.Sample( mapSampler, uv ).xy );
    mapped.xy *= scale;
    if ( lengthSquared <= 1e-12 || scale == 0 ) {
        return n;
    }
    float3 result = ( tangent * mapped.x + bitangent * mapped.y ) * rsqrt( lengthSquared ) + n * mapped.z;
    return dot( result, result ) > 1e-12 ? normalize( result ) : n;
}

// GetClearCoatNormalFromMap with explicit derivatives, for compute shading.
float3 GetClearCoatNormalFromMapGrad( Texture2D normalMap, SamplerState mapSampler, float2 uv, float2 uvDx, float2 uvDy,
                                      float3 inNormal, float3 positionDx, float3 positionDy, float scale ) {
    float3 n = normalize( inNormal );
    float3 dp2perp = cross( positionDy, n );
    float3 dp1perp = cross( n, positionDx );
    float3 tangent = dp2perp * uvDx.x + dp1perp * uvDy.x;
    float3 bitangent = dp2perp * uvDx.y + dp1perp * uvDy.y;
    float lengthSquared = max( dot( tangent, tangent ), dot( bitangent, bitangent ) );
    float3 mapped = UnpackNormal( normalMap.SampleGrad( mapSampler, uv, uvDx, uvDy ).xy );
    mapped.xy *= scale;
    if ( lengthSquared <= 1e-12 || scale == 0 ) {
        return n;
    }
    float3 result = ( tangent * mapped.x + bitangent * mapped.y ) * rsqrt( lengthSquared ) + n * mapped.z;
    return dot( result, result ) > 1e-12 ? normalize( result ) : n;
}

// View distance from a [0, 1] perspective depth (n = near, f = far):
//   z_ndc = 2 d - 1,   z_view = 2 n f / ( f + n - z_ndc ( f - n ) )
float LinearDepth( float depth, float2 planes ) {
    float z = depth * 2.0 - 1.0;

    return ( 2.0 * planes.x * planes.y ) / ( planes.y + planes.x - z * ( planes.y - planes.x ) );
}

// The depth view: near reads bright, the far plane black.
float4 GetDepthViewColor( float viewDepth, float2 planes ) {
    float shade = abs( 1.0 - ( viewDepth - planes.x ) / ( planes.y - planes.x ) );
    return float4( shade.xxx, 1.0 );
}

// glTF emission: L_e = emissiveFactor * emissiveTexture * emissiveStrength.
float3 CalculateEmissive( float3 emissiveFactors, float emissiveIntensity, int emissionIndex, Sampler2D emissiveMap,
                          float2 uv ) {
    return emissiveFactors * emissiveMap.Sample( uv ).rgb * emissiveIntensity;
}

// Emission without a texture (the texture term is white).
float3 CalculateEmissive( float3 emissiveFactors, float emissiveIntensity, int emissionIndex, float2 uv ) {
    return emissiveFactors * emissiveIntensity;
}

// Hash of a 2D coordinate: frac( sin( dot( co, ( 12.9898, 78.233 ) ) ) * 43758.5453 ), with the
// dot product wrapped by fmod to keep sin's argument small (precision on mobile GPUs).
// Ref: http://byteblacksmith.com/improvements-to-the-canonical-one-liner-glsl-rand-for-opengl-es-2-0/
float Random( float2 co ) {
    const float a = 12.9898;
    const float b = 78.233;
    const float c = 43758.5453;

    float dt = dot( co, float2( a, b ) );
    float sn = fmod( dt, 3.14 );
    return frac( sin( sn ) * c );
}

// i-th of N Hammersley points: ( i / N, radical inverse base 2 of i ). The radical inverse
// mirrors the bits of i about the binary point (swap halves, then bytes, nibbles, pairs, bits).
// Ref: http://holger.dammertz.org/stuff/notes_HammersleyOnHemisphere.html
float2 Hammersley2D( uint i, uint N ) {
    uint bits = ( i << 16 ) | ( i >> 16 );
    bits = ( ( bits & 0x55555555u ) << 1 ) | ( ( bits & 0xAAAAAAAAu ) >> 1 );
    bits = ( ( bits & 0x33333333u ) << 2 ) | ( ( bits & 0xCCCCCCCCu ) >> 2 );
    bits = ( ( bits & 0x0F0F0F0Fu ) << 4 ) | ( ( bits & 0xF0F0F0F0u ) >> 4 );
    bits = ( ( bits & 0x00FF00FFu ) << 8 ) | ( ( bits & 0xFF00FF00u ) >> 8 );

    float rdi = float( bits ) * 2.3283064365386963e-10;
    return float2( float( i ) / float( N ), rdi );
}

// GGX half-vector importance sampling (Karis 2013), alpha = roughness^2:
//
//   phi       = 2 pi Xi.x
//   cos theta = sqrt( ( 1 - Xi.y ) / ( 1 + ( alpha^2 - 1 ) Xi.y ) )
//
// The azimuth gets a small per-normal jitter to break up banding in prefiltering.
// Ref: http://blog.selfshadow.com/publications/s2013-shading-course/karis/s2013_pbs_epic_slides.pdf
float3 ImportanceSample_GGX( float2 Xi, float roughness, float3 normal ) {
    float alpha = roughness * roughness;
    float phi = 2.0 * PI_Value * Xi.x + Random( normal.xz ) * 0.1;
    float cosTheta = sqrt( ( 1.0 - Xi.y ) / ( 1.0 + ( alpha * alpha - 1.0 ) * Xi.y ) );
    float sinTheta = sqrt( 1.0 - cosTheta * cosTheta );

    float3 H = float3( sinTheta * cos( phi ), sinTheta * sin( phi ), cosTheta );

    // Tangent space
    float3 up = abs( normal.z ) < 0.999 ? float3( 0, 0, 1 ) : float3( 1, 0, 0 );
    float3 tangentX = normalize( cross( up, normal ) );
    float3 tangentY = normalize( cross( normal, tangentX ) );

    // Convert to world Space
    return normalize( tangentX * H.x + tangentY * H.y + normal * H.z );
}

// Equirectangular lookup: u = atan2( z, x ) / 2 pi + 1/2, v = asin( y ) / pi + 1/2.
float2 SampleSphericalMap( float3 v ) {
    float2 uv = float2( atan2( v.z, v.x ), asin( v.y ) );
    uv *= invAtan;
    uv += 0.5f;
    return uv;
}

// Split-sum specular radiance: the prefiltered cube's mip is linear in roughness,
// lod = roughness * maxLod, with explicit trilinear blending between the two mips.
float3 PrefilteredReflection( SamplerCube prefilteredEnv, float3 R, float roughness, float maxReflectionLOD ) {
    float lod = roughness * maxReflectionLOD;
    float lodFloor = floor( lod );
    float lodCeil = ceil( lod );

    float3 a = prefilteredEnv.SampleLevel( R, lodFloor ).rgb;
    float3 b = prefilteredEnv.SampleLevel( R, lodCeil ).rgb;

    return lerp( a, b, lod - lodFloor );
}

// GGX distribution, a = roughness^2: D = a^2 / ( pi ( (n.h)^2 ( a^2 - 1 ) + 1 )^2 ).
float DistributionGGX( float3 N, float3 H, float roughness ) {
    float a = roughness * roughness;
    float a2 = a * a;

    float NdotH = max( dot( N, H ), 0.0 );
    float NdotH2 = NdotH * NdotH;

    float denom = NdotH2 * ( a2 - 1.0 ) + 1.0;
    denom = PI_Value * denom * denom;

    return a2 / denom;
}

// Roughness-aware Schlick Fresnel for ambient light (Lagarde):
//   F = F0 + ( max( 1 - roughness, F0 ) - F0 )( 1 - cos )^5
// Rough surfaces lose the grazing Fresnel peak they would average out over the lobe.
float3 F_SchlickR( float cosTheta, float3 F0, float roughness ) {
    return F0 + ( max( float3( 1.0 - roughness ), F0 ) - F0 ) * pow( 1.0 - cosTheta, 5.0 );
}

// Schlick-GGX masking for direct lighting (Karis 2013): k = ( roughness + 1 )^2 / 8,
//   G1( n.v ) = (n.v) / ( (n.v)( 1 - k ) + k )
float GeometrySchlickGGX( float NdotV, float roughness ) {
    float r = ( roughness + 1.0 );
    float k = ( r * r ) / 8.0;

    float nom = NdotV;
    float denom = NdotV * ( 1.0 - k ) + k;

    return nom / denom;
}

// Separable Smith: G = G1( n.v ) G1( n.l ).
float GeometrySmith( float3 N, float3 V, float3 L, float roughness ) {
    float NdotV = max( dot( N, V ), 0.0 );
    float NdotL = max( dot( N, L ), 0.0 );
    float ggx2 = GeometrySchlickGGX( NdotV, roughness );
    float ggx1 = GeometrySchlickGGX( NdotL, roughness );

    return ggx1 * ggx2;
}

// Lights shade with color × mIntensity in shader units ( PunctualLighting_Helpers.slang ).
float3 ComputeDirectionalLight( float3 N, float3 V, float3 F0, float roughness, float metallic, float3 albedo,
                                LightInfo lightInfo ) {
    float3 L = normalize( -lightInfo.mDirection.xyz );
    float3 H = normalize( V + L );

    float3 radiance = lightInfo.mDiffuse.xyz * lightInfo.mIntensity;

    // NDF, Geometry, Fresnel
    float NDF = DistributionGGX( N, H, roughness );
    float G = GeometrySmith( N, V, L, roughness );
    float3 F = FresnelSchlick( max( dot( H, V ), 0.0 ), F0 );

    float3 numerator = NDF * G * F;
    float denom = 4.0 * max( dot( N, V ), 0.0 ) * max( dot( N, L ), 0.0 ) + 0.0001;
    float3 specular = numerator / denom;

    // Diffuse term
    float3 kS = F;
    float3 kD = ( 1.0 - kS ) * ( 1.0 - metallic );

    float NdotL = max( dot( N, L ), 0.0 );
    return ( kD * ( albedo / PI_Value ) + specular ) * radiance * NdotL;
}

float3 ComputeSpotLight( float3 N, float3 V, float3 F0, float roughness, float metallic, float3 albedo,
                         LightInfo lightInfo, float3 worldPos ) {
    float3 L = normalize( lightInfo.mPosition.xyz - worldPos );
    float3 H = normalize( V + L );

    // The point light's falloff masked by the cone.
    float3 radiance = lightInfo.mDiffuse.xyz * lightInfo.mIntensity * GetPunctualAttenuation( lightInfo, lightInfo.mPosition.xyz - worldPos );

    // BRDF
    float NDF = DistributionGGX( N, H, roughness );
    float G = GeometrySmith( N, V, L, roughness );
    float3 F = FresnelSchlick( max( dot( H, V ), 0.0 ), F0 );

    float3 numerator = NDF * G * F;
    float denom = 4.0 * max( dot( N, V ), 0.0 ) * max( dot( N, L ), 0.0 ) + 0.0001;
    float3 specular = numerator / denom;

    float3 kS = F;
    float3 kD = ( 1.0 - kS ) * ( 1.0 - metallic );

    float NdotL = max( dot( N, L ), 0.0 );
    return ( kD * ( albedo / PI_Value ) + specular ) * radiance * NdotL;
}

float3 ComputePointLight( float3 N, float3 V, float3 F0, float roughness, float metallic, float3 albedo,
                          LightInfo lightInfo, float3 worldPos ) {
    float3 L = normalize( lightInfo.mPosition.xyz - worldPos );
    float3 H = normalize( V + L );

    float3 radiance = lightInfo.mDiffuse.xyz * lightInfo.mIntensity * GetPunctualAttenuation( lightInfo, lightInfo.mPosition.xyz - worldPos );

    // BRDF
    float NDF = DistributionGGX( N, H, roughness );
    float G = GeometrySmith( N, V, L, roughness );
    float3 F = FresnelSchlick( max( dot( H, V ), 0.0 ), F0 );

    float3 numerator = NDF * G * F;
    float denom = 4.0 * max( dot( N, V ), 0.0 ) * max( dot( N, L ), 0.0 ) + 0.0001;
    float3 specular = numerator / denom;

    // Diffuse term
    float3 kS = F;
    float3 kD = ( 1.0 - kS ) * ( 1.0 - metallic );

    float NdotL = max( dot( N, L ), 0.0 );
    return ( kD * ( albedo / PI_Value ) + specular ) * radiance * NdotL;
}
