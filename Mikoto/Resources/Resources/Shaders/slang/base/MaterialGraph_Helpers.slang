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

#ifndef MIKOTO_MATERIAL_GRAPH_HELPERS_SLANG
#define MIKOTO_MATERIAL_GRAPH_HELPERS_SLANG

#include "Memory_Helpers.slang"

// CPU layout and opcode order: Material/MaterialGraphRuntime.hh.
struct MaterialGraphBinding {
    uint64_t mProgram;
    uint mConstantMask;
    uint mConnectedMask;
    float4 mColorOpacity;
    float4 mSurface;
    float4 mEmission;
    float4 mNormal;
};

struct MaterialGraphInstruction {
    uint4 mOperation;
    float4 mValue;
};

struct MaterialGraphInputs {
    float2 mUV;
    float2 mUvDx;
    float2 mUvDy;
    float3 mWorldPosition;
    float3 mWorldNormal;
    float3 mNormalDx;
    float3 mNormalDy;
    float3 mPositionDx;
    float3 mPositionDy;
    float3 mTangent;
    float3 mBitangent;
    float4 mVertexColor;
    float4 mInputColor;
    float mDepth;
    float mParticleAge;
    float mDensity;
};

struct MaterialGraphResult {
    uint mMask;
    float4 mColorOpacity;
    float4 mSurface;
    float4 mEmission;
    float4 mNormal;
};

static const uint GraphColor = 1u << 0;
static const uint GraphMetallic = 1u << 1;
static const uint GraphRoughness = 1u << 2;
static const uint GraphEmissionStrength = 1u << 3;
static const uint GraphEmissionColor = 1u << 4;
static const uint GraphOpacity = 1u << 5;
static const uint GraphNormal = 1u << 6;
static const uint GraphDensity = 1u << 7;
static const uint GraphAllOutputs = 255u;
static const uint GraphStackSize = 8;
static const uint GraphColorTextureBit = 1u << 0;
static const uint GraphTextureGradientBit = 1u << 1;

static const uint GraphOpLiteral = 0;
static const uint GraphOpUV = 1;
static const uint GraphOpWorldPosition = 2;
static const uint GraphOpWorldNormal = 3;
static const uint GraphOpTangent = 4;
static const uint GraphOpVertexColor = 5;
static const uint GraphOpInputColor = 6;
static const uint GraphOpDepth = 7;
static const uint GraphOpParticleAge = 8;
static const uint GraphOpDensity = 9;
static const uint GraphOpHeight = 10;
static const uint GraphOpAdd = 11;
static const uint GraphOpSubtract = 12;
static const uint GraphOpMultiply = 13;
static const uint GraphOpDivide = 14;
static const uint GraphOpPower = 15;
static const uint GraphOpClamp = 16;
static const uint GraphOpLerp = 17;
static const uint GraphOpTexture2D = 18;
static const uint GraphOpTextureCube = 19;
static const uint GraphOpNormalMap = 20;
static const uint GraphOpStore = 21;

MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) materialGraphTextures;
MKT_DECLARE_TEXTURE_SRV( TextureCube<float4> ) materialGraphCubes;

MaterialGraphInputs GetMaterialGraphInputs( float2 uv, float3 position, float3 normal, float4 color ) {
    MaterialGraphInputs input = {};
    input.mUV = uv;
    input.mWorldPosition = position;
    input.mWorldNormal = normal;
    input.mTangent = float3( 1, 0, 0 );
    input.mBitangent = float3( 0, 0, 1 );
    input.mVertexColor = color;
    input.mInputColor = color;
    input.mDensity = 1;
    return input;
}

// Reconstruct both UV axes. A cross product alone loses the handedness of
// mirrored texture coordinates, including in ray hits without screen derivatives.
void SetMaterialGraphTangentFrame( inout MaterialGraphInputs input, float2 uvEdge1, float2 uvEdge2,
    float3 positionEdge1, float3 positionEdge2 ) {
    float determinant = uvEdge1.x * uvEdge2.y - uvEdge1.y * uvEdge2.x;
    if ( abs( determinant ) > 1e-10 ) {
        input.mTangent = ( positionEdge1 * uvEdge2.y - positionEdge2 * uvEdge1.y ) / determinant;
        input.mBitangent = ( positionEdge2 * uvEdge1.x - positionEdge1 * uvEdge2.x ) / determinant;
    }
}

void StoreMaterialGraphOutput( inout MaterialGraphResult result, uint output, float4 value ) {
    result.mMask |= 1u << output;
    switch ( output ) {
        case 0:
            result.mColorOpacity.rgb = value.rgb;
            break;
        case 1:
            result.mSurface.x = value.x;
            break;
        case 2:
            result.mSurface.y = value.x;
            break;
        case 3:
            result.mSurface.z = value.x;
            break;
        case 4:
            result.mEmission = value;
            break;
        case 5:
            result.mColorOpacity.a = dot( value.rgb, float3( 1.0 / 3.0 ) );
            break;
        case 6:
            result.mNormal = value;
            break;
        case 7:
            result.mSurface.w = value.x;
            break;
    }
}

MaterialGraphResult EvaluateMaterialGraph( MaterialGraphBinding binding, MaterialGraphInputs input,
    SamplerState sampler, uint requestedOutputs = GraphAllOutputs ) {
    MaterialGraphResult result;
    result.mMask = binding.mConstantMask & requestedOutputs;
    result.mColorOpacity = binding.mColorOpacity;
    result.mSurface = binding.mSurface;
    result.mEmission = binding.mEmission;
    result.mNormal = binding.mNormal;
    // Constant graphs never allocate executable code. Default material records
    // also take this path, without reading an instruction or sampling a texture.
    if ( binding.mProgram == 0 ) {
        return result;
    }
    uint4 header = LoadBufferValue<uint4>( binding.mProgram, 0 );
    Pointer codeAddress = binding.mProgram + sizeof( uint4 );
    float4 stack[GraphStackSize] = {};
    float4 gradientX[GraphStackSize] = {};
    float4 gradientY[GraphStackSize] = {};
    uint count = 0;
    [loop]
    for ( uint index = 0; index < header.x; ++index ) {
        MaterialGraphInstruction instruction = LoadBufferValue<MaterialGraphInstruction>( codeAddress,
            index * sizeof( MaterialGraphInstruction ) );
        uint operation = instruction.mOperation.x;
        uint output = instruction.mOperation.y;
        // Outputs are independent postfix expressions. Depth, shadows and
        // selection evaluate opacity only, skipping unrelated shading work.
        if ( ( requestedOutputs & ( 1u << output ) ) == 0 ) {
            continue;
        }
        float4 value = 0;
        float4 dx = 0;
        float4 dy = 0;
        if ( operation == GraphOpLiteral ) {
            value = instruction.mValue;
        }
        else if ( operation == GraphOpUV ) {
            value = float4( input.mUV, 0, 0 );
            dx = float4( input.mUvDx, 0, 0 );
            dy = float4( input.mUvDy, 0, 0 );
        }
        else if ( operation == GraphOpWorldPosition ) {
            value = float4( input.mWorldPosition, 0 );
            dx = float4( input.mPositionDx, 0 );
            dy = float4( input.mPositionDy, 0 );
        }
        else if ( operation == GraphOpWorldNormal ) {
            value = float4( input.mWorldNormal, 0 );
            dx = float4( input.mNormalDx, 0 );
            dy = float4( input.mNormalDy, 0 );
        }
        else if ( operation == GraphOpTangent ) {
            value = float4( input.mTangent, 0 );
        }
        else if ( operation == GraphOpVertexColor ) {
            value = input.mVertexColor;
        }
        else if ( operation == GraphOpInputColor ) {
            value = input.mInputColor;
        }
        else if ( operation == GraphOpDepth ) {
            value = input.mDepth.xxxx;
        }
        else if ( operation == GraphOpParticleAge ) {
            value = input.mParticleAge.xxxx;
        }
        else if ( operation == GraphOpDensity ) {
            value = input.mDensity.xxxx;
        }
        else if ( operation == GraphOpHeight ) {
            value = input.mWorldPosition.yyyy;
            dx = input.mPositionDx.yyyy;
            dy = input.mPositionDy.yyyy;
        }
        else if ( operation <= GraphOpLerp ) {
            // Arithmetic consumes two values; clamp and lerp consume three.
            float4 third = 0;
            float4 thirdX = 0;
            float4 thirdY = 0;
            if ( operation >= GraphOpClamp ) {
                third = stack[--count];
                thirdX = gradientX[count];
                thirdY = gradientY[count];
            }
            float4 b = stack[--count];
            float4 bx = gradientX[count];
            float4 by = gradientY[count];
            float4 a = stack[--count];
            float4 ax = gradientX[count];
            float4 ay = gradientY[count];
            switch ( operation ) {
                case GraphOpAdd:
                    value = a + b;
                    dx = ax + bx;
                    dy = ay + by;
                    break;
                case GraphOpSubtract:
                    value = a - b;
                    dx = ax - bx;
                    dy = ay - by;
                    break;
                case GraphOpMultiply:
                    value = a * b;
                    dx = ax * b + a * bx;
                    dy = ay * b + a * by;
                    break;
                case GraphOpDivide:
                    value = a / b;
                    dx = ( ax * b - a * bx ) / ( b * b );
                    dy = ( ay * b - a * by ) / ( b * b );
                    break;
                case GraphOpPower:
                    value = pow( a, b );
                    dx = value * ( bx * log( max( a, 1e-20 ) ) + b * ax / max( a, 1e-20 ) );
                    dy = value * ( by * log( max( a, 1e-20 ) ) + b * ay / max( a, 1e-20 ) );
                    break;
                case GraphOpClamp:
                    value = clamp( a, b, third );
                    dx = select( a < b, bx, select( a > third, thirdX, ax ) );
                    dy = select( a < b, by, select( a > third, thirdY, ay ) );
                    break;
                case GraphOpLerp:
                    value = lerp( a, b, third.x );
                    dx = lerp( ax, bx, third.x ) + ( b - a ) * thirdX.x;
                    dy = lerp( ay, by, third.x ) + ( b - a ) * thirdY.x;
                    break;
            }
        }
        else if ( operation == GraphOpTexture2D || operation == GraphOpTextureCube ) {
            float4 coordinate = stack[--count];
            uint texture = instruction.mOperation.z;
            value = float4( 1 );
            if ( texture != ~0u ) {
                texture = NonUniformResourceIndex( texture );
                // Explicit gradients work in raster, compute and ray shaders;
                // non-raster callers supply their footprint, or mip zero.
                value = operation == GraphOpTexture2D ? materialGraphTextures[texture].SampleGrad(
                    sampler, coordinate.xy, gradientX[count].xy, gradientY[count].xy ) :
                    materialGraphCubes[texture].SampleGrad( sampler, coordinate.xyz, gradientX[count].xyz, gradientY[count].xyz );
                if ( ( instruction.mOperation.w & GraphTextureGradientBit ) != 0 ) {
                    // Finite differences propagate a texture used as another
                    // texture's coordinates; arithmetic nodes use analytic rules.
                    float4 coordinateX = coordinate + gradientX[count];
                    float4 coordinateY = coordinate + gradientY[count];
                    dx = operation == GraphOpTexture2D ? materialGraphTextures[texture].SampleGrad(
                        sampler, coordinateX.xy, gradientX[count].xy, gradientY[count].xy ) - value :
                        materialGraphCubes[texture].SampleGrad( sampler, coordinateX.xyz, gradientX[count].xyz, gradientY[count].xyz ) - value;
                    dy = operation == GraphOpTexture2D ? materialGraphTextures[texture].SampleGrad(
                        sampler, coordinateY.xy, gradientX[count].xy, gradientY[count].xy ) - value :
                        materialGraphCubes[texture].SampleGrad( sampler, coordinateY.xyz, gradientX[count].xyz, gradientY[count].xyz ) - value;
                }
            }
            if ( ( instruction.mOperation.w & GraphColorTextureBit ) != 0 ) {
                float3 converted = pow( max( value.rgb, 0 ), float3( 2.2 ) );
                if ( ( instruction.mOperation.w & GraphTextureGradientBit ) != 0 ) {
                    dx.rgb = pow( max( value.rgb + dx.rgb, 0 ), float3( 2.2 ) ) - converted;
                    dy.rgb = pow( max( value.rgb + dy.rgb, 0 ), float3( 2.2 ) ) - converted;
                }
                value.rgb = converted;
            }
        }
        else if ( operation == GraphOpNormalMap ) {
            float scale = stack[--count].x;
            float3 mapped = stack[--count].xyz * 2.0 - 1.0;
            mapped.xy *= scale;
            float3 normal = normalize( input.mWorldNormal );
            float3 tangent = input.mTangent - normal * dot( normal, input.mTangent );
            if ( dot( tangent, tangent ) < 1e-8 ) {
                tangent = abs( normal.y ) < 0.99 ? cross( float3( 0, 1, 0 ), normal ) :
                    cross( float3( 1, 0, 0 ), normal );
            }
            tangent = normalize( tangent );
            float3 bitangent = cross( normal, tangent );
            bitangent *= dot( bitangent, input.mBitangent ) < 0 ? -1.0 : 1.0;
            value = float4( normalize( tangent * mapped.x + bitangent * mapped.y + normal * mapped.z ), 0 );
        }
        else if ( operation == GraphOpStore ) {
            StoreMaterialGraphOutput( result, output, stack[--count] );
            continue;
        }
        stack[count] = value;
        gradientX[count] = dx;
        gradientY[count] = dy;
        ++count;
    }
    return result;
}

float4 ApplyMaterialGraphColor( float4 color, MaterialGraphResult graph ) {
    if ( ( graph.mMask & GraphColor ) != 0 ) {
        color.rgb = graph.mColorOpacity.rgb;
    }
    if ( ( graph.mMask & GraphOpacity ) != 0 ) {
        color.a *= saturate( graph.mColorOpacity.a );
    }
    return color;
}

#endif// MIKOTO_MATERIAL_GRAPH_HELPERS_SLANG
