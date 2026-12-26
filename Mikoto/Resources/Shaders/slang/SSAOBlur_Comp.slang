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

// Bilateral blur of the SSAO term: weight_xy = exp( -( x^2 + y^2 ) / 2 ) exp( -|z_xy - z_0| / sigma_z ).
// The spatial Gaussian removes the per-pixel kernel rotation; the depth term keeps a
// foreground silhouette from bleeding occlusion into the background and back.

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"
#include "base/SSAO_Helpers.slang"

struct Parameters {
    uint2 mResolution;
    uint mDistances;
    uint mSource;
    uint mOutput;
    int mRadius;      // Pixels on each side.
    float mDepthSigma;// View-space meters.
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) ssaoBlurSources;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float> ) ssaoBlurTargets;

[shader( "compute" )]
[numthreads( kSsaoGroupSize, kSsaoGroupSize, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    int2 pixel = int2( thread.xy );

    if ( any( thread.xy >= parameters.mResolution ) ) {
        return;
    }

    float center = -ssaoBlurSources[parameters.mDistances].Load( int3( pixel, 0 ) ).r;

    if ( !IsSsaoSurface( center ) ) {
        ssaoBlurTargets[parameters.mOutput][pixel] = 1.0;
        return;
    }

    int2 last = int2( parameters.mResolution ) - 1;
    float result = 0.0;
    float weights = 0.0;

    for ( int y = -parameters.mRadius; y <= parameters.mRadius; ++y ) {
        for ( int x = -parameters.mRadius; x <= parameters.mRadius; ++x ) {
            int2 tap = clamp( pixel + int2( x, y ), int2( 0 ), last );
            float depth = -ssaoBlurSources[parameters.mDistances].Load( int3( tap, 0 ) ).r;

            if ( !IsSsaoSurface( depth ) ) {
                continue;
            }

            float weight = exp( -0.5 * float( x * x + y * y ) ) * exp( -abs( depth - center ) / parameters.mDepthSigma );
            result += weight * ssaoBlurSources[parameters.mSource].Load( int3( tap, 0 ) ).r;
            weights += weight;
        }
    }

    ssaoBlurTargets[parameters.mOutput][pixel] = result / max( weights, kSsaoMinDistance );
}
