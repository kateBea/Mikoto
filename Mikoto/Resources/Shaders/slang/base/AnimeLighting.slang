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

// The scene's light on a drawn character ( base/AnimeShading.slang ), with the lights, shadow maps and sky of the physical
// surfaces. base/PbrShading.slang includes this where its helpers are known.
//
// The sun decides the edge. Its shade keeps the sun's light and only changes color, so the light is looked up twice: at
// the surface for the edge, and beyond the character for whether the sun reaches this place at all. A character in a
// building's shadow or a dark room is lit by what is there, and never glows. Lamps add their light with a soft edge, and the sky
// or traced light comes in from everywhere at once.

#pragma once

#include "AnimeShading.slang"

// https://github.com/NoiRC256/URPSimpleGenshinShaders/tree/master

/** How the hair of a character shades its face. */
interface IFaceShade {
    /** 0 where hair keeps the light away. */
    float GetHairLight( PbrPixel pixel, float3 toLight );
    /** How far before the face its shadow is looked up. */
    float GetReach();
};

/** Without the finished picture's neighbors: from the shadow map, near enough to the face to find the hair before it. */
struct NearShadowMap : IFaceShade {
    float GetHairLight( PbrPixel pixel, float3 toLight ) {
        return 1.0;
    }

    float GetReach() {
        return 0.03;
    }
};

float3 GetDirectionToLight( LightInfo light, float3 world ) {
    return normalize( light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL ? -light.mDirection.xyz : light.mPosition.xyz - world );
}

/** A light's visibility at a point moved toward it, where a surface no longer shades itself. */
float GetMovedShadow( LightInfo light, PbrPixel pixel, float3 toLight, float reach ) {
    PbrShadowMaps maps;
    ShadowMetadata record;
    return FindShadowRecord( maps, light, parameters.mShadowRecordCount, record )
        ? SampleShadow( maps, light, record, pixel.mWorldPosition + toLight * reach, toLight, -pixel.mViewPosition.z ) : 1.0;
}

float GetAnimeShadow( LightInfo light, CameraInfo camera, PbrPixel pixel, PbrSurfacePoint point, float3 toLight, float faceReach ) {
    if ( point.mAnime.mPart == AnimePartFace ) {
        return GetMovedShadow( light, pixel, toLight, faceReach );
    }

    if ( IsAnimeAlwaysLit( point.mAnime.mPart ) ) {
        return GetMovedShadow( light, pixel, toLight, kAnimeFaceReach );
    }

    return LightShadow( light, camera.mHairShadow, pixel.mWorldPosition, point.mReceiverNormal, -pixel.mViewPosition.z, pixel.mScreenPosition.xyz );
}

/** What a lamp sends to a point, whichever way the surface faces, and the way there. */
float3 GetLampIlluminance( LightInfo light, float3 world, float3 view, inout float3 toLight ) {
    float3 color = light.mDiffuse.xyz * light.mIntensity;
    if ( light.mActiveLightType != LIGHT_TYPE_AREA ) {
        return color * GetPunctualAttenuation( light, light.mPosition.xyz - world );
    }

    AreaSurfaceLighting area = EvaluateAreaLight( light, world, toLight, view, float3( 0.0 ), float3( 0.0 ), float3( 1.0 ), 1.0 );
    toLight = area.mDirection;
    return color * area.mWeight;
}

/** The light around: the sky's from above and below alike, or what the probes hold. */
float3 GetAnimeAmbient( PbrPixel pixel, CameraInfo camera ) {
    if ( ( parameters.mPrefilterMipLevelsAndSkybox & kPbrEnvironmentLightingBit ) == 0u ) {
        return float3( 0.0 );
    }

    SamplerState sampler = samplers[parameters.mSamplerCubeID];
    TextureCube irradiance = texturesCube[parameters.mIrradianceCubeRtID];
    float3 up = float3( 0.0, 1.0, 0.0 );
    float3 sky = 0.5 * ( irradiance.SampleLevel( sampler, up, 0 ).rgb + irradiance.SampleLevel( sampler, -up, 0 ).rgb ) * parameters.mScaleIblAmbient;
    return GetAmbientLight( camera.mAmbientLight, pixel.mWorldPosition, float3( 0.0 ), sky );
}

/** The light a point of a drawn character sends to the camera. */
float3 LightAnimeSurface<TShade : IFaceShade>( PbrPixel pixel, CameraInfo camera, PbrSurfacePoint point, TShade shade ) {
    static const float kPi = 3.14159265;
    AnimePoint anime = point.mAnime;
    float3 albedo = point.mOpenPbr.mBaseColor * point.mOpenPbr.mBaseWeight;
    float3 world = pixel.mWorldPosition;
    float3 view = normalize( camera.mViewPosition.xyz - world );
    bool waterRefraction = ( parameters.mPrefilterMipLevelsAndSkybox & kPbrWaterRefractionPass ) != 0;
    bool isTraced = !waterRefraction && parameters.mRayIndirect != kInvalidTextureIndex && ( parameters.mPrefilterMipLevelsAndSkybox & kPbrRayDiffuseBit ) != 0;

    // Traced light has met the surface's color already ( RenderHybridFrame ).
    float3 color = isTraced ? textures2D[parameters.mRayIndirect].Load( int3( int2( pixel.mScreenPosition.xy ), 0 ) ).rgb
                            : albedo * GetAnimeAmbient( pixel, camera ) * point.mOcclusion;

    LightIterator lights = waterRefraction ? GetAllLights( camera ) : GetLights( camera, pixel.mViewPosition, pixel.mScreenPosition );
    LightInfo light;

    while ( GetNextLight( lights, world, light ) ) {
        light = PrepareSurfaceLight( light, world, camera );
        float3 toLight = GetDirectionToLight( light, world );
        float3 reflected = float3( 0.0 );

        if ( light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL ) {
            float3 sun = light.mDiffuse.xyz * light.mIntensity * GetMovedShadow( light, pixel, toLight, kAnimeBodyReach );
            if ( all( sun <= 0.0 ) ) {
                continue;
            }

            float visibility = GetAnimeShadow( light, camera, pixel, point, toLight, shade.GetReach() );
            if ( anime.mPart == AnimePartFace ) {
                visibility *= shade.GetHairLight( pixel, toLight );
            }

            float lit = GetAnimeSunlit( anime, point.mNormal, toLight, visibility );
            float3 body = GetAnimeColor( anime, albedo, lit ) + GetAnimeHighlight( anime, albedo, point.mNormal, view, toLight ) * lit;
            reflected = body * sun;
        }
        else {
            float3 illuminance = GetLampIlluminance( light, world, view, toLight );
            if ( all( illuminance <= 0.0 ) ) {
                continue;
            }

            float lit = GetAnimeLamplit( anime, point.mNormal, toLight, GetAnimeShadow( light, camera, pixel, point, toLight, shade.GetReach() ) );
            float3 body = albedo + GetAnimeHighlight( anime, albedo, point.mNormal, view, toLight );
            reflected = body * illuminance * lit;
        }

        if ( any( reflected > 0.0 ) ) {
            color += reflected / kPi * EvaluateLightTransmittance( light, world, camera );
        }
    }

    color = lerp( color, albedo * GetUnlitLight( camera ), anime.mOwnLight ) * anime.mBrightness;
    return FinishLitColor( pixel, camera, color + point.mEmission );
}
