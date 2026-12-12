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

// Builds the sky's importance table ( pbrt/InfiniteLights.slang ) in three dispatches, told apart
// by their size: N x N fills the cells, N x 1 builds each row's conditional distribution, 1 x 1
// the marginal over rows ( PiecewiseConstant1D, A.5.1 ):
//
//   cdf[ 0 ] = 0,   cdf[ i + 1 ] = cdf[ i ] + f[ i ] / N,   integral = cdf[ N ],   cdf /= integral
//
// A row or table without energy gets a uniform CDF. The 1 x 1 dispatch also finds the media
// around the camera ( FindCameraMedia ).

#include "base/PathTracing_RayGeneration.slang"

static const float kInvCellSamples = 1.0 / float( kEnvironmentCellSamples );

void StoreSkyValue( uint64_t table, uint index, float value ) {
    StoreBufferValue<float>( table, index * sizeof( float ), value );
}

// One cell: the mean brightness ( channel average ) of stratified directions inside it.
void FillCell( uint64_t table, uint2 cell ) {
    float sum = 0.0;

    if ( HasEnvironment() ) {
        for ( uint sy = 0; sy < kEnvironmentCellSamples; ++sy ) {
            for ( uint sx = 0; sx < kEnvironmentCellSamples; ++sx ) {
                float2 uv = ( float2( cell ) + ( float2( sx, sy ) + 0.5 ) * kInvCellSamples ) / float( kEnvironmentSize );
                sum += AverageRgb( max( EvaluateEnvironmentRadiance( EqualAreaSquareToSphere( uv ) ), 0.0 ) );
            }
        }
    }

    StoreSkyValue( table, kEnvironmentFunctionOffset + cell.y * kEnvironmentSize + cell.x, sum * kInvCellSamples * kInvCellSamples );
}

// One normalized CDF of kEnvironmentSize values; returns their integral.
float BuildCdf( uint64_t table, uint function, uint cdf ) {
    float running = 0.0;
    StoreSkyValue( table, cdf, 0.0 );

    for ( uint i = 0; i < kEnvironmentSize; ++i ) {
        running += LoadSkyValue( table, function + i ) / float( kEnvironmentSize );
        StoreSkyValue( table, cdf + i + 1, running );
    }

    for ( uint i = 1; i <= kEnvironmentSize; ++i ) {
        float value = running > 0.0 ? LoadSkyValue( table, cdf + i ) / running : float( i ) / float( kEnvironmentSize );
        StoreSkyValue( table, cdf + i, value );
    }

    return running;
}

// Interface crossings the camera probe follows before giving up.
static const uint kCameraMediumProbeLayers = 16;

/** The media enclosing the camera: walk a ray straight up and keep the refractive interfaces met
 *  from inside ( back faces ) that were not entered on the way ( front faces open a nesting the
 *  matching back face closes ). A camera under a water surface sees its back face first. */
void FindCameraMedia( uint64_t table ) {
    float3 origin = Parameters.mCamera.xyz;
    float3 direction = float3( 0.0, 1.0, 0.0 );
    PathSampler random = StartPathSampler( uint2( 0, 0 ), 0 );
    uint entered[kPathMediumStackCapacity] = {};
    uint enteredCount = 0;
    uint enclosing[kPathMediumStackCapacity] = {};
    uint enclosingCount = 0;

    for ( uint layer = 0; layer < kCameraMediumProbeLayers; ++layer ) {
        Surface surface;
        Hit hit;

        if ( !IntersectSurface( origin, direction, RAY_MAX_DISTANCE, random, surface, hit, false, true ) ) {
            break;
        }

        if ( surface.mModel == MATERIAL_DIELECTRIC && !surface.mIsThinWalled ) {
            if ( surface.mIsFrontFace ) {
                entered[min( enteredCount, kPathMediumStackCapacity - 1u )] = surface.mMaterial;
                enteredCount = min( enteredCount + 1u, kPathMediumStackCapacity );
            }
            else if ( enteredCount > 0 && entered[enteredCount - 1] == surface.mMaterial ) {
                --enteredCount;
            }
            else if ( enclosingCount < kPathMediumStackCapacity ) {
                enclosing[enclosingCount++] = surface.mMaterial;
            }
        }

        origin = GetOffsetRayOrigin( surface, direction );
    }

    // The probe met the innermost medium first; the stack lists the outermost first.
    StoreBufferValue<uint>( table, kCameraMediaOffset * sizeof( uint ), enclosingCount );

    for ( uint i = 0; i < enclosingCount; ++i ) {
        StoreBufferValue<uint>( table, ( kCameraMediaOffset + 1 + i ) * sizeof( uint ), enclosing[enclosingCount - 1 - i] );
    }
}

[shader( "raygeneration" )]
void main() {
    LoadFrameParameters();

    uint64_t table = Parameters.mEnvironmentDistribution;

    if ( table == 0 ) {
        return;
    }

    uint2 index = DispatchRaysIndex().xy;
    uint2 size = DispatchRaysDimensions().xy;

    if ( size.y == kEnvironmentSize ) {
        FillCell( table, index );
    }
    else if ( size.x == kEnvironmentSize ) {
        uint row = index.x;
        float integral = BuildCdf( table, kEnvironmentFunctionOffset + row * kEnvironmentSize, kEnvironmentConditionalOffset + row * ( kEnvironmentSize + 1 ) );
        StoreSkyValue( table, kEnvironmentRowIntegralOffset + row, integral );
    }
    else {
        StoreSkyValue( table, kEnvironmentIntegralOffset, BuildCdf( table, kEnvironmentRowIntegralOffset, kEnvironmentMarginalOffset ) );
        FindCameraMedia( table );
    }
}
