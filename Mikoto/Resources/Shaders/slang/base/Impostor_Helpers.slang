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

// Impostors: a model as pictures of it from all around ( asset::Impostor ).
//
// The pictures' directions lie on a square, a half sphere folded flat ( octahedral mapping ):
//
//   p = d.xz / ( |d.x| + |d.y| + |d.z| ),   place = ( p.x + p.y, p.x - p.y ) / 2 + 1/2
//
// Between them a view falls into a triangle of three pictures.
//
// R. Brucks, "Octahedral Impostors", 2018. https://shaderbits.com/blog/octahedral-impostors

#pragma once

#include "Base.slang"

static const uint kImpostorViews = 3;// mixed per card
static const uint kImpostorRows = 8; // a card is as wide in each as the model is there
static const uint kImpostorRowVertices = 6;
static const uint kImpostorCardVertices = kImpostorRows * kImpostorRowVertices;
static const float kImpostorSmallest = 1e-4;

/** One camera around the model: where it looks from, and its picture's axes. In the model's space. */
struct ImpostorCamera {
    float3 mToCamera;
    float3 mRight;
    float3 mUp;
};

/** One of the pictures around a direction. */
struct ImpostorView {
    uint2 mCell;
    float mWeight;
};

float2 GetImpostorPlace( float3 toCamera, bool upperHalfOnly ) {
    if ( upperHalfOnly ) {
        toCamera.y = max( toCamera.y, 0.0 );
    }

    float3 folded = toCamera / max( abs( toCamera.x ) + abs( toCamera.y ) + abs( toCamera.z ), kImpostorSmallest );
    if ( upperHalfOnly ) {
        return saturate( float2( folded.x + folded.z, folded.x - folded.z ) * 0.5 + 0.5 );
    }

    float2 square = folded.xz;
    if ( folded.y < 0.0 ) {
        square = ( 1.0 - abs( folded.zx ) ) * select( folded.xz >= 0.0, float2( 1.0 ), float2( -1.0 ) );
    }

    return saturate( square * 0.5 + 0.5 );
}

float3 GetImpostorDirection( float2 place, bool upperHalfOnly ) {
    float2 square = place * 2.0 - 1.0;
    float3 direction;

    if ( upperHalfOnly ) {
        direction.x = ( square.x + square.y ) * 0.5;
        direction.z = ( square.x - square.y ) * 0.5;
        direction.y = 1.0 - abs( direction.x ) - abs( direction.z );
        return normalize( direction );
    }

    direction = float3( square.x, 1.0 - abs( square.x ) - abs( square.y ), square.y );
    if ( direction.y < 0.0 ) {
        direction.xz = ( 1.0 - abs( square.yx ) ) * select( square >= 0.0, float2( 1.0 ), float2( -1.0 ) );
    }

    return normalize( direction );
}

ImpostorCamera MakeImpostorCamera( float3 toCamera ) {
    ImpostorCamera camera;
    camera.mToCamera = toCamera;

    // From straight above there is no up.
    float3 reference = abs( toCamera.y ) > 0.999 ? float3( 0.0, 0.0, -1.0 ) : float3( 0.0, 1.0, 0.0 );
    camera.mRight = normalize( cross( reference, toCamera ) );
    camera.mUp = cross( toCamera, camera.mRight );
    return camera;
}

/** The camera of one picture. */
ImpostorCamera GetImpostorCamera( uint2 cell, uint grid, bool upperHalfOnly ) {
    return MakeImpostorCamera( GetImpostorDirection( float2( cell ) / float( grid - 1 ), upperHalfOnly ) );
}

/** The three pictures around a direction: the corners of the grid's triangle it falls in. */
void SelectImpostorViews( float3 toCamera, uint grid, bool upperHalfOnly, out ImpostorView views[kImpostorViews] ) {
    float2 place = GetImpostorPlace( toCamera, upperHalfOnly ) * float( grid - 1 );
    uint2 cell = min( uint2( place ), grid - 2 );
    float2 inside = place - float2( cell );

    views[0].mCell = cell;
    views[0].mWeight = min( 1.0 - inside.x, 1.0 - inside.y );
    views[1].mCell = cell + ( inside.x > inside.y ? uint2( 1, 0 ) : uint2( 0, 1 ) );
    views[1].mWeight = abs( inside.x - inside.y );
    views[2].mCell = cell + 1;
    views[2].mWeight = min( inside.x, inside.y );
}

float3 RotateByQuaternion( float4 rotation, float3 vector ) {
    return vector + 2.0 * cross( rotation.xyz, cross( rotation.xyz, vector ) + rotation.w * vector );
}
