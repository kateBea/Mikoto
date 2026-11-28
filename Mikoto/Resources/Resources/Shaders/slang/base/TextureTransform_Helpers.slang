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

#pragma once

// Serialized MapType IDs from Material/SurfaceMaterial.hh. Keep the row array
// in all three CPU/GPU material records synchronized when adding a map role.
static const uint MaterialMapDiffuse = 0;
static const uint MaterialMapBaseColor = 1;
static const uint MaterialMapNormal = 2;
static const uint MaterialMapMetallic = 3;
static const uint MaterialMapRoughness = 4;
static const uint MaterialMapMetallicRoughness = 5;
static const uint MaterialMapOcclusion = 6;
static const uint MaterialMapEmissive = 7;
static const uint MaterialMapSpecularGlossiness = 8;
static const uint MaterialMapClearCoatNormal = 9;
static const uint MaterialMapHeight = 10;
static const uint MaterialMapSheenColor = 11;
static const uint MaterialMapSheenRoughness = 12;
static const uint MaterialMapSpecularStrength = 13;
static const uint MaterialMapSpecularColor = 14;
static const uint MaterialTextureMapCount = 15;
static const uint MaterialTextureRowsPerMap = 2;
static const uint MaterialTextureTransformRowCount = MaterialTextureMapCount * MaterialTextureRowsPerMap;

// KHR_texture_transform: offset + rotation * scale * uv. Rows are prepared on
// the CPU; apply the same linear part to derivatives to preserve mip footprints.
// https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_texture_transform
float2 GetTextureTransformUV( float4 rows[MaterialTextureTransformRowCount], uint map, float2 uv ) {
    uint row = map * MaterialTextureRowsPerMap;
    return float2( dot( rows[row].xy, uv ) + rows[row].z, dot( rows[row + 1].xy, uv ) + rows[row + 1].z );
}

float2 GetTextureTransformGradient( float4 rows[MaterialTextureTransformRowCount], uint map, float2 gradient ) {
    uint row = map * MaterialTextureRowsPerMap;
    return float2( dot( rows[row].xy, gradient ), dot( rows[row + 1].xy, gradient ) );
}
