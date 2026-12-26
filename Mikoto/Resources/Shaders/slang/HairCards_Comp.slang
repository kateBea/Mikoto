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

// Moves a groom's cards with its strands ( HairWorld ), one thread per point. A card's point is its own place in the
// pose plus how far the strand it follows has moved off the pose there, as strands follow their guides
// ( HairFollow_Comp ). Its look is that strand's, too.

#include "base/Hair_Types.slang"

struct HairCardParameters {
    uint64_t mPositions;
    uint64_t mRest;
    uint64_t mStrands;
    uint64_t mGrooms;
    uint64_t mFrames;
    uint64_t mLooks;
    uint64_t mCards;        // of this groom, as everything below
    uint64_t mCardRest;     // two float4 per point: its place and half its width, the way across
    uint64_t mCardPositions;
    uint64_t mCardSides;
    uint64_t mCardLooks;
    uint mGroom;
    uint mPoints;// along each card
    uint mCount; // of points
    uint mDispatchWidth;
};
MKT_DECLARE_PUSH_CONSTANT( HairCardParameters, parameters );

float3 GetDisplacement( float4x4 frame, uint point ) {
    float3 rest = LoadBufferValue<float4>( parameters.mRest, point * sizeof( float4 ) ).xyz;
    return LoadBufferValue<float4>( parameters.mPositions, point * sizeof( float4 ) ).xyz - mul( frame, float4( rest, 1.0 ) ).xyz;
}

[shader( "compute" )]
[numthreads( kHairGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint index = HairDispatchIndex( thread, parameters.mDispatchWidth );

    if ( index >= parameters.mCount ) {
        return;
    }

    HairCardRecord card = LoadBufferValue<HairCardRecord>( parameters.mCards, ( index / parameters.mPoints ) * sizeof( HairCardRecord ) );
    HairGroomRecord groom = LoadHairGroom( parameters.mGrooms, parameters.mGroom );
    HairStrandRecord strand = LoadHairStrand( parameters.mStrands, card.mStrand );
    float4x4 frame = HairRootFrame( strand, groom, parameters.mFrames );
    float4 rest = LoadBufferValue<float4>( parameters.mCardRest, 2 * index * sizeof( float4 ) );
    float3 side = LoadBufferValue<float4>( parameters.mCardRest, ( 2 * index + 1 ) * sizeof( float4 ) ).xyz;

    float place = float( index % parameters.mPoints ) / float( parameters.mPoints - 1 ) * float( groom.mLayout.z - 1 );
    uint lower = min( uint( place ), groom.mLayout.z - 2 );
    uint first = HairFirstPoint( groom, card.mStrand );
    float3 moved = lerp( GetDisplacement( frame, first + lower ), GetDisplacement( frame, first + lower + 1 ), place - float( lower ) );
    float3 across = mul( frame, float4( side, 0.0 ) ).xyz;

    StoreBufferValue<float4>( parameters.mCardPositions, index * sizeof( float4 ), float4( mul( frame, float4( rest.xyz, 1.0 ) ).xyz + moved, rest.w * HairFrameScale( frame ) ) );
    StoreBufferValue<float4>( parameters.mCardSides, index * sizeof( float4 ), float4( across / max( length( across ), 1e-6 ), 0.0 ) );
    StoreBufferValue<uint2>( parameters.mCardLooks, index * sizeof( uint2 ), LoadBufferValue<uint2>( parameters.mLooks, ( first + uint( place + 0.5 ) ) * sizeof( uint2 ) ) );
}
