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

// A far model drawn as a card with pictures of it ( renderer/ImpostorModule ).

#pragma once

#include "Camera_Helpers.slang"
#include "Geometry_Types.slang"
#include "Impostor_Helpers.slang"
#include "Memory_Helpers.slang"

// Mirrors ImpostorRecord in ImpostorModule.cc.
struct ImpostorRecord {
    uint mColor;  // Texture2D: sRGB, coverage
    uint mSurface;// Texture2D: normal along the picture's axes, light let through, height
    uint mGrid;
    uint mUpperHalfOnly;
    uint64_t mRows;// uint2 per picture: eight rows, four bits for each side, in sixteenths of its width
    uint mViewResolution;
    float mRoughness;
};

struct ImpostorDrawParameters {
    Pointer mScene;
    Pointer mEntries;// GeometryImpostorList: slot, and how much the card shows in the top bits
    Pointer mRecords;
    Pointer mCamera;
    uint mSampler;

    // What lights them in the Forward path.
    uint mShadowCount;
    Pointer mShadows;
    uint mIrradiance;
    uint mIrradianceSampler;
    float mAmbient;

    // Where their layers go in the deferred one ( SurfaceLayerPool ).
    uint mLayerCapacity;
    Pointer mLayers;
    Pointer mLayerCount;

    // Cards of far cells instead of the scene's; 0 = the scene's.
    Pointer mFarCards;
    Pointer mFarOrigins;// float4 for each grove
    uint mFarFirstPicture;
    uint mPadding;
};
MKT_DECLARE_PUSH_CONSTANT( ImpostorDrawParameters, parameters );

struct ImpostorVertex {
    float2 mPlace : TEXCOORD0;// on the card, -1 to 1
    nointerpolation uint mSlot : TEXCOORD1;// of the instance, or the far card
    nointerpolation float mShown : TEXCOORD2;
    nointerpolation uint3 mCells : TEXCOORD3;// x | y << 16 of each picture
    nointerpolation float3 mWeights : TEXCOORD4;
    nointerpolation float3 mToCamera : TEXCOORD5;// in the model's space

    // D3D12 wants a position at the centroid in pixel shaders that write SV_DepthGreaterEqual.
    noperspective centroid float4 mPosition : SV_Position;
};

/** A model where it stands: from its own space, in radii around its middle, to the world. */
struct ImpostorFrame {
    float3 mCenter;
    float mRadius;
    float3x3 mRotation;// the model's axes in the world, as rows of the transpose: world = mul( v, mRotation )
};

ImpostorFrame GetImpostorFrame( GeometrySceneRecord scene, GeometryInstanceRecord instance, uint slot, GeometryImpostorPlacement placement ) {
    float4x4 transform = LoadGeometryTransform( scene, slot );
    ImpostorFrame frame;
    frame.mCenter = mul( transform, float4( placement.mCenter, 1.0 ) ).xyz;
    frame.mRadius = placement.mRadius * instance.mScale;

    // The mesh stands turned in its model: undo that first.
    float4 back = float4( -placement.mRotation.xyz, placement.mRotation.w );
    frame.mRotation[0] = normalize( mul( ( float3x3 )transform, RotateByQuaternion( back, float3( 1.0, 0.0, 0.0 ) ) ) );
    frame.mRotation[1] = normalize( mul( ( float3x3 )transform, RotateByQuaternion( back, float3( 0.0, 1.0, 0.0 ) ) ) );
    frame.mRotation[2] = normalize( mul( ( float3x3 )transform, RotateByQuaternion( back, float3( 0.0, 0.0, 1.0 ) ) ) );
    return frame;
}

float3 ToImpostorWorld( ImpostorFrame frame, float3 direction ) {
    return mul( direction, frame.mRotation );
}

float3 ToImpostorModel( ImpostorFrame frame, float3 direction ) {
    return mul( frame.mRotation, direction );
}

GeometryImpostorPlacement LoadImpostorPlacement( GeometrySceneRecord scene, GeometryInstanceRecord instance ) {
    return LoadBufferValue<GeometryImpostorPlacement>( scene.mImpostors, ( instance.mImpostor - 1 ) * sizeof( GeometryImpostorPlacement ) );
}

/** A card outside of the scene's geometry; FarCardRecord on the C++ side. */
struct FarCard {
    float3 mCenter;// from its grove's origin
    float mRadius;
    float4 mRotation;
    uint mPicture;
    uint mGrove;
    uint2 mPadding;
};

/** Where a card stands and what is on it. */
struct ImpostorSubject {
    ImpostorFrame mFrame;
    ImpostorRecord mRecord;
};

ImpostorSubject LoadImpostorSubject( uint slot ) {
    ImpostorSubject subject;
    uint picture;

    if ( parameters.mFarCards != 0 ) {
        FarCard card = LoadBufferValue<FarCard>( parameters.mFarCards, slot * sizeof( FarCard ) );
        subject.mFrame.mCenter = LoadBufferValue<float4>( parameters.mFarOrigins, card.mGrove * sizeof( float4 ) ).xyz + card.mCenter;
        subject.mFrame.mRadius = card.mRadius;
        subject.mFrame.mRotation[0] = RotateByQuaternion( card.mRotation, float3( 1.0, 0.0, 0.0 ) );
        subject.mFrame.mRotation[1] = RotateByQuaternion( card.mRotation, float3( 0.0, 1.0, 0.0 ) );
        subject.mFrame.mRotation[2] = RotateByQuaternion( card.mRotation, float3( 0.0, 0.0, 1.0 ) );
        picture = parameters.mFarFirstPicture + card.mPicture;
    }
    else {
        GeometrySceneRecord scene = LoadGeometryScene( parameters.mScene );
        GeometryInstanceRecord instance = LoadGeometryInstanceRecord( scene, slot );
        GeometryImpostorPlacement placement = LoadImpostorPlacement( scene, instance );
        subject.mFrame = GetImpostorFrame( scene, instance, slot, placement );
        picture = placement.mImpostor;
    }

    subject.mRecord = LoadBufferValue<ImpostorRecord>( parameters.mRecords, picture * sizeof( ImpostorRecord ) );
    return subject;
}
