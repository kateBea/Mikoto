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

// Runs a project's screen effect ( IScreenEffect of Mikoto.slang ) for every pixel and mixes it with the picture
// by the weight of the volume it belongs to. The file and the effect's name come from the engine as macros.

#include "Mikoto.slang"
#include MKT_USER_EFFECT_FILE

[shader( "fragment" )]
float4 main( FullScreenVertex vertex ) : SV_Target0 {
    MKT_USER_EFFECT effect = LoadBufferValue<MKT_USER_EFFECT>( mktCall.mParameters, 0 );

    ScreenEffectInput input;
    input.uv = vertex.uv;
    input.pixel = vertex.position.xy;
    input.size = float2( GetViewSize() );

    float4 before = mktTextures[mktCall.mColor].Load( int3( vertex.position.xy, 0 ) );
    float4 after = effect.Apply( input );

    return float4( lerp( before.rgb, after.rgb, mktCall.mWeight ), before.a );
}
