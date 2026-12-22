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

// Fills one face and mip of a reflection probe's cube from its saved atlas.

#include "base/ReflectionProbeAtlas_Helpers.slang"

MKT_DECLARE_PUSH_CONSTANT( AtlasParams, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D ) textures;

[shader( "fragment" )]
float4 main( float2 unusedUV : TEXCOORD0, float4 position : SV_Position ) : SV_Target0 {
    uint cell = GetProbeAtlasCell( parameters.mSize, parameters.mMip );
    uint size = max( parameters.mSize >> parameters.mMip, 1u );
    uint2 corner = uint2( parameters.mFace * cell, GetProbeAtlasTop( parameters.mSize, parameters.mMip ) );
    return float4( textures[parameters.mSource].Load( int3( corner + uint2( position.xy ) * cell / size, 0 ) ).rgb, 1 );
}
