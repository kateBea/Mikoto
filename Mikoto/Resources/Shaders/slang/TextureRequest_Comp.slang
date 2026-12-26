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

// Asks for the textures of what a view shows ( TextureRequestModule ). A thread stands for one
// pixel of a small block, another one each frame; it finds the pixel's triangle in the visibility
// buffer and how far its UVs move from one pixel to the next.

#include "base/Base.slang"
#include "base/Animation_Helpers.slang"
#include "base/Camera_Helpers.slang"
#include "base/Material_Helpers.slang"
#include "base/Memory_Helpers.slang"
#include "base/Geometry_Helpers.slang"
#include "base/VisibilityBuffer_Helpers.slang"
#include "base/TextureRequest_Helpers.slang"

struct RequestParameters {
    uint64_t mScene;
    uint64_t mCamera;
    uint64_t mMaterials;
    uint64_t mRequests;
    uint mVisibility;
    uint mDepth;
    uint mFrame;
};

MKT_DECLARE_PUSH_CONSTANT( RequestParameters, parameters );

MKT_DECLARE_TEXTURE_SRV( Texture2D<uint2> ) visibility;
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) depths;

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint2 size;
    visibility[parameters.mVisibility].GetDimensions( size.x, size.y );

    const uint2 pixel = thread.xy * kTextureRequestBlock + GetTextureRequestPixel( parameters.mFrame );

    if ( any( pixel >= size ) || depths[parameters.mDepth].Load( int3( pixel, 0 ) ).r >= 1.0 ) {
        return;
    }

    const uint2 packed = visibility[parameters.mVisibility].Load( int3( pixel, 0 ) );

    if ( IsVisibilityForeign( packed ) ) {
        return;
    }

    const VisibilitySample visibilitySample = UnpackVisibility( packed );
    const GeometryInstance mesh = LoadVisibleInstance( LoadGeometryScene( parameters.mScene ), visibilitySample.mSlot, visibilitySample.mTriangle );
    const uint3 corners = LoadGeometryTriangle( mesh, visibilitySample.mTriangle );
    const CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );

    float4 clips[3];
    float2 uv0s[3];
    float2 uv1s[3];

    for ( uint corner = 0; corner < 3; ++corner ) {
        VertexDescription vertex = PullShadingVertex( mesh, corners[corner] );
        clips[corner] = CameraClipPosition( ApplySkinning( vertex, mesh ).mPosition, camera );
        uv0s[corner] = vertex.mUv0;
        uv1s[corner] = vertex.mUv1;
    }

    const float2 pixelNdc = ( float2( pixel ) + 0.5 ) / float2( size ) * float2( 2.0, -2.0 ) + float2( -1.0, 1.0 );
    const VisibilityBarycentrics barycentrics = GetVisibilityBarycentrics( clips[0], clips[1], clips[2], pixelNdc, float2( size ) );
    const VisibilityFloat2 uv0 = InterpolateVisibility( barycentrics, uv0s[0], uv0s[1], uv0s[2] );
    const VisibilityFloat2 uv1 = InterpolateVisibility( barycentrics, uv1s[0], uv1s[1], uv1s[2] );

    const MaterialParameters material = LoadMaterial( parameters.mMaterials, mesh.mMaterialIndex );
    const float2 scale = material.mUvTransform.xy;
    RequestMaterialTextures( parameters.mRequests, mesh.mMaterialIndex, material,
        uv0.mDdx * scale, uv0.mDdy * scale, uv1.mDdx * scale, uv1.mDdy * scale );
}
