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

// Lays a raster strand into the picture ( HairModule ). Its light was worked out at its points before
// ( HairShade_Comp ); in between it changes too little to see.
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
// With the scene's order-independent transparency on ( TransparencyModule ), strands
// share its targets and its grid: the occupancy and splat stages put their coverage into the
// grid, and the weight becomes coverage times the grid's transmittance in front of the
// fragment ( base/Transparency_Helpers ), so hair, glass and smoke order correctly together.
//
// HairDepth_Frag runs afterwards: where the hair is mostly opaque, its nearest fragment writes
// depth, so fog, depth of field and later passes see the hair.

#include "base/AirLight.slang"
#include "base/HairRaster_Helpers.slang"
#include "base/Transparency_Helpers.slang"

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

struct HairAccumulation {
    float4 mColor : SV_Target0;     // sum of w alpha C, sum of w alpha
    float4 mExtinction : SV_Target1;// sum of -ln( 1 - alpha ), per channel; coverage in a ( base/Transparency_Helpers )
};

[shader( "fragment" )]
[earlydepthstencil]
HairAccumulation main( HairVaryings input ) {
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    HairFragment fragment = GetHairFragment( input );
    float coverage = clamp( fragment.mCoverage, 0.0, kMaximumCoverage );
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
    float3 color = input.mRadiance * fragment.mBrightness;

    // Without the grid hair is laid over the picture before the air is, and gets it by its depth.
    if ( grid ) {
        color = ApplyAir( GetAirLight( camera, input.mPosition.xy / camera.mScreenDimensions.xy, input.mWorld ), color );
    }

    output.mColor = float4( color * weight, weight );
    // Hair filters no colour: its coverage extinction equals the per-channel one.
    output.mExtinction = float4( float3( extinction ), extinction );
    return output;
}

