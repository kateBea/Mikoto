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

// Kelvin wakes over the camera's coast window. Moving interactors drop point sources along
// their path ( WaterSimulationModule::EmitWakeSources ); each source is an initial surface
// displacement of volume V that radiates deep-water gravity waves. Far from the source, the
// Cauchy-Poisson solution ( Lamb, Hydrodynamics, art. 255 ) is
//
//   eta( r, t ) ~ V g t^2 / ( 4 pi r^3 ) * cos( g t^2 / ( 4 r ) ),
//
// whose local wavenumber k = g t^2 / ( 4 r^2 ) grows with time at a fixed distance: waves
// disperse, long ones ahead. Summed over a straight path, the stationary-phase points of these
// rings form the Kelvin pattern, transverse and diverging waves inside the 19.47 degree wedge
// ( Lamb, art. 256 ), with no wake model of its own. Curved paths bend the pattern naturally.
//
// Mikoto's adaptations:
//   - r is softened by the source radius R, r' = sqrt( r^2 + R^2 ), so the core stays finite;
//   - waves shorter than the one-metre cells cannot be represented: the window W( k ) fades
//     them before the grid's Nyquist wavenumber pi;
//   - sources fade out over the last part of their lifetime;
//   - the sum is clamped, as the coast ripples are.
//
// The wave equation in WaterCoast_Comp stays the near-field response ( pushed water, impacts ).

#include "base/Water_Helpers.slang"

struct WakeParameters {
    Pointer mSurfaces;
    uint mSurface;
};

MKT_DECLARE_PUSH_CONSTANT( WakeParameters, parameters );

static const float kWakeGravity = 9.81;
static const float kWakeLifetime = 12.0;       // Seconds; keep in sync with kWaterWakeLifetime.
static const float kWakeFadeStart = 0.6;       // Fraction of the lifetime where fading starts.
static const float kWakeNyquist = 3.14159265;  // pi rad/m on one-metre cells.
static const float kWakeWindowStart = 0.35;    // Fractions of the Nyquist wavenumber where
static const float kWakeWindowEnd = 0.7;       // short waves fade out.
static const float kWakeMaximumHeight = 1.0;   // Metres.
static const float kWakeInverseFourPi = 0.0795774715;

[shader( "compute" )]
[numthreads( kWaterFftTile, kWaterFftTile, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    WaterSurface surface = LoadBufferValue<WaterSurface>( parameters.mSurfaces, parameters.mSurface * sizeof( WaterSurface ) );
    uint side = surface.mCoastRange.y;
    if ( any( thread.xy >= side ) ) {
        return;
    }

    float2 rest = surface.mCoastPatch.xy + ( float2( thread.xy ) + .5 ) * surface.mCoastPatch.zw;
    float2 horizontalScale = float2( length( mul( ( float3x3 )surface.mWorld, float3( 1, 0, 0 ) ) ),
        length( mul( ( float3x3 )surface.mWorld, float3( 0, 0, 1 ) ) ) );

    BufferReference<WaterWakeSource> sources = ( BufferReference<WaterWakeSource> )surface.mWakeSources;
    float height = 0;

    for ( uint index = 0; index < surface.mWakeRange.y; ++index ) {
        WaterWakeSource source = sources[surface.mWakeRange.x + index];
        float age = source.mPositionAge.z;
        float radius = source.mPositionAge.w;
        float2 offset = ( rest - source.mPositionAge.xy ) * horizontalScale;
        float distance = sqrt( dot( offset, offset ) + radius * radius );

        // Local wavenumber of the dispersing ring at this distance and age.
        float phase = kWakeGravity * age * age / ( 4 * distance );
        float wavenumber = phase / distance;
        float window = 1 - smoothstep( kWakeWindowStart * kWakeNyquist, kWakeWindowEnd * kWakeNyquist, wavenumber );
        if ( window <= 0 ) {
            continue;
        }

        float fade = 1 - smoothstep( kWakeFadeStart * kWakeLifetime, kWakeLifetime, age );
        float amplitude = source.mStrength.x * kWakeInverseFourPi * kWakeGravity * age * age / ( distance * distance * distance );
        height += amplitude * cos( phase ) * window * fade;
    }

    RWBufferReference<float4> output = ( RWBufferReference<float4> )surface.mWakeField;
    output[surface.mCoastRange.x + thread.y * side + thread.x] = float4( clamp( height, -kWakeMaximumHeight, kWakeMaximumHeight ), 0, 0, 0 );
}
