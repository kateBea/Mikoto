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

// The guides raster leaves of each pixel's mesh, as pictures: the view-space position, or the world normal
// from -1..1 to 0..1. Black where no mesh is.

#include "base/Memory_Helpers.slang"
#include "base/SurfaceGuides.slang"

struct Parameters {
    Pointer mCamera;
    uint mGuide;
    uint mShowsNormal;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) guides;

[shader( "fragment" )]
float4 main( float2 uv : TEXCOORD0 ) : SV_Target0 {
    uint width;
    uint height;
    guides[parameters.mGuide].GetDimensions( width, height );
    int2 pixel = int2( min( uint2( uv * float2( width, height ) ), uint2( width, height ) - 1 ) );

    if ( parameters.mShowsNormal != 0 ) {
        float4 texel = guides[parameters.mGuide].Load( int3( pixel, 0 ) );
        return float4( texel.a > 0.0 ? DecodeGuideNormal( texel ) * 0.5 + 0.5 : float3( 0.0 ), 1.0 );
    }

    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    return float4( LoadGuidePosition( guides[parameters.mGuide], pixel, camera ).xyz, 1.0 );
}
