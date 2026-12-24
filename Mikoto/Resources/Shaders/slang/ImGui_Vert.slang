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

#include "base/ImGui_Helpers.slang"

[shader( "vertex" )]
ImGuiVaryings main( uint vertexID : SV_VertexID ) {
    uint address = vertexID * kImGuiVertexStride;
    float2 position = LoadBufferValue<float2>( parameters.mVertices, address );
    float2 uv = LoadBufferValue<float2>( parameters.mVertices, address + kImGuiCoordinateOffset );
    uint color = LoadBufferValue<uint>( parameters.mVertices, address + kImGuiColorOffset );

    ImGuiVaryings output;
    output.mPosition = float4( position * parameters.mScale + parameters.mTranslation, 0.0, 1.0 );
    output.mColor = float4( color & 0xFFu, ( color >> 8 ) & 0xFFu, ( color >> 16 ) & 0xFFu, color >> 24 ) / 255.0;
    output.mUv = uv;
    output.mGlyph = kImGuiNoGlyph;

    if ( uv.x >= kImGuiGlyphCoordinate ) {
        float code = uv.x - kImGuiGlyphCoordinate;
        output.mGlyph = uint( code / kImGuiGlyphSpan );
        float2 place = float2( code - float( output.mGlyph ) * kImGuiGlyphSpan, uv.y );
        float4 bounds = LoadBufferValue<float4>( parameters.mGlyphs, output.mGlyph * sizeof( ImGuiGlyph ) );
        output.mUv = float2( lerp( bounds.x, bounds.z, place.x ), lerp( bounds.w, bounds.y, place.y ) );
    }

    return output;
}
