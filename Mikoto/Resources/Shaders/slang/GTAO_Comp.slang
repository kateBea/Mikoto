// Copyright (C) 2016-2021, Intel Corporation
// Copyright 2026 ケイト
// SPDX-License-Identifier: MIT
// Full MIT notice and shared formulas are in base/GTAO_Helpers.slang.

#include "base/Base.slang"
#include "base/Camera_Helpers.slang"
#include "base/Memory_Helpers.slang"
#include "base/GTAO_Helpers.slang"
#include "base/SurfaceGuides.slang"

struct Parameters {
    uint64_t mCamera;
    uint2 mDimensions;
    uint mNormals;
    uint mTarget;
    uint mEdges;
    uint mDepthLevels[kGtaoDepthLevelCount];
    uint mSlices;
    uint mStepsPerSlice;
    float mRadius;
    float mRadiusMultiplier;
    float mFalloffRange;
    float mSampleDistributionPower;
    float mThinOccluderCompensation;
    float mDepthMipOffset;
    float mFinalValuePower;
    uint mNoiseFrame;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) gtaoSources;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float> ) gtaoTargets;

float GetGtaoDepth( uint level, int2 pixel ) {
    uint width;
    uint height;
    Texture2D<float4> depth = gtaoSources[NonUniformResourceIndex( parameters.mDepthLevels[level] )];
    depth.GetDimensions( width, height );
    return depth.Load( int3( clamp( pixel, int2( 0 ), int2( width, height ) - 1 ), 0 ) ).r;
}

float GetGtaoHorizonSample( float2 uv, uint level, float3 center, float3 viewDirection,
    float lowHorizonCosine, float4x4 inverseProjection, bool isOrthographic, float effectRadius ) {
    if ( any( uv < 0.0 ) || any( uv >= 1.0 ) ) {
        return lowHorizonCosine;
    }
    uint width;
    uint height;
    gtaoSources[NonUniformResourceIndex( parameters.mDepthLevels[level] )].GetDimensions( width, height );
    float depth = GetGtaoDepth( level, int2( uv * float2( width, height ) ) );
    if ( depth <= 0.0 ) {
        return lowHorizonCosine;
    }
    float3 delta = GetGtaoViewPosition( uv, depth, inverseProjection, isOrthographic ) - center;
    float distanceSquared = dot( delta, delta );
    if ( distanceSquared <= kGtaoDistanceSquaredEpsilon ) {
        return lowHorizonCosine;
    }

    // XeGTAO's thickness compensation fades depth-separated occluders sooner.
    // Its units are dimensionless; radius and the falloff start remain world units.
    float3 falloffDelta = delta * float3( 1, 1, 1.0 + parameters.mThinOccluderCompensation );
    float falloffStart = effectRadius * ( 1.0 - parameters.mFalloffRange );
    float weight = saturate( ( effectRadius - length( falloffDelta ) ) / ( effectRadius - falloffStart ) );
    float horizonCosine = dot( delta * rsqrt( distanceSquared ), viewDirection );
    return lerp( lowHorizonCosine, horizonCosine, weight );
}

[shader( "compute" )]
[numthreads( kGtaoGroupSize, kGtaoGroupSize, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint2 pixel = thread.xy;
    if ( any( pixel >= parameters.mDimensions ) ) {
        return;
    }

    float positiveDepth = GetGtaoDepth( 0, int2( pixel ) );
    if ( positiveDepth <= 0.0 ) {
        gtaoTargets[parameters.mTarget][pixel] = 1.0;
        gtaoTargets[parameters.mEdges][pixel] = 0.0;
        return;
    }

    // Preserve depth discontinuities for spatial reconstruction. A surface at
    // the screen border has no neighbor beyond that border, not a clamped wall.
    float4 neighborDepths = float4( GetGtaoDepth( 0, int2( pixel ) + int2( -1, 0 ) ),
        GetGtaoDepth( 0, int2( pixel ) + int2( 1, 0 ) ),
        GetGtaoDepth( 0, int2( pixel ) + int2( 0, -1 ) ),
        GetGtaoDepth( 0, int2( pixel ) + int2( 0, 1 ) ) );
    float4 edges = GetGtaoEdges( positiveDepth, neighborDepths );
    edges *= float4( pixel.x > 0 ? 1.0 : 0.0, pixel.x + 1u < parameters.mDimensions.x ? 1.0 : 0.0,
        pixel.y > 0 ? 1.0 : 0.0, pixel.y + 1u < parameters.mDimensions.y ? 1.0 : 0.0 );
    gtaoTargets[parameters.mEdges][pixel] = PackGtaoEdges( edges );

    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    const bool isOrthographic = camera.mProjection[3][3] != 0.0;
    float2 reciprocalSize = rcp( float2( parameters.mDimensions ) );
    float2 uv = ( float2( pixel ) + 0.5 ) * reciprocalSize;
    float3 center = GetGtaoViewPosition( uv, positiveDepth * kGtaoDepthBias, camera.mInverseProjection, isOrthographic );
    float3 viewDirection = isOrthographic ? float3( 0, 0, 1 ) : normalize( -center );
    float3 normal = normalize( mul( ( float3x3 )camera.mViewMatrix, LoadGuideNormal( gtaoSources[parameters.mNormals], int2( pixel ) ) ) );
    float2 noise = GetGtaoNoise( pixel, parameters.mNoiseFrame );

    float effectRadius = parameters.mRadius * parameters.mRadiusMultiplier;
    float3 nextPixel = GetGtaoViewPosition( uv + float2( reciprocalSize.x, 0 ), positiveDepth * kGtaoDepthBias,
        camera.mInverseProjection, isOrthographic );
    float pixelWidth = max( length( nextPixel - center ), kGtaoDirectionEpsilon );
    float screenRadius = effectRadius / pixelWidth;
    float minimumStep = kGtaoMinimumSampleOffset / screenRadius;
    float visibility = saturate( ( kGtaoSmallRadiusStart - screenRadius ) / kGtaoSmallRadiusRange ) * kGtaoSmallRadiusWeight;
    float unoccludedVisibility = 0.0;

    // Each direction defines a plane through the view ray. Project the normal
    // into that plane, then find the nearest horizon on both sides of the pixel.
    // https://github.com/GameTechDev/XeGTAO/blob/a5b1686c7ea37788eeb3576b5be47f7c03db532c/Source/Rendering/Shaders/XeGTAO.hlsli#L368
    for ( uint slice = 0; slice < parameters.mSlices; ++slice ) {
        float phi = ( float( slice ) + noise.x ) * kGtaoPi / float( parameters.mSlices );
        float3 sliceDirection = float3( cos( phi ), sin( phi ), 0 );
        float3 orthogonalDirection = sliceDirection - dot( sliceDirection, viewDirection ) * viewDirection;
        float3 sliceAxis = normalize( cross( orthogonalDirection, viewDirection ) );
        float3 projectedNormal = normal - sliceAxis * dot( normal, sliceAxis );
        float projectedLength = length( projectedNormal );
        if ( projectedLength <= kGtaoDirectionEpsilon ) {
            continue;
        }
        float cosNormalAngle = saturate( dot( projectedNormal, viewDirection ) / projectedLength );
        float normalAngle = sign( dot( orthogonalDirection, projectedNormal ) ) * acos( cosNormalAngle );
        float2 lowHorizon = cos( normalAngle + float2( kGtaoHalfPi, -kGtaoHalfPi ) );
        float2 horizon = lowHorizon;
        float2 screenDirection = sliceDirection.xy * float2( 1, -1 ) * screenRadius;

        for ( uint step = 0; step < parameters.mStepsPerSlice; ++step ) {
            float stepNoise = frac( noise.y + float( slice + step * parameters.mStepsPerSlice ) * kGtaoGoldenRatioConjugate );
            float sampleDistance = pow( ( float( step ) + stepNoise ) / float( parameters.mStepsPerSlice ),
                parameters.mSampleDistributionPower ) + minimumStep;
            float2 offsetPixels = sampleDistance * screenDirection;
            uint level = uint( clamp( log2( length( offsetPixels ) ) - parameters.mDepthMipOffset,
                0.0, float( kGtaoDepthLevelCount - 1u ) ) );
            float2 offsetUv = round( offsetPixels ) * reciprocalSize;
            horizon.x = max( horizon.x, GetGtaoHorizonSample( uv + offsetUv, level, center, viewDirection,
                lowHorizon.x, camera.mInverseProjection, isOrthographic, effectRadius ) );
            horizon.y = max( horizon.y, GetGtaoHorizonSample( uv - offsetUv, level, center, viewDirection,
                lowHorizon.y, camera.mInverseProjection, isOrthographic, effectRadius ) );
        }

        // Algorithm 1 integrates the two horizon angles analytically with the
        // projected normal. Retain upstream's 5% projection-length correction.
        float negativeAngle = -acos( clamp( horizon.y, -1.0, 1.0 ) );
        float positiveAngle = acos( clamp( horizon.x, -1.0, 1.0 ) );
        float projectedWeight = lerp( projectedLength, 1.0, kGtaoProjectedNormalBias );
        visibility += projectedWeight * ( IntegrateGtaoCosineWeightedArc( negativeAngle, normalAngle, cosNormalAngle ) +
            IntegrateGtaoCosineWeightedArc( positiveAngle, normalAngle, cosNormalAngle ) );
        unoccludedVisibility += projectedWeight * (
            IntegrateGtaoCosineWeightedArc( normalAngle - kGtaoHalfPi, normalAngle, cosNormalAngle ) +
            IntegrateGtaoCosineWeightedArc( normalAngle + kGtaoHalfPi, normalAngle, cosNormalAngle ) );
    }

    // Preserve the upstream working value above one until filtering finishes;
    // the lighting consumer clamps it. Saturating each noisy slice biases edges.
    // Mikoto samples angles in screen space, whose slice weights change away
    // from the optical axis. Normalize by those SAME slices with no occluders,
    // rather than by slice count alone: an open plane must not gain a dark
    // vignette merely because the camera's field of view or projection changes.
    visibility = unoccludedVisibility > kGtaoDirectionEpsilon ? visibility / unoccludedVisibility : 1.0;
    visibility = pow( max( visibility, 0.0 ), parameters.mFinalValuePower );
    gtaoTargets[parameters.mTarget][pixel] = max( kGtaoMinimumVisibility, visibility );
}
