// SPDX-License-Identifier: CC-BY-SA-4.0
// Alligator Noise, Side Effects Software Inc. GPU adaptation by Mikoto, 2026.
// Reference: https://www.sidefx.com/docs/hdk/alligator_2alligator_8_c-example.html
// License: https://creativecommons.org/licenses/by-sa/4.0/
// Changes: periodic lattice hashing, float arithmetic and two running maxima
// replace HDK hashing, double arithmetic and the priority queue.
// See Alligator.LICENSE.txt for the retained HDK sample notice.

// Cloud detail erosion and curl helpers derived from the adapted noise model. Curl perturbs
// sampling positions while the erosion term breaks up smooth cloud silhouettes.

#pragma once
#include "CloudNoise_Helpers.slang"

// Alligator is the difference between the two strongest random, compact radial
// kernels. Nearest-point distance alone would produce a different noise family.
float CloudAlligatorNoise( float3 position, int period ) {
    int3 cell = int3( floor( position ) );
    float3 fraction = frac( position );
    float largestKernelValue = 0;
    float secondLargestKernelValue = 0;
    for ( int z = -1; z <= 1; ++z ) {
        for ( int y = -1; y <= 1; ++y ) {
            for ( int x = -1; x <= 1; ++x ) {
                int3 offset = int3( x, y, z );
                uint seed = CloudLatticeHash( cell + offset, period );
                float3 center = float3( offset ) + float3( CloudRandom( seed ), CloudRandom( seed + 17 ), CloudRandom( seed + 73 ) );
                float radius = saturate( 1 - length( fraction - center ) );
                float kernel = radius * radius * ( 3 - 2 * radius );
                float weightedKernelValue = CloudRandom( seed + 119 ) * kernel;
                secondLargestKernelValue = max( secondLargestKernelValue, min( largestKernelValue, weightedKernelValue ) );
                largestKernelValue = max( largestKernelValue, weightedKernelValue );
            }
        }
    }
    return largestKernelValue - secondLargestKernelValue;
}

float3 CloudCurlNoisePotential( float3 p, int period ) {
    return float3( CloudPerlinGradientNoise( p, period ), CloudPerlinGradientNoise( p + float3( 17.3, 9.2, 3.7 ), period ),
        CloudPerlinGradientNoise( p + float3( 7.1, 31.8, 11.6 ), period ) );
}

// Curl noise: central differences approximate curl of the vector potential.
float3 CloudCurlNoise( float3 p, int period ) {
    const float finiteDifferenceStep = .08;
    float3 dPotentialDx = ( CloudCurlNoisePotential( p + float3( finiteDifferenceStep, 0, 0 ), period ) - CloudCurlNoisePotential( p - float3( finiteDifferenceStep, 0, 0 ), period ) ) / ( 2 * finiteDifferenceStep );
    float3 dPotentialDy = ( CloudCurlNoisePotential( p + float3( 0, finiteDifferenceStep, 0 ), period ) - CloudCurlNoisePotential( p - float3( 0, finiteDifferenceStep, 0 ), period ) ) / ( 2 * finiteDifferenceStep );
    float3 dPotentialDz = ( CloudCurlNoisePotential( p + float3( 0, 0, finiteDifferenceStep ), period ) - CloudCurlNoisePotential( p - float3( 0, 0, finiteDifferenceStep ), period ) ) / ( 2 * finiteDifferenceStep );
    return float3( dPotentialDy.z - dPotentialDz.y, dPotentialDz.x - dPotentialDx.z, dPotentialDx.y - dPotentialDy.x );
}
