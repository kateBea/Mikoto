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

// How a drawn character takes light ( material::AnimeSettings ): the texture is the color in the light, and one narrow
// edge divides it from the shade, which gets a tint instead of turning grey:
//
//   color = texture * lerp( tint, 1, lit ),   lit = step( edge, ( 1 + n.l ) / 2 ) * step( 1 / 2, shadow )
//
// Everything here works on colors and directions alone, so every renderer shows the same.

#pragma once

#include "MaterialParameters.slang"
#include "SurfaceGuides.slang"

// material::AnimePart
static const uint AnimePartFace = 0;
static const uint AnimePartSkin = 1;
static const uint AnimePartHair = 2;
static const uint AnimePartCloth = 3;
static const uint AnimePartEyes = 4;
static const uint AnimePartLens = 5;

// Flags in MaterialAnime::mSkin ( MeshMaterialInfo.cc ).
static const uint AnimeFlagFindsSkin = 1;
static const uint AnimeFlagFaceMapHasBothSides = 2;

// What the anime look needs to know about a point.
struct AnimePoint {
    uint mPart;
    float3 mTint; // of the shade
    float mSkin;  // how much of it is skin, which gets a reddish line between light and shade
    float mEdge;
    float mSoftness;
    float mHighlight;
    float mHighlightSize;
    float mOwnLight;
    float mBrightness;

    // A face: the normal of a ball around the head, where the head looks and its up.
    float3 mBall;
    float3 mForward;
    float3 mUp;
    float2 mFaceMap;// the face shadow map for light from the left and from the right; below 0 without one
};

// Where the head of a character is and looks.
struct AnimeHead {
    float3 mCenter;
    float3 mForward;
    float3 mUp;
    float mRadius;
};

// A shadow map's soft border turns into the edge between these.
static const float kAnimeShadowStart = 0.35;
static const float kAnimeShadowEnd = 0.65;

// A head is flatter than a ball for light from above, and that light counts less, so that nose and brow draw no shade.
static const float kAnimeFaceFlatness = 0.3;
static const float kAnimeFaceLightRise = 0.25;
static const float kAnimeFaceDepth = 0.2;// the ball's center behind the face's, of its radius

// The line where light turns to shade on skin.
static const float3 kAnimeSkinLine = float3( 1.0, 0.62, 0.52 );
static const float kAnimeSkinLineStrength = 0.6;

// Lamps are nearer and many, so their edges are softer than the sun's.
static const float kAnimeLampSoftness = 0.15;

static const float4 kAnimeNoLightMap = float4( 1.0, 0.5, 1.0, 0.0 );

// Metres toward the light: past the character's own body, and past brow and nose.
static const float kAnimeBodyReach = 1.2;
static const float kAnimeFaceReach = 0.12;

// From the hair to the face behind it: less than to the face through the back of the head.
static const float kAnimeHairGap = 0.12;

// Seen from the side, a lens would shift its picture without end.
static const float kAnimeLeastLensFacing = 0.2;

static const float kAnimeLargestHighlight = 0.3;// of n.h
static const float kAnimeHighlightEdge = 0.01;

// Skin in a texture that holds clothes too: more red than green, more green than blue, neither dark nor vivid.
static const float kSkinRedOverGreen = 1.12;
static const float kSkinGreenOverBlue = 0.98;
static const float kSkinLeastRed = 0.45;
static const float kSkinLeastGrey = 0.35;
static const float kSkinTolerance = 0.05;

bool IsAnimeAlwaysLit( uint part ) {
    return part == AnimePartEyes || part == AnimePartLens;
}

bool HasAnimeFlag( MaterialAnime settings, uint flag ) {
    return ( uint( settings.mSkin.w ) & flag ) != 0;
}

/**
 * The face shadow map for light from the left and from the right.
 * @param here What it holds at the point.
 * @param across What it holds at the same height on the other side of the texture.
 */
float2 GetAnimeFaceMap( MaterialAnime settings, float4 here, float4 across ) {
    return HasAnimeFlag( settings, AnimeFlagFaceMapHasBothSides ) ? here.rg : float2( here.r, across.r );
}

/** How much a texture's color looks like skin. */
float FindAnimeSkin( float3 color ) {
    float least = min( color.r, min( color.g, color.b ) );
    float most = max( color.r, max( color.g, max( color.b, 1e-4 ) ) );
    float4 margins = float4( color.r - color.g * kSkinRedOverGreen, color.g - color.b * kSkinGreenOverBlue, color.r - kSkinLeastRed, least / most - kSkinLeastGrey );
    float4 shares = saturate( margins / kSkinTolerance );
    return shares.x * shares.y * shares.z * shares.w;
}

/** The normal of a ball around the head at @p position. */
float3 GetAnimeBall( AnimeHead head, float3 position ) {
    float3 outward = position - ( head.mCenter - head.mForward * head.mRadius * kAnimeFaceDepth );
    return normalize( outward - head.mUp * dot( outward, head.mUp ) * ( 1.0 - kAnimeFaceFlatness ) );
}

/** A light's direction without what comes along the head's up, but for a share of it. */
float3 LevelAnimeLight( AnimePoint point, float3 toLight, float rise ) {
    float3 level = toLight - point.mUp * dot( toLight, point.mUp ) * ( 1.0 - rise );
    float size = dot( level, level );
    return size > 1e-6 ? level * rsqrt( size ) : point.mForward;
}

/** How far a point faces the light, before any shadow: 0 in the shade, 1 in the light. */
float GetAnimeFacing( AnimePoint point, float3 normal, float3 toLight, float softness ) {
    if ( IsAnimeAlwaysLit( point.mPart ) ) {
        return 1.0;
    }

    if ( point.mPart == AnimePartFace && point.mFaceMap.x >= 0.0 ) {
        float3 level = LevelAnimeLight( point, toLight, 0.0 );
        bool isLeft = dot( cross( point.mUp, point.mForward ), level ) >= 0.0;
        // A map of 0 stays dark and one of 1 lit, for a light right before or behind the face too.
        float angle = lerp( softness, 1.0 - softness, ( 1.0 - dot( point.mForward, level ) ) * 0.5 );
        return smoothstep( angle - softness, angle + softness, isLeft ? point.mFaceMap.x : point.mFaceMap.y );
    }

    float facing = point.mPart == AnimePartFace ? dot( point.mBall, LevelAnimeLight( point, toLight, kAnimeFaceLightRise ) ) : dot( normal, toLight );
    return smoothstep( point.mEdge - softness, point.mEdge + softness, facing * 0.5 + 0.5 );
}

/** In the sun's light or in the shade: 1 or 0, with a narrow edge. */
float GetAnimeSunlit( AnimePoint point, float3 normal, float3 toLight, float visibility ) {
    float facing = GetAnimeFacing( point, normal, toLight, max( point.mSoftness, 1e-4 ) );
    return IsAnimeAlwaysLit( point.mPart ) ? facing : facing * smoothstep( kAnimeShadowStart, kAnimeShadowEnd, visibility );
}

/** A lamp's share, which leaves the shade to the light around. */
float GetAnimeLamplit( AnimePoint point, float3 normal, float3 toLight, float visibility ) {
    return GetAnimeFacing( point, normal, toLight, max( point.mSoftness, kAnimeLampSoftness ) ) * saturate( visibility );
}

/** The texture's color between its shade ( @p lit 0 ) and the light ( 1 ). */
float3 GetAnimeColor( AnimePoint point, float3 color, float lit ) {
    float3 body = IsAnimeAlwaysLit( point.mPart ) ? color : color * lerp( point.mTint, float3( 1.0 ), lit );
    float redness = 4.0 * lit * ( 1.0 - lit ) * kAnimeSkinLineStrength * point.mSkin;
    return lerp( body, color * kAnimeSkinLine, redness );
}

/** The highlight, a crisp spot, half white and half the texture's color. */
float3 GetAnimeHighlight( AnimePoint point, float3 color, float3 normal, float3 toView, float3 toLight ) {
    if ( point.mHighlight <= 0.0 || point.mHighlightSize <= 0.0 ) {
        return float3( 0.0 );
    }

    float3 sum = toLight + toView;
    float facing = dot( normal, sum * rsqrt( max( dot( sum, sum ), 1e-8 ) ) );
    float start = 1.0 - kAnimeLargestHighlight * point.mHighlightSize * point.mHighlightSize;
    return lerp( color, float3( 1.0 ), 0.5 ) * smoothstep( start - kAnimeHighlightEdge, start, facing ) * point.mHighlight;
}

// Darker textures can't be told from black when an outline with a color of its own is measured against them.
static const float kAnimeDarkestAlbedo = 0.03;

/** The outline guide of a pixel: what the picture is multiplied by, as a square root, and the width. */
float4 GetAnimeOutline( MaterialAnime settings, float3 color ) {
    float3 share = settings.mExtra.x != 0.0 ? settings.mOutline.rgb / max( color, kAnimeDarkestAlbedo ) : settings.mOutline.rgb;
    return float4( sqrt( saturate( share ) ), saturate( settings.mOutline.w / kContourWidthRange ) );
}

/** A part without settings of its own: the texture as it is, in the shade too. */
AnimePoint MakePlainAnimePoint( uint part ) {
    AnimePoint point = ( AnimePoint )0;
    point.mPart = part;
    point.mTint = float3( 1.0 );
    point.mEdge = 0.5;
    point.mBrightness = 1.0;
    point.mBall = float3( 0.0, 0.0, 1.0 );
    point.mForward = float3( 0.0, 0.0, 1.0 );
    point.mUp = float3( 0.0, 1.0, 0.0 );
    point.mFaceMap = float2( -1.0 );
    return point;
}

/** What the settings and the light map ( @p lightMap; kAnimeNoLightMap without one ) make of a texture's color. */
AnimePoint MakeAnimePoint( MaterialAnime settings, float3 color, float4 lightMap ) {
    AnimePoint point = MakePlainAnimePoint( uint( settings.mLight.w ) );
    float3 tint = settings.mTints[min( uint( lightMap.a * 4.0 ), 3u )].rgb;
    float found = HasAnimeFlag( settings, AnimeFlagFindsSkin ) ? FindAnimeSkin( color ) : 0.0;
    point.mTint = lerp( tint, settings.mSkin.rgb, found );
    point.mSkin = point.mPart == AnimePartFace || point.mPart == AnimePartSkin ? 1.0 : found;

    point.mEdge = settings.mTints[0].w - ( lightMap.g - 0.5 );
    point.mSoftness = settings.mTints[1].w;
    point.mHighlight = settings.mTints[2].w * lightMap.r;
    point.mHighlightSize = settings.mTints[3].w * lightMap.b;
    point.mOwnLight = settings.mLight.x;
    point.mBrightness = settings.mLight.y;
    return point;
}
