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

// The editor's looks at reflection probes, over the presented image ( renderer/ReflectionProbeModule ):
//
//   - reflections: every surface as a perfect mirror that sees only the probes, black where none reaches;
//   - coverage: a colour per probe, mixed by their weights on the surface, grey where the sky is left;
//   - a mirror ball at the selected probe's capture point, showing its cube as it was captured.

#include "base/Luminance.slang"
#include "base/ReflectionProbe_Helpers.slang"
#include "base/SurfaceGuides.slang"

// Matches DebugParams in ReflectionProbeModule.cc.
struct DebugParams {
    float4 mBall;     // the ball's centre in the world; w its radius, 0 without a ball
    uint64_t mCamera;
    uint mDepth;
    uint mNormals;
    uint mSampler;
    uint mMode;
    uint mBallCube;
};

// ReflectionProbeDebugView in ReflectionProbeModule.hh.
static const uint kReflectionsView = 1;
static const uint kCoverageView = 2;

// The coverage colours: hues a golden ratio apart, so neighbours in the list look different.
static const float kGoldenRatioFraction = 0.61803398875;
static const float3 kUncoveredColor = float3( 0.18 );
static const float3 kLightDirection = float3( 0.36, 0.8, 0.48 );
static const float kAmbient = 0.35;

static const float kDisplayGamma = 1.0 / 2.2;

MKT_DECLARE_PUSH_CONSTANT( DebugParams, parameters );
MKT_DECLARE_SAMPLERS samplers;
MKT_DECLARE_TEXTURE_SRV( Texture2D ) textures;
MKT_DECLARE_TEXTURE_SRV( TextureCube ) cubes;

struct ProbeCubes : IReflectionProbeCubes {
    float3 SampleCube( uint cube, float3 direction, float lod ) {
        return cubes[NonUniformResourceIndex( cube )].SampleLevel( samplers[parameters.mSampler], direction, lod ).rgb;
    }
};

// Radiance on screen: the camera's exposure, then Reinhard's c / ( 1 + L ) on the luminance.
float3 ToDisplay( float3 radiance, float exposure ) {
    float3 exposed = max( radiance * exposure, 0.0 );
    return pow( exposed / ( 1.0 + GetLuminance( exposed ) ), kDisplayGamma );
}

// The hue circle at full saturation: three triangle waves a third apart.
float3 GetProbeColor( uint index ) {
    float hue = frac( float( index ) * kGoldenRatioFraction );
    return saturate( abs( frac( hue + float3( 0.0, 2.0, 1.0 ) / 3.0 ) * 6.0 - 3.0 ) - 1.0 );
}

float3 GetCoverage( ReflectionProbeSet probes, float3 position ) {
    float remaining = 1.0;
    float3 color = float3( 0.0 );
    uint index;

    while ( remaining > kReflectionProbeMinWeight && TakeReflectionProbe( probes, index ) ) {
        float weight = GetReflectionProbeWeight( LoadReflectionProbe( probes.mRecords, index ), position );
        color += GetProbeColor( index ) * weight * remaining;
        remaining *= 1.0 - weight;
    }

    return color + kUncoveredColor * remaining;
}

// The pixel's ray in view space, from two points at different depths: right for perspective and
// orthographic views. The camera looks down -Z, and the ray starts on its plane.
void GetPixelRay( CameraInfo camera, float2 ndc, out float3 origin, out float3 direction ) {
    static const float kFirstDepth = 0.25;
    static const float kSecondDepth = 0.75;
    float3 first = CameraViewFromDepth( camera, ndc, kFirstDepth );
    direction = normalize( CameraViewFromDepth( camera, ndc, kSecondDepth ) - first );
    direction = direction.z > 0.0 ? -direction : direction;
    origin = first - direction * ( first.z / direction.z );
}

[shader( "fragment" )]
float4 main( float2 unusedUV : TEXCOORD0, float4 position : SV_Position ) : SV_Target0 {
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );

    // The depth may be smaller than the image: read it at the same place.
    uint2 size;
    textures[parameters.mDepth].GetDimensions( size.x, size.y );
    float2 uv = position.xy / camera.mScreenDimensions.xy;
    int2 pixel = int2( uv * float2( size ) );
    float2 ndc = float2( uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0 );
    float depth = textures[parameters.mDepth].Load( int3( pixel, 0 ) ).r;
    float3 viewPosition = CameraViewFromDepth( camera, ndc, depth );
    bool surface = depth < 1.0;

    if ( parameters.mBall.w > 0.0 ) {
        // |o + t d - c| = r with |d| = 1: t = -b - sqrt( b^2 - q ), b = ( o - c ).d, q = |o - c|^2 - r^2.
        float3 origin, direction;
        GetPixelRay( camera, ndc, origin, direction );
        float3 centre = mul( camera.mViewMatrix, float4( parameters.mBall.xyz, 1.0 ) ).xyz;
        float3 toOrigin = origin - centre;
        float b = dot( toOrigin, direction );
        float discriminant = b * b - ( dot( toOrigin, toOrigin ) - parameters.mBall.w * parameters.mBall.w );
        float t = -b - sqrt( max( discriminant, 0.0 ) );
        float3 hit = origin + direction * t;

        if ( discriminant > 0.0 && t > 0.0 && ( !surface || hit.z > viewPosition.z ) ) {
            // Back to world axes: the view matrix' rotation transposed.
            float3 mirrored = mul( reflect( direction, ( hit - centre ) / parameters.mBall.w ), float3x3( camera.mViewMatrix ) );
            return float4( ToDisplay( ProbeCubes().SampleCube( parameters.mBallCube, mirrored, 0.0 ), camera.mExposure ), 1.0 );
        }
    }

    if ( parameters.mMode != kReflectionsView && parameters.mMode != kCoverageView ) {
        discard;
    }

    if ( !surface ) {
        return float4( 0.0, 0.0, 0.0, 1.0 );
    }

    float3 world = CameraWorldFromDepth( camera, ndc, depth );
    float3 normal = LoadGuideNormal( textures[parameters.mNormals], int2( pixel ) );
    float4 fragCoord = float4( uv * camera.mScreenDimensions.xy, depth, 1.0 );
    ReflectionProbeSet probes = GetPixelReflectionProbes( camera, viewPosition, fragCoord );

    if ( parameters.mMode == kCoverageView ) {
        float shading = lerp( kAmbient, 1.0, saturate( dot( normal, kLightDirection ) * 0.5 + 0.5 ) );
        return float4( pow( GetCoverage( probes, world ) * shading, kDisplayGamma ), 1.0 );
    }

    float remaining;
    float3 reflection = reflect( normalize( world - camera.mViewPosition.xyz ), normal );
    return float4( ToDisplay( EvaluateReflectionProbes( ProbeCubes(), probes, world, reflection, 0.0, remaining ), camera.mExposure ), 1.0 );
}
