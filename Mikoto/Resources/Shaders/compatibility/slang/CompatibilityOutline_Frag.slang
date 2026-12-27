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

static const uint kMaxStyles = 32;

struct OutlineStyle {
    float4 Color;
    float4 Radius; // x: pixels, y: share of the opacity that is gone where the line ends
};

// Matches CompatibilityOutlineParameters.
struct OutlineParameters {
    OutlineStyle Selection;
    int MaxSceneRadius;
    uint OutputForPreview;
    uint2 Padding;
    OutlineStyle Styles[kMaxStyles];
};

[[vk::binding( 0, 0 )]] ConstantBuffer<OutlineParameters> parameters : register( b0 );
[[vk::binding( 1, 0 )]] Texture2D<float4> sceneColor : register( t1 );
[[vk::binding( 3, 0 )]] Texture2D<uint2> selection : register( t3 );

// Packed by PackCompatibilityOutline: bit 0 selected, bits 1 to 15 the group, 16 to 31 the style.
bool IsSelected( uint bits ) { return ( bits & 1u ) != 0u; }
uint GetGroup( uint bits ) { return ( bits >> 1 ) & 0x7FFFu; }
uint GetStyle( uint bits ) { return bits >> 16; }

float4 DrawOver( float4 color, float4 outline ) {
    return float4( lerp( color.rgb, outline.rgb, outline.a ), color.a );
}

// The line at a number of pixels from the edge, 1 being the first; as GetOutlineFade in Outline_Helpers.
float4 GetLine( OutlineStyle style, int step ) {
    float fade = style.Radius.y * smoothstep( 0.0f, 1.0f, float( step - 1 ) / max( style.Radius.x, 1.0f ) );
    return float4( style.Color.rgb, style.Color.a * ( 1.0f - fade ) );
}

// Dilates the depth-tested masks and draws their outer edges, the scene's outlines first and the
// selection over them. OutlineModule does the same with distances in the forward renderer.
[shader( "fragment" )]
float4 main( float4 position : SV_Position ) : SV_Target0 {
    int2 pixel = int2( position.xy );
    float4 color = sceneColor.Load( int3( pixel, 0 ) );

    uint width, height;
    selection.GetDimensions( width, height );
#if defined( MKT_SUPPORT_OPENGL )
    if ( parameters.OutputForPreview != 0u ) {
        pixel.y = int( height ) - 1 - pixel.y;
    }
#endif

    uint here = selection.Load( int3( pixel, 0 ) ).y;
    int2 last = int2( width, height ) - 1;
    int selectionRadius = int( parameters.Selection.Radius.x );
    int radius = max( selectionRadius, parameters.MaxSceneRadius );
    bool groupFound = false;
    int selectionStep = 0;

    for ( int step = 1; step <= radius; ++step ) {
        for ( int y = -1; y <= 1; ++y ) {
            for ( int x = -1; x <= 1; ++x ) {
                int2 tap = clamp( pixel + step * int2( x, y ), int2( 0 ), last );
                uint there = selection.Load( int3( tap, 0 ) ).y;
                OutlineStyle style = parameters.Styles[GetStyle( there )];

                if ( !groupFound && GetGroup( there ) > GetGroup( here ) && step <= int( style.Radius.x ) ) {
                    color = DrawOver( color, GetLine( style, step ) );
                    groupFound = true;
                }

                selectionStep = selectionStep == 0 && step <= selectionRadius && IsSelected( there ) ? step : selectionStep;
            }
        }
    }

    return selectionStep > 0 && !IsSelected( here ) ? DrawOver( color, GetLine( parameters.Selection, selectionStep ) ) : color;
}
