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

// The sprite renderer's records, shared with ParticleRenderData ( Renderer/Particle/ParticleTypes.hh )
// and ParticleSpriteRecord ( ParticleSimulationModule.cc ).

#pragma once

#include "base/Camera_Helpers.slang"
#include "base/ColorGradient_Helpers.slang"
#include "base/Memory_Helpers.slang"
#include "ParticleQuad.slang"

static const uint kInvalidParticleTextureIndex = 0xffffffffu;

// ParticleBlend and ParticleFlipbookMode ( ParticleTypes.hh ).
static const uint kParticleBlendAlpha = 0;
static const uint kParticleFlipbookRandom = 1;

// Byte offsets into the view's draw arguments: two indirect draws ( alpha, then additive ),
// each { vertex count, instance count, first vertex, first instance }, then the record count.
static const uint kParticleAlphaInstances = 4;
static const uint kParticleAdditiveInstances = 20;
static const uint kParticleRecordCount = 32;

// Billboard stages beyond the transparency grid's ( kTransparencyStage* ); the vertex shader
// drops the billboards that belong to the other side of depth of field.
static const uint kParticleStageAccumulate = 3;
static const uint kParticleStageAdditive = 4;
static const uint kParticleStageAfterDepthOfField = 5;

struct ParticleRenderData {
    float4 mPositionSize;    // World position, size ( the quad's height ).
    float4 mColor;           // Straight alpha.
    float4 mVelocityRotation;// World velocity, rotation in radians.
    uint4 mData;             // Texture descriptor, sprite record, flipbook cell ( random bits before the gather ), age bits.
};

// What every particle of one emitter instance shares, for one view.
struct ParticleSpriteRecord {
    float4 mTint;          // The material colour.
    float4 mAxisAspect;    // Fixed axis, width over height.
    float4 mPivotSoftness; // Pivot, procedural disc softness, bloom intensity.
    uint4 mOptions;        // Facing, blend, material graph index, flipbook mode.
    uint4 mFlipbook;       // Columns, rows, cycles bits, whether drawn after depth of field.
    float4 mSixWay;        // Whether the first two textures hold light from six sides, and how bright the fire glows.
    uint4 mTextures;       // Descriptors of the GPU texture slots.
    ColorGradientSettings mGradient;
};

ParticleView GetParticleView( CameraInfo camera ) {
    ParticleView view;
    view.mRight = camera.mViewMatrix[0].xyz;
    view.mUp = camera.mViewMatrix[1].xyz;
    view.mPosition = camera.mViewPosition.xyz;
    return view;
}

ParticleQuad GetParticleQuad( ParticleRenderData particle, ParticleSpriteRecord sprite ) {
    ParticleQuad quad;
    quad.mPosition = particle.mPositionSize.xyz;
    quad.mSize = particle.mPositionSize.w;
    quad.mVelocity = particle.mVelocityRotation.xyz;
    quad.mRotation = particle.mVelocityRotation.w;
    quad.mAxis = sprite.mAxisAspect.xyz;
    quad.mAspect = sprite.mAxisAspect.w;
    quad.mPivot = sprite.mPivotSoftness.xy;
    quad.mFacing = sprite.mOptions.x;
    return quad;
}

// The flipbook cell a particle shows: through the cells over its life, or one at random.
uint GetFlipbookCell( ParticleSpriteRecord sprite, float age, float random ) {
    uint cells = sprite.mFlipbook.x * sprite.mFlipbook.y;

    if ( cells <= 1 ) {
        return 0;
    }

    if ( sprite.mOptions.w == kParticleFlipbookRandom ) {
        return min( uint( random * float( cells ) ), cells - 1 );
    }

    float cycles = asfloat( sprite.mFlipbook.z );
    return uint( age * cycles * float( cells ) ) % cells;
}

// The light that reaches a billboard from six sides, turned with it. Its two textures say how much of each reaches the
// eye: ( right, top, back, opacity ) and ( left, bottom, front, fire ), where the front looks at the camera.
// Bouvier and Reinartz, "Realistic smoke lighting with 6-way lighting in VFX Graph", Unity 2023.
// https://unity.com/blog/engine-platform/realistic-smoke-with-6-way-lighting-in-vfx-graph
struct ParticleLight {
    float4 mRight;
    float4 mTop;
    float4 mBack;
    float4 mLeft;
    float4 mBottom;
    float4 mFront;
};
