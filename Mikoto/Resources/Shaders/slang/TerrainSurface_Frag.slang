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

// The ground for the deferred path ( base/DeferredSurface.slang ): what it is like, not how it is lit.
// It then gets the same lamps, shadows, occlusion and reflections as everything else.

#include "base/DeferredSurface.slang"
#include "base/TerrainPoint.slang"

struct SurfaceTargets {
    uint4 mSurface : SV_Target0;
    float mDistance : SV_Target1;
    float4 mNormal : SV_Target2;
    float4 mColor : SV_Target3;
    float4 mEmissive : SV_Target4;
};

[shader( "fragment" )]
SurfaceTargets main( float height : TEXCOORD0, float2 grid : TEXCOORD1, float3 world : TEXCOORD2, float3 normal : TEXCOORD3, float2 uv : TEXCOORD4, float4 position : SV_Position ) {
    TerrainSurfaceData surface = LoadBufferValue<TerrainSurfaceData>( parameters.mSurface, 0 );
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    float3 receiverNormal = GetReceiverNormal( world, normal );
    TerrainPoint ground = EvaluateTerrainPoint( height, world, normal, uv, position, camera, surface, false );
    PbrSurfacePoint point = MakePlainSurfacePoint( ground.mAlbedo, ground.mMetalness, ground.mRoughness, ground.mNormal, receiverNormal,
        ground.mOcclusion, ground.mEmission );

    // Debug colors have no light of their own to mix with yet: where they show for half, they show.
    static const float kDebugShare = 0.5;
    float4 shown = GetTerrainDebugColor( height, grid, surface.mOptions.w > .5 );
    if ( shown.a > kDebugShare ) {
        point.mModel = SurfaceModelUnlit;
        point.mOpenPbr.mBaseColor = shown.rgb / shown.a;
        point.mEmission = float3( 0.0 );
    }

    SurfaceTargets targets;
    targets.mSurface = PackSurface( point, false, PackSurfaceEmission( point.mEmission ) );
    targets.mDistance = -ground.mViewPosition.z;
    targets.mNormal = EncodeGuideNormal( point.mNormal );
    targets.mColor = EncodeGuideColor( point.mOpenPbr.mBaseColor, point.mModel == SurfaceModelUnlit );
    targets.mEmissive = float4( 0.0 );
    return targets;
}
