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

// Debug views of the order-independent transparency grid ( TransparencyModule ), drawn over
// the final colour, half blended so the scene stays readable:
//
// - Transmittance: the grid's light reaching the opaque surface behind each pixel ( white: no
//   transparency in front, black: none gets through ), with the cell borders drawn.
// - Slices: the physical slice of the opaque surface's depth, from blue ( first ) to red
//   ( last ), showing where the adaptive warp spends the slice budget.

#include "base/Base.slang"
#include "base/ClusterHeatmap_Helpers.slang"
#include "base/Transparency_Helpers.slang"

struct Parameters {
    uint64_t mCamera;
    uint mDepth;
    uint mMode;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;

static const uint kModeTransmittance = 1;
static const float kOverlayOpacity = 0.65;
static const float3 kCellBorder = float3( 1.0, 0.8, 0.1 );

float3 SliceColor( float position ) {
    // Blue through green to red.
    return saturate( float3( position * 2.0 - 1.0, 1.0 - abs( position * 2.0 - 1.0 ), 1.0 - position * 2.0 ) );
}

[shader( "fragment" )]
float4 main( float2 uv : TEXCOORD0, float4 position : SV_Position ) : SV_Target0 {
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    TransparencyFrame frame = LoadTransparencyFrame( camera.mTransparency );

    if ( frame.mEnabled == 0 ) {
        discard;
    }

    float depth = textures[parameters.mDepth].Load( int3( int2( position.xy ), 0 ) ).r;
    float distance = -ClusterHeatmapViewPosition( uv, depth, camera.mInverseProjection ).z;

    if ( parameters.mMode == kModeTransmittance ) {
        float3 transmittance = TransparencyTransmittance( frame, position.xy, distance );
        uint2 inCell = uint2( position.xy ) % frame.mCellSize;
        bool border = any( inCell == 0 );
        return float4( border ? kCellBorder : transmittance, kOverlayOpacity );
    }

    float slice = float( TransparencySlice( frame, distance ) ) / float( max( frame.mSlices - 1, 1u ) );
    return float4( SliceColor( slice ), kOverlayOpacity );
}
