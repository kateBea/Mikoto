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

// Tints one actor of the finished picture.

#pragma once

#include "base/Memory_Helpers.slang"

// Matches MousePickingModule::RegisterTint.
struct DrawParams {
    uint mIDs;
    uint mActor;
};

MKT_DECLARE_PUSH_CONSTANT( DrawParams, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<uint> ) ids;

static const float4 kTint = float4( 1.0f, 0.95f, 0.25f, 0.12f );

[shader( "fragment" )]
float4 main( float2 unusedUV : TEXCOORD0, float4 position : SV_Position ) : SV_Target0 {
    if ( ids[parameters.mIDs].Load( int3( int2( position.xy ), 0 ) ) != parameters.mActor ) {
        discard;
    }

    return kTint;
}
