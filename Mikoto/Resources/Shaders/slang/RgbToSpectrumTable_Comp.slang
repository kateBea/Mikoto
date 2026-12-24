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

// Builds the RGB-to-spectrum table of spectral path tracing once ( pbrt/SpectrumFit.slang ): one
// thread per table column ( x, y ) of one largest component ( the dispatch's z ). The first group
// also writes the CIE rows the path tracer samples ( pbrt/Spectrum.slang ).

#include "base/Base.slang"
#include "pbrt/SpectrumFit.slang"

struct RgbToSpectrumParameters {
    uint64_t mTable;
};

MKT_DECLARE_PUSH_CONSTANT( RgbToSpectrumParameters, parameters );

static const uint kRgbToSpectrumGroupSize = 8;
static const uint kRgbToSpectrumGroupThreads = kRgbToSpectrumGroupSize * kRgbToSpectrumGroupSize;

groupshared float3 gQuadratureWeights[kFitQuadratureSamples];
groupshared float3 gQuadratureWhite;

struct SharedQuadrature : IFitQuadrature {
    float3 Weight( uint k ) {
        return gQuadratureWeights[k];
    }

    float3 White() {
        return gQuadratureWhite;
    }
};

struct TableStore : IFitStore {
    uint64_t mTable;

    void Store( uint maxComponent, uint z, uint y, uint x, float3 coefficients ) {
        uint cell = ( ( maxComponent * kRgbToSpectrumResolution + z ) * kRgbToSpectrumResolution + y ) * kRgbToSpectrumResolution + x;
        uint offset = cell * kSigmoidCoefficientCount * sizeof( float );
        StoreBufferValue<float>( mTable, offset, coefficients.x );
        StoreBufferValue<float>( mTable, offset + sizeof( float ), coefficients.y );
        StoreBufferValue<float>( mTable, offset + 2 * sizeof( float ), coefficients.z );
    }
};

[shader( "compute" )]
[numthreads( kRgbToSpectrumGroupSize, kRgbToSpectrumGroupSize, 1 )]
void main( uint3 thread : SV_DispatchThreadID, uint3 group : SV_GroupID, uint local : SV_GroupIndex ) {
    for ( uint k = local; k < kFitQuadratureSamples; k += kRgbToSpectrumGroupThreads ) {
        float3 white;
        gQuadratureWeights[k] = GetFitQuadraturePoint( k, white );
    }

    if ( local == 0 ) {
        float3 white = float3( 0.0 );

        for ( uint k = 0; k < kFitQuadratureSamples; ++k ) {
            float3 share;
            GetFitQuadraturePoint( k, share );
            white += share;
        }

        gQuadratureWhite = white;
    }

    if ( all( group == 0 ) ) {
        for ( uint row = local; row < kCieTableSamples; row += kRgbToSpectrumGroupThreads ) {
            StoreBufferValue<float4>( parameters.mTable, kRgbToSpectrumCieOffset + row * sizeof( float4 ), kCieTable[row] );
        }
    }

    GroupMemoryBarrierWithGroupSync();

    if ( thread.x >= kRgbToSpectrumResolution || thread.y >= kRgbToSpectrumResolution || thread.z >= 3 ) {
        return;
    }

    SharedQuadrature quadrature;
    TableStore store;
    store.mTable = parameters.mTable;
    FitTableColumn( quadrature, store, thread.z, thread.y, thread.x );
}
