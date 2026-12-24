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

// Derive surface slopes and compression from ocean displacement. These fields drive water
// normals and foam after the inverse FFT.

#include "base/Memory_Helpers.slang"
#include "base/WaterFFT_Helpers.slang"

struct WaterFftGradientParameters {
    BufferReference<float4> mDisplacement;
    RWBufferReference<float4> mGradients;
    BufferReference<float4> mPrevious;
    uint mSampleOffset;
    float mInverseDoubleSpacing;
    float mInverseDelta;
    float mFoamThreshold;
    float mFoamGrowth;
    float mFoamDecay;
};

MKT_DECLARE_PUSH_CONSTANT( WaterFftGradientParameters, parameters );

// Foam that lasts ( as Tessendorf's folding criterion, kept over time ): the Jacobian J is how much
// the surface is squeezed sideways, 1 at rest. Below the threshold T crests fold and foam grows; it
// fades exponentially:
//
//   f' = f exp( -decay dt ) + growth max( T - J, 0 ) dt
//
// Foam belongs to a rest position, so it moves with the water. It lives in the free channel of the
// third gradient record, where its last value still is. Without one it starts half way to where it
// would settle.
float GetWaterFoam( float previous, float jacobian ) {
    float source = parameters.mFoamGrowth * max( parameters.mFoamThreshold - jacobian, 0 );

    if ( parameters.mInverseDelta <= 0 ) {
        return saturate( .5 * source / max( parameters.mFoamDecay, .01 ) );
    }

    float delta = 1 / parameters.mInverseDelta;
    return saturate( previous * exp( -parameters.mFoamDecay * delta ) + source * delta );
}

float3 LoadWaterDisplacement( uint2 coordinate ) {
    return parameters.mDisplacement[GetWaterFftDisplacementPatchOffset( parameters.mSampleOffset ) + WaterFftIndex( coordinate & kWaterFftMask )].xyz;
}

[shader("compute")]
[numthreads(kWaterFftTile, kWaterFftTile, 1)]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint2 coordinate = thread.xy;
    const uint2 stepX = uint2( 1, 0 );
    const uint2 stepZ = uint2( 0, 1 );

    // Arm's gradient pass samples neighbouring displacement values. Keep both
    // tangents so the water draw can apply its world transform and compute foam.
    // https://arm-software.github.io/opengl-es-sdk-for-android/ocean_f_f_t.html
    // Finite differences of displaced neighbors produce the two water tangents. Preserve both
    // vectors so surface normals and compression can use the same derivatives.
    float3 tangentX = float3( 1, 0, 0 ) + parameters.mInverseDoubleSpacing *
        (LoadWaterDisplacement( coordinate + stepX ) - LoadWaterDisplacement( coordinate - stepX ));
    float3 tangentZ = float3( 0, 0, 1 ) + parameters.mInverseDoubleSpacing *
        (LoadWaterDisplacement( coordinate + stepZ ) - LoadWaterDisplacement( coordinate - stepZ ));

    uint index = GetWaterFftGradientPatchOffset( parameters.mSampleOffset ) +
        WaterFftIndex( coordinate ) * kWaterFftGradientComponents;
    // Mips retain both mean tangents, vertical second moments and their cross moment. The
    // variance of filtered slopes can then broaden the BRDF instead of creating
    // a perfectly flat mirror when small waves leave the normal representation.
    parameters.mGradients[index] = float4( tangentX, tangentX.y * tangentX.y );
    parameters.mGradients[index + 1] = float4( tangentZ, tangentZ.y * tangentZ.y );
    float2 velocity = 0;
    if ( parameters.mInverseDelta > 0 ) {
        uint sample = GetWaterFftDisplacementPatchOffset( parameters.mSampleOffset ) + WaterFftIndex( coordinate );
        velocity = ( parameters.mDisplacement[sample].xz - parameters.mPrevious[sample].xz ) * parameters.mInverseDelta;
    }
    // The mixed second moment preserves off-axis slope covariance. Orbital
    // velocities share the same pyramid for foam flow, without another FFT.
    float jacobian = tangentX.x * tangentZ.z - tangentX.z * tangentZ.x;
    float foam = GetWaterFoam( parameters.mGradients[index + 2].w, jacobian );
    parameters.mGradients[index + 2] = float4( tangentX.y * tangentZ.y, velocity, foam );
}
