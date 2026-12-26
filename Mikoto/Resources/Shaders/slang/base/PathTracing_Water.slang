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

// Traced water ( RaySurfaceKind::eWater, RayTracingWaterSurface_Comp ): the mesh a ray meets only holds the
// waves its grid can, so a hit takes the rest from the simulation itself, as raster water does
// ( WaterPlane_Frag ): the waves' normal over the ray's footprint, the roughness of the waves too small to
// see, detail normals and foam.

#pragma once

#include "NormalMap_Helpers.slang"
#include "WaterDry_Helpers.slang"
#include "WaterMedium_Helpers.slang"
#include "WaterRiver_Helpers.slang"

static const float kTracedWaterCutoff = 0.5;
static const float3 kTracedFoamColor = float3( 0.92, 0.96, 1.0 );
static const float kTracedFoamRoughness = 0.9;
static const float kMostTracedFoam = 0.98;

WaterSurface LoadTracedWater( InstanceRecord placement ) {
    return LoadBufferValue<WaterSurface>( Parameters.mWaterSurfaces, GetSurfaceRecord( placement ) * sizeof( WaterSurface ) );
}

bool IsTracedWater( InstanceRecord placement ) {
    return kPathWater && IsSurfaceInstance( placement ) && GetSurfaceKind( placement ) == RaySurfaceWater && Parameters.mWaterSurfaces != 0;
}

// The rest position whose wave is at @p local ( GetWaterDepthBelowWaves ).
float2 GetTracedWaterRest( WaterSurface water, float2 local ) {
    static const uint kSteps = 2;
    float2 rest = local;

    if ( water.mSimulation.z == kWaterSimulationFft ) {
        for ( uint step = 0; step < kSteps; ++step ) {
            rest = local - GetWaterFftDisplacement( water, water.mDisplacementField, rest, 0 ).xz * WaterWaveWeight( water, rest );
        }
    }

    return rest;
}

// @p indices name the triangle's points on the surface's grid; a river's are its strip's.
void ApplyTracedWater( inout Surface surface, WaterSurface water, uint3 indices, float3 weights, float3 worldDx, float3 worldDy ) {
    float3 tangentX;
    float3 tangentZ;
    float3 variance;
    float foam = 0;
    float2 rest;
    float footprint = max( length( worldDx ), length( worldDy ) );

    if ( ( water.mGeometry.w & kWaterRiver ) != 0 ) {
        uint columns = water.mRiverGrid.y;
        float4 flow = 0;
        float4 place = 0;

        for ( uint corner = 0; corner < 3; ++corner ) {
            RiverVertex vertex = LoadRiverVertex( water, indices[corner] / columns, indices[corner] % columns );
            flow += vertex.mFlow * weights[corner];
            place += vertex.mPlace * weights[corner];
        }

        rest = surface.mPosition.xz;
        GetRiverNormalTangents( water, rest, flow.xy, worldDx.xz, worldDy.xz, tangentX, tangentZ, variance );
        float ripples = smoothstep( 0, kRiverRippleDepth, flow.w );
        tangentX = float3( 1, 0, 0 ) + ( tangentX - float3( 1, 0, 0 ) ) * ripples + float3( 0, place.x, 0 );
        tangentZ = float3( 0, 0, 1 ) + ( tangentZ - float3( 0, 0, 1 ) ) * ripples + float3( 0, place.y, 0 );
        float coverage = GetRiverFoam( water, rest, flow.xy, flow.z, flow.w, length( place.xy ), place.zw );
        RiverLayers layers = GetRiverLayers( rest, flow.xy, water.mBounds.w );
        foam = lerp( WaterFoam( coverage, rest + layers.mFirst, water.mBounds.w, footprint ),
            WaterFoam( coverage, rest + layers.mSecond, water.mBounds.w, footprint ), layers.mShare );
    }
    else {
        rest = GetTracedWaterRest( water, mul( water.mWorldToLocal, float4( surface.mPosition, 1 ) ).xz );
        float2 restDx = mul( ( float3x3 )water.mWorldToLocal, worldDx ).xz;
        float2 restDy = mul( ( float3x3 )water.mWorldToLocal, worldDy ).xz;
        float seaFoam = 0;

        if ( water.mSimulation.z == kWaterSimulationFft ) {
            GetWaterFftNormalTangents( water, water.mGradientField, rest, restDx, restDy, tangentX, tangentZ, variance, seaFoam );
        }
        else {
            GetWaterWaveNormalTangents( water, water.mWaveField, rest, restDx, restDy, tangentX, tangentZ, variance );
        }

        float weight = WaterWaveWeight( water, rest );
        tangentX = float3( 1, 0, 0 ) + ( tangentX - float3( 1, 0, 0 ) ) * weight;
        tangentZ = float3( 0, 0, 1 ) + ( tangentZ - float3( 0, 0, 1 ) ) * weight;
        variance *= weight * weight;

        // Ripples from objects, and wakes.
        float2 step = water.mCoastPatch.zw * .5;
        tangentX.y += ( WaterInteractionHeight( water, rest + float2( step.x, 0 ) ) - WaterInteractionHeight( water, rest - float2( step.x, 0 ) ) ) / ( 2 * step.x );
        tangentZ.y += ( WaterInteractionHeight( water, rest + float2( 0, step.y ) ) - WaterInteractionHeight( water, rest - float2( 0, step.y ) ) ) / ( 2 * step.y );

        float jacobian = tangentX.x * tangentZ.z - tangentX.z * tangentZ.x;
        float crest = ( water.mGeometry.w & kWaterSeaFoam ) != 0 ? saturate( seaFoam ) * weight : pow( saturate( 1 - jacobian ), 4 );
        float coverage = crest * water.mOptics.w;

        if ( ( water.mGeometry.w & kWaterShoreFoam ) != 0 ) {
            float shore = saturate( 1 - max( WaterBedDepth( water, rest ), 0 ) / max( water.mCoast.x, .01 ) ) * water.mCoast.y;
            coverage += WaterPersistentFoam( water, rest, shore );
        }

        foam = WaterFoam( saturate( coverage ), rest, water.mBounds.w, footprint );
    }

    float2 metres = rest * float2( length( mul( ( float3x3 )water.mWorld, float3( 1, 0, 0 ) ) ), length( mul( ( float3x3 )water.mWorld, float3( 0, 0, 1 ) ) ) );

    if ( water.mArtTextures.y != 0xffffffffu ) {
        float2 uv = ( metres - water.mArtScroll.xy * water.mBounds.w ) * water.mArtSettings.z;
        float3 detail = UnpackNormal( GetMaterialTexture( water.mArtTextures.y )
            .SampleGrad( RaySamplers[NonUniformResourceIndex( water.mArtTextures.z )], uv, worldDx.xz * water.mArtSettings.z, worldDy.xz * water.mArtSettings.z ).xy );
        float2 slope = -detail.xy / max( detail.z, .2 ) * water.mArtSettings.w;
        tangentX.y += slope.x;
        tangentZ.y += slope.y;
    }

    if ( water.mArtTextures.x != 0xffffffffu ) {
        float2 uv = ( metres - water.mArtScroll.xy * water.mBounds.w ) * water.mArtSettings.x;
        float mask = GetMaterialTexture( water.mArtTextures.x )
            .SampleGrad( RaySamplers[NonUniformResourceIndex( water.mArtTextures.z )], uv, worldDx.xz * water.mArtSettings.x, worldDy.xz * water.mArtSettings.x ).r;
        foam *= lerp( 1.0, pow( saturate( mask ), water.mArtSettings.y ), water.mArtScroll.z );
    }

    float3 normal = cross( mul( ( float3x3 )water.mWorld, tangentZ ), mul( ( float3x3 )water.mWorld, tangentX ) );
    normal = normalize( normal );
    surface.mNormal = dot( normal, surface.mGeometricNormal ) < 0 ? -normal : normal;

    // Waves smaller than the footprint spread the reflection instead: their slopes' variance adds to
    // GGX's alpha squared.
    float roughness = surface.mOpenPbr.mSpecularRoughness;
    roughness = sqrt( sqrt( saturate( roughness * roughness * roughness * roughness + .5 * ( variance.x + variance.y ) ) ) );

    // Foam is a white, rough surface over the water.
    surface.mOpenPbr.mSpecularRoughness = lerp( roughness, kTracedFoamRoughness, foam );
    // A little stays water, so rays still enter and leave its body here.
    surface.mOpenPbr.mTransmissionWeight *= 1 - kMostTracedFoam * foam;
    surface.mOpenPbr.mBaseColor = lerp( surface.mOpenPbr.mBaseColor, kTracedFoamColor, foam );
}
