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

// A color for each stop around middle grey, as the monitors of film cameras have them: what looks
// right is grey, middle grey itself is green, skin in full light is pink, what is about to lose its
// detail is violet or red. Matches graphics::GetExposureColor.

#pragma once

static const int kFirstExposureStop = -6;
static const uint kExposureStopCount = 12;
static const float3 kExposureStopColors[kExposureStopCount] = {
    float3( 0.02, 0.00, 0.05 ),
    float3( 0.10, 0.00, 0.30 ),
    float3( 0.00, 0.03, 0.60 ),
    float3( 0.00, 0.25, 0.60 ),
    float3( 0.03, 0.05, 0.06 ),
    float3( 0.10, 0.10, 0.10 ),
    float3( 0.03, 0.40, 0.05 ),
    float3( 0.60, 0.25, 0.28 ),
    float3( 0.45, 0.45, 0.45 ),
    float3( 0.90, 0.80, 0.05 ),
    float3( 1.00, 0.30, 0.00 ),
    float3( 1.00, 0.00, 0.00 ),
};

// exposed is the luminance after exposure and before the tone curve.
float3 GetExposureColor( float exposed ) {
    float stops = log2( max( exposed, 1e-12 ) / 0.18 );
    int index = int( floor( stops + 0.5 ) ) - kFirstExposureStop;
    return kExposureStopColors[clamp( index, 0, int( kExposureStopCount ) - 1 )];
}
