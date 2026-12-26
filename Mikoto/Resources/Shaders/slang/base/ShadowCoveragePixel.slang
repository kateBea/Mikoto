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

// What pixel shaders of alpha-tested shadow casters share: whether light passes at a point.

#pragma once

#include "Base.slang"
#include "LightInfo.slang"
#include "Material_Helpers.slang"
#include "Memory_Helpers.slang"
#include "ShadowMap_Helpers.slang"

MKT_DECLARE_SAMPLERS samplers;
MKT_DECLARE_TEXTURE_SRV( Texture2D ) textures;
MKT_DECLARE_PUSH_CONSTANT( ShadowDrawParams, parameters );

/** Whether a caster lets the light pass at this point: its back, a hole of its material, or glass. */
bool IsShadowCoverageOpen( ShadowVertexOutput input, bool frontFacing ) {
    if ( MaterialBackfaceDiscard( input.mFaceFlags, frontFacing ) ) {
        return true;
    }

    // Opaque fragments never fetch material data or sample an alpha texture.
    // Match the depth prepass: only opaque coverage casts a depth-map shadow.
    if ( input.mAlphaMode != AlphaModeOpaque ) {
        MaterialParameters material = LoadMaterial( parameters.mMaterials, input.mMaterialIndex );
        float2 graphUV = input.mUv0 * material.mUvTransform.xy + material.mUvTransform.zw;
        MaterialGraphInputs graphInput = GetSurfaceGraphInputs( graphUV, input.mWorldPosition, normalize( input.mGraphNormal ), input.mGraphColor,
            ddx( graphUV ), ddy( graphUV ), ddx( input.mWorldPosition ), ddy( input.mWorldPosition ) );
        MaterialGraphBinding graphBinding = LoadMaterialGraph( material );
        SetSurfaceGraphPlacement( graphInput, graphBinding, parameters.mScene, input.mDrawIdentity - 1 );

        ApplySurfaceGraphFactors( material, EvaluateMaterialGraph( graphBinding, graphInput, samplers[parameters.mSampler], GraphOpacity ) );

        int index = MaterialAlphaTexture( material );
        float alpha = ( index == INVALID_TEXTURE_INDEX ) ?
            1.0 : textures[NonUniformResourceIndex( index )].Sample( samplers[parameters.mSampler], MaterialAlphaUV( material, input.mUv0, input.mUv1 ) ).a;

        if ( MaterialSurfaceDiscard( material, MaterialAlpha( material, alpha, input.mVertexAlpha ), false ) ) {
            return true;
        }
    }

    return false;
}
