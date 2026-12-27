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

// Screen-space ambient occlusion over a normal-oriented hemisphere kernel.
// Crytek's sphere kernel ( Mittring, "Finding Next Gen", SIGGRAPH 2007 ) as refined by
// Chapman ( https://john-chapman-graphics.blogspot.com/2013/01/ssao-tutorial.html ):
// samples lie in the hemisphere around the surface normal, scaled toward the center, and
// each one occludes when the depth buffer holds a surface in front of it.
//
// Instead of a kernel buffer and a tiled noise texture, the kernel is a spherical
// Fibonacci set ( golden-angle spiral, uniform in cos theta ) rotated per pixel by
// interleaved gradient noise ( Jimenez, "Next Generation Post Processing in Call of Duty:
// Advanced Warfare", SIGGRAPH 2014 ). The bilateral blur removes the rotation pattern.

#include "base/Base.slang"
#include "base/Camera_Helpers.slang"
#include "base/Memory_Helpers.slang"
#include "base/SSAO_Helpers.slang"
#include "base/SurfaceGuides.slang"

struct Parameters {
    Pointer mCamera;
    uint2 mResolution;
    uint mDistances;// GBuffer_Distance
    uint mNormals;  // GBuffer_Normal
    uint mOutput;
    uint mSampleCount;
    float mRadius;// View-space meters.
    float mBias;  // View-space meters, against self-occlusion on flat surfaces.
    uint mNoiseFrame;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) ssaoSources;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float> ) ssaoTargets;

static const float kGoldenAngle = 2.39996323;// pi ( 3 - sqrt( 5 ) )
static const float kTwoPi = 6.28318531;
static const float kMinKernelScale = 0.1;

// The next frame's pattern lies this far beside the last one's ( Jimenez 2014 ).
static const float kNoiseFrameStride = 5.588238;

// Jimenez 2014: IGN( p ) = fract( 52.9829189 fract( dot( p, ( 0.06711056, 0.00583715 ) ) ) ).
float InterleavedGradientNoise( float2 pixel ) {
    return frac( 52.9829189 * frac( dot( pixel, float2( 0.06711056, 0.00583715 ) ) ) );
}

// Duff et al., "Building an Orthonormal Basis, Revisited", JCGT 2017.
void OrthonormalBasis( float3 n, out float3 tangent, out float3 bitangent ) {
    float s = n.z >= 0.0 ? 1.0 : -1.0;
    float a = -1.0 / ( s + n.z );
    float b = n.x * n.y * a;
    tangent = float3( 1.0 + s * n.x * n.x * a, s * b, -s * n.x );
    bitangent = float3( b, s + n.y * n.y * a, -n.y );
}

// Sample i of n: azimuth phi_i = i golden angle, cos theta_i = 1 - ( i + 0.5 ) / n, and
// distance scale lerp( 0.1, 1, t^2 ) with t = ( i + 0.5 ) / n, which puts more samples
// close to the receiver ( Chapman ).
float3 KernelSample( uint index, uint count, float rotation ) {
    float t = ( float( index ) + 0.5 ) / float( count );
    float cosTheta = 1.0 - t;
    float sinTheta = sqrt( saturate( 1.0 - cosTheta * cosTheta ) );
    float phi = float( index ) * kGoldenAngle + rotation;
    float scale = lerp( kMinKernelScale, 1.0, t * t );

    return float3( cos( phi ) * sinTheta, sin( phi ) * sinTheta, cosTheta ) * scale;
}

[shader( "compute" )]
[numthreads( kSsaoGroupSize, kSsaoGroupSize, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    int2 pixel = int2( thread.xy );

    if ( any( thread.xy >= parameters.mResolution ) ) {
        return;
    }

    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    float3 position = LoadGuidePosition( ssaoSources[parameters.mDistances], pixel, camera ).xyz;

    if ( !IsSsaoSurface( position.z ) ) {
        ssaoTargets[parameters.mOutput][pixel] = 1.0;
        return;
    }

    float3 world = LoadGuideNormal( ssaoSources[parameters.mNormals], pixel );
    float3 normal = normalize( mul( ( float3x3 )camera.mViewMatrix, world ) );

    float3 tangent;
    float3 bitangent;
    OrthonormalBasis( normal, tangent, bitangent );

    float rotation = kTwoPi * InterleavedGradientNoise( float2( pixel ) + kNoiseFrameStride * float( parameters.mNoiseFrame ) );
    float2 size = float2( parameters.mResolution );
    float occlusion = 0.0;

    for ( uint i = 0; i < parameters.mSampleCount; ++i ) {
        float3 kernel = KernelSample( i, parameters.mSampleCount, rotation );
        float3 samplePosition = position + parameters.mRadius * ( kernel.x * tangent + kernel.y * bitangent + kernel.z * normal );
        float4 projected = mul( camera.mProjection, float4( samplePosition, 1.0 ) );

        if ( projected.w <= 0.0 ) {
            continue;
        }

        float2 uv = projected.xy / projected.w * float2( 0.5, -0.5 ) + 0.5;

        if ( any( uv < 0.0 ) || any( uv >= 1.0 ) ) {
            continue;
        }

        float sceneDepth = -ssaoSources[parameters.mDistances].Load( int3( int2( uv * size ), 0 ) ).r;

        if ( !IsSsaoSurface( sceneDepth ) ) {
            continue;
        }

        // Range check: an occluder much farther from the receiver than the kernel radius
        // ( a background object behind a silhouette ) fades out instead of darkening it.
        float range = smoothstep( 0.0, 1.0, parameters.mRadius / max( abs( position.z - sceneDepth ), kSsaoMinDistance ) );
        occlusion += ( sceneDepth >= samplePosition.z + parameters.mBias ? 1.0 : 0.0 ) * range;
    }

    ssaoTargets[parameters.mOutput][pixel] = saturate( 1.0 - occlusion / float( max( parameters.mSampleCount, 1u ) ) );
}
