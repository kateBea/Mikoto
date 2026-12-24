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

#include "base/Exposure_Helpers.slang"
#include "base/Lightness.slang"

MKT_DECLARE_PUSH_CONSTANT( ExposureParameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;

groupshared uint mHistogram[kExposureHistogramBins];

// Tardif's two-stage log-luminance histogram: accumulate in group memory,
// then merge one counter per bin. Bin zero deliberately excludes black.
// https://alextardif.com/HistogramLuminance.html
[shader( "compute" )]
[numthreads( kExposureHistogramGroupSize, kExposureHistogramGroupSize, 1 )]
void main( uint index : SV_GroupIndex, uint3 pixel : SV_DispatchThreadID ) {
    mHistogram[index] = 0;
    GroupMemoryBarrierWithGroupSync();
    if ( pixel.x < parameters.mWidth && pixel.y < parameters.mHeight ) {
        float3 color = max( textures[parameters.mSource].Load( int3( pixel.xy, 0 ) ).rgb, 0.0 );
        float luminance = GetLuminance( color );

        // Metered by luminance alone, a scene of saturated colours comes out too bright.
        if ( parameters.mPerceivedLightness > 0.0 ) {
            luminance *= lerp( 1.0, GetLightnessScale( color ), parameters.mPerceivedLightness );
        }

        // Bins span log2 luminance in nits: the fixed pre-exposure is divided out ( Exposure_Helpers ).
        float nits = luminance / parameters.mPreExposure;
        uint bin = luminance < 1e-6 ? 0u : uint( saturate( ( log2( nits ) - parameters.mMinimumLog ) / parameters.mLogRange ) * float( kExposureInteriorBins ) + 1.0 );
        uint weight = 1;
        if ( parameters.mMetering == kExposureCenterWeightedHistogram ) {
            float2 centered = ( float2( pixel.xy ) + 0.5 ) / float2( parameters.mWidth, parameters.mHeight ) * 2.0 - 1.0;
            weight = 1u + uint( 15.0 * exp( -4.0 * dot( centered, centered ) ) );
        }
        InterlockedAdd( mHistogram[bin], weight );
    }
    GroupMemoryBarrierWithGroupSync();
    InterlockedAddBufferUint( parameters.mHistogram, index * sizeof( uint ), mHistogram[index] );
}
