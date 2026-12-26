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

// Which kinds of light each tile of 8 x 8 pixels needs ( base/LightingPass.slang ), one group per tile.
// Pixels without a surface end here: they keep the sky, or get the background's color.

#include "base/LightingPass.slang"

groupshared uint sKinds;

void WriteBackground( LightingFrame frame, uint2 pixel ) {
    if ( frame.mClearBackground != 0 ) {
        images[lightingParameters.mColor][pixel] = frame.mClearColor;
    }

    if ( lightingParameters.mSurfaceResponse != kInvalidTextureIndex ) {
        images[lightingParameters.mSurfaceResponse][pixel] = float4( 0.0 );
        images[lightingParameters.mEnvironmentSpecular][pixel] = float4( 0.0 );
    }
}

uint GetLightingKind( uint4 surface ) {
    if ( SurfaceStylized( GetPackedSurfaceModel( surface ) ) ) {
        return kLightingStylized;
    }

    return HasSurfaceLayers( surface ) ? kLightingLayered : kLightingBase;
}

[shader( "compute" )]
[numthreads( kSurfaceTileSize, kSurfaceTileSize, 1 )]
void main( uint3 thread : SV_DispatchThreadID, uint3 group : SV_GroupID, uint lane : SV_GroupIndex ) {
    if ( lane == 0 ) {
        sKinds = 0;
    }
    GroupMemoryBarrierWithGroupSync();

    uint2 pixel = thread.xy;
    LightingFrame frame = LoadBufferValue<LightingFrame>( lightingParameters.mFrame, 0 );
    uint2 size;
    surfaces[lightingParameters.mSurface].GetDimensions( size.x, size.y );

    if ( all( pixel < size ) ) {
        uint4 surface = surfaces[lightingParameters.mSurface].Load( int3( pixel, 0 ) );

        if ( HasSurface( surface ) ) {
            InterlockedOr( sKinds, 1u << GetLightingKind( surface ) );
        }
        else {
            WriteBackground( frame, pixel );
        }
    }

    GroupMemoryBarrierWithGroupSync();

    if ( lane != 0 ) {
        return;
    }

    uint kinds = sKinds;

    // The layered shader lights the everyday pixels of its tiles too.
    if ( ( kinds & ( 1u << kLightingLayered ) ) != 0 ) {
        kinds &= ~( 1u << kLightingBase );
    }

    for ( uint kind = 0; kind < kLightingKindCount; ++kind ) {
        if ( ( kinds & ( 1u << kind ) ) != 0 ) {
            AddSurfaceTile( lightingParameters.mLists, kind, group.xy );
        }
    }
}
