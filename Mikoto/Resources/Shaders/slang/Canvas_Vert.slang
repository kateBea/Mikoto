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

// Two triangles a quad. Letters grow by half a pixel, so their antialiased edges fit.

#include "base/Canvas_Helpers.slang"
#include "base/SlugDilate.slang"

static const uint kCanvasCorners[kVerticesPerQuad] = { 0, 1, 2, 0, 2, 3 };
static const float2 kCanvasCoordinates[kQuadCornerCount] = { float2( 0, 0 ), float2( 1, 0 ), float2( 1, 1 ), float2( 0, 1 ) };

[shader( "vertex" )]
CanvasVaryings main( uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID ) {
    uint index = parameters.mOffset + instanceID;
    CanvasQuad quad = ( ( BufferReference<CanvasQuad> )parameters.mQuads )[index];
    uint corner = kCanvasCorners[vertexID];
    uint kind = quad.mKind & kCanvasKindMask;

    CanvasVaryings output;
    output.mIndex = index;
    output.mPosition = quad.mPositions[corner];
    output.mLocal = kCanvasCoordinates[corner];
    output.mUv = lerp( quad.mUv.xy, quad.mUv.zw, output.mLocal );

    if ( kind == kCanvasGlyphQuad || kind == kCanvasSoftGlyphQuad ) {
        GrowGlyphQuad( quad.mPositions[0], quad.mPositions[1], quad.mPositions[3], quad.mSize, quad.mUv, parameters.mTargetSize,
                       output.mLocal, output.mPosition, output.mUv );
    }

    output.mWorldPosition = float3( 0.0 );

#if defined( MKT_CANVAS_MATERIAL_GRAPH )
    uint record = quad.mKind >> kCanvasRecordShift;

    if ( record != 0 ) {
        CanvasTextRecord text = ( ( BufferReference<CanvasTextRecord> )parameters.mTexts )[record - 1];
        float4 world = mul( text.mClipToWorld, output.mPosition );
        output.mWorldPosition = world.xyz / world.w;
    }
#endif

    return output;
}
