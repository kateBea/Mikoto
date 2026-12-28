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

// Per-map UV transforms (KHR_texture_transform) and the material map ids they are indexed by.

#pragma once

// MapType ids from Material/SurfaceMaterial.hh, OpenPBR's texture roles. Keep the row array of every
// material record (MeshMaterialInfo and the thumbnail record) in sync when adding a map role.
static const uint MaterialMapBaseColor = 0;
static const uint MaterialMapMetalnessRoughness = 1;// green specular_roughness, blue base_metalness ( MaterialRoughnessInRedBit )
static const uint MaterialMapMetalness = 2;// red
static const uint MaterialMapRoughness = 3;// red
static const uint MaterialMapSpecularWeight = 4;
static const uint MaterialMapSpecularColor = 5;
static const uint MaterialMapNormal = 6;
static const uint MaterialMapCoatWeight = 7;
static const uint MaterialMapCoatRoughness = 8;
static const uint MaterialMapCoatNormal = 9;
static const uint MaterialMapFuzzColor = 10;
static const uint MaterialMapFuzzRoughness = 11;
static const uint MaterialMapTransmissionWeight = 12;
static const uint MaterialMapThinFilmThickness = 13;// green, as KHR_materials_iridescence's
static const uint MaterialMapEmission = 14;
static const uint MaterialMapOcclusion = 15;
static const uint MaterialMapHeight = 16;
static const uint MaterialMapLightMap = 17;  // the anime model's: highlight, light or shade, the highlight's size, tint
static const uint MaterialMapFaceShadow = 18;// red: where the shade reaches a face at which angle of the light
static const uint MaterialTextureMapCount = 19;
static const uint MaterialTextureRowsPerMap = 2;
static const uint MaterialTextureTransformRowCount = MaterialTextureMapCount * MaterialTextureRowsPerMap;

// Carry only the selected map's two rows through shading. Passing the full
// transform table by value creates large local copies for dynamic map IDs.
struct TextureTransformRows {
    float4 mRow0;
    float4 mRow1;
};

// KHR_texture_transform: uv' = T R S uv, prepared on the CPU as two affine rows,
//
//   u' = row0.xy . uv + row0.z,   v' = row1.xy . uv + row1.z
//
// Derivatives take the same linear part without the offset, preserving mip footprints.
// https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_texture_transform
float2 GetTextureTransformUV( TextureTransformRows transform, float2 uv ) {
    return float2( dot( transform.mRow0.xy, uv ) + transform.mRow0.z,
        dot( transform.mRow1.xy, uv ) + transform.mRow1.z );
}

float2 GetTextureTransformGradient( TextureTransformRows transform, float2 gradient ) {
    return float2( dot( transform.mRow0.xy, gradient ), dot( transform.mRow1.xy, gradient ) );
}

// Table variants: select the two rows of one map from the full transform table.
float2 GetTextureTransformUV( float4 rows[MaterialTextureTransformRowCount], uint map, float2 uv ) {
    uint row = map * MaterialTextureRowsPerMap;
    TextureTransformRows transform;
    transform.mRow0 = rows[row];
    transform.mRow1 = rows[row + 1];

    return GetTextureTransformUV( transform, uv );
}

float2 GetTextureTransformGradient( float4 rows[MaterialTextureTransformRowCount], uint map, float2 gradient ) {
    uint row = map * MaterialTextureRowsPerMap;
    TextureTransformRows transform;
    transform.mRow0 = rows[row];
    transform.mRow1 = rows[row + 1];

    return GetTextureTransformGradient( transform, gradient );
}
