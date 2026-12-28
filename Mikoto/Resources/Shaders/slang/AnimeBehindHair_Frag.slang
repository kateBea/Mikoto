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

// Brows, lashes and eyes where hair covers them, into a picture of their own that is laid over the hair afterwards
// ( AnimeBehindHairBlend_Frag ). It has a depth buffer without any hair, and the face is drawn into it as well, so
// that nothing shows through nose or cheek. Alpha is how much shows.
//
// Ray-traced light has no part in this, so its two textures bring the guides ( base/SurfaceGuides.slang ):
// mRayIndirect the color, mRayDirect the distance.

#include "base/PbrShading.slang"

bool IsBehindHair( FSInput input ) {
    int3 pixel = int3( int2( input.mScreenPos.xy ), 0 );
    uint part;
    float edgeLight;
    float gap = -input.mFragmentViewPos.z - textures2D[parameters.mRayDirect].Load( pixel ).r;
    return GetGuideAnime( textures2D[parameters.mRayIndirect].Load( pixel ), part, edgeLight ) && part == AnimePartHair && gap > 0.0 && gap < kAnimeHairGap;
}

[shader( "fragment" )]
float4 main( FSInput input ) : SV_Target0 {
    PbrSurfaceDerivatives derivatives = GetPbrSurfaceDerivatives( input );
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCameraPtr, 0 );
    PbrSurfacePoint point;
    float alpha;
    if ( !EvaluatePbrSurface( input, derivatives, camera, point, alpha ) ) {
        discard;
    }

    float strength = LoadMaterialAnime( LoadMaterial( parameters.mMaterialsPtr, input.mMaterialIndex ) ).mExtra.y;
    if ( strength <= 0.0 || !IsBehindHair( input ) ) {
        return float4( 0.0 );
    }

    return float4( LightAnimeSurface( MakePbrPixel( input ), camera, point, NearShadowMap() ), strength );
}
