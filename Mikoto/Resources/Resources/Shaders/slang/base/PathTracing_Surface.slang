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

// Hit surfaces: rebuild the glTF material at a triangle hit (attributes,
// textures with ray-cone footprints, normal mapping, shading model) and filter
// hardware intersections for visibility and shadows (alpha coverage, ray-origin
// offsets against self-intersection).

#pragma once

#include "Iridescence_Helpers.slang"
#include "SheenLayer_Helpers.slang"
#include "Specular_Helpers.slang"

#include "Checkerboard_Helpers.slang"

// Authoring clamp: alpha_min = 0.025^2 in the opaque GGX BSDF.
static const float kMinPerceptualRoughness = 0.025;

// Floors for footprint projection at grazing angles and on degenerate triangles / UVs.
static const float kMinFootprintCosine = 1e-3;
static const float kMinTriangleDoubleArea = 1e-12;
static const float kMinUvDeterminant = 1e-10;
static const float kMinShadingVectorLengthSquared = 1e-12;
static const float kAlphaOpaqueTolerance = 1e-6;
static const float kDeterministicAlphaThreshold = 0.5;

// IEC 61966-2-1 sRGB decoding (piecewise, not a pure gamma):
//   c <= 0.04045:  c / 12.92
//   otherwise:     ( ( c + 0.055 ) / 1.055 )^2.4
float3 SrgbToLinear( float3 value ) {
    return select( value <= 0.04045, value / 12.92, pow( ( value + 0.055 ) / 1.055, 2.4 ) );
}

float4 SampleMaterialTexture( int index, float2 uv, float2 dx = float2( 0 ), float2 dy = float2( 0 ) ) {
    if ( index < 0 ) {
        return float4( 1.0 );
    }

    // Ray stages have no implicit raster derivatives. Supply the projected
    // footprint explicitly so both mip selection and anisotropy can operate.
    return GetMaterialTexture( uint( index ) ).SampleGrad( GetMaterialSampler(), uv, dx, dy );
}

float2 GetMaterialTexCoord( float4 uv, int set ) {
    return set == 0 ? uv.xy : uv.zw;
}

float4 GetMaterialMap( uint materialIndex, int texture, uint map, int set, float4 uv, float4 dx, float4 dy ) {
    // Untextured surfaces are common (including the transmission dragons).
    // Return the neutral texel before touching their unused UV transform rows.
    if ( texture < 0 ) {
        return float4( 1.0 );
    }
    TextureTransformRows transform = GetMaterialTextureTransform( materialIndex, map );
    return SampleMaterialTexture( texture, GetTextureTransformUV( transform, GetMaterialTexCoord( uv, set ) ),
        GetTextureTransformGradient( transform, GetMaterialTexCoord( dx, set ) ),
        GetTextureTransformGradient( transform, GetMaterialTexCoord( dy, set ) ) );
}

// Object-space vertex moved into world space by its instance:
//
//   p_world = M p,   n_world = normalize( n M^-1 )   (row vector, i.e. the inverse transpose)
VertexRecord TransformVertex( VertexRecord vertex, float3x4 objectToWorld, float3x4 worldToObject ) {
    vertex.mPosition.xyz = mul( objectToWorld, float4( vertex.mPosition.xyz, 1.0 ) );

    float3 normal = mul( vertex.mNormal.xyz, ( float3x3 )worldToObject );
    vertex.mNormal.xyz = dot( normal, normal ) > kMinShadingVectorLengthSquared ? normalize( normal ) : normal;

    return vertex;
}

// Everything transport needs at a hit, evaluated once per vertex: interpolated
// position (with its floating-point error bound), normals, texture coordinates and
// their footprint, and the material model's BSDF coefficients. The instance places
// the shape's object-space triangle in the world and selects the material.
Surface EvaluateSurface( uint instance, uint triangle, float2 barycentrics, bool isVisibilityQuery = false, float3 toEye = float3( 0 ) ) {
    InstanceRecord placement = LoadInstanceRecord( instance );
    float3x4 objectToWorld = GetObjectToWorld( placement );
    float3x4 worldToObject = GetWorldToObject( placement );

    uint3 indices = LoadInstanceTriangle( placement, triangle );
    VertexRecord a = LoadInstanceVertex( placement, indices.x );
    VertexRecord b = LoadInstanceVertex( placement, indices.y );
    VertexRecord c = LoadInstanceVertex( placement, indices.z );

    MaterialRecord material = LoadMaterialRecord( placement.mMaterial );
    MaterialGraphBinding graphBinding = {};
    if ( ( material.mProperties.w & RayMaterialGraphBit ) != 0 ) {
        graphBinding = GetRayMaterialGraph( placement.mMaterial );
    }
    float3 weights = float3( 1.0 - barycentrics.x - barycentrics.y, barycentrics );

    // Position, its rounding bound and the geometric normal come from the object-space
    // triangle exactly as closest hit reconstructs them; light samples get the same bounds.
    Surface surface = ( Surface )0;
    ReconstructHit( a.mPosition.xyz, b.mPosition.xyz, c.mPosition.xyz, barycentrics, objectToWorld, worldToObject,
        surface.mPosition, surface.mPositionError, surface.mGeometricNormal );

    // Everything below (footprints, tangents, interpolated normals) works in world space.
    // A mirroring instance reverses the world-space winding against the outward normal;
    // handedness-dependent frames take this sign.
    float winding = determinant( ( float3x3 )objectToWorld ) < 0.0 ? -1.0 : 1.0;
    a = TransformVertex( a, objectToWorld, worldToObject );
    b = TransformVertex( b, objectToWorld, worldToObject );
    c = TransformVertex( c, objectToWorld, worldToObject );

    surface.mAlpha = 1.0;
    surface.mAlphaMode = uint( material.mValues.z );
    surface.mCutoff = material.mValues.w;
    surface.mIsDoubleSided = material.mExtra.y != 0.0;
    surface.mModel = material.mProperties.x;
    surface.mMaterial = placement.mMaterial;
    surface.mProfile = material.mProperties.z;
    surface.mIsThinWalled = material.mProperties.y != 0;
    surface.mIOR = material.mOptical.x;
    surface.mTransmission = material.mOptical.y;
    surface.mThickness = material.mOptical.z;
    surface.mAbsorption = material.mAbsorption.xyz;
    surface.mScattering = material.mScattering.xyz;
    surface.mAnisotropy = material.mAbsorption.w;
    surface.mIsDoubleSided = surface.mIsDoubleSided || surface.mModel == MATERIAL_SUBSURFACE || surface.mModel == MATERIAL_DIELECTRIC;
    surface.mIsAreaLight = material.mEmission.w != 0.0;
    surface.mIsEmissionTwoSided = surface.mIsAreaLight ? material.mEmission.w > 1.0 : surface.mIsDoubleSided;
    surface.mIsEmissionOnly = material.mExtra.z != 0.0;

    // Opaque visibility needs sidedness only; alpha coverage still needs textures.
    if ( isVisibilityQuery && surface.mAlphaMode == kAlphaModeOpaque ) {
        return surface;
    }

    float4 uvA = a.mUV * material.mUVTransform.xyxy + material.mUVTransform.zwzw;
    float4 uvB = b.mUV * material.mUVTransform.xyxy + material.mUVTransform.zwzw;
    float4 uvC = c.mUV * material.mUVTransform.xyxy + material.mUVTransform.zwzw;
    float4 uv = uvA * weights.x + uvB * weights.y + uvC * weights.z;

    float3 worldDx = 0;
    float3 worldDy = 0;
    float4 uvDx = 0;
    float4 uvDy = 0;
    if ( graphBinding.mProgram != 0 || any( material.mMaps >= 0 ) || any( material.mSheenTextureInfo.xy >= 0 ) ||
         any( material.mSpecularTextureInfo.xy >= 0 ) || material.mCheckerboardColorA.w != 0 ) {
        float3 cameraOrigin;
        float3 cameraDirection;
        float3 originX;
        float3 directionX;
        float3 originY;
        float3 directionY;
        uint2 pixel = DispatchRaysIndex().xy;
        GenerateCameraRay( pixel, float2( 0.5 ), cameraOrigin, cameraDirection );
        GenerateCameraRay( pixel, float2( 1.5, 0.5 ), originX, directionX );
        GenerateCameraRay( pixel, float2( 0.5, 1.5 ), originY, directionY );
        float3 incoming = dot( toEye, toEye ) > 0 ? -normalize( toEye ) : cameraDirection;
        float distance = length( surface.mPosition - cameraOrigin );
        worldDx = originX - cameraOrigin + distance * ( directionX - cameraDirection );
        worldDy = originY - cameraOrigin + distance * ( directionY - cameraDirection );
        float cosine = dot( incoming, surface.mGeometricNormal );
        cosine = ( cosine < 0 ? -1 : 1 ) * max( abs( cosine ), kMinFootprintCosine );
        worldDx -= incoming * dot( worldDx, surface.mGeometricNormal ) / cosine;
        worldDy -= incoming * dot( worldDy, surface.mGeometricNormal ) / cosine;

        // Project the pixel's world-space footprint into both authored UV sets.
        // At secondary hits this is a conservative camera-cone approximation.
        //
        //   r1 = ( e2 x n ) / |e1 x e2|,   r2 = ( n x e1 ) / |e1 x e2|,   n along e1 x e2
        float3 edge1 = b.mPosition.xyz - a.mPosition.xyz;
        float3 edge2 = c.mPosition.xyz - a.mPosition.xyz;
        float area = max( length( cross( edge1, edge2 ) ), kMinTriangleDoubleArea );
        float3 faceNormal = surface.mGeometricNormal * winding;
        float3 reciprocal1 = cross( edge2, faceNormal ) / area;
        float3 reciprocal2 = cross( faceNormal, edge1 ) / area;
        uvDx = ( uvB - uvA ) * dot( reciprocal1, worldDx ) + ( uvC - uvA ) * dot( reciprocal2, worldDx );
        uvDy = ( uvB - uvA ) * dot( reciprocal1, worldDy ) + ( uvC - uvA ) * dot( reciprocal2, worldDy );
    }


    // Use the height map's UV set to build its tangent frame. Parallax shifts
    // the UVs used for shading while the geometric intersection stays fixed.
    float3 heightDu = 0.0;
    float3 heightDv = 0.0;
    bool hasHeightTangentFrame = HeightTangents( b.mPosition.xyz - a.mPosition.xyz, c.mPosition.xyz - a.mPosition.xyz,
        GetMaterialTexCoord( uvB - uvA, material.mHeightInfo.y ), GetMaterialTexCoord( uvC - uvA, material.mHeightInfo.y ), heightDu, heightDv );
    float2 heightUV = GetMaterialTexCoord( uv, material.mHeightInfo.y );

    static const uint parallaxMode = 2u;
    if ( !isVisibilityQuery && material.mHeightInfo.x >= 0 && uint( material.mHeightMapping.z ) == parallaxMode && hasHeightTangentFrame && dot( toEye, toEye ) > 0.0 ) {
        heightUV = HeightParallax( GetMaterialTexture( uint( material.mHeightInfo.x ) ), GetMaterialSampler(), heightUV,
            normalize( toEye ), surface.mGeometricNormal, heightDu, heightDv, material.mHeightMapping.x,
            material.mHeightMapping.y, uint( material.mHeightMapping.w ) );

        if ( material.mHeightInfo.y == 0 ) {
            uv.xy = heightUV;
        }
        else {
            uv.zw = heightUV;
        }
    }

    float4 color = a.mColor * weights.x + b.mColor * weights.y + c.mColor * weights.z;
    float4 texel = GetMaterialMap( surface.mMaterial, material.mMaps.x, material.mExtra.w > 0.0 ? MaterialMapDiffuse : MaterialMapBaseColor, material.mUVSets.x, uv, uvDx, uvDy );
    float4 base = material.mBase * float4( SrgbToLinear( texel.rgb ), texel.a ) * color;

    if ( material.mCheckerboardColorA.w != 0.0 ) {
        // Integrate cells over the pixel instead of relying on a few random
        // point samples to resolve an arbitrarily high-frequency checkerboard.
        base.rgb *= CheckerboardColor( surface.mPosition, abs( worldDx ) + abs( worldDy ), surface.mGeometricNormal, material.mCheckerboardColorA.rgb,
            material.mCheckerboardColorB, material.mCheckerboardOffset.xyz );
    }
    if ( !isVisibilityQuery && ( material.mProperties.w & RayMaterialGradientBit ) != 0 ) {
        ColorGradientSettings gradient = GetRayColorGradient( surface.mMaterial );
        float coordinate = GetColorGradientCoordinate( gradient, uv.xy, surface.mPosition, 0.0, 0.0, 0.0, 0.0 );
        base.rgb *= lerp( float3( 1.0 ), EvaluateColorGradient( gradient, coordinate ).rgb, gradient.mRange.z );
    }
    float3 graphNormal = normalize( a.mNormal.xyz * weights.x + b.mNormal.xyz * weights.y + c.mNormal.xyz * weights.z );
    MaterialGraphInputs graphInput = GetMaterialGraphInputs( uv.xy, surface.mPosition, graphNormal, color );
    graphInput.mUvDx = uvDx.xy;
    graphInput.mUvDy = uvDy.xy;
    graphInput.mPositionDx = worldDx;
    graphInput.mPositionDy = worldDy;
    float2 edgeUV1 = uvB.xy - uvA.xy;
    float2 edgeUV2 = uvC.xy - uvA.xy;
    SetMaterialGraphTangentFrame( graphInput, edgeUV1, edgeUV2,
        b.mPosition.xyz - a.mPosition.xyz, c.mPosition.xyz - a.mPosition.xyz );
    MaterialGraphResult graph = EvaluateMaterialGraph( graphBinding, graphInput, GetMaterialSampler(),
        isVisibilityQuery ? GraphOpacity : GraphAllOutputs );
    base = ApplyMaterialGraphColor( base, graph );
    if ( ( graph.mMask & GraphOpacity ) != 0 ) {
        base.a = saturate( graph.mColorOpacity.a );
    }
    surface.mAlpha = saturate( base.a );
    if ( isVisibilityQuery ) {
        return surface;
    }

    float3 normal = a.mNormal.xyz * weights.x + b.mNormal.xyz * weights.y + c.mNormal.xyz * weights.z;
    surface.mNormal = dot( normal, normal ) > kMinShadingVectorLengthSquared ? normalize( normal ) : surface.mGeometricNormal;
    if ( dot( surface.mNormal, surface.mGeometricNormal ) < 0.0 ) {
        surface.mNormal = -surface.mNormal;
    }

    if ( material.mHeightInfo.x >= 0 && material.mHeightMapping.z != 0.0 && hasHeightTangentFrame ) {
        surface.mNormal = HeightBumpNormal( GetMaterialTexture( uint( material.mHeightInfo.x ) ), GetMaterialSampler(),
            heightUV, surface.mNormal, heightDu, heightDv, material.mHeightMapping.x );
    }

    // Reconstruct the texture's tangent frame while rejecting degenerate UVs.
    if ( material.mMaps.w >= 0 ) {
        TextureTransformRows normalTransform = GetMaterialTextureTransform( surface.mMaterial, MaterialMapNormal );
        float2 d1 = GetTextureTransformGradient( normalTransform, GetMaterialTexCoord( uvB - uvA, material.mUVSets.w ) );
        float2 d2 = GetTextureTransformGradient( normalTransform, GetMaterialTexCoord( uvC - uvA, material.mUVSets.w ) );
        float determinant = d1.x * d2.y - d1.y * d2.x;
        if ( abs( determinant ) > kMinUvDeterminant ) {
            float3 tangent = ( ( b.mPosition.xyz - a.mPosition.xyz ) * d2.y -
                                 ( c.mPosition.xyz - a.mPosition.xyz ) * d1.y ) /
                             determinant;
            tangent -= surface.mNormal * dot( surface.mNormal, tangent );
            if ( dot( tangent, tangent ) > kMinShadingVectorLengthSquared ) {
                tangent = normalize( tangent );
                float3 bitangent = cross( surface.mNormal, tangent ) * sign( determinant ) * winding;
                float3 mapped = GetMaterialMap( surface.mMaterial, material.mMaps.w, MaterialMapNormal, material.mUVSets.w, uv, uvDx, uvDy ).xyz * 2.0 - 1.0;
                mapped.xy *= material.mExtra.x;
                normal = tangent * mapped.x + bitangent * mapped.y + surface.mNormal * mapped.z;
                if ( dot( normal, normal ) > kMinShadingVectorLengthSquared ) {
                    surface.mNormal = normalize( normal );
                }
            }
        }
    }

    if ( ( graph.mMask & GraphNormal ) != 0 ) {
        surface.mNormal = normalize( graph.mNormal.xyz );
        if ( dot( surface.mNormal, surface.mGeometricNormal ) < 0 ) {
            surface.mNormal = -surface.mNormal;
        }
    }

    // Preserve glTF's RGB metallic/roughness and legacy specular/glossiness inputs.
    // https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#metallic-roughness-material
    float4 mr = GetMaterialMap( surface.mMaterial, material.mMaps.y, material.mExtra.w > 0.0 ? MaterialMapSpecularGlossiness : MaterialMapMetallicRoughness, material.mUVSets.y, uv, uvDx, uvDy );
    surface.mBase = max( base.rgb, 0.0 );
    surface.mEmission = max( material.mEmission.rgb * SrgbToLinear( GetMaterialMap( surface.mMaterial, material.mMaps.z, MaterialMapEmissive, material.mUVSets.z, uv, uvDx, uvDy ).rgb ), 0.0 );
    surface.mMetallic = saturate( material.mValues.x * mr.b );
    surface.mRoughness = clamp( material.mValues.y * mr.g, 0.0, 1.0 );
    surface.mF90 = 1.0;
    surface.mSpecularStrength = 1.0;
    surface.mDielectricF0 = float3( 0.04 );
    surface.mHasCustomSpecular = material.mSpecularOptions.x != 0 && material.mExtra.w == 0.0 &&
        ( surface.mModel == MATERIAL_PBR || surface.mModel == MATERIAL_CLEAR_COAT || surface.mModel == MATERIAL_DIELECTRIC );
    if ( surface.mHasCustomSpecular ) {
        // KHR_materials_specular: preserve independent UVs and explicit mip
        // footprints; only colour RGB is decoded from sRGB.
        int4 info = material.mSpecularTextureInfo;
        surface.mSpecularStrength = material.mSpecularColorStrength.a * GetMaterialMap( surface.mMaterial, info.x, MaterialMapSpecularStrength, info.z, uv, uvDx, uvDy ).a;
        float3 color = material.mSpecularColorStrength.rgb * GetSpecularLinearColor( GetMaterialMap( surface.mMaterial, info.y, MaterialMapSpecularColor, info.w, uv, uvDx, uvDy ).rgb );
        if ( surface.mModel == MATERIAL_DIELECTRIC ) {
            float ratio = ( surface.mIOR - 1.0 ) / ( surface.mIOR + 1.0 );
            surface.mDielectricF0 = float3( ratio * ratio );
        }
        surface.mDielectricF0 = GetSpecularInterfaceF0( surface.mDielectricF0, color );
        surface.mF90 = lerp( surface.mSpecularStrength, 1.0, surface.mMetallic );
    }
    surface.mF0 = lerp( surface.mDielectricF0 * surface.mSpecularStrength, surface.mBase, surface.mMetallic );
    if ( material.mExtra.w > 0.0 ) {
        surface.mF0 = material.mSpecular.rgb * SrgbToLinear( mr.rgb );
        surface.mRoughness = clamp( 1.0 - ( 1.0 - material.mValues.y ) * mr.a, kMinPerceptualRoughness, 1.0 );
    }
    // KHR_materials_iridescence shares raster's linear channels and independent
    // texture transforms. Ray-cone gradients choose the thickness/factor mips.
    if ( material.mIridescence.x > 0.0 && material.mExtra.w == 0.0 &&
         ( surface.mModel == MATERIAL_PBR || surface.mModel == MATERIAL_CLEAR_COAT || surface.mModel == MATERIAL_DIELECTRIC ) ) {
        int4 info = material.mIridescenceTextureInfo;
        float factorSample = GetMaterialMap( surface.mMaterial, info.x, MaterialMapIridescence, info.z, uv, uvDx, uvDy ).r;
        float thicknessSample = GetMaterialMap( surface.mMaterial, info.y, MaterialMapIridescenceThickness, info.w, uv, uvDx, uvDy ).g;
        surface.mIridescence = GetIridescenceParameters( material.mIridescence, factorSample, thicknessSample );
        if ( surface.mIridescence.x > 0.0 && surface.mModel == MATERIAL_DIELECTRIC && !surface.mHasCustomSpecular ) {
            // Physical dielectric materials use their authored substrate IOR;
            // the standard metallic/roughness substrate retains its default F0.
            float ratio = ( surface.mIOR - 1.0 ) / ( surface.mIOR + 1.0 );
            surface.mDielectricF0 = float3( ratio * ratio );
        }
    }

    if ( ( graph.mMask & GraphMetallic ) != 0 ) {
        surface.mMetallic = saturate( graph.mSurface.x );
    }
    if ( ( graph.mMask & GraphRoughness ) != 0 ) {
        surface.mRoughness = clamp( graph.mSurface.y, kMinPerceptualRoughness, 1 );
    }
    if ( ( graph.mMask & ( GraphEmissionColor | GraphEmissionStrength ) ) != 0 ) {
        surface.mEmission = max( graph.mEmission.rgb * graph.mSurface.z, 0 );
        if ( ( graphBinding.mConnectedMask & GraphEmissionColor ) == 0 ) {
            surface.mEmission *= SrgbToLinear( GetMaterialMap( surface.mMaterial, material.mMaps.z, MaterialMapEmissive, material.mUVSets.z, uv, uvDx, uvDy ).rgb );
        }
    }
    surface.mF0 = lerp( surface.mDielectricF0 * surface.mSpecularStrength, surface.mBase, surface.mMetallic );

    // KHR_materials_sheen. Ray stages use the same selected visibility model
    // and directional-albedo table as raster, with explicit texture gradients.
    surface.mSheenColor = material.mSheenColorRoughness.rgb;
    surface.mSheenRoughness = material.mSheenColorRoughness.a;
    surface.mUseSimplerVisibilityTerm = material.mSheenOptions.x != 0;
    if ( any( surface.mSheenColor > 0.0 ) ) {
        int4 sheenInfo = material.mSheenTextureInfo;
        surface.mSheenColor *= GetSheenLinearColor( GetMaterialMap( surface.mMaterial, sheenInfo.x, MaterialMapSheenColor, sheenInfo.z, uv, uvDx, uvDy ).rgb );
        surface.mSheenRoughness *= GetMaterialMap( surface.mMaterial, sheenInfo.y, MaterialMapSheenRoughness, sheenInfo.w, uv, uvDx, uvDy ).a;
        surface.mSheenAlbedo = GetSheenDirectionalAlbedo( GetMaterialTexture( Parameters.mSheenAlbedoLut ),
            saturate( abs( dot( surface.mNormal, toEye ) ) ), surface.mSheenRoughness, surface.mUseSimplerVisibilityTerm );
    }

    if ( surface.mModel == MATERIAL_CONDUCTOR ) {
        surface.mMetallic = 1.0;
    }
    if ( surface.mModel == MATERIAL_UNLIT ) {
        surface.mEmission += surface.mBase;
        surface.mIsEmissionOnly = true;
    }
    return surface;
}

// Offsets a new ray's origin along the geometric normal, to the side the ray
// leaves through, by the position's error bound (PBRT OffsetRayOrigin), so it
// cannot re-hit its own triangle. The shading normal is unaffected.
float3 GetOffsetRayOrigin( Surface surface, float3 direction ) {
    return OffsetRayOrigin( surface.mPosition, surface.mPositionError, surface.mGeometricNormal, direction );
}

// Closest usable hit along a ray: candidate hits are filtered by alpha coverage
// (stochastic or deterministic) and, on request, translucent surfaces are skipped.
bool IntersectSurface( float3 origin, float3 direction, float maximum, inout uint random, out Surface surface, out Hit hit,
    bool shouldSkipTranslucentSurfaces = false, bool isVisibilityQuery = false, bool useDeterministicAlphaCoverage = false ) {
    RayDesc ray = { origin, 0.0, direction, maximum };
    surface = ( Surface )0;
    hit = ( Hit )0;

    // Engine adapter: retry nearest hits to implement glTF sidedness and coverage
    // on opaque BLASes. Advancing one representable t avoids skipping thin layers.
    static const uint kMaxAlphaCoverageLayers = 128u;
    for ( uint layer = 0; layer < kMaxAlphaCoverageLayers; ++layer ) {
        hit.mDistance = RAY_MISS_DISTANCE;
        TraceRay( LoadRayScene( Parameters.mSceneIndex ), RAY_FLAG_NONE, RAY_ALL_INSTANCES, kSurfaceHitGroupOffset, kGeometryHitGroupStride, kSurfaceMissShaderIndex, ray, hit );
        if ( hit.mDistance < 0.0 ) {
            return false;
        }

        surface = EvaluateSurface( hit.mInstance, hit.mTriangle, hit.mBarycentrics, isVisibilityQuery, -direction );
        surface.mPosition = hit.mPosition;
        surface.mPositionError = hit.mPositionError;
        surface.mGeometricNormal = hit.mGeometricNormal;
        bool isBackFace = dot( surface.mGeometricNormal, direction ) > 0.0;
        surface.mIsFrontFace = !isBackFace;
        bool isTranslucentSurface = surface.mAlphaMode == kAlphaModeBlend && surface.mAlpha < 1.0 - kAlphaOpaqueTolerance;
        bool shouldRejectIntersection = ( !surface.mIsDoubleSided && !surface.mIsAreaLight && isBackFace ) || ( shouldSkipTranslucentSurfaces && isTranslucentSurface ) ||
                      ( surface.mAlphaMode == kAlphaModeMask && surface.mAlpha < surface.mCutoff ) ||
                      ( isTranslucentSurface && ( useDeterministicAlphaCoverage ? surface.mAlpha < kDeterministicAlphaThreshold : SamplePCG1D( random ) >= surface.mAlpha ) );
        if ( !shouldRejectIntersection ) {
            // PBRT DiffuseAreaLight::L: the unlit back remains an opaque surface.
            // https://pbr-book.org/4ed/Light_Sources/Area_Lights
            if ( surface.mIsAreaLight && !surface.mIsEmissionTwoSided && isBackFace ) {
                surface.mEmission = float3( 0.0 );
            }

            if ( dot( surface.mNormal, surface.mGeometricNormal ) < 0.0 ) {
                surface.mNormal = -surface.mNormal;
            }
            if ( isBackFace ) {
                surface.mNormal = -surface.mNormal;
                surface.mGeometricNormal = -surface.mGeometricNormal;
            }
            return true;
        }

        ray.TMin = NextFloat( hit.mDistance, true );
        if ( ray.TMin >= maximum ) {
            return false;
        }
    }
    return false;
}

// Check whether a finite surface connection is unobstructed. The endpoints and origin offset
// use the same geometry convention as transport continuation.
bool IsDirectionVisible( Surface surface, float3 direction, float maximum, inout uint random ) {
    Surface blocker;
    Hit hit;
    return !IntersectSurface( GetOffsetRayOrigin( surface, direction ), direction, maximum, random, blocker, hit, false, true );
}

bool IsSurfaceConnectionVisible( Surface surface, float3 target, inout uint random ) {
    float3 origin = GetOffsetRayOrigin( surface, target - surface.mPosition );
    float3 delta = target - origin;
    float distance = length( delta );
    if ( distance <= 0.0 ) {
        return false;
    }

    Surface blocker;
    Hit hit;
    return !IntersectSurface( origin, delta / distance, NextFloat( distance, false ), random, blocker, hit, false, true );
}

bool IsSurfaceConnectionVisible( Surface surface, Surface light, inout uint random ) {
    // PBRT's SpawnRayTo offsets both ends before constructing a connection ray.
    // https://pbr-book.org/4ed/Shapes/Managing_Rounding_Error
    return IsSurfaceConnectionVisible( surface, GetOffsetRayOrigin( light, surface.mPosition - light.mPosition ), random );
}
