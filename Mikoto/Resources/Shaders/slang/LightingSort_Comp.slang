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
groupshared uint sIsUneven;

static const float kEvenTurn = 0.9995;     // between the normals of neighbors on the smoothest surface that shares light
static const float kEvenTurnRough = 0.995; // and on the roughest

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
    uint model = GetPackedSurfaceModel( surface );
    if ( model == SurfaceModelAnime ) {
        return kLightingAnime;
    }

    if ( SurfaceStylized( model ) ) {
        return kLightingStylized;
    }

    return HasSurfaceLayers( surface ) ? kLightingLayered : kLightingBase;
}

// Whether a pixel differs too much from the one of its quad that would be lit for it.
bool IsUneven( LightingFrame frame, uint2 pixel, uint4 surface ) {
    if ( !CanShareLight( surface ) ) {
        return true;
    }

    uint2 chosen = ( pixel & ~( kRateQuadSide - 1u ) ) + GetRateOffset( frame.mRateFlags );
    uint4 other = surfaces[lightingParameters.mSurface].Load( int3( chosen, 0 ) );
    float roughness = UnpackUnorm( surface.y, 22, 10 );

    if ( !HasSurface( other ) || roughness < kRateLeastRoughness || abs( roughness - UnpackUnorm( other.y, 22, 10 ) ) > kRateSameRoughness ||
         abs( UnpackUnorm( surface.x, 24, 8 ) - UnpackUnorm( other.x, 24, 8 ) ) > kRateSameMetalness ) {
        return true;
    }

    float distance = guides[lightingParameters.mDistance].Load( int3( pixel, 0 ) ).r;
    float otherDistance = guides[lightingParameters.mDistance].Load( int3( chosen, 0 ) ).r;
    float turn = dot( LoadGuideNormal( guides[lightingParameters.mNormal], int2( pixel ) ), LoadGuideNormal( guides[lightingParameters.mNormal], int2( chosen ) ) );
    return abs( distance - otherDistance ) > kRateSameDistance * distance || turn < lerp( kEvenTurn, kEvenTurnRough, roughness );
}

// How much the light differed around here in the last frame; the most when that isn't known.
float GetLastChange( LightingFrame frame, uint2 pixel, uint2 size ) {
    CameraInfo camera = LoadBufferValue<CameraInfo>( frame.mCamera, 0 );
    float3 world = CameraWorldFromView( camera, LoadGuidePosition( guides[lightingParameters.mDistance], int2( pixel ), camera ).xyz );
    float4 clip = mul( frame.mPreviousViewProjection, float4( world, 1.0 ) );
    float2 uv = float2( clip.x, -clip.y ) / clip.w * 0.5 + 0.5;

    if ( clip.w <= 0.0 || any( uv < 0.0 ) || any( uv >= 1.0 ) ) {
        return kRateMostChange;
    }

    // Shadows move: what is beside the tile counts, too.
    int2 tile = int2( uv * float2( size ) ) / int( kSurfaceTileSize );
    int2 last = int2( ( size - 1 ) / kSurfaceTileSize );
    float change = 0.0;

    for ( int y = -1; y <= 1; ++y ) {
        for ( int x = -1; x <= 1; ++x ) {
            change = max( change, guides[lightingParameters.mRateChange].Load( int3( clamp( tile + int2( x, y ), 0, last ), 0 ) ).r );
        }
    }

    return change * kRateMostChange;
}

[shader( "compute" )]
[numthreads( kSurfaceTileSize, kSurfaceTileSize, 1 )]
void main( uint3 thread : SV_DispatchThreadID, uint3 group : SV_GroupID, uint lane : SV_GroupIndex ) {
    if ( lane == 0 ) {
        sKinds = 0;
        sIsUneven = 0;
    }
    GroupMemoryBarrierWithGroupSync();

    uint2 pixel = thread.xy;
    LightingFrame frame = LoadBufferValue<LightingFrame>( lightingParameters.mFrame, 0 );
    uint2 size;
    surfaces[lightingParameters.mSurface].GetDimensions( size.x, size.y );

    bool mayShare = ( frame.mRateFlags & ( kRateEnabledBit | kRateHistoryBit ) ) == ( kRateEnabledBit | kRateHistoryBit );

    if ( any( pixel >= size ) ) {
        InterlockedOr( sIsUneven, 1u );
    }
    else {
        uint4 surface = surfaces[lightingParameters.mSurface].Load( int3( pixel, 0 ) );

        if ( HasSurface( surface ) ) {
            InterlockedOr( sKinds, 1u << GetLightingKind( surface ) );
        }

        if ( mayShare && IsUneven( frame, pixel, surface ) ) {
            InterlockedOr( sIsUneven, 1u );
        }

        if ( !HasSurface( surface ) ) {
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

    bool isShared = mayShare && sIsUneven == 0 && kinds == ( 1u << kLightingBase ) &&
        GetLastChange( frame, pixel + kSurfaceTileSize / 2, size ) < kRateLeastChange;

    if ( isShared ) {
        kinds = 0;
        AddSharedSurfaceTile( lightingParameters.mLists, kLightingShared, group.xy, kRateTilesPerGroup );
    }

    images[lightingParameters.mRates][group.xy] = float4( isShared ? 1.0 : 0.0, kinds != 0 ? 1.0 : 0.0, 0.0, 0.0 );

    for ( uint kind = 0; kind < kLightingShared; ++kind ) {
        if ( ( kinds & ( 1u << kind ) ) != 0 ) {
            AddSurfaceTile( lightingParameters.mLists, kind, group.xy );
        }
    }
}
