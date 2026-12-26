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

// The optical depth of clouds of smoke and uneven fog towards the sun, summed up along columns of cells that lie
// along the sunlight ( base/FogShadow.slang ).

#include "base/FogShadow.slang"
#include "base/ShaderConstants.slang"

struct Parameters {
    uint64_t mFrame;
    uint64_t mVolumes;
    uint mCascade;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_UAV( RWTexture3D<float4> ) outputs;

static const uint kStepsAboveBox = 8;

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    if ( any( thread.xy >= kFogShadowWidth ) ) {
        return;
    }

    FogShadowFrame frame = LoadBufferValue<FogShadowFrame>( parameters.mFrame, 0 );
    float4 box = frame.mCascades[parameters.mCascade];
    float2 across = ( ( float2( thread.xy ) + 0.5 ) / float( kFogShadowWidth ) * 2.0 - 1.0 ) * box.w;
    float3 top = box.xyz + frame.mRight.xyz * across.x + frame.mUp.xyz * across.y + frame.mToSun.xyz * box.w;
    float step = 2.0 * box.w / float( kFogShadowDepth );

    // What stands between the box and the sun, then cell by cell away from it.
    float3 depth = GetVolumeOpticalDepth( parameters.mVolumes, top, frame.mToSun.xyz, kSunDistance, kVolumesSampled, kStepsAboveBox );

    for ( uint slice = 0; slice < kFogShadowDepth; ++slice ) {
        float3 end = top - frame.mToSun.xyz * ( float( slice + 1 ) * step );
        float3 cell = GetVolumeOpticalDepth( parameters.mVolumes, end, frame.mToSun.xyz, step, kVolumesSampled, 1 );
        outputs[frame.mOutput][uint3( thread.xy, parameters.mCascade * kFogShadowDepth + slice )] = float4( depth + 0.5 * cell, 0.0 );
        depth += cell;
    }
}
