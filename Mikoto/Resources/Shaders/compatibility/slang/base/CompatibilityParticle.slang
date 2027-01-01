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

// Particles that the processor moved: one instance a particle, finished but for the corners ( CompatibilityParticleModule ).

#pragma once

struct ParticleParameters {
    float4 Right; // the view plane's axes
    float4 Up;
};

[[vk::binding( 1, 0 )]] ConstantBuffer<ParticleParameters> view : register( b1 );

struct ParticleVaryings {
    float4 Position : SV_Position;
    float2 Local : TEXCOORD0; // -1 to 1
    float3 WorldPosition : TEXCOORD1;
    nointerpolation float4 Color : TEXCOORD2;
    nointerpolation float2 Look : TEXCOORD3; // the disc's softness, bloom
    nointerpolation uint4 Picture : TEXCOORD4; // columns, rows, cell, kParticle...
};

// What a particle shows.
static const uint kParticleDisc = 0;
static const uint kParticlePicture = 1;
static const uint kParticleSmoke = 2; // a picture that holds light from six sides
