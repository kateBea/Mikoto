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

// Boxes against what a view sees: its planes, the drawn pages of a shadow map, and the depth that is already there.

#pragma once

#include "GeometryOcclusion_Helpers.slang"
#include "Geometry_Types.slang"
#include "Memory_Helpers.slang"
#include "ShadowPages.slang"

MKT_DECLARE_TEXTURE_SRV( Texture2D<float> ) hiZPyramids;

// Inward planes: six of the frustum, plus the clip plane when enabled. A box is outside when its nearest corner is behind
// any of them, with a tolerance that grows with the numbers.
bool IsBoxInsideView( GeometryCullView view, float3 center, float3 extent ) {
    uint first = ( view.mFlags & kGeometryCullFrustumBit ) != 0 ? 0 : 6;
    uint last = ( view.mFlags & kGeometryCullClipPlaneBit ) != 0 ? 7 : 6;

    for ( uint index = first; index < last; ++index ) {
        float4 plane = view.mPlanes[index];
        float distance = dot( plane.xyz, center ) + plane.w;
        float reach = dot( abs( plane.xyz ), extent );
        float tolerance = 1e-5 * ( dot( abs( plane.xyz ), abs( center ) ) + abs( plane.w ) + reach + 1.0 );

        if ( distance + reach < -tolerance ) {
            return false;
        }
    }

    return true;
}

// For a level of the sun's virtual shadow map: whether any page that is drawn this frame holds some of the box.
bool IsBoxOnDrawnPages( GeometryCullView view, float3 center, float3 extent ) {
    return view.mShadowPages == 0 || TouchesDrawnShadowPage( view.mShadowPages, view.mFlags >> kGeometryCullLevelShift, center, extent );
}

// Picks the level whose 2 x 2 texels cover the whole projected rectangle and compares the box's nearest depth with the
// farthest of those four.
bool IsBoxHidden( GeometryHiZFrame hiZ, float3 center, float3 extent ) {
    if ( hiZ.mEnabled == 0 ) {
        return false;
    }

    OcclusionFrame frame;
    frame.mViewProjection = hiZ.mViewProjection;
    frame.mDimensions = hiZ.mDimensions;
    frame.mLevelCount = hiZ.mLevelCount;
    frame.mEnabled = hiZ.mEnabled;

    OcclusionBounds bounds;
    bounds.mCenter = float4( center, 0.0 );
    bounds.mExtent = float4( extent, 1.0 );

    uint2 minimumPixel;
    uint2 maximumPixel;
    float nearestDepth;
    if ( !GetOcclusionRectangle( bounds, frame, minimumPixel, maximumPixel, nearestDepth ) ) {
        return false;
    }

    return nearestDepth > GetFarthestDepth( hiZPyramids[hiZ.mPyramid], frame, minimumPixel, maximumPixel ) + kHiZDepthBias;
}
