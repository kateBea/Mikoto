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

// Ray differentials after PBRT v4, section 10.1: how far a surface point moves on screen, which
// sets texture filter footprints ( mip levels, anisotropy ) and material-graph derivatives.
//
// A camera ray r( t ) = o + t d has offset rays r_x, r_y through the neighbouring pixels. Where
// they meet the tangent plane of the hit point p with normal n ( 10.1.1 ),
//
//   t_x = ( n . p - n . o_x ) / ( n . d_x ),   p_x = o_x + t_x d_x,   dp/dx ~ p_x - p
//
// and likewise for y. For hits after the first, PBRT's Camera::Approximate_dp_dxy ( 10.1.3 ) reuses
// the camera's differential rays: the frame is turned so the camera ray towards the hit lines up
// with the pixel's own ray, and the turned offset rays are intersected with the hit's plane, as if
// the camera looked straight at p. Mikoto uses the pixel's own differentials ( PBRT takes the
// smallest over the image ): the footprint matches the pixel that the path started from.
//
// With many samples per pixel the pixel area is integrated by the samples themselves, so PBRT
// shrinks the footprint by 1 / sqrt( samples per pixel ), never below kMinFootprintScale.

#pragma once

// Smallest footprint scale for many samples per pixel ( PBRT's 1/8 ).
static const float kMinFootprintScale = 0.125;

// Below this |n . d| an offset ray runs parallel to the tangent plane: no usable intersection.
static const float kMinDifferentialCosine = 1e-6;

// The camera ray of a pixel and its offset rays through the next pixel in x and in y.
struct RayDifferential {
    float3 mOrigin;
    float3 mDirection;
    float3 mOriginX;
    float3 mDirectionX;
    float3 mOriginY;
    float3 mDirectionY;
};

// Where an offset ray meets the plane through point with normal; the point itself when parallel.
float3 IntersectTangentPlane( float3 origin, float3 direction, float3 point, float3 normal ) {
    float cosine = dot( normal, direction );

    if ( abs( cosine ) < kMinDifferentialCosine ) {
        return point;
    }

    float distance = dot( normal, point - origin ) / cosine;
    return origin + distance * direction;
}

// Rotation taking unit vector from onto unit vector to ( Rodrigues, PBRT's RotateFromTo ), applied
// to v. Opposite vectors cannot occur here: both point from the camera into the scene.
float3 RotateFromTo( float3 from, float3 to, float3 v ) {
    float3 axis = cross( from, to );
    float cosine = dot( from, to );
    float k = 1.0 / max( 1.0 + cosine, kMinDifferentialCosine );
    return v * cosine + cross( axis, v ) + axis * ( dot( axis, v ) * k );
}

// Footprint scale for samplesPerPixel samples integrating each pixel.
float GetFootprintScale( uint samplesPerPixel ) {
    return max( kMinFootprintScale, rsqrt( float( max( samplesPerPixel, 1u ) ) ) );
}

/** dp/dx and dp/dy at point ( normal n ) seen through the pixel's ray differentials ( 10.1.1,
 *  10.1.3 ): the offset rays are turned about the camera so the central ray points at the hit,
 *  then intersected with the hit's tangent plane. For a primary hit the turn is the identity. */
void ApproximateDpDxy( RayDifferential camera, float3 point, float3 normal, float scale, out float3 dpdx, out float3 dpdy ) {
    float3 toPoint = point - camera.mOrigin;
    float3 forward = dot( toPoint, toPoint ) > 0.0 ? normalize( toPoint ) : camera.mDirection;

    float3 originX = camera.mOrigin + RotateFromTo( camera.mDirection, forward, camera.mOriginX - camera.mOrigin );
    float3 originY = camera.mOrigin + RotateFromTo( camera.mDirection, forward, camera.mOriginY - camera.mOrigin );
    float3 directionX = RotateFromTo( camera.mDirection, forward, camera.mDirectionX );
    float3 directionY = RotateFromTo( camera.mDirection, forward, camera.mDirectionY );

    dpdx = scale * ( IntersectTangentPlane( originX, directionX, point, normal ) - point );
    dpdy = scale * ( IntersectTangentPlane( originY, directionY, point, normal ) - point );
}
