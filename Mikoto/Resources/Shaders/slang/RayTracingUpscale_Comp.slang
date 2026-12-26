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

// Half-resolution indirect light over the full picture ( RayTracingModule ).
//
// The light is blended without the surfaces' own colors: each traced pixel's is divided by what its
// surface reflects, and the result multiplied by what this one does, so textures stay sharp. Only
// traced pixels on the same surface count:
//
//   L( p ) = A( p ) Σ w_i L_i / A_i / Σ w_i,   w_i = bilinear × exp( -|n · ( x_i - x )| / ( k z ) ) × max( n · n_i, 0 )^m

#include "base/Base.slang"
#include "base/Camera_Helpers.slang"
#include "base/Memory_Helpers.slang"
#include "base/SurfaceGuides.slang"

struct Parameters {
    Pointer mCamera;
    uint mLight;
    uint mAlbedos;
    uint mNormals;
    uint mDistances;// GBuffer_Distance
    uint mOutput;
    uint mScale;
    uint2 mSize;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) images;

static const int kTapsPerAxis = 2;
// How far off this surface's plane a traced pixel may lie, as a share of the viewing distance.
static const float kPlaneTolerance = 0.005;
static const float kNormalPower = 8.0;
// Keeps a blend of whatever is near where no traced pixel shares the surface.
static const float kSmallestMatch = 1.0e-4;
static const float kSmallestAlbedo = 0.01;

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint2 pixel = thread.xy;
    if ( any( pixel >= parameters.mSize ) ) {
        return;
    }

    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    float4 position = LoadGuidePosition( textures[parameters.mDistances], int2( pixel ), camera );
    if ( position.w <= 0.0 ) {
        images[parameters.mOutput][pixel] = float4( 0.0 );
        return;
    }

    float3 normal = textures[parameters.mNormals].Load( int3( pixel, 0 ) ).xyz;
    float3 viewNormal = mul( ( float3x3 )camera.mViewMatrix, normal );

    uint scale = parameters.mScale;
    uint2 corner = pixel / scale;
    float2 fraction = float2( pixel % scale ) / float( scale );

    float3 sum = float3( 0.0 );
    float total = 0.0;

    for ( int y = 0; y < kTapsPerAxis; ++y ) {
        for ( int x = 0; x < kTapsPerAxis; ++x ) {
            uint2 tap = corner + uint2( x, y );
            uint2 source = tap * scale;
            float bilinear = ( x == 0 ? 1.0 - fraction.x : fraction.x ) * ( y == 0 ? 1.0 - fraction.y : fraction.y );
            if ( bilinear <= 0.0 || any( source >= parameters.mSize ) ) {
                continue;
            }

            float4 tapPosition = LoadGuidePosition( textures[parameters.mDistances], int2( source ), camera );
            if ( tapPosition.w <= 0.0 ) {
                continue;
            }

            float3 tapNormal = textures[parameters.mNormals].Load( int3( source, 0 ) ).xyz;
            float offPlane = abs( dot( viewNormal, tapPosition.xyz - position.xyz ) );
            float match = exp( -offPlane / ( kPlaneTolerance * position.w ) ) * pow( saturate( dot( normal, tapNormal ) ), kNormalPower );
            float weight = bilinear * ( match + kSmallestMatch );

            float3 albedo = max( textures[parameters.mAlbedos].Load( int3( source, 0 ) ).rgb, kSmallestAlbedo );
            sum += weight * textures[parameters.mLight].Load( int3( tap, 0 ) ).rgb / albedo;
            total += weight;
        }
    }

    float3 albedo = max( textures[parameters.mAlbedos].Load( int3( pixel, 0 ) ).rgb, kSmallestAlbedo );
    images[parameters.mOutput][pixel] = float4( total > 0.0 ? sum / total * albedo : float3( 0.0 ), 1.0 );
}
