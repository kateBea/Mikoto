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

// Evaluate directional shadow visibility and filter it in screen space. Cascade selection,
// depth agreement and temporal rejection keep shadow history tied to the current receiver.

#include "base/Memory_Helpers.slang"
#include "base/Camera_Helpers.slang"
#include "base/ShadowMap_Helpers.slang"
#include "base/HairOpacityShadow_Helpers.slang"

// Tardif: camera-space visibility -> downsample -> horizontal/vertical Gaussian -> upsample.
// https://alextardif.com/shadowmapping.html
// Stable cascades and receiver-plane bias background, also linked from the article:
// https://therealmjp.github.io/posts/shadow-maps/
// https://learn.microsoft.com/en-us/windows/win32/dxtecharts/cascaded-shadow-maps
// Depth guidance is added to the filters to avoid mixing unrelated receivers at silhouettes.
// Seven-tap separable bilateral filtering; the Gaussian exponent denominator is twice the
// spatial variance.
static const int kShadowVisibilityBlurRadius = 3;
static const float kShadowVisibilitySpatialDenominator = 4.5;

enum class VisibilityStage : uint {
    eEvaluate,
    eDownsample,
    eBlurHorizontal,
    eBlurVertical,
    eUpsample
};

struct VisibilityParameters {
    uint64_t mCamera;
    uint mRecords;
    uint mRecord;
    uint mDepth;
    uint mInput;
    uint mOutput;
    VisibilityStage mStage;
    float3 mToLight;
    uint mRawVisibility;
};

MKT_DECLARE_PUSH_CONSTANT( VisibilityParameters, parameters );
MKT_DECLARE_STRUCTURED_SRV buffers;
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float> ) images;

// The receiver's position from the depth snapshot, through view space ( CameraWorldFromDepth ):
// the shadow test needs it to the millimetre.
float2 VisibilityNdc( int2 pixel, uint2 size ) {
    float2 uv = ( float2( pixel ) + 0.5 ) / float2( size );
    return uv * float2( 2, -2 ) + float2( -1, 1 );
}

float3 VisibilityWorld( int2 pixel, uint2 size, CameraInfo camera ) {
    pixel = clamp( pixel, int2( 0 ), int2( size ) - 1 );
    float depth = textures[parameters.mDepth].Load( int3( pixel, 0 ) ).r;
    return CameraWorldFromDepth( camera, VisibilityNdc( pixel, size ), depth );
}

float VisibilityViewDepth( int2 pixel, uint2 size, CameraInfo camera ) {
    pixel = clamp( pixel, int2( 0 ), int2( size ) - 1 );
    float depth = textures[parameters.mDepth].Load( int3( pixel, 0 ) ).r;
    return -CameraViewFromDepth( camera, VisibilityNdc( pixel, size ), depth ).z;
}

float VisibilityDepthWeight( float center, float neighbor ) {
    return exp( -abs( center - neighbor ) / max( 0.01, center * 0.005 ) );
}

// Normal offset in shadow-map texels, scaled by how far the surface turns from the light:
// the lookup moves off the receiver, so curved and grazing surfaces cannot shadow
// themselves between texel centers ( "normal offset shadows", Holbert, GDC 2011 ).
static const float kShadowNormalOffsetTexels = 1.5;

// 3x3 percentage-closer filtering: each tap compares on the receiver's plane at its own texel.
float VisibilityCascade( ShadowMetadata record, uint face, float3 world, float3 normal ) {
    float4x4 matrix = buffers[parameters.mRecords].LoadByteOffset<float4x4>( parameters.mRecord * sizeof( ShadowRecord ) + face * sizeof( float4x4 ) );

    Texture2D<float4> shadow = textures[NonUniformResourceIndex( record.TextureID( face ) )];
    
    uint width;
    uint height;
    shadow.GetDimensions( width, height );
    
    int2 size = int2( width, height );

    // Cascades are orthographic: one texel spans 2 / ( |row 0| * width ) world units.
    float texelWorld = 2.0 / ( length( matrix[0].xyz ) * float( width ) );
    float slope = saturate( 1.0 - abs( dot( normal, parameters.mToLight ) ) );
    float3 lookup = world + normal * ( texelWorld * kShadowNormalOffsetTexels * slope );

    float4 projected = mul( matrix, float4( lookup, 1 ) );
    float3 ndc = projected.xyz / projected.w;
    float2 uv = ndc.xy * float2( 0.5, -0.5 ) + 0.5;
    if ( any( uv < 0 ) || any( uv >= 1 ) || ndc.z < 0 || ndc.z > 1 ) {
        return 1.0;
    }

    float bias = record.mBias.x + record.mBias.y * slope;
    bias *= length( matrix[2].xyz );

    int2 center = clamp( int2( uv * float2( size ) ), int2( 0 ), size - 1 );
    float lit = 0.0;
    float taps = 0.0;

    for ( int y = -kShadowPcfRadius; y <= kShadowPcfRadius; ++y ) {
        for ( int x = -kShadowPcfRadius; x <= kShadowPcfRadius; ++x ) {
            int2 texel = clamp( center + int2( x, y ), int2( 0 ), size - 1 );
            float2 texelUV = ( float2( texel ) + 0.5 ) / float2( size );
            float receiver = DirectionalShadowReceiverDepth( matrix, texelUV, ndc, normal );

            // A plane parallel to the light rays has no receiver depth: count the tap as lit.
            lit += receiver < 0 || receiver - bias <= shadow.Load( int3( texel, 0 ) ).r ? 1.0 : 0.0;
            taps += 1.0;
        }
    }

    return lit / taps;
}

float EvaluateVisibility( int2 pixel, uint2 size, CameraInfo camera ) {
    float3 world = VisibilityWorld( pixel, size, camera );
    float depth = -mul( camera.mViewMatrix, float4( world, 1 ) ).z;
    ShadowMetadata record = buffers[parameters.mRecords].LoadByteOffset<ShadowMetadata>(
        parameters.mRecord * sizeof( ShadowRecord ) + ShadowMetadataOffset );
    if ( record.mFaceCount == 0 || depth <= 0 || depth > record.mCascadeSplits.w ) {
        return 1.0;
    }

    // Choose the nearer finite difference at discontinuities, rather than using a background edge as the receiver plane.
    float3 left = world - VisibilityWorld( pixel - int2( 1, 0 ), size, camera );
    float3 right = VisibilityWorld( pixel + int2( 1, 0 ), size, camera ) - world;
    float3 up = world - VisibilityWorld( pixel - int2( 0, 1 ), size, camera );
    float3 down = VisibilityWorld( pixel + int2( 0, 1 ), size, camera ) - world;
    float3 dx = dot( left, left ) > 1e-12 && ( dot( right, right ) <= 1e-12 || dot( left, left ) < dot( right, right ) ) ? left : right;
    float3 dy = dot( up, up ) > 1e-12 && ( dot( down, down ) <= 1e-12 || dot( up, up ) < dot( down, down ) ) ? up : down;
    float3 normal = cross( dx, dy );
    normal *= rsqrt( max( dot( normal, normal ), 1e-12 ) );

    // The normal offset must push toward the visible side of the surface.
    if ( dot( normal, camera.mViewPosition.xyz - world ) < 0 ) {
        normal = -normal;
    }

    uint cascade = 0;
    while ( cascade + 1 < record.mFaceCount && depth > record.mCascadeSplits[cascade] ) {
        ++cascade;
    }

    float visibility = VisibilityCascade( record, cascade, world, normal );
    float start = cascade == 0 ? record.mPositionRange.w : record.mCascadeSplits[cascade - 1];
    float span = max( record.mCascadeSplits[cascade] - start, 1e-4 );
    float blend = saturate( ( depth - ( record.mCascadeSplits[cascade] - 0.1 * span ) ) / ( 0.1 * span ) );
    if ( blend > 0 ) {
        float next = cascade + 1 < record.mFaceCount ? VisibilityCascade( record, cascade + 1, world, normal ) : 1.0;
        visibility = lerp( visibility, next, blend );
    }

    // Hair lets part of the light through ( base/HairOpacityShadow_Helpers ).
    if ( camera.mHairShadow != 0 ) {
        HairOpacityRecord hair = LoadBufferValue<HairOpacityRecord>( camera.mHairShadow, 0 );
        HairOpacityLookup lookup;

        if ( hair.mRecord == parameters.mRecord && FindHairOpacity( hair, world, depth, lookup ) ) {
            visibility *= ResolveHairOpacity( lookup,
                textures[NonUniformResourceIndex( GetHairOpacityTexture( hair.mOpticalDepth, lookup.mCascade ) )],
                textures[NonUniformResourceIndex( GetHairOpacityTexture( hair.mDepth, lookup.mCascade ) )] );
        }
    }

    return visibility;
}

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 dispatch : SV_DispatchThreadID ) {
    uint width;
    uint height;
    images[parameters.mOutput].GetDimensions( width, height );
    int2 pixel = int2( dispatch.xy );
    if ( any( dispatch.xy >= uint2( width, height ) ) ) {
        return;
    }

    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    uint2 depthSize;
    textures[parameters.mDepth].GetDimensions( depthSize.x, depthSize.y );
    float2 uv = ( float2( pixel ) + 0.5 ) / float2( width, height );
    int2 guidePixel = clamp( int2( uv * float2( depthSize ) ), int2( 0 ), int2( depthSize ) - 1 );
    float receiverDepth = textures[parameters.mDepth].Load( int3( guidePixel, 0 ) ).r;
    if ( receiverDepth >= 1.0 ) {
        images[parameters.mOutput][pixel] = 1.0;
        return;
    }

    if ( parameters.mStage == VisibilityStage::eEvaluate ) {
        images[parameters.mOutput][pixel] = EvaluateVisibility( pixel, depthSize, camera );
        return;
    }

    uint2 inputSize;
    textures[parameters.mInput].GetDimensions( inputSize.x, inputSize.y );
    float centerDepth = VisibilityViewDepth( guidePixel, depthSize, camera );
    float sum = 0.0;
    float weights = 0.0;

    if ( parameters.mStage == VisibilityStage::eBlurHorizontal || parameters.mStage == VisibilityStage::eBlurVertical ) {
        int2 axis = parameters.mStage == VisibilityStage::eBlurHorizontal ? int2( 1, 0 ) : int2( 0, 1 );
        for ( int tap = -kShadowVisibilityBlurRadius; tap <= kShadowVisibilityBlurRadius; ++tap ) {
            int2 neighbor = clamp( pixel + axis * tap, int2( 0 ), int2( inputSize ) - 1 );
            int2 depthPixel = int2( ( float2( neighbor ) + 0.5 ) / float2( inputSize ) * float2( depthSize ) );
            float weight = exp( -float( tap * tap ) / kShadowVisibilitySpatialDenominator ) * VisibilityDepthWeight( centerDepth, VisibilityViewDepth( depthPixel, depthSize, camera ) );
            sum += textures[parameters.mInput].Load( int3( neighbor, 0 ) ).r * weight;
            weights += weight;
        }
    }
    else {
        float2 source = uv * float2( inputSize ) - 0.5;
        int2 basePixel = int2( floor( source ) );
        float2 fraction = frac( source );
        for ( int y = 0; y < kLinearFilterSide; ++y ) {
            for ( int x = 0; x < kLinearFilterSide; ++x ) {
                int2 neighbor = clamp( basePixel + int2( x, y ), int2( 0 ), int2( inputSize ) - 1 );
                int2 depthPixel = int2( ( float2( neighbor ) + 0.5 ) / float2( inputSize ) * float2( depthSize ) );
                float spatial = ( x == 0 ? 1.0 - fraction.x : fraction.x ) * ( y == 0 ? 1.0 - fraction.y : fraction.y );
                float weight = spatial * VisibilityDepthWeight( centerDepth, VisibilityViewDepth( depthPixel, depthSize, camera ) );
                sum += textures[parameters.mInput].Load( int3( neighbor, 0 ) ).r * weight;
                weights += weight;
            }
        }
    }

    // At a thin silhouette, half-resolution taps may all belong to another surface.
    // Fall back to the original visibility instead of inventing an unshadowed receiver.
    float fallback = parameters.mStage == VisibilityStage::eUpsample ?
        textures[parameters.mRawVisibility].Load( int3( pixel, 0 ) ).r : textures[parameters.mInput].Load( int3( clamp( int2( uv * float2( inputSize ) ), int2( 0 ), int2( inputSize ) - 1 ), 0 ) ).r;
    images[parameters.mOutput][pixel] = saturate( weights > 1e-5 ? sum / weights : fallback );
}
