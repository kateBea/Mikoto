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

// How much of a far model's card shows ( renderer/ImpostorModule ), 0 to 1: the mesh stays until it is all there.
//
//   h = r P11 / w        the model's height on the screen, of the view's

#pragma once

#include "Geometry_Types.slang"

static const float kImpostorFadeStart = 1.25;// times the height where the mesh goes: its card starts to show there

struct ImpostorState {
    float mShare;
    bool mIsCarrier;
    GeometryInstanceRecord mModel;// the instance with the whole model's bounds
};

ImpostorState GetImpostorState( GeometrySceneRecord scene, GeometryInstanceRecord record, uint slot, GeometryCullView view ) {
    ImpostorState state;
    state.mShare = 0.0;
    state.mIsCarrier = false;
    state.mModel = record;

    bool drawsCards = ( view.mFlags & kGeometryCullCardsBit ) != 0 && ( view.mFlags & kGeometryCullLodBit ) != 0;
    if ( !drawsCards || record.mImpostor == 0 || ( record.mFlags & kGeometryLodBit ) == 0 ) {
        return state;
    }

    GeometryImpostorPlacement placement = LoadBufferValue<GeometryImpostorPlacement>( scene.mImpostors, ( record.mImpostor - 1 ) * sizeof( GeometryImpostorPlacement ) );
    float3 center = mul( LoadGeometryTransform( scene, slot ), float4( placement.mCenter, 1.0 ) ).xyz;
    float w = mul( view.mViewProjection, float4( center, 1.0 ) ).w;
    float radius = placement.mRadius * record.mScale;
    state.mIsCarrier = placement.mIsCarrier != 0;
    state.mModel.mCenter = center;
    state.mModel.mExtent = float3( radius );

    if ( w > radius ) {
        float height = radius * length( view.mViewProjection[1].xyz ) / w;
        state.mShare = saturate( ( placement.mScreenHeight * kImpostorFadeStart - height ) / ( placement.mScreenHeight * ( kImpostorFadeStart - 1.0 ) ) );
    }

    return state;
}
