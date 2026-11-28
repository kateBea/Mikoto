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

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"
#include "base/SheenBRDF_Helpers.slang"

struct Parameters {
    uint mOutput;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float2> ) outputs;

static const uint SheenAlbedoSampleCount = 2048;
static const uint SheenAlbedoGroupSize = 8;

[shader( "compute" )]
[numthreads( SheenAlbedoGroupSize, SheenAlbedoGroupSize, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint width;
    uint height;
    outputs[parameters.mOutput].GetDimensions( width, height );
    if ( thread.x >= width || thread.y >= height ) {
        return;
    }

    float normalView = ( float( thread.x ) + 0.5 ) / float( width );
    float roughness = ( float( thread.y ) + 0.5 ) / float( height );
    float3 view = float3( sqrt( 1.0 - normalView * normalView ), 0, normalView );
    float2 albedo = float2( 0 );

    // E(V) = integral f(V,L) * NdotL dL, over the upper hemisphere.
    // Uniform solid-angle Hammersley samples give both visibility variants the
    // same integration directions; no imported/downloaded lookup image is needed.
    for ( uint index = 0; index < SheenAlbedoSampleCount; ++index ) {
        float normalLight = ( float( index ) + 0.5 ) / float( SheenAlbedoSampleCount );
        float phi = 2.0 * SheenPi * float( reversebits( index ) ) * 2.3283064365386963e-10;
        float sine = sqrt( 1.0 - normalLight * normalLight );
        float3 light = float3( sine * cos( phi ), sine * sin( phi ), normalLight );
        float normalHalf = normalize( view + light ).z;
        float distribution = GetSheenDistribution( normalHalf, roughness );
        albedo.x += distribution * GetSheenVisibility( normalView, normalLight, roughness, false ) * normalLight;
        albedo.y += distribution * GetSheenVisibility( normalView, normalLight, roughness, true ) * normalLight;
    }

    outputs[parameters.mOutput][thread.xy] = albedo * ( 2.0 * SheenPi / float( SheenAlbedoSampleCount ) );
}
