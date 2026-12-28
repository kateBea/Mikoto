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
#include "base/CompatibilitySurface.slang"

struct VertexInput {
    [[vk::location( 0 )]] float3 Position : POSITION;
    [[vk::location( 1 )]] float3 Normal : NORMAL;
    [[vk::location( 2 )]] float2 UV : TEXCOORD0;
    [[vk::location( 3 )]] float4 Color : COLOR0;
    [[vk::location( 4 )]] float2 UV1 : TEXCOORD1;
#if defined( MKT_COMPATIBILITY_SKINNED )
    [[vk::location( 5 )]] uint4 Joints0 : JOINTS0;
    [[vk::location( 6 )]] float4 Weights0 : WEIGHTS0;
    [[vk::location( 7 )]] uint4 Joints1 : JOINTS1;
    [[vk::location( 8 )]] float4 Weights1 : WEIGHTS1;
#endif
};

#if defined( MKT_COMPATIBILITY_SKINNED )
// Match CompatibilityJointPalette: the three rows of each joint's matrix.
static const uint kMaxJoints = 1024;
static const uint kJointRows = 3;
static const uint kInfluencesPerStream = 4;
static const float kMinimumJointWeight = 0.000001;

struct JointParameters {
    float4 Rows[kMaxJoints * kJointRows];
};

[[vk::binding( 4, 0 )]] ConstantBuffer<JointParameters> joints : register( b4 );

// The pose of a vertex: its joints' matrices averaged by weight.
struct SkinTransform {
    float4 Rows[kJointRows];
    float Weight;
};

void AddJoints( inout SkinTransform skin, uint4 indices, float4 weights ) {
    for ( uint i = 0; i < kInfluencesPerStream; ++i ) {
        uint joint = min( indices[i], kMaxJoints - 1 ) * kJointRows;

        for ( uint row = 0; row < kJointRows; ++row ) {
            skin.Rows[row] += weights[i] * joints.Rows[joint + row];
        }

        skin.Weight += weights[i];
    }
}

void ApplySkin( VertexInput input, inout float3 position, inout float3 normal ) {
    SkinTransform skin = {};
    AddJoints( skin, input.Joints0, input.Weights0 );
    AddJoints( skin, input.Joints1, input.Weights1 );

    if ( skin.Weight <= kMinimumJointWeight ) {
        return;
    }

    float4 point = float4( position, 1.0 );
    float4 direction = float4( normal, 0.0 );
    position = float3( dot( skin.Rows[0], point ), dot( skin.Rows[1], point ), dot( skin.Rows[2], point ) ) / skin.Weight;
    normal = float3( dot( skin.Rows[0], direction ), dot( skin.Rows[1], direction ), dot( skin.Rows[2], direction ) ) / skin.Weight;
}
#endif

[shader( "vertex" )]
SurfaceInput main( VertexInput input ) {
    SurfaceInput output;
    float3 position = input.Position;
    float3 normal = input.Normal;
#if defined( MKT_COMPATIBILITY_SKINNED )
    ApplySkin( input, position, normal );
#endif
    float4 world = mul( draw.World, float4( position, 1.0 ) );

    output.Position = mul( frame.ViewProjection, world );
    output.WorldPosition = world.xyz;
    output.Normal = mul( draw.NormalMatrix, float4( normal, 0.0 ) ).xyz;
    output.UV = input.UV;
    output.UV1 = input.UV1;
    output.Color = input.Color;

    return output;
}
