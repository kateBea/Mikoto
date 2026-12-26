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

// The cards of far models for the deferred path ( base/DeferredSurface.slang ): what they are like, not
// how they are lit. A leaf's share of light that goes through it is the same thin-walled subsurface that
// the mesh's own leaves have.

#include "base/DeferredSurface.slang"
#include "base/ImpostorPoint.slang"
#include "base/VisibilityBuffer_Helpers.slang"

struct SurfaceTargets {
    uint4 mSurface : SV_Target0;
    float mDistance : SV_Target1;
    float4 mNormal : SV_Target2;
    float4 mColor : SV_Target3;
    float4 mEmissive : SV_Target4;
    float4 mContour : SV_Target5;
    uint2 mVisibility : SV_Target6;
    float mDepth : SV_DepthGreaterEqual;
};

[shader( "fragment" )]
SurfaceTargets main( ImpostorVertex input ) {
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    ImpostorPoint card = EvaluateImpostorPoint( input, camera );
    PbrSurfacePoint point = MakePlainSurfacePoint( card.mColor, 0.0, card.mRoughness, card.mNormal, card.mNormal, 1.0, float3( 0.0 ) );

    // Less than an eighth can't be told from none.
    static const float kLeastThrough = 0.125;
    if ( card.mThrough > kLeastThrough ) {
        point.mOpenPbr.mThinWalled = true;
        point.mOpenPbr.mSubsurfaceWeight = card.mThrough;
        point.mOpenPbr.mSubsurfaceColor = card.mColor;
    }

    SurfaceLayerPool pool = { parameters.mLayers, parameters.mLayerCount, parameters.mLayerCapacity };

    SurfaceTargets targets;
    targets.mSurface = StoreSurfaceLayers( point, pool );
    targets.mDistance = -card.mViewPosition.z;
    targets.mNormal = EncodeGuideNormal( card.mNormal );
    targets.mColor = float4( card.mColor, 1.0 );
    targets.mEmissive = float4( 0.0 );
    targets.mContour = float4( 0.0 );
    targets.mVisibility = PackVisibilityForeign( 0 );
    targets.mDepth = card.mDepth;
    return targets;
}
