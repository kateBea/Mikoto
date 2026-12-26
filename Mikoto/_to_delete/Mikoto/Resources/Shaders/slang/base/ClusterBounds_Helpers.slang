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

// Whether volumes touch a view cluster ( ClusterHeader's view-space bounds ), for the binning of
// decals and reflection probes.

#pragma once

// Half a box's extent along L: sum_i |dot( a_i, L )|, with a_i its half axes.
float GetBoxExtent( float3 axes[3], float3 axis ) {
    return abs( dot( axes[0], axis ) ) + abs( dot( axes[1], axis ) ) + abs( dot( axes[2], axis ) );
}

// An oriented box ( centre c, half axes a_i, view-aligned half extent e ) against the cluster's
// axis-aligned one ( centre m, half size h ). They are disjoint when some axis L separates them:
//
//   |dot( c - m, L )| > sum_i |dot( a_i, L )| + dot( h, |L| )
//
// Testing the three view axes and the box's three axes ( of the fifteen of the full separating axis
// theorem, the edge cross products are left out ) keeps a few boxes that only nearly touch: shading
// rejects their pixels exactly. Ericson, Real-Time Collision Detection, 4.4.1.
bool BoxTouchesCluster( float3 center, float3 axes[3], float3 extent, float3 clusterCenter, float3 clusterHalf ) {
    float3 offset = center - clusterCenter;

    if ( any( abs( offset ) > extent + clusterHalf ) ) {
        return false;
    }

    for ( uint i = 0; i < 3; ++i ) {
        float3 axis = axes[i];
        if ( dot( axis, axis ) <= 0.0 ) {
            continue;
        }

        if ( abs( dot( offset, axis ) ) > GetBoxExtent( axes, axis ) + dot( clusterHalf, abs( axis ) ) ) {
            return false;
        }
    }

    return true;
}

// A sphere against the cluster: the box's closest point to the centre lies within the radius.
bool SphereTouchesCluster( float3 center, float radius, float3 clusterCenter, float3 clusterHalf ) {
    float3 outside = max( abs( center - clusterCenter ) - clusterHalf, 0.0 );
    return dot( outside, outside ) <= radius * radius;
}
