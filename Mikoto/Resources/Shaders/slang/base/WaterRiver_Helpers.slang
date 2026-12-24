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

// Rivers: a strip of quads along the river's course ( scene::RiverCourse ), whose points carry the flow.
// Ripples and foam move with the flow in two layers. Each layer slides downstream for one period and
// starts over while the other one hides it, so nothing ever stretches ( Vlachos, "Water Flow in
// Portal 2", SIGGRAPH 2010 ).

#pragma once
#include "WaterNormal_Helpers.slang"
#include "WaterPattern_Helpers.slang"

static const float kRiverPeriod = 2.4;          // Seconds a layer slides before it starts over.
static const float kRiverPhaseScale = .13;      // The layers start over at different times in patches this many cycles per metre.
static const float kRiverRippleDepth = .4;      // Metres of water where ripples reach their full height.
static const float kRiverFallSlope = .8;        // From this slope on the water starts to come apart,
static const float kRiverSheetSlope = 2.5;      // and here it is a falling sheet.
static const float2 kRiverStreaks = float2( 3.0, .35 );// Cells of the falling streaks per metre, across and along.
static const float kRiverRapidsStart = 2.0;     // Metres per second where fast water whitens,
static const float kRiverRapidsEnd = 6.0;       // and where it is white.

// Matches RiverVertexGPU in WaterSimulationModule.cc.
struct RiverVertex {
    float4 mPosition;// World position, metres from the middle.
    float4 mFlow;    // Velocity XZ in metres per second, foam, depth in metres.
    float4 mPlace;   // Slope of the surface along X and Z, share of the half width, metres from the source.
    float4 mJoin;    // How much it is the water it starts in, and the one it ends in; reserved.
};

RiverVertex LoadRiverVertex( WaterSurface surface, uint row, uint column ) {
    return LoadBufferValue<RiverVertex>( surface.mRiver, ( row * surface.mRiverGrid.y + column ) * sizeof( RiverVertex ) );
}

// Corner @p vertexID of the strip, six to a quad.
RiverVertex GetRiverCorner( WaterSurface surface, uint vertexID ) {
    uint quad = vertexID / 6;
    uint2 corner = kWaterQuadCorners[vertexID % 6];
    uint quads = surface.mRiverGrid.y - 1;
    return LoadRiverVertex( surface, quad / quads + corner.y, quad % quads + corner.x );
}

struct RiverLayers {
    float2 mFirst; // What to add to a place for each layer,
    float2 mSecond;
    float mShare;  // and how much of the second shows.
};

RiverLayers GetRiverLayers( float2 position, float2 flow, float time ) {
    float2 cell = position * kRiverPhaseScale;
    float phase = time / kRiverPeriod + .5 * ( sin( cell.x + 1.7 * cell.y ) + sin( 1.3 * cell.y - .6 * cell.x ) );
    float first = frac( phase );
    float second = frac( phase + .5 );

    RiverLayers layers;
    layers.mFirst = -flow * ( first - .5 ) * kRiverPeriod;
    // Far from the first layer, so the two never show the same ripple twice.
    layers.mSecond = -flow * ( second - .5 ) * kRiverPeriod + float2( 7.3, 3.1 );
    layers.mShare = abs( 1 - 2 * first );
    return layers;
}

float3 GetRiverDisplacement( WaterSurface surface, float2 position, float2 flow, float footprint ) {
    if ( surface.mSimulation.z != kWaterSimulationFft ) {
        return 0;
    }

    RiverLayers layers = GetRiverLayers( position, flow, surface.mBounds.w );
    return lerp( GetWaterFftDisplacement( surface, surface.mDisplacementField, position + layers.mFirst, footprint ),
        GetWaterFftDisplacement( surface, surface.mDisplacementField, position + layers.mSecond, footprint ), layers.mShare );
}

void GetRiverNormalTangents( WaterSurface surface, float2 position, float2 flow, float2 positionDx, float2 positionDy,
    out float3 tangentX, out float3 tangentZ, out float3 slopeVariance ) {
    tangentX = float3( 1, 0, 0 );
    tangentZ = float3( 0, 0, 1 );
    slopeVariance = 0;

    if ( surface.mSimulation.z != kWaterSimulationFft ) {
        return;
    }

    RiverLayers layers = GetRiverLayers( position, flow, surface.mBounds.w );
    // Two independent layers mixed half and half are flatter than either: keep the ripples' strength.
    float strength = 1 / length( float2( 1 - layers.mShare, layers.mShare ) );

    for ( uint layer = 0; layer < 2; ++layer ) {
        float share = ( layer == 0 ? 1 - layers.mShare : layers.mShare ) * strength;
        float3 tx;
        float3 tz;
        float3 variance;
        float foam;
        GetWaterFftNormalTangents( surface, surface.mGradientField, position + ( layer == 0 ? layers.mFirst : layers.mSecond ), positionDx, positionDy,
            tx, tz, variance, foam );
        tangentX += ( tx - float3( 1, 0, 0 ) ) * share;
        tangentZ += ( tz - float3( 0, 0, 1 ) ) * share;
        slopeVariance += variance * share * share;
    }
}

// How much of the river is white: along the banks, where it runs fast, behind what stands in it and
// where the baked flow says so; falling water comes apart into streaks.
float GetRiverFoam( WaterSurface surface, float2 position, float2 flow, float baked, float depth, float slope, float2 place ) {
    float speed = length( flow );
    float bank = smoothstep( .7, 1.0, abs( place.x ) ) + ( 1 - smoothstep( 0, .35, depth ) );
    float coverage = max( baked, saturate( bank ) * surface.mRiverLook.x * saturate( .4 + .4 * speed ) );
    coverage = max( coverage, smoothstep( kRiverRapidsStart, kRiverRapidsEnd, speed ) * surface.mRiverLook.y );

    BufferReference<WaterInteractor> interactors = ( BufferReference<WaterInteractor> )surface.mInteractors;
    float2 downstream = flow / max( speed, .01 );

    for ( uint index = 0; index < surface.mInteractorRange.y; ++index ) {
        WaterInteractor interactor = interactors[surface.mInteractorRange.x + index];
        float radius = interactor.mPositionRadius.w;
        float2 relative = position - interactor.mPositionRadius.xz;
        // The wake is a strip downstream that widens and fades.
        float along = dot( relative, downstream );
        float length = radius * ( 2 + 2 * speed );
        float across = abs( relative.x * downstream.y - relative.y * downstream.x ) / ( radius * ( 1.1 + .4 * saturate( along / length ) ) );
        coverage = max( coverage, smoothstep( 1.0, .6, across ) * smoothstep( -1.3 * radius, -.6 * radius, along ) * saturate( 1 - along / length ) *
            saturate( speed ) * interactor.mPreviousFoam.z );
    }

    if ( slope > kRiverFallSlope ) {
        float2 streak = float2( place.x * kRiverStreaks.x * 3, ( place.y - surface.mBounds.w * speed ) * kRiverStreaks.y );
        float2 cells = WaterCells( streak, 0, 5 );
        float sheet = smoothstep( kRiverFallSlope, kRiverSheetSlope, slope );
        coverage = max( coverage, sheet * ( .55 + .45 * smoothstep( .1, .6, cells.y - cells.x ) ) );
    }

    return saturate( coverage );
}
