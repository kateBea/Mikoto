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

// What the passes that work out materials share ( SurfaceModule.hh ).

#pragma once

#include "MaterialParameters.slang"
#include "SurfaceTiles.slang"

// SurfaceMaterialKind: which shader evaluates a material, and the list its tiles are in.
static const uint kSurfaceMaterialPlain = 0;
static const uint kSurfaceMaterialGraph = 1;
static const uint kSurfaceMaterialKindCount = 2;

uint GetSurfaceMaterialKind( MaterialParameters material ) {
    return HasMaterialFeature( material, MaterialFeatureGraph ) ? kSurfaceMaterialGraph : kSurfaceMaterialPlain;
}

// SurfaceModule's push constants. Textures a pass writes are storage images.
struct SurfaceParameters {
    uint64_t mScene;
    uint64_t mCamera;
    uint64_t mMaterials;
    uint64_t mLayers;    // PackedSurfaceLayers, for the pixels that need them
    uint64_t mLayerCount;// how many asked for one
    SurfaceTileLists mLists;
    uint mLayerCapacity;
    uint mVisibility;
    uint mDepth;
    uint mSurface;// 0xFFFFFFFF without the deferred path
    uint mDistance;
    uint mNormal;
    uint mColor;
    uint mEmissive;
    uint mContour;
    uint mDepthColor;
    uint mSampler;
    uint mPadding;
};
