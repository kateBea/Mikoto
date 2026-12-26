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

// Raster strands and cards ( HairModule ): the draw's parameters, shared by Hair_Vert and
// Hair_Frag, and the far-field hair shading.

#pragma once

#include "Camera_Helpers.slang"
#include "Hair_Types.slang"
#include "Luminance.slang"

struct HairRasterParameters {
    uint64_t mPositions;// of the groom's strands, or of its cards
    uint64_t mGrooms;
    uint64_t mCamera;
    uint64_t mLight;   // the lit points of what is drawn ( HairShade_Comp ), RGB9E5
    uint64_t mPrevious;// where every point was a frame ago ( HairMotion_Frag )
    uint64_t mTemporal;// TemporalFrame, there too
    uint64_t mCards;   // HairCardRecord per card, or 0 for strands
    uint64_t mSides;   // the way across each point of the cards
    uint mGroom;
    uint mCount;       // strands or cards of the groom
    uint mPoints;      // along each
    uint mStride;
    float mWidthScale;
    float mMinimumPixels;
    uint mFirstLight;
    uint mTransmittance;// the accumulated -ln( 1 - alpha ) target, read by the depth pass
    uint mStage;        // kTransparencyStage*: shade, or the transparency grid's occupancy and splat
    uint mActor;        // the groom's number in an actor mask ( HairActor_Frag )
    uint mPicture;      // of the cards
    uint mSampler;
    float mFade;        // strands and cards change over to each other
    uint mPadding;
};
MKT_DECLARE_PUSH_CONSTANT( HairRasterParameters, parameters );

// Varyings.
struct HairVaryings {
    float3 mWorld : TEXCOORD0;
    float3 mTangent : TEXCOORD1;
    float4 mStrand : TEXCOORD2;// coverage, position along the strand ( 0 root, 1 tip ), side across it ( -1, 1 ), unused
    float3 mRadiance : TEXCOORD3;
    float3 mStep : TEXCOORD4;// where it was a frame ago, less where it is
    float2 mUv : TEXCOORD5;  // in the cards' picture
    float4 mPosition : SV_Position;
};

MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) hairPictures;
MKT_DECLARE_SAMPLERS hairSamplers;

/** How much of the pixel a fragment covers, and how bright its strands are. */
struct HairFragment {
    float mCoverage;
    float mBrightness;
};

HairFragment GetHairFragment( HairVaryings input ) {
    HairFragment result;
    result.mCoverage = input.mStrand.x * parameters.mFade;
    result.mBrightness = 1.0;

    if ( parameters.mCards != 0 ) {
        float4 texel = hairPictures[parameters.mPicture].Sample( hairSamplers[parameters.mSampler], input.mUv );
        result.mCoverage *= texel.a;
        result.mBrightness = texel.r;
    }

    return result;
}
