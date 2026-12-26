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

// Resolves the multisampled scene. A plain average of raw light lets one very bright sample hide
// all others: a dark bar in front of a window loses its edge, however many samples there are. Each
// sample is weighed by how bright it will be on screen instead, so the average means what the eye sees.
// Karis, "Tone Mapping", 2013: https://graphicrants.blogspot.com/2013/12/tone-mapping.html

#include "base/Base.slang"
#include "base/Camera_Helpers.slang"
#include "base/Memory_Helpers.slang"

struct ResolveParameters {
    Pointer mCamera;
    Pointer mExposureHistory;// automatic exposure's record, last frame's; 0 in other modes
    uint mSource;
    uint mTarget;
};

MKT_DECLARE_PUSH_CONSTANT( ResolveParameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2DMS<float4> ) sources;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) targets;

float GetResolveWeight( float3 color, float exposure ) {
    return 1.0 / ( 1.0 + exposure * max( color.r, max( color.g, color.b ) ) );
}

// What the picture is multiplied by before tone mapping. The first frame has no record yet.
float GetExposure() {
    float exposure = ( ( BufferReference<CameraInfo> )parameters.mCamera )[0].mExposure;
    if ( parameters.mExposureHistory != 0 ) {
        float measured = LoadBufferValue<float4>( parameters.mExposureHistory, 0 ).z;
        exposure = measured > 0.0 && isfinite( measured ) ? measured : exposure;
    }

    return exposure;
}

[shader( "compute" )]
[numthreads( 8, 8, 1 )]
void main( uint3 id : SV_DispatchThreadID ) {
    uint width;
    uint height;
    uint samples;
    sources[parameters.mSource].GetDimensions( width, height, samples );
    if ( id.x >= width || id.y >= height ) {
        return;
    }

    float exposure = GetExposure();
    float4 sum = 0.0;
    float weights = 0.0;

    for ( uint sample = 0; sample < samples; ++sample ) {
        float4 color = sources[parameters.mSource].Load( int2( id.xy ), int( sample ) );
        float weight = GetResolveWeight( color.rgb, exposure );
        sum += color * weight;
        weights += weight;
    }

    targets[parameters.mTarget][id.xy] = sum / weights;
}
