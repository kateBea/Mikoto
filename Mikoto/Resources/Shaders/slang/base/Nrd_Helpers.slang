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

// What the passes around NRD share ( NrdDenoiser ): how light is divided by a surface's color before
// filtering and multiplied after, so textures stay sharp.

#pragma once

#include "NRD.hlsli"

static const uint kNrdReblur = 0u;
// REBLUR normalizes hit distances with these ( nrd::HitDistanceParameters' defaults ).
static const float3 kNrdHitDistanceParameters = float3( 3.0, 0.1, 20.0 );
// Dark surfaces are divided by this instead: less would blow their noise up.
static const float kNrdMinFactor = 0.05;

/** The colors the two signals are divided by. */
struct NrdFactors {
    float3 mDiffuse;
    float3 mSpecular;
};

NrdFactors GetNrdFactors( float3 diffuseAlbedo, float3 specularAlbedo ) {
    NrdFactors factors;
    factors.mDiffuse = max( diffuseAlbedo, kNrdMinFactor );
    factors.mSpecular = max( specularAlbedo, kNrdMinFactor );
    return factors;
}
