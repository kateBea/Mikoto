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

#include "base/CompatibilitySurface.slang"
#include "../../slang/base/Checkerboard_Helpers.slang"
#include "../../slang/base/NormalMap_Helpers.slang"
#include "base/CompatibilityFog.slang"
#include "base/CompatibilityIBL.slang"
#include "base/CompatibilityLighting.slang"

[[vk::binding( 20, 0 )]] Texture2D metallicRoughness : register( t20 );
[[vk::binding( 21, 0 )]] Texture2D normalMap : register( t21 );
[[vk::binding( 22, 0 )]] Texture2D occlusion : register( t22 );
[[vk::binding( 23, 0 )]] Texture2D emissive : register( t23 );
[[vk::binding( 16, 0 )]] Texture2D<float> shadowMap : register( t16 );

// The receiver moves off its surface by the depth a texel spans across the filter's reach, so a lit
// surface does not shadow itself, and by a part of a texel toward the light.
// https://learn.microsoft.com/en-us/windows/win32/dxtecharts/common-techniques-to-improve-shadow-depth-maps
static const int kShadowFilterTaps = 4;
static const float kShadowFilterTexels = 3.0;// 3x3 comparisons, bilinearly weighted
static const float kShadowNormalOffset = 2.5;// texels
static const float kShadowDepthBias = 0.5;// texels
static const uint kShadowTilesPerSide = 2;

float GetShadowTapWeight( int tap, float fraction ) {
    return tap == 0 ? 1.0 - fraction : tap == kShadowFilterTaps - 1 ? fraction : 1.0;
}

float ShadowVisibility( float3 worldPosition, float3 normal, float3 lightDirection ) {
    uint width, height;
    shadowMap.GetDimensions( width, height );
    int resolution = int( width / kShadowTilesPerSide );
    float border = 1.0 - 2.0 * float( kShadowFilterTaps ) / float( resolution );
    float nDotL = saturate( dot( normal, -lightDirection ) );
    float slope = sqrt( 1.0 - nDotL * nDotL );

    for ( uint cascade = 0; cascade < kShadowCascades; ++cascade ) {
        float4x4 view = frame.ShadowViewProjections[cascade];
        float3 inView = mul( view, float4( worldPosition, 1.0 ) ).xyz;

        // The map's square also covers surfaces deeper than its casters; a later cascade holds those.
        if ( max( abs( inView.x ), abs( inView.y ) ) >= border || inView.z <= 0.0 || inView.z >= 1.0 ) {
            continue;
        }

        // The view is orthographic: a row's length is clip units per world unit.
        float texel = 2.0 / ( length( view[0].xyz ) * float( resolution ) );
        float3 receiver = worldPosition + normal * ( texel * kShadowNormalOffset * slope );
        float3 position = mul( view, float4( receiver, 1.0 ) ).xyz;
        float depth = position.z - texel * kShadowDepthBias * length( view[2].xyz );
        float2 pixel = ( position.xy * float2( 0.5, -0.5 ) + 0.5 ) * float( resolution ) - 0.5;
        int2 first = int2( floor( pixel ) ) - 1;
        float2 fraction = frac( pixel );
        int2 tile = int2( cascade % kShadowTilesPerSide, cascade / kShadowTilesPerSide ) * resolution;
        float visible = 0.0;

        for ( int y = 0; y < kShadowFilterTaps; ++y ) {
            for ( int x = 0; x < kShadowFilterTaps; ++x ) {
                int2 tap = clamp( first + int2( x, y ), int2( 0 ), int2( resolution - 1 ) );
                float lit = depth <= shadowMap.Load( int3( tile + tap, 0 ) ) ? 1.0 : 0.0;
                visible += lit * GetShadowTapWeight( x, fraction.x ) * GetShadowTapWeight( y, fraction.y );
            }
        }

        return visible / ( kShadowFilterTexels * kShadowFilterTexels );
    }

    return 1.0;
}

float3 SurfaceNormal( SurfaceInput input ) {
    float3 normal = normalize( input.Normal );
    if ( draw.Surface.z == 0.0 ) {
        return normal;
    }

    // Recover a tangent basis from the packed mesh's UVs and world position.
    // https://www.thetenthplanet.de/archives/1180
    float3 dpdx = ddx( input.WorldPosition );
    float3 dpdy = ddy( input.WorldPosition );
    float2 uv = SurfaceUV( input, draw.UVSets.z );
    float2 dtdx = ddx( uv );
    float2 dtdy = ddy( uv );

    float3 crossX = cross( normal, dpdx );
    float3 crossY = cross( dpdy, normal );
    float3 tangent = crossY * dtdx.x + crossX * dtdy.x;
    float3 bitangent = crossY * dtdx.y + crossX * dtdy.y;
    float scale = rsqrt( max( max( dot( tangent, tangent ), dot( bitangent, bitangent ) ), kEpsilon ) );

    float3 sampleNormal = UnpackNormal( SampleSurface( normalMap, input, draw.UVSets.z ).xy );
    sampleNormal.xy *= draw.Surface.z;

    return normalize( tangent * scale * sampleNormal.x + bitangent * scale * sampleNormal.y + normal * sampleNormal.z );
}

// A drawn character ( base/AnimeShading.slang beside the other renderers' shaders ): the edge, the cast shadow and the tint of the
// shade, without head, light maps and edge light.
float3 LightAnime( float3 worldPosition, float3 color, float3 normal ) {
    static const uint kPartEyes = 4;
    static const float kLampSoftness = 0.15;
    static const float kShadowStart = 0.35;
    static const float kShadowEnd = 0.65;
    bool isAlwaysLit = uint( draw.Anime.w ) >= kPartEyes;
    float3 light = 0.0;

    for ( uint i = 0; i < frame.Lighting.x; ++i ) {
        float3 incoming;
        float attenuation = GetLightAttenuation( frame.Lights[i], worldPosition, incoming );
        bool isSun = frame.Lights[i].PositionType.w <= 0.0;
        float visibility = i + 1 == frame.Lighting.y ? ShadowVisibility( worldPosition, normal, frame.Lights[i].DirectionRadius.xyz ) : 1.0;
        float softness = max( draw.Anime.x, isSun ? kEpsilon : kLampSoftness );
        float facing = dot( normal, incoming ) * 0.5 + 0.5;
        float lit = isAlwaysLit ? 1.0 : smoothstep( draw.AnimeTint.w - softness, draw.AnimeTint.w + softness, facing ) * smoothstep( kShadowStart, kShadowEnd, visibility );
        light += frame.Lights[i].Radiance.rgb * attenuation / kPi * ( isSun ? lerp( draw.AnimeTint.rgb, float3( 1.0 ), lit ) : float3( lit ) );
    }

    if ( frame.Environment.x > 0.0 && frame.Environment.w != 0.0 ) {
        float3 up = float3( 0.0, 1.0, 0.0 );
        light += GetCompatibilityIBL( worldPosition, up, up, 1.0, 1.0, float3( 1.0 ), float3( 0.0 ), frame.Environment.w ) * frame.Environment.x;
    }

    return color * lerp( light, float3( 1.0 ), draw.Anime.y ) * draw.Anime.z;
}

[shader( "fragment" )]
float4 main( SurfaceInput input, bool rasterFrontFace : SV_IsFrontFace ) : SV_Target {
    // Same material inputs as PBR_Shading_Frag.slang, using fixed slots.
    float4 base = SampleSurface( baseColor, input, draw.UVSets.x );
    if ( ( draw.Material.w & kBaseColorSRGB ) == 0u ) {
        base.rgb = pow( max( base.rgb, 0.0 ), 2.2 );
    }

    base *= draw.BaseColor * input.Color;

    if ( draw.CheckerboardColorA.w != 0.0 ) {
        base.rgb *= CheckerboardColor( input.WorldPosition, fwidth( input.WorldPosition ),
            cross( ddx( input.WorldPosition ), ddy( input.WorldPosition ) ),
            draw.CheckerboardColorA, draw.CheckerboardColorB, draw.CheckerboardOffset );
    }
    float3 normal = SurfaceNormal( input );
    float3 packed = SampleSurface( metallicRoughness, input, draw.UVSets.y ).rgb;
    float2 mr = ( draw.Material.w & kRoughnessInRed ) != 0u ? packed.gr : packed.bg;
    float ao = SampleSurface( occlusion, input, draw.UVSets.w ).r;
    float3 emission = SampleSurface( emissive, input, draw.Material.x ).rgb;
    if ( ( draw.Material.w & kEmissiveSRGB ) == 0u ) {
        emission = pow( max( emission, 0.0 ), 2.2 );
    }
    emission *= draw.Emission.rgb;

    // Evaluate texture derivatives before discarding coverage or backfaces.
    bool front = SurfaceFrontFacing( rasterFrontFace );
    float alpha = SurfaceAlpha( base.a );
    bool translucent = IsTranslucentBlend( alpha, draw.Object.z == kAlphaBlend );
    if ( translucent != ( draw.Object.w != 0u ) || IsFadedAway( draw.Material.y, input.Position.xy ) ) {
        discard;
    }

    alpha = translucent ? alpha : 1.0;
    if ( draw.Material.z == kSurfaceModelUnlit ) {
        return float4( EncodeSceneColor( ApplyFog( base.rgb + emission, input.WorldPosition ) ).rgb, alpha );
    }

    normal = front ? normal : -normal;
    if ( draw.Material.z == kSurfaceModelAnime ) {
        return float4( EncodeSceneColor( ApplyFog( LightAnime( input.WorldPosition, base.rgb, normal ) + emission, input.WorldPosition ) ).rgb, alpha );
    }

    float metallic = saturate( mr.x * draw.Surface.x );
    float roughness = clamp( mr.y * draw.Surface.y, kMinimumRoughness, 1.0 );
    float3 view = normalize( frame.CameraPosition.xyz - input.WorldPosition );
    // OpenPBR's reduced form: a metal or dielectric GGX base under a coat. The base keeps what the
    // coat's Fresnel lets through on the view's side, F_c = F0_c + ( 1 - F0_c )( 1 - n.v )^5.
    float dielectricF0 = draw.Layers.x;
    float3 albedo = base.rgb * ( 1.0 - metallic );
    float3 diffuse = albedo * ( 1.0 - dielectricF0 );
    float3 specular = lerp( float3( dielectricF0 ), base.rgb, metallic );
    float coatWeight = saturate( draw.Layers.z );
    float coatRoughness = clamp( draw.Layers.w, kMinimumRoughness, 1.0 );
    float3 coatF0 = float3( draw.Layers.y );
    float nDotV = saturate( dot( normal, view ) );
    float coatCover = 1.0 - coatWeight * ( draw.Layers.y + ( 1.0 - draw.Layers.y ) * pow( 1.0 - nDotV, 5.0 ) );
    float3 baseCompensation = GetEnergyCompensation( specular, nDotV, roughness );
    float3 coatCompensation = GetEnergyCompensation( coatF0, nDotV, coatRoughness );

    float3 color = 0.0;
    for ( uint i = 0; i < frame.Lighting.x; ++i ) {
        Light light = frame.Lights[i];
        float visibility = i + 1 == frame.Lighting.y ? ShadowVisibility( input.WorldPosition, normal, light.DirectionRadius.xyz ) : 1.0;
        float3 lit = DirectLight( light, input.WorldPosition, normal, view, diffuse, specular, metallic, roughness, baseCompensation ) * coatCover;
        if ( coatWeight > 0.0 ) {
            lit += coatWeight * DirectLight( light, input.WorldPosition, normal, view, float3( 0.0 ), coatF0, 0.0, coatRoughness, coatCompensation );
        }
        color += visibility * lit;
    }

    if ( frame.Environment.x > 0.0 && frame.Environment.w != 0.0 ) {
        float3 reflection = reflect( -view, normal );
        float3 lighting = GetCompatibilityIBL( input.WorldPosition, normal, reflection, nDotV, roughness, albedo, specular, frame.Environment.w ) * coatCover;
        if ( coatWeight > 0.0 ) {
            lighting += coatWeight * GetCompatibilityIBL( input.WorldPosition, normal, reflection, nDotV, coatRoughness, float3( 0.0 ), coatF0, frame.Environment.w );
        }
        color += lighting * lerp( 1.0, ao, draw.Emission.w ) * frame.Environment.x;
    }

    return float4( EncodeSceneColor( ApplyFog( color + emission, input.WorldPosition ) ).rgb, alpha );
}
