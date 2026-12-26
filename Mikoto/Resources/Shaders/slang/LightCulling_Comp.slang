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

// Puts the view's lights into the clusters they reach ( base/ClusterLists_Helpers ): one lane per
// light and depth slice. Suns reach everywhere and are in no list.

#include "base/Base.slang"
#include "base/ClusterLists_Helpers.slang"
#include "base/LightInfo.slang"
#include "base/Memory_Helpers.slang"
#include "base/SceneLights.slang"

MKT_DECLARE_PUSH_CONSTANT( ClusterListParameters, parameters );

// Up to this half angle a cone's tight sphere touches its tip and rim; a wider one's is centred on the rim.
static const float kConeSphereSplitCosine = 0.7071067811865476;

struct ClusterLight : IClusterItem {
    float3 mCenter;
    float3 mAxis;   // a spot's direction, or the way a one-sided area light shines; view space
    float mReach;
    float mCosine;  // of a spot's outer angle
    bool mIsSpot;
    bool mIsOneSided;

    // A spot is bounded by a tighter sphere than its reach around the lamp: Wronski's around the
    // spherical sector, centred R / ( 2 cos ) along the axis with that radius for narrow cones, and
    // R cos along it with radius R sin for wide ones.
    // https://bartwronski.com/2017/04/13/cull-that-cone/
    float3 GetCenter() {
        return mIsSpot ? mCenter + mAxis * ( mCosine >= kConeSphereSplitCosine ? mReach / ( 2.0 * mCosine ) : mReach * mCosine ) : mCenter;
    }

    float GetRadius() {
        if ( !mIsSpot ) {
            return mReach;
        }
        return mCosine >= kConeSphereSplitCosine ? mReach / ( 2.0 * mCosine ) : mReach * sqrt( max( 1.0 - mCosine * mCosine, 0.0 ) );
    }

    float3 GetExtent() {
        return float3( GetRadius() );
    }

    bool Touches( ClusterBounds cluster ) {
        if ( !SphereTouchesCluster( GetCenter(), GetRadius(), cluster ) ) {
            return false;
        }

        float3 offset = cluster.mCenter.xyz - mCenter;

        // Wholly behind a surface that shines one way.
        if ( mIsOneSided ) {
            return dot( offset, mAxis ) + dot( cluster.mHalfSize.xyz, abs( mAxis ) ) > 0.0;
        }

        if ( !mIsSpot ) {
            return true;
        }

        // The cluster's bounding sphere ( radius r ) against the endless cone: with a its distance along
        // the axis and d from it, none of it is lit when a < -r or d cos - a sin > r.
        // https://simoncoenen.com/blog/programming/graphics/SpotlightCulling
        float radius = length( cluster.mHalfSize.xyz );
        float along = dot( offset, mAxis );
        float away = sqrt( max( dot( offset, offset ) - along * along, 0.0 ) );
        return along >= -radius && away * mCosine - along * sqrt( max( 1.0 - mCosine * mCosine, 0.0 ) ) <= radius &&
            SphereTouchesCluster( mCenter, mReach, cluster );
    }
};

// How far an area light's shape reaches from its middle; the range counts from the shape.
float GetAreaLightExtent( RasterAreaShape shape, LightDetails details ) {
    return shape == RasterAreaShape::eRectangle ? length( float2( details.mAreaAxisX.w, details.mAreaAxisY.w ) ) :
        ( shape == RasterAreaShape::eTube ? details.mAreaAxisX.w : 0.0 ) + details.mPadding;
}

[shader( "compute" )]
[numthreads( kClusterListGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    LightGridFrame frame = LoadBufferValue<LightGridFrame>( parameters.mItems, 0 );
    uint index = frame.mSunCount + thread.x / parameters.mGrid.z;
    uint slice = thread.x % parameters.mGrid.z;

    if ( index >= frame.mViewCount ) {
        return;
    }

    LightReach light = LoadBufferValue<LightReach>( frame.mReaches, index * sizeof( LightReach ) );
    if ( light.mActiveLightType == LIGHT_TYPE_INACTIVE || light.mRadius <= 0.0 ) {
        return;
    }

    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    float3 axis = mul( camera.mViewMatrix, float4( light.mDirection.xyz, 0.0 ) ).xyz;

    ClusterLight item;
    item.mCenter = mul( camera.mViewMatrix, float4( light.mPosition.xyz, 1.0 ) ).xyz;
    item.mAxis = dot( axis, axis ) > 0.0 ? normalize( axis ) : float3( 0.0, 0.0, -1.0 );
    item.mReach = light.mRadius;
    item.mCosine = clamp( light.mOuterCutOff, 0.001, 1.0 );
    item.mIsSpot = light.mActiveLightType == LIGHT_TYPE_SPOT;
    item.mIsOneSided = false;

    if ( light.mActiveLightType == LIGHT_TYPE_AREA ) {
        RasterAreaShape shape = ( RasterAreaShape )uint( light.mPosition.w );
        item.mReach += GetAreaLightExtent( shape, LoadBufferValue<LightDetails>( frame.mDetails, index * sizeof( LightDetails ) ) );
        item.mIsOneSided = shape == RasterAreaShape::eRectangle && light.mDirection.w == 0.0;
    }

    BinClusterItem( parameters, camera, item, index, slice );
}
