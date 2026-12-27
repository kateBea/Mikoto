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


// The sun's visibility at every pixel that shows something solid ( renderer/SunShadowModule ), from its shadow maps. The
// surface is the depth buffer's: meshes, the ground and grass that is drawn with depth are all in it.
//
// R the visibility, G how wide the shadow's edge is there, in pixels, for the filter that follows ( SunShadowFinish_Comp ).

#include "base/Camera_Helpers.slang"
#include "base/DepthSurface.slang"
#include "base/Memory_Helpers.slang"

struct Parameters {
    uint64_t mCamera;
    uint64_t mRecords;
    uint mRecord;
    uint mDepth;
    uint mOutput;
    uint mMeshDistance;
    float3 mToLight;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) images;

#include "base/MediumLighting_Helpers.slang"

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint2 size;
    images[parameters.mOutput].GetDimensions( size.x, size.y );
    if ( any( thread.xy >= size ) ) {
        return;
    }

    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    DepthSurface surface = LoadDepthSurface( textures[parameters.mDepth], textures[parameters.mMeshDistance], int2( thread.xy ), int2( size ), camera );
    if ( surface.mIsSky ) {
        images[parameters.mOutput][thread.xy] = float4( 1.0, 0.0, 0.0, 0.0 );
        return;
    }

    MediumShadowMaps maps;
    maps.mRecords = parameters.mRecords;
    ShadowMetadata record = maps.LoadRecord( parameters.mRecord );
    LightInfo light = ( LightInfo )0;
    light.mActiveLightType = LIGHT_TYPE_DIRECTIONAL;
    light.mShadowIndex = int( parameters.mRecord );
    light.mDirection = float4( -parameters.mToLight, 0.0 );

    float edge = 0.0;
    float visibility;
    // Rays to the sun's disk look up its virtual shadow map already.
    if ( ( record.mFlags & kShadowSoftBit ) != 0 && record.mPages == 0 ) {
        float bias = GetShadowBias( record, surface.mNormal, parameters.mToLight );
        visibility = SampleSunDisk( maps, parameters.mRecord, record, surface.mWorld, surface.mNormal, surface.mDistance, bias, edge );
    }
    else {
        visibility = SampleShadow( maps, light, record, surface.mWorld, surface.mNormal, surface.mDistance );
    }

    images[parameters.mOutput][thread.xy] = float4( visibility, edge * GetPixelsPerMeter( camera, surface.mDistance ), 0.0, 0.0 );
}
