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

#pragma once

#include "../../../slang/base/ProbeVolume.slang"

// Match CompatibilityFrameModule's frame uniform.
static const uint kMaxLights = 32;
static const uint kShadowCascades = 4;
static const uint kMaxFogs = 4;

struct Light {
    float4 PositionType;
    float4 DirectionRadius;
    float4 Radiance;// Color × intensity in shader units ( LightInfo.mIntensity, LightUnits.hh ).
    float4 Spot;
};

struct Fog {
    float4x4 WorldToLocal; // a box of side one, or the sphere in it
    float4 Extinction; // per metre, shape
    float4 Scattering; // per metre, anisotropy
    float4 Height; // falloff per metre, the height where density is one, how far it reaches
};

struct FrameParameters {
    float4x4 ViewProjection;
    float4x4 InverseSkyViewProjection;
    float4 CameraPosition;
    float4 Environment; // strength, sky blur, last mip, source type
    uint4 Lighting; // light count, one-based shadow light index, fog count
    Light Lights[kMaxLights];
    float4x4 ShadowViewProjections[kShadowCascades]; // nearest first, tiles of one 2x2 map
    float4 Sun; // direction toward the atmosphere's sun, angular radius in radians
    float4 SunRadiance; // of its disk
    ProbeVolume Probes; // without bricks there is no baked light
    Fog Fogs[kMaxFogs];
};

[[vk::binding( 0, 0 )]] ConstantBuffer<FrameParameters> frame : register( b0 );
