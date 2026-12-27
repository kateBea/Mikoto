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

// What the visibility buffer holds: a color for each object and a shade of it for each of its
// triangles. Terrain has no triangle numbers there, so it is one gray. The sky is black.
//
// Or what virtual geometry made of its meshes: their clusters, groups or levels of detail, with everything else gray. Or
// how large each triangle is on screen, of all meshes.

#include "base/Base.slang"
#include "base/Camera_Helpers.slang"
#include "base/DebugColor_Helpers.slang"
#include "base/Geometry_Helpers.slang"
#include "base/Animation_Helpers.slang"
#include "base/Material_Helpers.slang"
#include "base/Memory_Helpers.slang"
#include "base/VisibilityBuffer_Helpers.slang"

struct Parameters {
    uint64_t mScene;
    uint64_t mCamera;
    uint mVisibility;
    uint mDepth;
    uint mView;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<uint2> ) visibility;
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) depths;

// Parameters::mView, in the order of FinalImageType.
static const uint kViewObjects = 0;
static const uint kViewClusters = 1;
static const uint kViewGroups = 2;
static const uint kViewLevels = 3;
static const uint kViewTriangleSize = 4;

static const float3 kTerrainColor = float3( 0.35 );
static const float3 kOrdinaryColor = float3( 0.2 );
static const float kDarkestTriangle = 0.45;

// Blue where a triangle covers this many pixels, green at a few, red at one or less.
static const float kLargeTriangle = 256.0;
static const float3 kSizeColors[3] = { float3( 0.85, 0.15, 0.1 ), float3( 0.2, 0.75, 0.25 ), float3( 0.15, 0.3, 0.8 ) };

float3 GetTriangleSizeColor( GeometryInstance instance, uint triangle ) {
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    uint3 corners = LoadGeometryTriangle( instance, triangle );
    float2 places[3];
    for ( uint corner = 0; corner < 3; ++corner ) {
        float4 clip = CameraClipPosition( ApplySkinningPosition( PullDepthVertex( instance, corners[corner] ), instance ), camera );
        if ( clip.w <= 0.0 ) {
            return kSizeColors[2];
        }

        places[corner] = clip.xy / clip.w * 0.5 * camera.mScreenDimensions.xy;
    }

    float2 a = places[1] - places[0];
    float2 b = places[2] - places[0];
    float size = 2.0 * saturate( log2( max( abs( a.x * b.y - a.y * b.x ) * 0.5, 1.0 ) ) / log2( kLargeTriangle ) );
    return lerp( kSizeColors[uint( min( size, 1.0 ) )], kSizeColors[uint( min( size, 1.0 ) ) + 1], size - floor( min( size, 1.0 ) ) );
}

float3 GetVirtualColor( GeometrySceneRecord scene, VisibilitySample visible, float shade ) {
    if ( parameters.mView == kViewTriangleSize ) {
        return GetTriangleSizeColor( LoadVisibleInstance( scene, visible.mSlot, visible.mTriangle ), visible.mTriangle );
    }

    if ( !IsVirtualTriangle( visible.mTriangle ) ) {
        return kOrdinaryColor * shade;
    }

    uint group = GetVirtualTriangleGroup( visible.mTriangle );
    if ( parameters.mView == kViewLevels ) {
        GeometryMeshRecord mesh = LoadGeometryMeshRecord( scene, LoadGeometryInstanceRecord( scene, visible.mSlot ).mMesh );
        VirtualMeshRecord clusters = LoadVirtualMesh( scene, mesh.mVirtualMesh - 1 );
        VirtualPart part = LoadVirtualPart( scene, clusters, FindVirtualPart( scene, clusters, group ) );
        return GetLodColor( LoadVirtualGroup( scene, clusters, part.GetRow( group ) ).mLevel ) * shade;
    }

    uint id = parameters.mView == kViewGroups ? group : ( visible.mTriangle & ~kVirtualTriangleFlag ) >> kVirtualTriangleBits;
    return GetDebugColor( id + 1 + visible.mSlot * 0x9e3779b9u ) * shade;
}

[shader( "fragment" )]
float4 main( float2 uv : TEXCOORD0 ) : SV_Target0 {
    uint width;
    uint height;
    depths[parameters.mDepth].GetDimensions( width, height );
    const int3 pixel = int3( min( uint2( uv * float2( width, height ) ), uint2( width, height ) - 1 ), 0 );

    // Cleared pixels hold the first object's numbers; only the depth tells them apart.
    if ( depths[parameters.mDepth].Load( pixel ).r >= 1.0 ) {
        return float4( 0.0, 0.0, 0.0, 1.0 );
    }

    const uint2 packed = visibility[parameters.mVisibility].Load( pixel );

    if ( IsVisibilityForeign( packed ) ) {
        return float4( kTerrainColor, 1.0 );
    }

    const VisibilitySample visible = UnpackVisibility( packed );
    const float shade = lerp( kDarkestTriangle, 1.0, float( HashDebugId( visible.mTriangle + 1 ) & 255u ) / 255.0 );
    if ( parameters.mView != kViewObjects ) {
        return float4( GetVirtualColor( LoadGeometryScene( parameters.mScene ), visible, shade ), 1.0 );
    }

    return float4( GetDebugColor( visible.mSlot + 1 ) * shade, 1.0 );
}
