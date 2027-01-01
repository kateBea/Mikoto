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

#include "base/CompatibilityFrame.slang"
#include "base/CompatibilityParticle.slang"
#include "../../slang/particles/ParticleQuad.slang"

// Matches CompatibilityParticle.
struct ParticleInput {
    [[vk::location( 0 )]] float4 PositionSize : TEXCOORD0;
    [[vk::location( 1 )]] float4 Color : TEXCOORD1;
    [[vk::location( 2 )]] float4 VelocityRotation : TEXCOORD2;
    [[vk::location( 3 )]] float4 AxisAspect : TEXCOORD3;
    [[vk::location( 4 )]] float4 PivotLook : TEXCOORD4; // pivot, softness, bloom
    [[vk::location( 5 )]] uint4 Picture : TEXCOORD5;
    [[vk::location( 6 )]] uint Facing : TEXCOORD6;
};

[shader( "vertex" )]
ParticleVaryings main( ParticleInput particle, uint vertexID : SV_VertexID ) {
    ParticleQuad quad;
    quad.mPosition = particle.PositionSize.xyz;
    quad.mSize = particle.PositionSize.w;
    quad.mVelocity = particle.VelocityRotation.xyz;
    quad.mRotation = particle.VelocityRotation.w;
    quad.mAxis = particle.AxisAspect.xyz;
    quad.mAspect = particle.AxisAspect.w;
    quad.mPivot = particle.PivotLook.xy;
    quad.mFacing = particle.Facing;

    ParticleView eye;
    eye.mRight = view.Right.xyz;
    eye.mUp = view.Up.xyz;
    eye.mPosition = frame.CameraPosition.xyz;

    ParticleVaryings output;
    output.Local = GetParticleCorner( vertexID );
    output.WorldPosition = GetParticleCornerPosition( quad, eye, output.Local );
    output.Position = mul( frame.ViewProjection, float4( output.WorldPosition, 1.0 ) );
    output.Color = particle.Color;
    output.Look = particle.PivotLook.zw;
    output.Picture = particle.Picture;
    return output;
}
