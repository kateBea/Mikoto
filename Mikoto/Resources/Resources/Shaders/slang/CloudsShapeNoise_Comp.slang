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

// Bake the low-frequency base-shape noise into a tiling 128^3 texture, once: derivative-warped
// fBm of periodic PSRD noise, the "puffy sphere" construction used by Cumulus. r is the 8-octave
// profile noise, g a 3-octave noise for the detail type; b and a repeat them.
// https://stegu.github.io/psrdnoise/3d-gallery/puffysphere-threejs.html

#include "base/PsrdNoise.slang"
#include "Clouds_Common.slang"

static const uint kCloudShapeNoiseSide = 128u;
static const uint kCloudProfileOctaves = 8u;
static const uint kCloudTypeOctaves = 3u;
static const float3 kCloudTypeOffset = float3( 0.25, 0.5, 0.75 );

// The base lattice has 6 cells across the texture, so every octave tiles.
static const float kCloudShapePeriod = 6.0;
static const float kCloudShapeAmplitude = 0.4;
static const float kCloudShapeWarp = 0.6;

// Each octave adds amplitude a noise( 6 f uv + w ), with f and a doubling and halving, and the
// warp w accumulating the octaves' gradients: lobes bulge along the slope of the larger ones.
float CloudWarpedFbm( float3 uv, uint octaves ) {
    float3 warp = 0;
    float frequency = 1;
    float amplitude = kCloudShapeAmplitude;
    float value = 0.5;

    for ( uint octave = 0; octave < octaves; ++octave ) {
        float3 gradient;
        value += amplitude * CloudPsrdNoise( uv * kCloudShapePeriod * frequency + warp, float3( kCloudShapePeriod ), frequency * 2, gradient );
        amplitude *= 0.5;
        frequency *= 2;
        warp += gradient * amplitude * kCloudShapeWarp;
    }

    return saturate( value );
}

[shader( "compute" )]
[numthreads( kVolumeGroupSide, kVolumeGroupSide, kVolumeGroupSide )]
void main( uint3 voxel : SV_DispatchThreadID ) {
    if ( any( voxel >= kCloudShapeNoiseSide ) ) {
        return;
    }

    float3 uv = ( float3( voxel ) + 0.5 ) / kCloudShapeNoiseSide;
    float profile = CloudWarpedFbm( uv, kCloudProfileOctaves );
    float type = CloudWarpedFbm( uv + kCloudTypeOffset, kCloudTypeOctaves );

    cloudVolumeOutputs[parameters.mOutput][voxel] = float4( profile, type, profile, type );
}
