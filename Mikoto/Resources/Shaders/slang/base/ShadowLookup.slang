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

// A receiver projected into one face of a light, and what every comparison there needs.
struct ShadowReceiver {
    int mLightType;
    float4 mPositionRange;
    float4x4 mViewProjection;

    float3 mWorld;
    float3 mNormal;// of the triangle, not of the shading
    float3 mNdc;
    float mBias;// in the map's depth

    uint mMap;
    int2 mDimensions;
    float2 mCenter;// in texels

    // Compares at the texel's own center on the receiver's plane. One depth for all taps would make
    // a sloping surface shadow itself.
    bool IsLit( Texture2D<float4> map, int2 texel ) {
        if ( any( texel < 0 ) || any( texel >= mDimensions ) ) {
            return true;
        }

        float2 uv = ( float2( texel ) + 0.5 ) / float2( mDimensions );
        float depth = mLightType == LIGHT_TYPE_DIRECTIONAL
            ? DirectionalShadowReceiverDepth( mViewProjection, uv, mNdc, mNormal )
            : LocalShadowReceiverDepth( mViewProjection, uv, mWorld, mNormal, mPositionRange );
        return depth < 0.0 || depth >= 1.0 || depth - mBias <= map.Load( int3( texel, 0 ) ).r;
    }
};

// Projects a receiver into a face; false where the face doesn't cover it, which counts as lit.
bool ProjectShadowReceiver<TMaps : IShadowMaps>( TMaps maps, uint index, ShadowMetadata record, uint face, float3 world, float3 normal,
    float bias, out ShadowReceiver receiver ) {
    receiver = ( ShadowReceiver )0;
    receiver.mMap = record.TextureID( face );
    if ( face >= record.mFaceCount || receiver.mMap == kMissingShadowTexture ) {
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

    uint width;
    uint height;
    maps.GetMap( receiver.mMap ).GetDimensions( width, height );
    receiver.mDimensions = int2( width, height );
    receiver.mCenter = float2( receiver.mNdc.x * 0.5 + 0.5, 0.5 - receiver.mNdc.y * 0.5 ) * float2( receiver.mDimensions );
    return true;
}

// Visibility of one face: nine comparisons, each weighed by how near its texel is.
float FilterShadowFace<TMaps : IShadowMaps>( TMaps maps, uint index, ShadowMetadata record, uint face, float3 world, float3 normal, float bias ) {
    ShadowReceiver receiver;
    if ( !ProjectShadowReceiver( maps, index, record, face, world, normal, bias, receiver ) ) {
        return 1.0;
    }

    Texture2D<float4> map = maps.GetMap( receiver.mMap );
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

// Whether the light has a map this frame, and its record.
bool FindShadowRecord<TMaps : IShadowMaps>( TMaps maps, LightInfo light, uint recordCount, out ShadowMetadata record ) {
    record = ( ShadowMetadata )0;
    if ( light.mShadowIndex < 0 || uint( light.mShadowIndex ) >= recordCount ) {
        return false;
    }

    record = maps.LoadRecord( uint( light.mShadowIndex ) );
    return record.mFaceCount != 0 && record.mLightType == light.mActiveLightType;
}

// Visibility of any light at a surface. @p normal is the triangle's, @p viewDepth the distance in
// front of the camera.
float SampleShadow<TMaps : IShadowMaps>( TMaps maps, LightInfo light, ShadowMetadata record, float3 world, float3 normal, float viewDepth ) {
    uint index = uint( light.mShadowIndex );
    bool distant = light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL;
    float3 toLight = distant ? normalize( -light.mDirection.xyz ) : normalize( light.mPosition.xyz - world );
    float bias = record.mBias.x + record.mBias.y * ( 1.0 - saturate( abs( dot( normal, toLight ) ) ) );

    if ( distant ) {
        // The cascades hold what isn't a mesh, such as terrain and grass, where a virtual shadow map holds the meshes.
        float meshes = record.mPages != 0 ? SampleShadowPages( record.mPages, world, normal ) : 1.0;
        return meshes > 0.0 ? meshes * SampleSunShadow( maps, index, record, world, normal, viewDepth, bias ) : 0.0;
    }

    if ( light.mActiveLightType != LIGHT_TYPE_POINT ) {
        return FilterShadowFace( maps, index, record, 0, world, normal, bias );
    }

    // A face is drawn a little wider than its quarter of the view, so the filter never leaves it.
    float3 delta = world - record.mPositionRange.xyz;
    float distance = length( delta );
    if ( distance < kPointShadowMinDistance || distance >= record.mPositionRange.w ) {
        return 1.0;
    }

    return FilterShadowFace( maps, index, record, PointShadowFace( delta ), world, normal, bias );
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
    else if ( light.mActiveLightType == LIGHT_TYPE_POINT ) {
        face = PointShadowFace( world - record.mPositionRange.xyz );
    }

    ShadowReceiver receiver;

    if ( !ProjectShadowReceiver( maps, index, record, face, world, float3( 0.0 ), 0.0, receiver ) ) {
        return float3( 0.0 );
    }

    Texture2D<float4> map = maps.GetMap( receiver.mMap );
    bool distant = light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL;
    float metres = distant ? 1.0 / length( receiver.mViewProjection[2].xyz ) : record.mPositionRange.w;
    float depth = distant ? receiver.mNdc.z : length( world - record.mPositionRange.xyz ) / record.mPositionRange.w;
    float3 through = float3( 0.0 );
    float total = 0.0;

    for ( int y = -kShadowPcfRadius; y <= kShadowPcfRadius; ++y ) {
        for ( int x = -kShadowPcfRadius; x <= kShadowPcfRadius; ++x ) {
            int2 texel = clamp( int2( receiver.mCenter ) + int2( x, y ), int2( 0 ), receiver.mDimensions - 1 );
            float2 distance = max( kShadowTentRadius - abs( float2( texel ) + 0.5 - receiver.mCenter ), 0.0 );
            float weight = distance.x * distance.y;
            through += weight * body.GetTransmittance( max( depth - map.Load( int3( texel, 0 ) ).r, 0.0 ) * metres );
            total += weight;
        }
    }

    return through / max( total, 1e-6 );
}
