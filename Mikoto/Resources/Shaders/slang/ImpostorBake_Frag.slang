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

// One picture of an impostor: the surface without any light on it, evaluated as every scene pass does.

#include "base/ImpostorBake_Helpers.slang"
#include "base/Lighting_Helpers.slang"
#include "base/Srgb_Helpers.slang"
#include "base/SurfaceShading_Helpers.slang"
#include "openpbr/OpenPbr_Raster.slang"

struct ImpostorBakeOutput {
    float4 mColor : SV_Target0;  // sRGB, coverage
    float4 mSurface : SV_Target1;// the normal along the picture's axes, light let through, height toward the camera
};

[shader( "fragment" )]
ImpostorBakeOutput main( ImpostorBakeVertex input, bool front : SV_IsFrontFace ) {
    PreviewDraw draw = ( ( BufferReference<PreviewDraw> )preview.mDraws )[preview.mDrawIndex];
    ImpostorBakeFrame frame = LoadBufferValue<ImpostorBakeFrame>( preview.mScene, 0 );
    ImpostorCamera camera = GetImpostorBakeCamera( frame );
    MaterialParameters material = LoadPreviewMaterial( preview.mDrawIndex );

    float3 worldDx = ddx( input.mWorld );
    float3 worldDy = ddy( input.mWorld );
    float3 flatNormal = SurfaceFaceNormal( worldDx, worldDy, input.mNormal );
    bool doubleSided = ( material.mFlags.y & MaterialDoubleSidedBit ) != 0;
    if ( front == ( draw.mMirrored != 0 ) && !doubleSided ) {
        discard;
    }

    float3 normal = normalize( input.mNormal );
    MaterialGraphInputs graphInput = GetSurfaceGraphInputs( input.mUv0, input.mWorld, normal,
        input.mColor, ddx( input.mUv0 ), ddy( input.mUv0 ), worldDx, worldDy );
    MaterialGraphResult graph = EvaluateMaterialGraph( LoadMaterialGraph( material ), graphInput, previewSamplers[preview.mSampler] );
    graph.mMask &= material.mGraphOutputs;

    RasterMaterialTextures maps = MakePreviewMaterialTextures( material, input );
    OpenPbrPoint surface = ResolveRasterOpenPbr( material, maps, input.mColor, input.mWorld, abs( worldDx ) + abs( worldDy ), flatNormal, graph );
    float cutoff = material.mAlphaMode == AlphaModeMask ? material.mAlphaCutoff : material.mAlphaMode == AlphaModeBlend ? 0.5 : 0.0;
    if ( surface.mOpacity < cutoff ) {
        discard;
    }

    int normalTexture = GetMaterialTexture( material, MaterialMapNormal );
    if ( normalTexture >= 0 ) {
        normal = GetNormalFromMapGrad( materialTextures[NonUniformResourceIndex( normalTexture )], previewSamplers[preview.mSampler],
            maps.GetUv( MaterialMapNormal ), maps.GetUvDx( MaterialMapNormal ), maps.GetUvDy( MaterialMapNormal ),
            normal, worldDx, worldDy, material.mNormalScale );
    }
    if ( ( graph.mMask & GraphNormal ) != 0 ) {
        normal = normalize( graph.mNormal.xyz );
    }

    // Both sides of a leaf are lit; the picture shows this one.
    normal = dot( normal, camera.mToCamera ) < 0.0 ? -normal : normal;
    float through = surface.mThinWalled ? saturate( surface.mSubsurfaceWeight ) : 0.0;
    float height = dot( input.mWorld - frame.mSphere.xyz, camera.mToCamera ) / frame.mSphere.w;

    ImpostorBakeOutput output;
    output.mColor = float4( EncodeSrgb( saturate( surface.mBaseColor * surface.mBaseWeight ) ), 1.0 );
    output.mSurface = float4( dot( normal, camera.mRight ) * 0.5 + 0.5, dot( normal, camera.mUp ) * 0.5 + 0.5, through, height * 0.5 + 0.5 );
    return output;
}
