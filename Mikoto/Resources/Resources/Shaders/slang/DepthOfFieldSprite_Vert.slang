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

// Places a quad around a highlight's disk.

#include "DepthOfFieldSprite.slang"

[shader( "vertex" )]
DofSpriteVaryings main( uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID ) {
    static const float2 corners[6] = { float2( -1, -1 ), float2( 1, -1 ), float2( 1, 1 ), float2( -1, -1 ), float2( 1, 1 ), float2( -1, 1 ) };

    DofFrame frame = LoadBufferValue<DofFrame>( parameters.mFrame, 0 );
    DofSprite sprite = LoadBufferValue<DofSprite>( parameters.mSprites, ( parameters.mLayer * frame.mSpriteCapacity + instanceID ) * sizeof( DofSprite ) );

    // One pixel more than the disk, for its soft edge.
    float radius = abs( sprite.mCenter.z );
    float2 pixel = sprite.mCenter.xy + corners[vertexID] * ( radius + 1.0 );
    float2 uv = pixel / float2( frame.mHalfWidth, frame.mHalfHeight );

    DofSpriteVaryings output;
    output.mPosition = float4( 2.0 * uv.x - 1.0, 1.0 - 2.0 * uv.y, 0.0, 1.0 );
    output.mColor = sprite.mColor.rgb;
    output.mCenter = sprite.mCenter.xyz;
    return output;
}
