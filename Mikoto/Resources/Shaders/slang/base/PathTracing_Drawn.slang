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

// The looks that aren't physical along a path: anime ( base/AnimeShading.slang ), toon and cell
// ( base/SurfaceShading_Helpers.slang ).
//
// A path averages many samples, and the average of a crisp step over noisy light is a wrong, soft edge. But the
// edge hangs on nothing noisy: only on the angle to the sun and on one ray to the sun's center. So where a path
// shows such a surface, every sun is lit exactly, in each sample alike, and the look's own function gives its
// color. What other lamps, the sky and other things send is sampled as always, without a step.
//
// The look belongs to the eye: it shows where the camera's ray arrives, straight or by way of mirrors and clear
// glass. For every other bounce the surface is an ordinary one, and its color lights the room.
//
//   suns       L += beta * reflection( n, v, l, own shade ) * E_sun * T
//   anime      the rest comes in flat, alike from every side:  f = albedo / 4 pi,  p = 1 / 4 pi
//   toon, cell the rest is that of a diffuse surface:          f = albedo / pi,    p = cos / pi
//
// Rays from a drawn character pass her own body, up to kAnimeBodyReach. Toward the sun they remember whether it
// was in the way: that is her own shade, which only changes the color, while a wall takes the sun away.

#pragma once

#include "AnimeShading.slang"
#include "Geometry_Helpers.slang"
#include "SurfaceShading_Helpers.slang"

struct DrawnLook {
    bool mIsActive; // the path's vertex shows its look
    bool mIsAtSun;  // the next light is a sun, mSun
    uint mSun;
    uint mModel;
    float3 mAlbedo;
    float3 mInterface;// toon and cell: the reflectance of their highlight
    float mRoughness;
    float4 mStylized;
    AnimePoint mAnime;
};

// Set where the path is, as gPathGuide is: the scattering functions keep one place where they are called.
static DrawnLook gLook = {};
static float gDrawnReach = 0.0;    // rays pass drawn characters this near to where they start
static bool gIsSelfShaded = false; // one that was passed keeps the light away
static float gHairDistance = 0.0;  // above 0, rays pass drawn hair until a little behind this distance

// Nearer than this, a mesh only meets its own neighboring triangles.
static const float kDrawnContact = 0.015;

// A bounce as narrow as this, in density over the solid angle, shows what it meets as a mirror does.
static const float kMirrorDensity = 4.0;

bool IsDrawnModel( uint model ) {
    return model == SurfaceModelAnime || SurfaceStylized( model );
}

bool IsAnimeLook() {
    return gLook.mModel == SurfaceModelAnime;
}

/** Whether what comes after a bounce of this density is seen as in a mirror. A density of 0 is a mirror's. */
bool IsSeenThrough( float density ) {
    return density == 0.0 || density > kMirrorDensity;
}

uint GetDrawnPart( Surface surface ) {
    return uint( LoadMaterialAnime( LoadRayMaterial( surface.mMaterial ) ).mLight.w );
}

/** How much a surface shows through the character's own hair. */
float GetStrengthThroughHair( Surface surface ) {
    return surface.mModel == SurfaceModelAnime ? LoadMaterialAnime( LoadRayMaterial( surface.mMaterial ) ).mExtra.y : 0.0;
}

/** Whether a ray goes on past an anime surface it met, and what that says about the light. */
bool PassesDrawnSurface( Surface surface, float distance ) {
    if ( gHairDistance > 0.0 ) {
        return distance < gHairDistance + kAnimeHairGap && GetDrawnPart( surface ) == AnimePartHair;
    }

    if ( distance >= gDrawnReach ) {
        return false;
    }

    // Brow and nose draw no shade on a face, but hair does.
    uint part = GetDrawnPart( surface );
    bool isOwnFace = gLook.mAnime.mPart == AnimePartFace && part != AnimePartHair && distance < kAnimeFaceReach;
    gIsSelfShaded = gIsSelfShaded || ( distance > kDrawnContact && !isOwnFace && !IsAnimeAlwaysLit( part ) );
    return true;
}

/** Light maps and the head, for the point a ray met. */
AnimePoint EvaluateRayAnimePoint( MaterialParameters material, Surface surface, Hit hit, float3 toEye ) {
    MaterialAnime settings = LoadMaterialAnime( material );
    bool isFace = uint( settings.mLight.w ) == AnimePartFace;
    int lightMap = GetMaterialTexture( material, MaterialMapLightMap );
    int faceMap = isFace ? GetMaterialTexture( material, MaterialMapFaceShadow ) : INVALID_TEXTURE_INDEX;
    InstanceRecord placement = LoadInstanceRecord( hit.mInstance );
    float4 lanes = kAnimeNoLightMap;
    float2 faceShadow = float2( -1.0 );

    if ( lightMap >= 0 || faceMap >= 0 ) {
        float3x4 objectToWorld = GetObjectToWorld( placement );
        float3x4 worldToObject = GetWorldToObject( placement );
        uint3 indices = LoadInstanceTriangle( placement, hit.mTriangle );
        VertexRecord a = TransformVertex( LoadInstanceVertex( placement, indices.x ), objectToWorld, worldToObject );
        VertexRecord b = TransformVertex( LoadInstanceVertex( placement, indices.y ), objectToWorld, worldToObject );
        VertexRecord c = TransformVertex( LoadInstanceVertex( placement, indices.z ), objectToWorld, worldToObject );
        float3 edge1 = b.mPosition.xyz - a.mPosition.xyz;
        float3 edge2 = c.mPosition.xyz - a.mPosition.xyz;
        float4 uvA = a.mUV * material.mUvTransform.xyxy + material.mUvTransform.zwzw;
        float4 uvEdge1 = ( b.mUV - a.mUV ) * material.mUvTransform.xyxy;
        float4 uvEdge2 = ( c.mUV - a.mUV ) * material.mUvTransform.xyxy;
        float3 worldDx;
        float3 worldDy;
        RayMaterialTextures textures;
        textures.mMaterial = material;
        textures.mUv = uvA + uvEdge1 * hit.mBarycentrics.x + uvEdge2 * hit.mBarycentrics.y;

        // The winding decides only the sign, which the footprint doesn't need.
        GetWorldFootprint( surface.mPosition, surface.mGeometricNormal, toEye, worldDx, worldDy );
        GetUvFootprint( edge1, edge2, normalize( cross( edge1, edge2 ) ), uvEdge1, uvEdge2, worldDx, worldDy, textures.mUvDx, textures.mUvDy );

        lanes = lightMap >= 0 ? textures.Sample( MaterialMapLightMap, lightMap ) : lanes;

        if ( faceMap >= 0 ) {
            TextureTransformRows transform = LoadMaterialTextureTransform( material, MaterialMapFaceShadow );
            uint set = GetMaterialUvSet( material, MaterialMapFaceShadow );
            float2 uv = GetTextureTransformUV( transform, GetMaterialTexCoord( textures.mUv, set ) );
            float2 dx = GetTextureTransformGradient( transform, GetMaterialTexCoord( textures.mUvDx, set ) );
            float2 dy = GetTextureTransformGradient( transform, GetMaterialTexCoord( textures.mUvDy, set ) );
            faceShadow = GetAnimeFaceMap( settings, SampleMaterialTexture( faceMap, uv, dx, dy ), SampleMaterialTexture( faceMap, float2( 1.0 - uv.x, uv.y ), dx, dy ) );
        }
    }

    AnimePoint point = MakeAnimePoint( settings, surface.mOpenPbr.mBaseColor, lanes );
    point.mBall = surface.mNormal;

    // The raster scene knows the head: a mesh's instance names its place there ( RayTracingModule::DescribeMesh ).
    if ( isFace && !IsSurfaceInstance( placement ) && placement.mSurface != 0 ) {
        AnimeHead head = LoadAnimeHead( LoadGeometryScene( Parameters.mGeometry ), placement.mSurface - 1 );
        point.mBall = GetAnimeBall( head, surface.mPosition );
        point.mForward = head.mForward;
        point.mUp = head.mUp;
        point.mFaceMap = faceShadow;
    }

    return point;
}

/** Takes the look of the surface the path is at. Until EndDrawnLook its light is lit and scattered by it. */
void BeginDrawnLook( Surface surface, Hit hit, float3 view ) {
    MaterialParameters material = LoadRayMaterial( surface.mMaterial );
    OpenPbrPoint p = surface.mOpenPbr;
    gLook = ( DrawnLook )0;
    gLook.mIsActive = true;
    gLook.mModel = surface.mModel;
    gLook.mAlbedo = p.mBaseColor * p.mBaseWeight;

    if ( IsAnimeLook() ) {
        gLook.mAnime = EvaluateRayAnimePoint( material, surface, hit, view );
        return;
    }

    // As EvaluateLobeColors in base/PbrShading.slang.
    float ior = ( p.mSpecularIor - 1.0 ) / ( p.mSpecularIor + 1.0 );
    gLook.mInterface = lerp( float3( ior * ior ) * p.mSpecularWeight, gLook.mAlbedo, p.mMetalness ) * p.mSpecularColor;
    gLook.mAlbedo *= ( 1.0 - p.mMetalness ) * ( 1.0 - p.mTransmissionWeight );
    gLook.mRoughness = p.mSpecularRoughness;
    gLook.mStylized = LoadMaterialRaster( material ).mStylized;
}

void EndDrawnLook() {
    gLook.mIsActive = false;
}

/** What rays that leave the look's surface pass. */
float GetDrawnReach() {
    return gLook.mIsActive && IsAnimeLook() ? kAnimeBodyReach : 0.0;
}

/** What a sun's or lamp's illuminance becomes on the way to the eye. */
float3 GetDrawnReflection( float3 normal, float3 view, float3 toLight, bool isSun ) {
    if ( !IsAnimeLook() ) {
        return StylizedDirect( gLook.mAlbedo, gLook.mInterface, gLook.mRoughness, normal, view, toLight, gLook.mModel, gLook.mStylized );
    }

    float visibility = gIsSelfShaded ? 0.0 : 1.0;
    float3 highlight = GetAnimeHighlight( gLook.mAnime, gLook.mAlbedo, normal, view, toLight );

    if ( isSun ) {
        float lit = GetAnimeSunlit( gLook.mAnime, normal, toLight, visibility );
        return ( GetAnimeColor( gLook.mAnime, gLook.mAlbedo, lit ) + highlight * lit ) * INV_PI;
    }

    return ( gLook.mAlbedo + highlight ) * GetAnimeLamplit( gLook.mAnime, normal, toLight, visibility ) * INV_PI;
}

/** f and p of the look for light that is sampled. */
SampledSpectrum EvaluateDrawnScattering( Surface surface, float3 view, float3 light, SampledWavelengths lambda, out float pdf ) {
    if ( IsAnimeLook() ) {
        pdf = INV_FOUR_PI;
        return lambda.Albedo( gLook.mAlbedo ) * INV_FOUR_PI;
    }

    pdf = 0.0;
    if ( dot( surface.mNormal, light ) <= 0.0 || !IsGeometrySideConsistent( surface, view, light ) ) {
        return SampledSpectrum( 0.0 );
    }

    pdf = dot( surface.mNormal, light ) * INV_PI;
    return lambda.Albedo( gLook.mAlbedo ) * INV_PI;
}

BSDFSample SampleDrawnScattering( Surface surface, float3 view, float2 u, SampledWavelengths lambda ) {
    BSDFSample result = ( BSDFSample )0;
    result.mEta = 1.0;

    if ( IsAnimeLook() ) {
        float height = 1.0 - 2.0 * u.x;
        float side = sqrt( max( 1.0 - height * height, 0.0 ) );
        result.mDirection = float3( side * cos( kTwoPi * u.y ), height, side * sin( kTwoPi * u.y ) );
    }
    else {
        result.mDirection = ToWorld( SampleCosineHemisphere( u ), surface.mNormal );
    }

    result.mValue = EvaluateDrawnScattering( surface, view, result.mDirection, lambda, result.mPDF );
    return result;
}

/** A lens shows a picture that seems to lie behind it, as EvaluateLensPicture in base/PbrShading.slang does. */
void ApplyRayLens( inout OpenPbrPoint p, MaterialParameters material, RayMaterialTextures textures, float3 edge1, float3 edge2, float4 uvEdge1, float4 uvEdge2,
    float3 normal, float3 toEye ) {
    MaterialAnime settings = LoadMaterialAnime( material );
    int texture = GetMaterialTexture( material, MaterialMapEmission );
    float3 tangent;
    float3 bitangent;

    if ( uint( settings.mLight.w ) != AnimePartLens ) {
        return;
    }

    if ( dot( toEye, toEye ) > 0.0 && HeightTangents( edge1, edge2, uvEdge1.xy, uvEdge2.xy, tangent, bitangent ) ) {
        float3 eye = normalize( toEye );
        float facing = max( abs( dot( eye, normal ) ), kAnimeLeastLensFacing );
        float2 shift = float2( dot( eye, normalize( tangent ) ), dot( eye, normalize( bitangent ) ) ) * settings.mExtra.z / facing;
        textures.mUv -= shift.xyxy;
    }

    float3 picture = texture >= 0 ? GetMaterialMapColor( material, MaterialMapEmission, textures.Sample( MaterialMapEmission, texture ).rgb ) * settings.mExtra.w : float3( 0.0 );
    float opacity = saturate( max( p.mOpacity, max( picture.r, max( picture.g, picture.b ) ) ) );
    p.mBaseColor = ( p.mBaseColor * p.mOpacity + picture ) / max( opacity, 1e-3 );
    p.mOpacity = opacity;
    p.mEmission = float3( 0.0 );
}
