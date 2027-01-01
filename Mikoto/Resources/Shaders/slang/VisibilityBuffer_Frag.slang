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

// Coverage (MASK/BLEND) instances of the visibility-buffer depth passes: accept
// the same coverage as ZPass_Frag, then store which job, record and triangle
// produced the depth. Back faces are culled by the mesh shader; opaque instances
// use VisibilityBuffer_OpaqueFrag, which has no discard and keeps early depth.

#include "base/VisibilityBufferRaster_Helpers.slang"

MKT_DECLARE_TEXTURE_SRV( Texture2D ) textures;
MKT_DECLARE_SAMPLERS samplers;
MKT_DECLARE_PUSH_CONSTANT( VisibilityDrawParams, parameters );

[shader( "fragment" )]
uint2 main( VisibilityVertexOutput input, uint triangle : SV_PrimitiveID ) : SV_Target0 {
    if ( IsFadedAway( input.mFaceFlags, input.mPosition.xy ) ) {
        discard;
    }

    MaterialParameters material = LoadMaterial( parameters.mMaterialsPtr, input.mMaterialIndex );

    // Include only the fully opaque coverage of BLEND materials. Fractional
    // coverage must not hide surfaces behind glass in the later blend pass.
    if ( material.mAlphaMode == AlphaModeMask || material.mAlphaMode == AlphaModeBlend ) {
        float2 graphUV = input.mUv0 * material.mUvTransform.xy + material.mUvTransform.zw;
        MaterialGraphInputs graphInput = GetSurfaceGraphInputs( graphUV, input.mGraphPosition,
            normalize( input.mGraphNormal ), input.mGraphColor,
            ddx( graphUV ), ddy( graphUV ), ddx( input.mGraphPosition ), ddy( input.mGraphPosition ) );
        SetMaterialGraphView( graphInput, LoadBufferValue<CameraInfo>( parameters.mCameraBda, 0 ) );
        MaterialGraphBinding graphBinding = LoadMaterialGraph( material );
        SetSurfaceGraphPlacement( graphInput, graphBinding, parameters.mScene, input.mSlot );
        ApplySurfaceGraphFactors( material, EvaluateMaterialGraph( graphBinding, graphInput,
            samplers[parameters.mBasicSamplerID], GraphOpacity ) );

        int textureIndex = MaterialAlphaTexture( material );
        float alpha = textureIndex == INVALID_TEXTURE_INDEX ?
            1.0f :
            textures[NonUniformResourceIndex( textureIndex )].Sample( samplers[parameters.mBasicSamplerID],
                MaterialAlphaUV( material, input.mUv0, input.mUv1 ) ).a;

        if ( MaterialSurfaceDiscard( material, MaterialAlpha( material, alpha, input.mVertexAlpha ), false ) ) {
            discard;
        }
    }

    return PackVisibility( input.mSlot, input.mFirstTriangle + triangle );
}
