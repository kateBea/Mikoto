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

// Strands into a shadow map. Each segment is a quad facing the light, Hair_Vert's construction
// with the light direction in place of the eye: corners at the segment's points, offset by half
// the width along s = normalize( T x L ). A strand thinner than a shadow texel is widened to one,
// and its true width over the drawn one becomes the strand's coverage of its texels, which the
// passes turn into depth ( HairOpacityDepth_Frag, HairLocalShadow_Frag ) and optical depth
// ( HairOpacity_Frag ).
//
// A texel spans 2 w / ( size |row_0( M )| ) world units along x, w being 1 in a sun cascade.

#include "base/HairShadow_Helpers.slang"

// Corners of a segment's quad: ( which end, which side ).
static const uint2 kQuadCorners[6] = { uint2( 0, 0 ), uint2( 0, 1 ), uint2( 1, 0 ), uint2( 1, 0 ), uint2( 0, 1 ), uint2( 1, 1 ) };

[shader( "vertex" )]
HairShadowVaryings main( uint vertex : SV_VertexID ) {
    HairGroomRecord groom = LoadHairGroom( parameters.mGrooms, parameters.mGroom );
    float4x4 lightMatrix = LoadBufferValue<float4x4>( parameters.mRecords,
        parameters.mRecord * sizeof( ShadowRecord ) + parameters.mFace * sizeof( float4x4 ) );

    uint points = min( groom.mLayout.z, kHairMaximumPoints );
    uint perStrand = ( points - 1 ) * 6;
    uint drawn = vertex / perStrand;
    uint local = uint( ( uint64_t( drawn ) * parameters.mStride ) % uint64_t( groom.mLayout.y ) );
    uint strand = groom.mLayout.x + local;
    uint first = HairFirstPoint( groom, strand );

    uint corner = vertex % perStrand;
    uint2 quad = kQuadCorners[corner % 6];
    uint point = corner / 6 + quad.x;
    float side = quad.y == 0 ? -1.0 : 1.0;

    float4 current = LoadBufferValue<float4>( parameters.mPositions, ( first + point ) * sizeof( float4 ) );
    float3 before = LoadBufferValue<float4>( parameters.mPositions, ( first + ( point > 0 ? point - 1 : 0 ) ) * sizeof( float4 ) ).xyz;
    float3 after = LoadBufferValue<float4>( parameters.mPositions, ( first + min( point + 1, points - 1 ) ) * sizeof( float4 ) ).xyz;
    float3 tangent = normalize( after - before + 1e-9 );

    float3 toLight = parameters.mLight.w > 0.0 ? normalize( parameters.mLight.xyz - current.xyz ) : parameters.mLight.xyz;
    float3 across = cross( tangent, toLight );
    across = dot( across, across ) > 1e-12 ? normalize( across ) : float3( 1, 0, 0 );

    float distance = max( mul( lightMatrix, float4( current.xyz, 1.0 ) ).w, 0.0 );
    float texel = 2.0 * distance / max( parameters.mMapSize * length( float3( lightMatrix[0][0], lightMatrix[0][1], lightMatrix[0][2] ) ), 1e-6 );
    float width = 2.0 * current.w * parameters.mWidthScale;
    float coverage = saturate( width / max( texel, 1e-9 ) );
    width = max( width, texel );

    float3 world = current.xyz + across * ( side * 0.5 * width );

    HairShadowVaryings output;
    output.mCoverage = coverage;
    output.mWorld = world;
    output.mStrand = strand;
    output.mPosition = mul( lightMatrix, float4( world, 1.0 ) );
    return output;
}
