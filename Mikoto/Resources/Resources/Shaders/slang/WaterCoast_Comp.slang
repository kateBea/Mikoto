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

// Local, camera-windowed wave equation plus foam transport. FFT ocean shape is
// world-owned; these small perturbations and their history remain per view.
#include "base/Water_Helpers.slang"

struct CoastParameters {
    Pointer mSurfaces;
    Pointer mWaves;
    Pointer mDisplacement;
    Pointer mGradients;
    Pointer mInput;
    Pointer mOutput;
    uint mSurface;
    uint mStep;
    uint mStepCount;
};

struct WaterInteractor {
    float4 mPositionRadius;
    float4 mVelocityStrength;
    float4 mPreviousFoam;
};

MKT_DECLARE_PUSH_CONSTANT( CoastParameters, parameters );

static const float kMaximumInteractionHeight = 2.0;

float4 ReadCoastState( WaterSurface surface, float2 rest ) {
    float2 origin = parameters.mStep == 0 ? surface.mCoastPrevious.xy : surface.mCoastPatch.xy;
    float2 grid = ( rest - origin ) / surface.mCoastPatch.zw;
    if ( ( parameters.mStep == 0 && surface.mCoastPrevious.w != 0 ) || any( grid < .5 ) || any( grid > surface.mCoastRange.y - 1.5 ) ) {
        return 0;
    }
    return WaterCoastLookup( parameters.mInput, surface, rest, origin );
}

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    WaterSurface surface = LoadBufferValue<WaterSurface>( parameters.mSurfaces, parameters.mSurface * sizeof( WaterSurface ) );
    uint side = surface.mCoastRange.y;
    if ( any( thread.xy >= side ) ) {
        return;
    }
    float delta = surface.mCoastPrevious.z / parameters.mStepCount;
    float2 cell = surface.mCoastPatch.zw;
    float2 rest = surface.mCoastPatch.xy + ( float2( thread.xy ) + .5 ) * cell;
    float4 old = ReadCoastState( surface, rest );
    float bed = parameters.mStep == 0 ? WaterBedDepth( surface, rest ) : old.x;
    if ( bed < -.05 || ( ( surface.mGeometry.w & 64u ) == 0 && ( any( rest < 0 ) || any( rest > surface.mBounds.xy ) ) ) ) {
        RWBufferReference<float4> output = ( RWBufferReference<float4> )parameters.mOutput;
        output[surface.mCoastRange.x + thread.y * side + thread.x] = float4( bed, 0, 0, 0 );
        return;
    }
    float weight = smoothstep( 0, max( surface.mCoastSettings.y, .1 ), bed );
    float verticalScale = length( mul( ( float3x3 )surface.mWorld, float3( 0, 1, 0 ) ) );
    float2 horizontalScale = float2( length( mul( ( float3x3 )surface.mWorld, float3( 1, 0, 0 ) ) ), length( mul( ( float3x3 )surface.mWorld, float3( 0, 0, 1 ) ) ) );
    float3 displacement = 0;
    float3 tx = float3( 1, 0, 0 );
    float3 tz = float3( 0, 0, 1 );
    float2 orbitalVelocity = 0;
    if ( surface.mSimulation.z == kWaterSimulationFft ) {
        displacement = GetWaterFftDisplacement( surface, parameters.mDisplacement, rest, 0 );
        for ( uint cascade = 0; cascade < uint( surface.mFft.w ); ++cascade ) {
            WaterFftSample sample = GetWaterFftSample( rest, surface.mFft[cascade] );
            uint offset = GetWaterFftGradientPatchOffset( surface.mSimulation.w + cascade * kWaterFftSampleCount );
            tx += SampleWaterFft( parameters.mGradients, offset, sample, kWaterFftGradientComponents ).xyz - float3( 1, 0, 0 );
            tz += SampleWaterFft( parameters.mGradients, offset + 1, sample, kWaterFftGradientComponents ).xyz - float3( 0, 0, 1 );
            orbitalVelocity += SampleWaterFft( parameters.mGradients, offset + 2, sample, kWaterFftGradientComponents ).yz * horizontalScale;
        }
    }
    else {
        float3 position;
        EvaluateWater( float3( rest.x, 0, rest.y ), surface, parameters.mWaves, position, tx, tz );
        displacement = position - float3( rest.x, 0, rest.y );
    }
    float wetDepth = bed + displacement.y * weight * verticalScale;
    bool wet = wetDepth >= -.05 && ( ( surface.mGeometry.w & 64u ) != 0 || ( all( rest >= 0 ) && all( rest <= surface.mBounds.xy ) ) );

    float4 left = ReadCoastState( surface, rest - float2( cell.x, 0 ) );
    float4 right = ReadCoastState( surface, rest + float2( cell.x, 0 ) );
    float4 down = ReadCoastState( surface, rest - float2( 0, cell.y ) );
    float4 up = ReadCoastState( surface, rest + float2( 0, cell.y ) );
    float acceleration = 0;
    float contactFoam = 0;
    float2 contactFlow = 0;
    BufferReference<WaterInteractor> interactions = ( BufferReference<WaterInteractor> )surface.mInteractors;
    for ( uint index = 0; index < surface.mInteractorRange.y; ++index ) {
        WaterInteractor contact = interactions[surface.mInteractorRange.x + index];
        float radius = contact.mPositionRadius.w;
        float2 position = contact.mPositionRadius.xz;
        float2 motion = ( position - contact.mPreviousFoam.xy ) * horizontalScale;
        float2 relative = ( rest - contact.mPreviousFoam.xy ) * horizontalScale;
        // A swept sphere leaves a continuous wake when a fast actor crosses cells.
        float along = saturate( dot( relative, motion ) / max( dot( motion, motion ), .0001 ) );
        float2 radial = relative - motion * along;
        float distanceSquared = dot( radial, radial ) / ( radius * radius );
        float immersion = 1 - saturate( abs( contact.mPositionRadius.y * verticalScale - displacement.y * weight * verticalScale ) / radius );
        if ( distanceSquared > 9 || immersion == 0 ) {
            continue;
        }
        float mask = exp( -distanceSquared * 2 ) * immersion;
        float3 velocity = contact.mVelocityStrength.xyz;
        // A horizontal dipole pushes water ahead and pulls it behind, without a
        // permanent sea-level offset. Vertical motion generates impact rings.
        float2 centred = ( rest - position ) * horizontalScale / radius;
        acceleration += mask * contact.mVelocityStrength.w *
            ( 3 * dot( centred, velocity.xz ) - 2 * velocity.y );
        contactFoam += mask * length( velocity ) * contact.mPreviousFoam.z;
        contactFlow += mask * velocity.xz;
    }

    // A damped linear wave equation, not a nonlinear breaking-water solver.
    // Metre-spaced cells, c <= 8m/s and dt <= .04s satisfy the 2D CFL limit.
    // Each substep reads a distinct buffer; shore/patch edges absorb outgoing waves.
    // Dynamic waves layered over FFT: https://crest.readthedocs.io/en/4.14/user/ocean-simulation.html#dynamic-waves
    float laplacian = left.z + right.z + down.z + up.z - 4 * old.z;
    float edge = min( min( thread.x, thread.y ), min( side - 1 - thread.x, side - 1 - thread.y ) );
    float damping = surface.mDynamics.y + 3 * ( 1 - smoothstep( 2, 20, edge ) ) + 1 / max( bed + 1, 1 );
    float velocity = ( old.w + ( surface.mDynamics.x * surface.mDynamics.x * laplacian + acceleration ) * delta ) * exp( -damping * delta );
    float height = clamp( old.z + velocity * delta, -kMaximumInteractionHeight, kMaximumInteractionHeight );
    if ( !wet || surface.mDynamics.x == 0 ) {
        height = 0;
        velocity = 0;
    }

    // Backtrace foam with the local orbital/contact velocity, then mix a positive
    // diffusion stencil. The exponential blend stays bounded at low frame rates.
    // Rare's feedback/dispersal mask is a reference; local velocity replaces a
    // uniform drift and an optional artist mask is applied by the surface shader.
    // https://history.siggraph.org/wp-content/uploads/2022/09/2018-Talks-Ang_The-Technical-Art-of-Sea-of-Thieves.pdf
    float2 flow = surface.mCoastSettings.zw * surface.mCoast.z + surface.mDynamics.w * orbitalVelocity + contactFlow;
    flow = clamp( flow, -12.0, 12.0 );
    float2 advected = rest - flow * delta * cell;
    float retained = ReadCoastState( surface, advected ).y;
    float spread = .25 * ( left.y + right.y + down.y + up.y );
    retained = lerp( retained, spread, 1 - exp( -4 * surface.mDynamics.z * delta ) );
    tx = float3( 1, 0, 0 ) + ( tx - float3( 1, 0, 0 ) ) * weight;
    tz = float3( 0, 0, 1 ) + ( tz - float3( 0, 0, 1 ) ) * weight;
    float compression = 1 - smoothstep( .55, .88, tx.x * tz.z - tx.z * tz.x );
    float shore = ( surface.mGeometry.w & 4 ) != 0 ? saturate( 1 - max( wetDepth, 0.0 ) / surface.mCoast.x ) * surface.mCoast.y : 0;
    float source = max( compression * surface.mOptics.w, shore );
    float lifetime = max( surface.mCoastSettings.x, .1 );
    float foam = lerp( source, retained, exp( -delta / lifetime ) );
    foam += ( 1 - foam ) * ( 1 - exp( -contactFoam * delta ) );
    if ( parameters.mStep == 0 && surface.mCoastPrevious.w != 0 ) {
        foam = source;// Prewarm new/invalidated history, while ripples start flat.
    }
    RWBufferReference<float4> output = ( RWBufferReference<float4> )parameters.mOutput;
    output[surface.mCoastRange.x + thread.y * side + thread.x] = float4( bed, wet ? saturate( foam ) : 0, height, velocity );
}
