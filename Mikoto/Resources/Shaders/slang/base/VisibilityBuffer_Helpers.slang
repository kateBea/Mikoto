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

// Visibility buffer encoding and attribute reconstruction.
//
// The depth passes (seed and occlusion recovery) write, per pixel, which mesh
// workgroup job and which triangle of that job produced the visible depth. Later
// passes rebuild the surface from the same draw-record stream instead of
// rasterizing the scene again.
// https://jcgt.org/published/0002/02/04/ (Burns & Hunt, The Visibility Buffer)

#ifndef MIKOTO_VISIBILITY_BUFFER_HELPERS
#define MIKOTO_VISIBILITY_BUFFER_HELPERS

// R32G32_UINT layout: x = instance slot, y = triangle of the mesh's index buffer. Vertex and
// mesh-shader passes write the same identity ( meshlets carry each triangle's original index ),
// so the seed, recovery and coverage passes need no record of their own.
// Written by depth-only passes that cover visibility pixels without a mesh
// ( terrain ). Shading passes treat such pixels as not covered by meshes.
static const uint2 kVisibilityForeign = uint2( 0xffffffffu, 0xffffffffu );

bool IsVisibilityForeign( uint2 packed ) {
    return packed.x == kVisibilityForeign.x;
}

// A foreign pixel ( terrain ) with the decal layers it receives in y.
uint2 PackVisibilityForeign( uint decalLayers ) {
    return uint2( kVisibilityForeign.x, decalLayers );
}

uint GetVisibilityForeignDecalLayers( uint2 packed ) {
    return packed.y;
}

struct VisibilitySample {
    uint mSlot;
    uint mTriangle;
};

uint2 PackVisibility( uint slot, uint triangle ) {
    return uint2( slot, triangle );
}

VisibilitySample UnpackVisibility( uint2 packed ) {
    VisibilitySample result;
    result.mSlot = packed.x;
    result.mTriangle = packed.y;
    return result;
}

// Perspective-correct barycentrics of a pixel, with their screen-space
// derivatives, from the triangle's clip-space vertices. Attributes rebuilt with
// these weights and derivatives match what the rasterizer would interpolate,
// so texture LOD selection needs no helper-lane derivatives.
// Derivation: Schied & Dachsbacher, "Deferred Attribute Interpolation for
// Memory-Efficient Deferred Shading" (HPG 2015), section 4.
// https://cg.ivd.kit.edu/publications/2015/dais/DAIS.pdf
// Same formulation as The Forge's visibility buffer (CalcFullBary, Apache 2.0):
// https://github.com/ConfettiFX/The-Forge (Examples_3/Visibility_Buffer)
struct VisibilityBarycentrics {
    float3 mWeights;
    float3 mDdx;
    float3 mDdy;
};

// Each weight divided by its vertex w is affine in NDC, so with g_i = lambda_i / w_i:
//
//   g_i( p ) = g_i( p0 ) + dp . grad( g_i ),   1 / w( p ) = sum_i g_i( p ),   lambda_i = w g_i
//
// The derivatives are finite differences one pixel over, exactly as ddx/ddy produce them.
//
// pixelNdc uses y-up normalized device coordinates (the projection convention on
// both backends: Vulkan flips the viewport, D3D12 is y-up natively).
VisibilityBarycentrics GetVisibilityBarycentrics( float4 clip0, float4 clip1, float4 clip2,
    float2 pixelNdc, float2 targetSize ) {
    VisibilityBarycentrics result;

    float3 inverseW = 1.0 / float3( clip0.w, clip1.w, clip2.w );
    float2 ndc0 = clip0.xy * inverseW.x;
    float2 ndc1 = clip1.xy * inverseW.y;
    float2 ndc2 = clip2.xy * inverseW.z;

    // Screen-space plane gradients of each vertex weight divided by w.
    float2 edge0 = ndc2 - ndc1;
    float2 edge1 = ndc0 - ndc1;
    float inverseDeterminant = 1.0 / ( edge0.x * edge1.y - edge0.y * edge1.x );
    float3 ddxOverW = float3( ndc1.y - ndc2.y, ndc2.y - ndc0.y, ndc0.y - ndc1.y ) * inverseDeterminant * inverseW;
    float3 ddyOverW = float3( ndc2.x - ndc1.x, ndc0.x - ndc2.x, ndc1.x - ndc0.x ) * inverseDeterminant * inverseW;
    float ddxSum = dot( ddxOverW, float3( 1.0 ) );
    float ddySum = dot( ddyOverW, float3( 1.0 ) );

    // Interpolate 1/w and the weights at this pixel, then undo the w division.
    float2 delta = pixelNdc - ndc0;
    float interpolatedInverseW = inverseW.x + delta.x * ddxSum + delta.y * ddySum;
    float interpolatedW = 1.0 / interpolatedInverseW;
    result.mWeights = interpolatedW * ( float3( inverseW.x, 0.0, 0.0 ) + delta.x * ddxOverW + delta.y * ddyOverW );

    // Convert NDC gradients to one-pixel steps. Screen y grows downwards.
    float2 ndcPerPixel = 2.0 / targetSize;
    ddxOverW *= ndcPerPixel.x;
    ddyOverW *= -ndcPerPixel.y;
    ddxSum *= ndcPerPixel.x;
    ddySum *= -ndcPerPixel.y;

    // Weights at the neighbouring pixel minus the weights here, as ddx/ddy do.
    float wAtDx = 1.0 / ( interpolatedInverseW + ddxSum );
    float wAtDy = 1.0 / ( interpolatedInverseW + ddySum );
    result.mDdx = wAtDx * ( result.mWeights * interpolatedInverseW + ddxOverW ) - result.mWeights;
    result.mDdy = wAtDy * ( result.mWeights * interpolatedInverseW + ddyOverW ) - result.mWeights;

    return result;
}

// Interpolated value and its ddx/ddy for one attribute of the triangle.
struct VisibilityFloat2 {
    float2 mValue;
    float2 mDdx;
    float2 mDdy;
};

struct VisibilityFloat3 {
    float3 mValue;
    float3 mDdx;
    float3 mDdy;
};

struct VisibilityFloat4 {
    float4 mValue;
    float4 mDdx;
    float4 mDdy;
};

VisibilityFloat2 InterpolateVisibility( VisibilityBarycentrics barycentrics, float2 a0, float2 a1, float2 a2 ) {
    VisibilityFloat2 result;
    result.mValue = a0 * barycentrics.mWeights.x + a1 * barycentrics.mWeights.y + a2 * barycentrics.mWeights.z;
    result.mDdx = a0 * barycentrics.mDdx.x + a1 * barycentrics.mDdx.y + a2 * barycentrics.mDdx.z;
    result.mDdy = a0 * barycentrics.mDdy.x + a1 * barycentrics.mDdy.y + a2 * barycentrics.mDdy.z;
    return result;
}

VisibilityFloat3 InterpolateVisibility( VisibilityBarycentrics barycentrics, float3 a0, float3 a1, float3 a2 ) {
    VisibilityFloat3 result;
    result.mValue = a0 * barycentrics.mWeights.x + a1 * barycentrics.mWeights.y + a2 * barycentrics.mWeights.z;
    result.mDdx = a0 * barycentrics.mDdx.x + a1 * barycentrics.mDdx.y + a2 * barycentrics.mDdx.z;
    result.mDdy = a0 * barycentrics.mDdy.x + a1 * barycentrics.mDdy.y + a2 * barycentrics.mDdy.z;
    return result;
}

VisibilityFloat4 InterpolateVisibility( VisibilityBarycentrics barycentrics, float4 a0, float4 a1, float4 a2 ) {
    VisibilityFloat4 result;
    result.mValue = a0 * barycentrics.mWeights.x + a1 * barycentrics.mWeights.y + a2 * barycentrics.mWeights.z;
    result.mDdx = a0 * barycentrics.mDdx.x + a1 * barycentrics.mDdx.y + a2 * barycentrics.mDdx.z;
    result.mDdy = a0 * barycentrics.mDdy.x + a1 * barycentrics.mDdy.y + a2 * barycentrics.mDdy.z;
    return result;
}

// Raster front-facing for counter-clockwise front faces (the RHI default on
// both backends), evaluated in world space so vertices behind the camera are
// handled: a triangle is front-facing when its winding normal faces the eye.
bool IsVisibilityFrontFacing( float3 world0, float3 world1, float3 world2, float3 eye ) {
    float3 windingNormal = cross( world1 - world0, world2 - world0 );
    return dot( windingNormal, eye - world0 ) > 0.0;
}

#endif
