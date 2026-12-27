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

// One lookup into the shadow maps for everything that receives shadows: meshes, terrain, grass, hair,
// subsurface layers and media. Shaders bind the records and the maps in different ways, so each
// says how to reach them through IShadowMaps.

#pragma once

#include "LightInfo.slang"
#include "ShadowMap_Helpers.slang"
#include "ShadowPagesLookup.slang"

// Where a shader finds the shadow records and the maps.
interface IShadowMaps {
    ShadowMetadata LoadRecord( uint index );
    float4x4 LoadMatrix( uint index, uint face );
    Texture2D<float4> GetMap( uint texture );
}

// The filter weighs the 3x3 texels around a point with a tent this many texels wide on each side,
// so visibility changes smoothly as the point moves instead of in steps of a texel.
static const float kShadowTentRadius = 1.5;

// A cascade hands over to the next across the last tenth of its range: the blend starts at 90% of
// the way from its start to its split.
static const float kCascadeBlendStart = 0.9;
static const float kCascadeBlendWidth = 0.1;
static const float kCascadeMinBlendRange = 0.0001;

// A point light has no direction to a receiver this close.
static const float kPointShadowMinDistance = 1e-5;

// Where a face's map lies: a whole texture, or a tile of one.
struct ShadowMapPlace {
    uint mTexture;
    int2 mOrigin;
    int2 mSize;

    float Load( Texture2D<float4> map, int2 texel ) {
        return map.Load( int3( mOrigin + texel, 0 ) ).r;
    }
};

// False where the face has no map this frame.
bool FindShadowMap<TMaps : IShadowMaps>( TMaps maps, ShadowMetadata record, uint face, out ShadowMapPlace place ) {
    place = ( ShadowMapPlace )0;
    uint name = record.TextureID( face );
    if ( face >= record.mFaceCount || name == kMissingShadowTexture ) {
        return false;
    }

    if ( record.mLightType != LIGHT_TYPE_DIRECTIONAL ) {
        place.mTexture = record.mAtlas;
        place.mOrigin = int2( uint2( name, name >> kShadowTilePlaceBits ) & kShadowTilePlaceMask ) * int( kShadowTileStep );
        place.mSize = int2( 1 << int( name >> ( 2 * kShadowTilePlaceBits ) ) );
        return true;
    }

    uint width;
    uint height;
    maps.GetMap( name ).GetDimensions( width, height );
    place.mTexture = name;
    place.mSize = int2( width, height );
    return true;
}

// A receiver projected into one face of a light, and what every comparison there needs.
struct ShadowReceiver {
    int mLightType;
    float4 mPositionRange;
    float4x4 mViewProjection;

    float3 mWorld;
    float3 mNormal;// of the triangle, not of the shading
    float3 mNdc;
    float mBias;// in the map's depth

    ShadowMapPlace mPlace;
    float2 mCenter;// in texels

    bool Holds( int2 texel ) {
        return all( texel >= 0 ) && all( texel < mPlace.mSize );
    }

    // Depth at the texel's own center on the receiver's plane, less the bias. One depth for all taps would make
    // a sloping surface shadow itself. Below 0 where the plane says nothing.
    float GetDepth( int2 texel ) {
        float2 uv = ( float2( texel ) + 0.5 ) / float2( mPlace.mSize );
        float depth = mLightType == LIGHT_TYPE_DIRECTIONAL
            ? DirectionalShadowReceiverDepth( mViewProjection, uv, mNdc, mNormal )
            : LocalShadowReceiverDepth( mViewProjection, uv, mWorld, mNormal, mPositionRange );
        return depth < 0.0 || depth >= 1.0 ? -1.0 : depth - mBias;
    }

    bool IsLit( Texture2D<float4> map, int2 texel ) {
        return !Holds( texel ) || GetDepth( texel ) <= mPlace.Load( map, texel );
    }
};

// Projects a receiver into a face; false where the face doesn't cover it, which counts as lit.
bool ProjectShadowReceiver<TMaps : IShadowMaps>( TMaps maps, uint index, ShadowMetadata record, uint face, float3 world, float3 normal,
    float bias, out ShadowReceiver receiver ) {
    receiver = ( ShadowReceiver )0;
    if ( !FindShadowMap( maps, record, face, receiver.mPlace ) ) {
        return false;
    }

    receiver.mViewProjection = maps.LoadMatrix( index, face );
    float4 clip = mul( receiver.mViewProjection, float4( world, 1.0 ) );
    if ( clip.w <= 0.0 ) {
        return false;
    }

    receiver.mNdc = clip.xyz / clip.w;
    if ( receiver.mNdc.z < 0.0 || receiver.mNdc.z > 1.0 || any( abs( receiver.mNdc.xy ) > 1.0 ) ) {
        return false;
    }

    receiver.mLightType = record.mLightType;
    receiver.mPositionRange = record.mPositionRange;
    receiver.mWorld = world;
    receiver.mNormal = normal;

    // Directional bias is in meters: row 2 turns them into this cascade's depth, so contact stays
    // the same across cascades of different depth.
    receiver.mBias = record.mLightType == LIGHT_TYPE_DIRECTIONAL ? bias * length( receiver.mViewProjection[2].xyz ) : bias;
    receiver.mCenter = float2( receiver.mNdc.x * 0.5 + 0.5, 0.5 - receiver.mNdc.y * 0.5 ) * float2( receiver.mPlace.mSize );
    return true;
}

// Visibility of a projected receiver: nine comparisons, each weighed by how near its texel is.
float FilterShadow<TMaps : IShadowMaps>( TMaps maps, ShadowReceiver receiver ) {
    Texture2D<float4> map = maps.GetMap( receiver.mPlace.mTexture );
    int2 middle = int2( receiver.mCenter );
    float lit = 0.0;
    float total = 0.0;

    for ( int y = -kShadowPcfRadius; y <= kShadowPcfRadius; ++y ) {
        for ( int x = -kShadowPcfRadius; x <= kShadowPcfRadius; ++x ) {
            int2 texel = middle + int2( x, y );
            float2 distance = max( kShadowTentRadius - abs( float2( texel ) + 0.5 - receiver.mCenter ), 0.0 );
            float weight = distance.x * distance.y;
            lit += receiver.IsLit( map, texel ) ? weight : 0.0;
            total += weight;
        }
    }

    return lit / total;
}

float FilterShadowFace<TMaps : IShadowMaps>( TMaps maps, uint index, ShadowMetadata record, uint face, float3 world, float3 normal, float bias ) {
    ShadowReceiver receiver;
    return ProjectShadowReceiver( maps, index, record, face, world, normal, bias, receiver ) ? FilterShadow( maps, receiver ) : 1.0;
}

// ---------------------------------------------------------------------------------------------
// Lights with a size: the filter is as wide as the edge gets behind a blocker ( Fernando 2005 )
//
//   radius = distance to the blocker * size of the light as the receiver sees it
//
// A few taps look for blockers first, the rest compare within that radius. The pattern turns from point to point.
// ---------------------------------------------------------------------------------------------

static const uint kBlockerTaps = 12;
static const uint kDiskTaps = 24;
static const uint kLampDiskTaps = 16;

// Below this many texels the weighted nine do as well; above the largest the taps lie too far apart.
static const float kSmallestDisk = 1.5;
static const float kLargestDisk = 16.0;

// Meters in front of a receiver that the sun's search is wide enough for.
static const float kSunSearchReach = 30.0;

// The widest search for a lamp's blockers, as a tangent seen from the lamp.
static const float kWidestLampSearch = 0.35;

/** Point @p tap of @p count on a disk of radius one, evenly spread ( Vogel 1979 ). */
float2 GetDiskPoint( uint tap, uint count, float turn ) {
    float angle = turn + float( tap ) * kGoldenAngle;
    return sqrt( ( float( tap ) + 0.5 ) / float( count ) ) * float2( cos( angle ), sin( angle ) );
}

float GetShadowTurn( float3 world, ShadowMetadata record ) {
    return float( HashShadowPoint( world, record.mFlags >> kShadowNoiseShift ) & 0xffffu ) * ( 6.2831853 / 65536.0 );
}

/** One cascade for a sun with a size. @p edge is how wide the shadow's edge is around the receiver, in meters. */
float FilterSunDisk<TMaps : IShadowMaps>( TMaps maps, uint index, ShadowMetadata record, uint face, float3 world, float3 normal, float bias, out float edge ) {
    edge = 0.0;
    ShadowReceiver receiver;
    if ( !ProjectShadowReceiver( maps, index, record, face, world, normal, bias, receiver ) ) {
        return 1.0;
    }

    Texture2D<float4> map = maps.GetMap( receiver.mPlace.mTexture );
    float texel = 2.0 / ( float( receiver.mPlace.mSize.x ) * length( receiver.mViewProjection[0].xyz ) );
    float depthPerMeter = length( receiver.mViewProjection[2].xyz );
    float turn = GetShadowTurn( world, record );
    float search = clamp( kSunSearchReach * record.mBias.z / texel, kSmallestDisk, kLargestDisk );
    float distance = 0.0;
    float blockers = 0.0;

    for ( uint tap = 0; tap < kBlockerTaps; ++tap ) {
        int2 place = int2( floor( receiver.mCenter + GetDiskPoint( tap, kBlockerTaps, turn ) * search ) );
        if ( receiver.Holds( place ) ) {
            float ahead = receiver.GetDepth( place ) - receiver.mPlace.Load( map, place );
            distance += ahead > 0.0 ? ahead : 0.0;
            blockers += ahead > 0.0 ? 1.0 : 0.0;
        }
    }

    if ( blockers == 0.0 ) {
        return 1.0;
    }

    edge = distance / ( blockers * depthPerMeter ) * record.mBias.z;
    float radius = min( edge / texel, kLargestDisk );
    if ( radius < kSmallestDisk ) {
        return FilterShadow( maps, receiver );
    }

    float lit = 0.0;
    for ( uint tap = 0; tap < kDiskTaps; ++tap ) {
        lit += receiver.IsLit( map, int2( floor( receiver.mCenter + GetDiskPoint( tap, kDiskTaps, turn ) * radius ) ) ) ? 1.0 : 0.0;
    }

    return lit / float( kDiskTaps );
}

/** Looks from a lamp in any direction, across the sides of its cube. */
struct LampView<TMaps : IShadowMaps> {
    TMaps mMaps;
    uint mIndex;
    ShadowMetadata mRecord;

    // The side it looked at last.
    uint mFace;
    bool mHasMap;
    ShadowMapPlace mPlace;
    float4x4 mViewProjection;

    [mutating]
    void Open( uint face ) {
        if ( face != mFace ) {
            mFace = face;
            mHasMap = FindShadowMap( mMaps, mRecord, face, mPlace );
            mViewProjection = mMaps.LoadMatrix( mIndex, face );
        }
    }

    /** What stands in a direction, and how far the receiver's plane is there, both as shares of the lamp's range. */
    [mutating]
    bool Look( float3 direction, float3 world, float3 normal, out float blocker, out float receiver ) {
        blocker = 1.0;
        receiver = -1.0;
        Open( mRecord.mLightType == LIGHT_TYPE_SPOT ? 0 : PointShadowFace( direction ) );
        if ( !mHasMap ) {
            return false;
        }

        float4 clip = mul( mViewProjection, float4( mRecord.mPositionRange.xyz + direction * ( 0.5 * mRecord.mPositionRange.w ), 1.0 ) );
        if ( clip.w <= 0.0 || any( abs( clip.xy ) > clip.w ) ) {
            return false;
        }

        float2 size = float2( mPlace.mSize );
        int2 texel = clamp( int2( ( clip.xy / clip.w * float2( 0.5, -0.5 ) + 0.5 ) * size ), int2( 0 ), mPlace.mSize - 1 );
        blocker = mPlace.Load( mMaps.GetMap( mPlace.mTexture ), texel );
        receiver = LocalShadowReceiverDepth( mViewProjection, ( float2( texel ) + 0.5 ) / size, world, normal, mRecord.mPositionRange );
        return receiver >= 0.0 && receiver < 1.0;
    }
};

/** Visibility of a lamp with a size, for a receiver inside its range. */
float FilterLampDisk<TMaps : IShadowMaps>( TMaps maps, uint index, ShadowMetadata record, float3 world, float3 normal, float bias ) {
    float3 delta = world - record.mPositionRange.xyz;
    float distance = length( delta );
    float3 axis = delta / distance;
    float3 side = normalize( cross( axis, abs( axis.y ) < 0.9 ? float3( 0.0, 1.0, 0.0 ) : float3( 1.0, 0.0, 0.0 ) ) );
    float3 up = cross( side, axis );
    float turn = GetShadowTurn( world, record );
    float size = record.mBias.z;

    LampView<TMaps> view;
    view.mMaps = maps;
    view.mIndex = index;
    view.mRecord = record;
    view.mFace = kShadowFaceCapacity;
    view.mHasMap = false;
    view.mPlace = ( ShadowMapPlace )0;
    view.mViewProjection = float4x4( 0.0 );

    // Wide enough for blockers half way to the lamp.
    float search = min( size / distance, kWidestLampSearch );
    float found = 0.0;
    float blockers = 0.0;
    for ( uint tap = 0; tap < kBlockerTaps; ++tap ) {
        float2 point = GetDiskPoint( tap, kBlockerTaps, turn ) * search;
        float blocker;
        float receiver;
        if ( view.Look( normalize( axis + side * point.x + up * point.y ), world, normal, blocker, receiver ) && receiver - bias > blocker ) {
            found += blocker * record.mPositionRange.w;
            blockers += 1.0;
        }
    }

    if ( blockers == 0.0 ) {
        return 1.0;
    }

    float nearest = max( found / blockers, 1e-3 );
    float radius = min( size * max( distance - nearest, 0.0 ) / ( distance * nearest ), kWidestLampSearch );
    uint face = record.mLightType == LIGHT_TYPE_SPOT ? 0 : PointShadowFace( delta );
    view.Open( face );
    if ( !view.mHasMap || radius < kSmallestDisk * 2.0 / ( float( view.mPlace.mSize.x ) * length( view.mViewProjection[0].xyz ) ) ) {
        return FilterShadowFace( maps, index, record, face, world, normal, bias );
    }

    float lit = 0.0;
    for ( uint tap = 0; tap < kLampDiskTaps; ++tap ) {
        float2 point = GetDiskPoint( tap, kLampDiskTaps, turn ) * radius;
        float blocker;
        float receiver;
        bool isKnown = view.Look( normalize( axis + side * point.x + up * point.y ), world, normal, blocker, receiver );
        lit += !isKnown || receiver - bias <= blocker ? 1.0 : 0.0;
    }

    return lit / float( kLampDiskTaps );
}

// The cascade that shades @p viewDepth, and how far it has handed over to the next one.
uint SelectShadowCascade( ShadowMetadata record, float viewDepth, out float blend ) {
    uint cascade = 0;
    while ( cascade + 1 < record.mFaceCount && viewDepth > record.mCascadeSplits[cascade] ) {
        ++cascade;
    }

    float start = cascade == 0 ? record.mPositionRange.w : record.mCascadeSplits[cascade - 1];
    blend = saturate( ( viewDepth - lerp( start, record.mCascadeSplits[cascade], kCascadeBlendStart ) ) /
                      max( ( record.mCascadeSplits[cascade] - start ) * kCascadeBlendWidth, kCascadeMinBlendRange ) );
    return cascade;
}

// The sun's visibility, blended between cascades and out to nothing at the last one's end.
float SampleSunShadow<TMaps : IShadowMaps>( TMaps maps, uint index, ShadowMetadata record, float3 world, float3 normal, float viewDepth, float bias ) {
    if ( viewDepth <= 0.0 || viewDepth > record.mCascadeSplits.w ) {
        return 1.0;
    }

    float blend;
    uint cascade = SelectShadowCascade( record, viewDepth, blend );
    float visibility = FilterShadowFace( maps, index, record, cascade, world, normal, bias );

    if ( blend > 0.0 ) {
        float next = cascade + 1 < record.mFaceCount ? FilterShadowFace( maps, index, record, cascade + 1, world, normal, bias ) : 1.0;
        visibility = lerp( visibility, next, blend );
    }

    return visibility;
}

/** The same for a sun with a size. @p edge is how wide the shadow's edge is there, in meters. */
float SampleSunDisk<TMaps : IShadowMaps>( TMaps maps, uint index, ShadowMetadata record, float3 world, float3 normal, float viewDepth, float bias, out float edge ) {
    edge = 0.0;
    if ( viewDepth <= 0.0 || viewDepth > record.mCascadeSplits.w ) {
        return 1.0;
    }

    float blend;
    uint cascade = SelectShadowCascade( record, viewDepth, blend );
    float visibility = FilterSunDisk( maps, index, record, cascade, world, normal, bias, edge );

    if ( blend > 0.0 ) {
        float next = 1.0;
        float nextEdge = edge;
        if ( cascade + 1 < record.mFaceCount ) {
            next = FilterSunDisk( maps, index, record, cascade + 1, world, normal, bias, nextEdge );
        }

        visibility = lerp( visibility, next, blend );
        edge = lerp( edge, nextEdge, blend );
    }

    return visibility;
}

// Whether the light has a map this frame, and its record.
bool FindShadowRecord<TMaps : IShadowMaps>( TMaps maps, LightInfo light, uint recordCount, out ShadowMetadata record ) {
    record = ( ShadowMetadata )0;
    if ( light.mShadowIndex < 0 || uint( light.mShadowIndex ) >= recordCount ) {
        return false;
    }

    record = maps.LoadRecord( uint( light.mShadowIndex ) );
    return record.mFaceCount != 0 && record.mLightType == light.mActiveLightType;
}

/** A surface that light only grazes needs more bias. */
float GetShadowBias( ShadowMetadata record, float3 normal, float3 toLight ) {
    return record.mBias.x + record.mBias.y * ( 1.0 - saturate( abs( dot( normal, toLight ) ) ) );
}

// Visibility of any light at a surface. @p normal is the triangle's, @p viewDepth the distance in
// front of the camera.
float SampleShadow<TMaps : IShadowMaps>( TMaps maps, LightInfo light, ShadowMetadata record, float3 world, float3 normal, float viewDepth ) {
    uint index = uint( light.mShadowIndex );
    bool distant = light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL;
    float3 toLight = distant ? normalize( -light.mDirection.xyz ) : normalize( record.mPositionRange.xyz - world );
    float bias = GetShadowBias( record, normal, toLight );

    if ( distant ) {
        // The cascades hold what isn't a mesh, such as terrain and grass, where a virtual shadow map holds the meshes.
        float meshes = record.mPages != 0 ? SampleShadowPages( record.mPages, world, normal ) : 1.0;
        return meshes > 0.0 ? meshes * SampleSunShadow( maps, index, record, world, normal, viewDepth, bias ) : 0.0;
    }

    float3 delta = world - record.mPositionRange.xyz;
    float distance = length( delta );
    if ( distance < kPointShadowMinDistance || distance >= record.mPositionRange.w ) {
        return 1.0;
    }

    float visibility;
    if ( ( record.mFlags & kShadowSoftBit ) != 0 ) {
        visibility = FilterLampDisk( maps, index, record, world, normal, bias );
    }
    else {
        // A face is drawn a little wider than its quarter of the view, so the filter never leaves it.
        uint face = light.mActiveLightType == LIGHT_TYPE_SPOT ? 0 : PointShadowFace( delta );
        visibility = FilterShadowFace( maps, index, record, face, world, normal, bias );
    }

    return lerp( 1.0, visibility, record.mBias.w );
}

/** Visibility of any light at a point in the air: the four nearest texels, weighed by how near they are. */
float SampleShadowInAir<TMaps : IShadowMaps>( TMaps maps, LightInfo light, ShadowMetadata record, float3 world, float viewDepth ) {
    bool distant = light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL;
    float meshes = distant && record.mPages != 0 ? SampleShadowPagesInAir( record.mPages, world ) : 1.0;
    uint face = 0;

    if ( distant ) {
        while ( face + 1 < record.mFaceCount && viewDepth > record.mCascadeSplits[face] ) {
            ++face;
        }
    }
    else if ( light.mActiveLightType != LIGHT_TYPE_SPOT ) {
        face = PointShadowFace( world - record.mPositionRange.xyz );
    }

    ShadowReceiver receiver;
    if ( !ProjectShadowReceiver( maps, uint( light.mShadowIndex ), record, face, world, float3( 0.0 ), record.mBias.x, receiver ) ) {
        return meshes;
    }

    static const float kSmallestBias = 1e-6;
    float depth = ( distant ? receiver.mNdc.z : LocalShadowDepth( world, record.mPositionRange ) ) - max( receiver.mBias, kSmallestBias );
    Texture2D<float4> map = maps.GetMap( receiver.mPlace.mTexture );
    float2 corner = receiver.mCenter - 0.5;
    float2 share = corner - floor( corner );
    float lit = 0.0;

    for ( int y = 0; y < 2; ++y ) {
        for ( int x = 0; x < 2; ++x ) {
            int2 texel = clamp( int2( floor( corner ) ) + int2( x, y ), int2( 0 ), receiver.mPlace.mSize - 1 );
            float weight = ( x == 0 ? 1.0 - share.x : share.x ) * ( y == 0 ? 1.0 - share.y : share.y );
            lit += depth <= receiver.mPlace.Load( map, texel ) ? weight : 0.0;
        }
    }

    return meshes * ( distant ? lit : lerp( 1.0, lit, record.mBias.w ) );
}

/** How a surface lets light through, by the metres it has to cross. */
interface ILightThrough {
    float3 GetTransmittance( float metres );
}

// The same from the sun's virtual shadow map.
float3 SampleShadowPagesThrough<TBody : ILightThrough>( uint64_t frame, TBody body, float3 world ) {
    ShadowPagesHead head = LoadShadowPages( frame );
    uint level = GetShadowLevel( head, world );
    float texel = GetShadowTexel( head, level );
    float2 place = GetShadowPlane( head, world );
    float depth = dot( head.mForward.xyz, world );
    float3 through = float3( 0.0 );
    float total = 0.0;

    for ( int y = -kShadowPcfRadius; y <= kShadowPcfRadius; ++y ) {
        for ( int x = -kShadowPcfRadius; x <= kShadowPcfRadius; ++x ) {
            float front;
            if ( LoadShadowDepth( head, frame, place + float2( x, y ) * texel, level, front ) ) {
                through += body.GetTransmittance( max( depth - front, 0.0 ) );
                total += 1.0;
            }
        }
    }

    return through / max( total, 1.0 );
}

// Light through the thing itself, from how far behind its lit side a point lies in the light's map. The filter is that
// of shadows. Nothing comes through where the map doesn't reach.
float3 SampleLightThrough<TMaps : IShadowMaps, TBody : ILightThrough>( TMaps maps, TBody body, LightInfo light, ShadowMetadata record,
    float3 world, float viewDepth ) {
    uint index = uint( light.mShadowIndex );
    uint face = 0;

    if ( light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL && record.mPages != 0 ) {
        return SampleShadowPagesThrough( record.mPages, body, world );
    }

    if ( light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL ) {
        if ( viewDepth <= 0.0 || viewDepth > record.mCascadeSplits.w ) {
            return float3( 0.0 );
        }

        float blend;
        face = SelectShadowCascade( record, viewDepth, blend );
    }
    else if ( light.mActiveLightType != LIGHT_TYPE_SPOT ) {
        face = PointShadowFace( world - record.mPositionRange.xyz );
    }

    ShadowReceiver receiver;

    if ( !ProjectShadowReceiver( maps, index, record, face, world, float3( 0.0 ), 0.0, receiver ) ) {
        return float3( 0.0 );
    }

    Texture2D<float4> map = maps.GetMap( receiver.mPlace.mTexture );
    bool distant = light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL;
    float metres = distant ? 1.0 / length( receiver.mViewProjection[2].xyz ) : record.mPositionRange.w;
    float depth = distant ? receiver.mNdc.z : length( world - record.mPositionRange.xyz ) / record.mPositionRange.w;
    float3 through = float3( 0.0 );
    float total = 0.0;

    for ( int y = -kShadowPcfRadius; y <= kShadowPcfRadius; ++y ) {
        for ( int x = -kShadowPcfRadius; x <= kShadowPcfRadius; ++x ) {
            int2 texel = clamp( int2( receiver.mCenter ) + int2( x, y ), int2( 0 ), receiver.mPlace.mSize - 1 );
            float2 distance = max( kShadowTentRadius - abs( float2( texel ) + 0.5 - receiver.mCenter ), 0.0 );
            float weight = distance.x * distance.y;
            through += weight * body.GetTransmittance( max( depth - receiver.mPlace.Load( map, texel ), 0.0 ) * metres );
            total += weight;
        }
    }

    return through / max( total, 1e-6 );
}
