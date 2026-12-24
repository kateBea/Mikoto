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

// The outline's silhouette from its actor mask: the top group of a pixel, with its coverage and
// its distance where it is visible.

#pragma once

#include "Camera_Helpers.slang"
#include "Memory_Helpers.slang"
#include "Outline_Helpers.slang"

// Matches OutlineModule::RegisterResolve.
struct DrawParams {
    Pointer mCamera;
    uint mMask;
    uint mVisibleActors;
    uint mVisibleDepth;
    uint mHasVisibleActors; // 0: no line needs to know what is visible
};

MKT_DECLARE_PUSH_CONSTANT( DrawParams, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<uint> ) visibleActors;
MKT_DECLARE_TEXTURE_SRV( Texture2D<float> ) visibleDepths;

// The nearest visible point of the pixel's group. The neighbours count too: a pixel the group
// covers in part often has another surface at its centre, where the visible actors are sampled.
float FindVisibleDistance( int2 pixel, uint group ) {
    if ( parameters.mHasVisibleActors == 0u || group == 0u ) {
        return 0.0f;
    }

    uint width;
    uint height;
    visibleActors[parameters.mVisibleActors].GetDimensions( width, height );
    int2 last = int2( width, height ) - 1;
    float nearest = 1.0f;

    for ( int y = -1; y <= 1; ++y ) {
        for ( int x = -1; x <= 1; ++x ) {
            int3 tap = int3( clamp( pixel + int2( x, y ), int2( 0 ), last ), 0 );

            if ( UnpackOutlineActor( visibleActors[parameters.mVisibleActors].Load( tap ) ).mGroup == group ) {
                nearest = min( nearest, visibleDepths[parameters.mVisibleDepth].Load( tap ) );
            }
        }
    }

    CameraInfo camera = ( ( BufferReference<CameraInfo> )parameters.mCamera )[0];
    return nearest < 1.0f ? CameraDistanceFromDepth( camera, nearest ) : 0.0f;
}
