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

// A far model at a pixel, from three pictures of it, each shifted by its own height so that a trunk stays
// one trunk between them. The passes that light it themselves ( ImpostorCard_Frag ) and the deferred path
// ( ImpostorSurface_Frag ) share it.

#pragma once

#include "ImpostorCard_Helpers.slang"
#include "Weather.slang"

MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) impostorTextures;
MKT_DECLARE_SAMPLERS impostorSamplers;

static const float kCoverage = 0.5;
static const float kCoarsestPicture = 8.0;// texels a picture keeps in the smallest mip used

struct ImpostorPoint {
    float3 mColor;
    float mThrough;// of the light on a leaf, what goes on to the other side
    float mRoughness;
    float3 mNormal;
    float3 mWorld;
    float3 mViewPosition;
    float mDepth;
};

float GetPattern( float2 pixel ) {
    return frac( 52.9829189 * frac( dot( pixel, float2( 0.06711056, 0.00583715 ) ) ) );
}

float2 GetAtlasPlace( ImpostorRecord record, uint2 cell, float2 place, float lod ) {
    // Half a texel of the mip that is read stays between two pictures.
    float edge = 1.0 - exp2( lod ) / float( record.mViewResolution );
    float2 inside = clamp( place, -edge, edge ) * float2( 0.5, -0.5 ) + 0.5;
    return ( float2( cell ) + inside ) / float( record.mGrid );
}

// Discards beside the model, and where its mesh still shows.
ImpostorPoint EvaluateImpostorPoint( ImpostorVertex input, CameraInfo camera ) {
    if ( GetPattern( input.mPosition.xy ) > input.mShown ) {
        discard;
    }

    GeometrySceneRecord scene = LoadGeometryScene( parameters.mScene );
    GeometryInstanceRecord instance = LoadGeometryInstanceRecord( scene, input.mSlot );
    GeometryImpostorPlacement placement = LoadImpostorPlacement( scene, instance );
    ImpostorRecord record = LoadBufferValue<ImpostorRecord>( parameters.mRecords, placement.mImpostor * sizeof( ImpostorRecord ) );
    ImpostorFrame frame = GetImpostorFrame( scene, instance, input.mSlot, placement );
    ImpostorCamera card = MakeImpostorCamera( normalize( input.mToCamera ) );

    float texels = max( length( ddx( input.mPlace ) ), length( ddy( input.mPlace ) ) ) * 0.5 * float( record.mViewResolution );
    float lod = clamp( log2( max( texels, 1.0 ) ), 0.0, log2( float( record.mViewResolution ) / kCoarsestPicture ) );
    float3 onCard = card.mRight * input.mPlace.x + card.mUp * input.mPlace.y;

    float3 color = float3( 0.0 );
    float3 normal = float3( 0.0 );
    float coverage = 0.0;
    float through = 0.0;
    float height = 0.0;

    for ( uint view = 0; view < kImpostorViews; ++view ) {
        if ( input.mWeights[view] <= 0.0 ) {
            continue;
        }

        uint2 cell = uint2( input.mCells[view] & 0xFFFFu, input.mCells[view] >> 16 );
        ImpostorCamera picture = GetImpostorCamera( cell, record.mGrid, record.mUpperHalfOnly != 0 );

        // Where the ray through this pixel meets the height the picture has there:  dot( p + t v, v_i ) = h.
        float facing = max( dot( card.mToCamera, picture.mToCamera ), 0.1 );
        float2 place = float2( dot( onCard, picture.mRight ), dot( onCard, picture.mUp ) );
        float guess = impostorTextures[NonUniformResourceIndex( record.mSurface )].SampleLevel( impostorSamplers[parameters.mSampler],
            GetAtlasPlace( record, cell, place, lod ), lod ).a * 2.0 - 1.0;
        float along = ( guess - dot( onCard, picture.mToCamera ) ) / facing;
        float3 hit = onCard + card.mToCamera * along;
        float2 atlas = GetAtlasPlace( record, cell, float2( dot( hit, picture.mRight ), dot( hit, picture.mUp ) ), lod );

        float4 seen = impostorTextures[NonUniformResourceIndex( record.mColor )].SampleLevel( impostorSamplers[parameters.mSampler], atlas, lod );
        float4 surface = impostorTextures[NonUniformResourceIndex( record.mSurface )].SampleLevel( impostorSamplers[parameters.mSampler], atlas, lod );
        float weight = input.mWeights[view] * seen.a;
        float2 slope = surface.xy * 2.0 - 1.0;

        color += seen.rgb * weight;
        normal += ( picture.mRight * slope.x + picture.mUp * slope.y + picture.mToCamera * sqrt( saturate( 1.0 - dot( slope, slope ) ) ) ) * weight;
        through += surface.z * weight;
        height += clamp( along, -1.0, 1.0 ) * weight;
        coverage += weight;
    }

    if ( coverage < kCoverage ) {
        discard;
    }

    ImpostorPoint point;
    point.mColor = color / coverage;
    point.mNormal = normalize( ToImpostorWorld( frame, normal ) );
    point.mThrough = through / coverage;
    point.mRoughness = record.mRoughness;
    point.mWorld = frame.mCenter + ToImpostorWorld( frame, onCard + card.mToCamera * ( height / coverage ) ) * frame.mRadius;
    point.mViewPosition = mul( camera.mViewMatrix, float4( point.mWorld, 1.0 ) ).xyz;

    WeatheredSurface weathered;
    weathered.mColor = point.mColor;
    weathered.mMetalness = 0.0;
    weathered.mRoughness = point.mRoughness;
    weathered.mNormal = point.mNormal;
    weathered.mCover = 0.0;
    weathered = ApplyWeather( camera.mWeather, weathered, point.mWorld, point.mNormal, kAutomaticPorosity, GetWeatherFootprint( length( camera.mViewPosition.xyz - point.mWorld ) ) );
    point.mColor = weathered.mColor;
    point.mRoughness = weathered.mRoughness;
    point.mNormal = weathered.mNormal;

    float4 clip = CameraClipPosition( float4( point.mWorld, 1.0 ), camera );
    point.mDepth = max( clip.z / clip.w, input.mPosition.z );
    return point;
}
