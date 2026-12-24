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

// Cloud phase functions, shared by the raster march ( Clouds_Lighting ) and the path tracer
// ( PathTracing_Clouds ). The scattering cosine mu is between the directions light travels before
// and after scattering, so mu = 1 is forward scattering.

#pragma once

#include "Clouds_Types.slang"

static const float kCloudInverseFourPi = 0.07957747154594767;// 1 / ( 4 pi ): phase functions integrate to 1.
static const float kCloudMaxAnisotropy = 0.95;
static const float kCloudMinimumPhaseDenominator = 1e-4;

// Henyey-Greenstein: p( mu ) = ( 1 - g^2 ) / ( 4 pi ( 1 + g^2 - 2 g mu )^( 3/2 ) ), for scattering
// cosine mu and anisotropy g ( Henyey and Greenstein, "Diffuse radiation in the Galaxy", 1941 ).
float CloudHenyeyGreenstein( float cosTheta, float g ) {
    g = clamp( g, -kCloudMaxAnisotropy, kCloudMaxAnisotropy );

    return kCloudInverseFourPi * ( 1 - g * g ) / pow( max( 1 + g * g - 2 * g * cosTheta, kCloudMinimumPhaseDenominator ), 1.5 );
}

// Draine: Henyey-Greenstein times ( 1 + alpha mu^2 ) / ( 1 + alpha ( 1 + 2 g^2 ) / 3 ), which
// stays normalized; alpha = 0 is Henyey-Greenstein ( Draine, "Scattering by Interstellar Dust
// Grains", ApJ 2003 ).
float CloudDraine( float cosTheta, float g, float alpha ) {
    return CloudHenyeyGreenstein( cosTheta, g ) * ( 1 + alpha * cosTheta * cosTheta ) / ( 1 + alpha * ( 1 + 2 * g * g ) / 3 );
}

// Water-droplet phase function: Jendersie and d'Eon, "An Approximate Mie Scattering
// Function for Fog and Cloud Rendering", SIGGRAPH 2023 Talks. A Henyey-Greenstein lobe for the
// forward peak blended with a Draine lobe for the back scattering ( fogbow, glory ):
//
//   p = ( 1 - w_D ) HG( g_HG ) + w_D Draine( g_D, alpha )
//
// with parameters fitted to Mie scattering for droplet diameters d of 5 to 50 micrometres:
//
//   g_HG = exp( -0.0990567 / ( d - 1.67154 ) )
//   g_D  = exp( -2.20679 / ( d + 3.91029 ) - 0.428934 )
//   alpha = exp( 3.62489 - 8.29288 / ( d + 5.52825 ) )
//   w_D  = exp( -0.599085 / ( d - 0.641583 ) - 0.665888 )
static const float2 kCloudDropletDiameterRange = float2( 5.0, 50.0 );

struct CloudDropletPhase {
    float mForward; // g_HG
    float mBackward;// g_D
    float mAlpha;
    float mWeight;  // w_D
};

CloudDropletPhase GetCloudDropletPhase( float diameter ) {
    float d = clamp( diameter, kCloudDropletDiameterRange.x, kCloudDropletDiameterRange.y );
    CloudDropletPhase phase;
    phase.mForward = exp( -0.0990567 / ( d - 1.67154 ) );
    phase.mBackward = exp( -2.20679 / ( d + 3.91029 ) - 0.428934 );
    phase.mAlpha = exp( 3.62489 - 8.29288 / ( d + 5.52825 ) );
    phase.mWeight = exp( -0.599085 / ( d - 0.641583 ) - 0.665888 );

    return phase;
}

// The legacy two-lobe phase: 0.85 HG( g ) + 0.15 HG( -0.2 ), a forward lobe plus a little back scattering.
static const float kCloudLegacyForwardWeight = 0.85;
static const float kCloudLegacyBackwardG = -0.2;

static const uint kCloudPhaseLegacy = 0u;
static const uint kCloudPhaseDroplet = 1u;

// The phase function at a multiple-scattering order: each order halves the anisotropy, as
// light that has scattered more often forgets its direction ( Wrenninge et al. 2013 ). The
// legacy model uses its two lobes for single scattering and one lobe for the higher orders.
float CloudPhase( CloudsFrameData frame, CloudRecord cloud, float cosTheta, float anisotropyScale ) {
    if ( frame.mPhaseModel == kCloudPhaseDroplet ) {
        CloudDropletPhase phase = GetCloudDropletPhase( cloud.mWind.w );

        return ( 1 - phase.mWeight ) * CloudHenyeyGreenstein( cosTheta, phase.mForward * anisotropyScale ) +
               phase.mWeight * CloudDraine( cosTheta, phase.mBackward * anisotropyScale, phase.mAlpha );
    }

    float g = cloud.mScattering.w * anisotropyScale;

    if ( anisotropyScale < 1 ) {
        return CloudHenyeyGreenstein( cosTheta, g );
    }

    return kCloudLegacyForwardWeight * CloudHenyeyGreenstein( cosTheta, g ) +
           ( 1 - kCloudLegacyForwardWeight ) * CloudHenyeyGreenstein( cosTheta, kCloudLegacyBackwardG * anisotropyScale );
}
