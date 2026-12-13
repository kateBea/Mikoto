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

// Shades a raster strand ( HairModule ): far-field hair scattering ( base/HairRaster_Helpers )
// for every punctual light, times the groom's self-shadowing ( its density grid ), the sun's
// cascades and cloud shadows, plus image-based ambient light through the hair's own density.
//
// Strands are blended, not dithered: every fragment carries its coverage ( the strand's true
// width over its drawn width, Hair_Vert ) as opacity into weighted blended order-independent
// transparency ( McGuire and Bavoil 2013, "Weighted Blended Order-Independent Transparency" ).
// With alpha_i the coverage, C_i the shaded colour and z_i the view depth of fragment i,
// the accumulate entry adds
//
//   A   += ( w_i alpha_i C_i, w_i alpha_i ),   w_i = clamp( 10 / ( 1e-5 + ( z / 5 )^2 + ( z / 200 )^6 ), 1e-2, 3e3 )
//   L   += -ln( 1 - alpha_i )
//
// and TransparencyResolve_Frag lays C = A.rgb / A.a over the scene with opacity 1 - exp( -L ),
// the product of every fragment's 1 - alpha_i. The weight ( the paper's equation 7 ) favours
// near fragments, standing in for sorting. Summing logarithms keeps both targets additive.
//
// With the scene's order-independent transparency on ( TransparencyModule, phase 36 ), strands
// share its targets and its grid: the occupancy and splat stages put their coverage into the
// grid, and the weight becomes coverage times the grid's transmittance in front of the
// fragment ( base/Transparency_Helpers ), so hair, glass and smoke order correctly together.
//
// HairDepth_Frag runs afterwards: where the hair is mostly opaque, its nearest fragment writes
// depth, so fog, depth of field and later passes see the hair.

#include "base/HairRaster_Helpers.slang"
#include "base/PunctualLighting_Helpers.slang"
#include "base/Atmosphere_Helpers.slang"
#include "base/Clouds_Helpers.slang"
#include "base/TerrainLighting_Helpers.slang"
#include "base/Transparency_Helpers.slang"

static const float kRootDarkening = 0.35;// ambient lost at the root, where the hair is densest

// McGuire and Bavoil's depth weight ( equation 7 ): view depths in metres.
static const float kWeightScale = 10.0;
static const float kWeightNear = 5.0;
static const float kWeightFar = 200.0;
static const float kWeightBias = 1e-5;
static const float kWeightMinimum = 1e-2;
static const float kWeightMaximum = 3e3;

// Coverage is capped below 1, so -ln( 1 - alpha ) stays finite.
static const float kMaximumCoverage = 0.999;

float BlendWeight( float depth ) {
    float near = depth / kWeightNear;
    float far = depth / kWeightFar;
    return clamp( kWeightScale / ( kWeightBias + near * near + pow( far, 6.0 ) ), kWeightMinimum, kWeightMaximum );
}

float3 ShadeStrand( HairVaryings input ) {
    HairGroomRecord groom = LoadHairGroom( parameters.mGrooms, parameters.mGroom );
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );

    float3 world = input.mWorld;
    float3 tangent = normalize( input.mTangent );
    float3 view = normalize( camera.mViewPosition.xyz - world );
    float3 normal = normalize( view - tangent * dot( tangent, view ) + 1e-6 );
    float depth = -mul( camera.mViewMatrix, float4( world, 1 ) ).z;

    float3 color = groom.mColor.rgb;
    float eta = groom.mAbsorption.w;
    float betaM = groom.mRoughness.x;
    float alpha = groom.mRoughness.z;

    // TerrainSunShadow reads the shadow records through a terrain surface record.
    TerrainSurfaceData shadowSource = ( TerrainSurfaceData )0;
    shadowSource.mLighting = float4( float( parameters.mLightCount ), 0, float( parameters.mShadowRecords ), 0 );
    shadowSource.mShadowBuffer = parameters.mShadows;

    float3 radiance = 0.0;

    for ( uint index = 0; index < parameters.mLightCount; ++index ) {
        LightInfo light = LoadBufferValue<LightInfo>( parameters.mLights, index * sizeof( LightInfo ) );

        if ( light.mActiveLightType == LIGHT_TYPE_INACTIVE || light.mActiveLightType == LIGHT_TYPE_AREA ) {
            continue;
        }

        float3 delta = light.mPosition.xyz - world;
        float distance = max( length( delta ), .001 );
        float3 l = light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL ? normalize( -light.mDirection.xyz ) : delta / distance;
        float attenuation = light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL ? 1 : pow( saturate( 1 - pow( distance / max( light.mRadius, .001 ), 4 ) ), 2 ) / ( distance * distance );

        if ( light.mActiveLightType == LIGHT_TYPE_SPOT ) {
            attenuation *= GetSpotConeAttenuation( dot( -l, normalize( light.mDirection.xyz ) ), light.mCutOff, light.mOuterCutOff );
        }

        float3 incoming = light.mDiffuse.rgb * light.mIntensity * attenuation;

        if ( light.mDirection.w > .5 && camera.mAtmosphere != 0 ) {
            AtmosphereData atmosphere = LoadBufferValue<AtmosphereData>( camera.mAtmosphere, 0 );
            incoming = AtmosSurfaceSun( atmosphere, world, terrainTextures[camera.mAtmosphereTransmittance], terrainSamplers[camera.mAtmosphereSampler] );
        }

        if ( light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL ) {
            incoming *= CloudSurfaceShadow( camera.mClouds, world, l ) * TerrainSunShadow( shadowSource, light, world, normal, depth, input.mPosition.xyz, false, false );
        }

        if ( !any( incoming > 0.0 ) ) {
            continue;
        }

        float3 selfShadow = HairShadowTransmittance( parameters.mDensity, groom, world, l );
        float shadow = dot( selfShadow, float3( 1.0 / 3.0 ) );
        radiance += incoming * selfShadow * HairShading( tangent, l, view, color, eta, betaM, alpha, shadow );
    }

    // Ambient: irradiance about the view-facing normal, through the hair above the fibre.
    if ( parameters.mEnvironment.z != 0 ) {
        float3 skyNormal = normalize( float3( normal.x, abs( normal.y ) + .35, normal.z ) );
        float3 irradiance = terrainEnvironments[parameters.mEnvironment.x].SampleLevel( terrainSamplers[parameters.mEnvironment.y], skyNormal, 0 ).rgb;
        float3 occlusion = HairShadowTransmittance( parameters.mDensity, groom, world, skyNormal );
        float root = lerp( 1.0 - kRootDarkening, 1.0, input.mStrand.y );
        radiance += sqrt( color ) * irradiance * parameters.mEnvironmentIntensity * occlusion * root / kHairPi;
    }

    return max( radiance, 0.0 );
}

struct HairAccumulation {
    float4 mColor : SV_Target0;     // sum of w alpha C, sum of w alpha
    float4 mExtinction : SV_Target1;// sum of -ln( 1 - alpha ), per channel; coverage in a ( base/Transparency_Helpers )
};

[shader( "fragment" )]
[earlydepthstencil]
HairAccumulation main( HairVaryings input ) {
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    float coverage = clamp( input.mStrand.x, 0.0, kMaximumCoverage );
    float depth = -mul( camera.mViewMatrix, float4( input.mWorld, 1 ) ).z;
    float extinction = -log( 1.0 - coverage );
    bool grid = TransparencyEnabled( camera.mTransparency );
    TransparencyFrame frame = grid ? LoadTransparencyFrame( camera.mTransparency ) : ( TransparencyFrame )0;

    // The grid's stages draw no colour.
    HairAccumulation output = ( HairAccumulation )0;

    if ( parameters.mStage == kTransparencyStageOccupancy ) {
        TransparencyMarkOccupied( frame, depth );
        return output;
    }

    if ( parameters.mStage == kTransparencyStageSplat ) {
        TransparencySplat( frame, input.mPosition.xy, depth, float3( extinction ) );
        return output;
    }

    if ( grid && TransparencyHidden( frame, input.mPosition.xy, depth ) ) {
        discard;
    }

    float weight = grid ? TransparencyWeight( frame, input.mPosition.xy, depth, coverage ) : coverage * BlendWeight( depth );
    output.mColor = float4( ShadeStrand( input ) * weight, weight );
    // Hair filters no colour: its coverage extinction equals the per-channel one.
    output.mExtinction = float4( float3( extinction ), extinction );
    return output;
}

