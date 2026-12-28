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

#include "MaterialXNoise_Helpers.slang"
#include "Memory_Helpers.slang"

// The material graph interpreter: a register VM over float4 values, with screen-space
// gradients carried alongside each value for texture filtering. Scalars are kept
// splatted across all four components, so component-wise operations broadcast them.
// CPU layout, encoding and opcode order: Material/MaterialGraphRuntime.hh, produced by
// Material/Graph/MaterialEncoder.cc.

struct MaterialGraphBinding {
    uint64_t mProgram;
    uint mConstantMask;
    uint mConnectedMask;
    float4 mColorOpacity;
    float4 mSurface;
    float4 mEmission;
    float4 mNormal;
    float4 mLayers;// Coat, fuzz, transmission and thin-film weights.
    float4 mLobes;// Specular weight, coat roughness, subsurface weight.
    float4 mFuzzColor;
};

struct MaterialGraphInstruction {
    uint4 mOperation;// Opcode and outputs, packed registers, sources or texture, immediate.
    float4 mValue;
};

struct MaterialGraphInputs {
    float2 mUV;
    float2 mUvDx;
    float2 mUvDy;
    float2 mUV1;
    float3 mWorldPosition;
    float3 mWorldNormal;
    float3 mNormalDx;
    float3 mNormalDy;
    float3 mPositionDx;
    float3 mPositionDy;
    float3 mTangent;
    float3 mBitangent;
    float3 mCameraVector;
    float2 mScreenPosition;
    float4 mVertexColor;
    float4 mInputColor;// Scene color ( post process ) or particle color.
    float mDepth;
    float mParticleAge;
    float mDensity;
    float mTime;
    float3 mStrand;// of hair: 0 at the root to 1 at the tip, a random number of its own, its length in metres

    // The instance's placement, mul( M, p ) from object to world; identity where there is none.
    float4x4 mObjectToWorld;
};

struct MaterialGraphResult {
    uint mMask;
    float4 mColorOpacity;
    float4 mSurface;
    float4 mEmission;
    float4 mNormal;
    float4 mLayers;// Coat, fuzz, transmission and thin-film weights.
    float4 mLobes;// Specular weight, coat roughness, subsurface weight.
    float4 mFuzzColor;
};

static const uint GraphColor = 1u << 0;
static const uint GraphMetallic = 1u << 1;
static const uint GraphRoughness = 1u << 2;
static const uint GraphEmissionStrength = 1u << 3;
static const uint GraphEmissionColor = 1u << 4;
static const uint GraphOpacity = 1u << 5;
static const uint GraphNormal = 1u << 6;
static const uint GraphDensity = 1u << 7;
static const uint GraphIrisWeight = GraphDensity;// in a surface
static const uint GraphCoatWeight = 1u << 8;
static const uint GraphFuzzWeight = 1u << 9;
static const uint GraphTransmissionWeight = 1u << 10;
static const uint GraphThinFilmWeight = 1u << 11;
static const uint GraphSpecularWeight = 1u << 12;
static const uint GraphCoatRoughness = 1u << 13;
static const uint GraphSubsurfaceWeight = 1u << 14;
static const uint GraphFuzzColor = 1u << 15;
static const uint GraphAllOutputs = 0xFFFFu;
static const uint GraphColorTextureBit = 1u << 0;

// Texture sample addressing ( graph::kSampleAddressing ): MaterialX's address mode per axis and
// its nearest filter, applied to the coordinates ( SampleMaterialGraphTexture2D ).
static const uint GraphSampleAddressUShift = 2;
static const uint GraphSampleAddressVShift = 4;
static const uint GraphSampleAddressMask = 3;
static const uint GraphSampleClosestBit = 1u << 6;
static const uint GraphAddressPeriodic = 0;
static const uint GraphAddressClamp = 1;
static const uint GraphAddressMirror = 2;
static const uint GraphAddressConstant = 3;

static const uint GraphRegisterCount = 12;
static const uint GraphFieldMask = 0xFF;
static const uint GraphOpcodeMask = 0xFF;
static const uint GraphOutputMaskShift = 8;
static const uint GraphCompiledShapeShift = 16;

// MaterialGraphBinding::mConnectedMask's top bit: the graph reads object-space position or normal,
// so the caller loads the instance's placement ( SetMaterialGraphObjectToWorld ).
static const uint GraphObjectSpaceBit = 1u << 31;

// Opcodes ( MaterialGraphOperation ).
static const uint GraphOpLiteral = 0;
static const uint GraphOpInput = 1;
static const uint GraphOpAdd = 2;
static const uint GraphOpSubtract = 3;
static const uint GraphOpMultiply = 4;
static const uint GraphOpDivide = 5;
static const uint GraphOpPower = 6;
static const uint GraphOpMinimum = 7;
static const uint GraphOpMaximum = 8;
static const uint GraphOpAbsolute = 9;
static const uint GraphOpFloor = 10;
static const uint GraphOpFraction = 11;
static const uint GraphOpSaturate = 12;
static const uint GraphOpOneMinus = 13;
static const uint GraphOpSine = 14;
static const uint GraphOpCosine = 15;
static const uint GraphOpClamp = 16;
static const uint GraphOpLerp = 17;
static const uint GraphOpStep = 18;
static const uint GraphOpSmoothStep = 19;
static const uint GraphOpSelect = 20;
static const uint GraphOpDot = 21;
static const uint GraphOpCross = 22;
static const uint GraphOpNormalize = 23;
static const uint GraphOpLength = 24;
static const uint GraphOpComponent = 25;
static const uint GraphOpAppend = 26;
static const uint GraphOpSwizzle = 27;
static const uint GraphOpConvert = 28;
static const uint GraphOpTransform = 29;
static const uint GraphOpTexture2D = 30;
static const uint GraphOpTextureCube = 31;
static const uint GraphOpNormalMap = 32;
static const uint GraphOpNoise = 33;
static const uint GraphOpVoronoi = 34;
static const uint GraphOpStore = 35;
static const uint GraphOpMaterialXNoise = 36;
static const uint GraphOpMaterialXFractal = 37;
static const uint GraphOpMaterialXCellNoise = 38;
static const uint GraphOpMaterialXWorley = 39;
static const uint GraphOpHsvToRgb = 40;
static const uint GraphOpRgbToHsv = 41;

// MaterialX noise immediates ( graph::PackMaterialXNoise ).
static const uint GraphNoiseDimensionMask = 0xFu;
static const uint GraphNoiseWidthShift = 4;
static const uint GraphNoiseWidthMask = 0xFu;
static const uint GraphNoiseSolidBit = 1u << 8;
static const uint GraphNoiseOctavesShift = 12;
static const uint GraphNoiseOctavesMask = 0x3Fu;

// Built-in inputs ( graph::MaterialInput ).
static const uint GraphInputUV0 = 0;
static const uint GraphInputUV1 = 1;
static const uint GraphInputWorldPosition = 2;
static const uint GraphInputWorldNormal = 3;
static const uint GraphInputTangent = 4;
static const uint GraphInputVertexColor = 5;
static const uint GraphInputCameraVector = 6;
static const uint GraphInputTime = 7;
static const uint GraphInputScreenPosition = 8;
static const uint GraphInputSceneColor = 9;
static const uint GraphInputSceneDepth = 10;
static const uint GraphInputSceneNormal = 11;
static const uint GraphInputParticleColor = 12;
static const uint GraphInputParticleAge = 13;
static const uint GraphInputDensity = 14;
static const uint GraphInputHeight = 15;
static const uint GraphInputObjectPosition = 16;
static const uint GraphInputObjectNormal = 17;
static const uint GraphInputStrandPosition = 18;
static const uint GraphInputStrandRandom = 19;
static const uint GraphInputStrandLength = 20;

static const uint GraphSpaceTangent = 0;
static const uint GraphSpaceWorld = 1;

static const float GraphSafeEpsilon = 1e-20;
static const float GraphTangentEpsilon = 1e-8;
static const float GraphParallelThreshold = 0.99;
static const float GraphGamma = 2.2;

MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) materialGraphTextures;
MKT_DECLARE_TEXTURE_SRV( TextureCube<float4> ) materialGraphCubes;

MaterialGraphInputs GetMaterialGraphInputs( float2 uv, float3 position, float3 normal, float4 color ) {
    MaterialGraphInputs input = {};
    input.mUV = uv;
    input.mUV1 = uv;
    input.mWorldPosition = position;
    input.mWorldNormal = normal;
    input.mTangent = float3( 1, 0, 0 );
    input.mBitangent = float3( 0, 0, 1 );
    input.mVertexColor = color;
    input.mInputColor = color;
    input.mDensity = 1;
    input.mObjectToWorld = float4x4( 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 );
    return input;
}

// Object space for MaterialX's default position and normal ( graph::MaterialInput::eObjectPosition ).
void SetMaterialGraphObjectToWorld( inout MaterialGraphInputs input, float4x4 objectToWorld ) {
    input.mObjectToWorld = objectToWorld;
}

bool MaterialGraphReadsObjectSpace( MaterialGraphBinding binding ) {
    return ( binding.mConnectedMask & GraphObjectSpaceBit ) != 0;
}

// The inverse of the placement's linear part A ( rows a0, a1, a2 ), through its adjugate:
//
//   A^-1 = transpose( [ a1 x a2, a2 x a0, a0 x a1 ] ) / det A,   det A = a0 . ( a1 x a2 )
float3x3 GetMaterialGraphWorldToObjectLinear( MaterialGraphInputs input ) {
    float3 a0 = input.mObjectToWorld[0].xyz;
    float3 a1 = input.mObjectToWorld[1].xyz;
    float3 a2 = input.mObjectToWorld[2].xyz;
    float3x3 adjugate = float3x3( cross( a1, a2 ), cross( a2, a0 ), cross( a0, a1 ) );
    float determinant = dot( a0, adjugate[0] );
    return transpose( adjugate ) / ( abs( determinant ) > GraphSafeEpsilon ? determinant : GraphSafeEpsilon );
}

// p_o = A^-1 ( p_w - t ), with t the placement's translation; its screen derivatives map by A^-1 alone.
float3 GetMaterialGraphObjectPosition( MaterialGraphInputs input ) {
    float3 translation = float3( input.mObjectToWorld[0].w, input.mObjectToWorld[1].w, input.mObjectToWorld[2].w );
    return mul( GetMaterialGraphWorldToObjectLinear( input ), input.mWorldPosition - translation );
}

// Normals map by the inverse transpose of A, so n_o is proportional to A^T n_w ( the row vector n_w A ).
float3 GetMaterialGraphObjectNormal( MaterialGraphInputs input ) {
    float3 normal = mul( input.mWorldNormal, ( float3x3 )input.mObjectToWorld );
    return dot( normal, normal ) > GraphSafeEpsilon ? normalize( normal ) : input.mWorldNormal;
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
            result.mColorOpacity.a = value.x;
            break;
        case 6:
            result.mNormal = value;
            break;
        case 7:
            result.mSurface.w = value.x;
            break;
        case 8:
            result.mLayers.x = value.x;
            break;
        case 9:
            result.mLayers.y = value.x;
            break;
        case 10:
            result.mLayers.z = value.x;
            break;
        case 11:
            result.mLayers.w = value.x;
            break;
        case 12:
            result.mLobes.x = value.x;
            break;
        case 13:
            result.mLobes.y = value.x;
            break;
        case 14:
            result.mLobes.z = value.x;
            break;
        case 15:
            result.mFuzzColor = value;
            break;
    }
}

// The orthonormal shading frame: the normal, a tangent made perpendicular to it ( or any
// perpendicular when the mesh has none ) and a bitangent matching the UV handedness.
void GetMaterialGraphFrame( MaterialGraphInputs input, out float3 tangent, out float3 bitangent, out float3 normal ) {
    normal = normalize( input.mWorldNormal );
    tangent = input.mTangent - normal * dot( normal, input.mTangent );
    if ( dot( tangent, tangent ) < GraphTangentEpsilon ) {
        tangent = abs( normal.y ) < GraphParallelThreshold ? cross( float3( 0, 1, 0 ), normal ) : cross( float3( 1, 0, 0 ), normal );
    }
    tangent = normalize( tangent );
    bitangent = cross( normal, tangent );
    bitangent *= dot( bitangent, input.mBitangent ) < 0 ? -1.0 : 1.0;
}

float MaterialGraphHash( float3 cell ) {
    // PCG3D, reduced to one value: https://www.jcgt.org/published/0009/03/02/
    uint3 v = asuint( int3( floor( cell ) ) ) * 1664525u + 1013904223u;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    v ^= v >> 16u;
    v.x += v.y * v.z;
    return float( v.x ) * ( 1.0 / 4294967296.0 );
}

// MaterialX's colour conversions, as stdlib's mx_hsv.glsl ports them from OSL ( Foley and van
// Dam ): hue in turns, saturation and value; HDR values pass through. MaterialIR.cc folds constants
// with the same formulas.
// https://github.com/AcademySoftwareFoundation/MaterialX/blob/main/libraries/stdlib/genglsl/lib/mx_hsv.glsl
static const float GraphHueSectors = 6.0;
static const float GraphMinSaturation = 0.0001;

float3 MaterialGraphHsvToRgb( float3 hsv ) {
    float h = hsv.x;
    float s = hsv.y;
    float v = hsv.z;

    if ( s < GraphMinSaturation ) {
        return v.xxx;
    }

    float sector = GraphHueSectors * ( h - floor( h ) );
    int index = int( sector );
    float f = sector - float( index );
    float p = v * ( 1.0 - s );
    float q = v * ( 1.0 - s * f );
    float t = v * ( 1.0 - s * ( 1.0 - f ) );

    switch ( index ) {
        case 0: return float3( v, t, p );
        case 1: return float3( q, v, p );
        case 2: return float3( p, v, t );
        case 3: return float3( p, q, v );
        case 4: return float3( t, p, v );
        default: return float3( v, p, q );
    }
}

float3 MaterialGraphRgbToHsv( float3 rgb ) {
    float minimum = min( rgb.x, min( rgb.y, rgb.z ) );
    float maximum = max( rgb.x, max( rgb.y, rgb.z ) );
    float chroma = maximum - minimum;
    float saturation = maximum > 0.0 ? chroma / maximum : 0.0;

    if ( saturation <= 0.0 ) {
        return float3( 0.0, saturation, maximum );
    }

    float hue;
    if ( rgb.x >= maximum ) {
        hue = ( rgb.y - rgb.z ) / chroma;
    }
    else if ( rgb.y >= maximum ) {
        hue = 2.0 + ( rgb.z - rgb.x ) / chroma;
    }
    else {
        hue = 4.0 + ( rgb.x - rgb.y ) / chroma;
    }

    hue /= GraphHueSectors;
    return float3( hue < 0.0 ? hue + 1.0 : hue, saturation, maximum );
}

// One texture coordinate under a MaterialX address mode, for a repeating sampler. Clamp and mirror
// stay half a texel inside the edges, where the bilinear footprint stops at the edge texel (
// exact at mip zero; coarser mips still reach half a coarser texel across ). Mirror folds every
// other period back: 1 - | 2 frac( u / 2 ) - 1 |.
float AddressMaterialGraphCoordinate( float u, uint mode, float halfTexel ) {
    if ( mode == GraphAddressMirror ) {
        u = 1.0 - abs( frac( u * 0.5 ) * 2.0 - 1.0 );
    }

    if ( mode == GraphAddressClamp || mode == GraphAddressMirror ) {
        return clamp( u, halfTexel, 1.0 - halfTexel );
    }

    return u;
}

// Texture.Sample2D with MaterialX's uaddressmode, vaddressmode and filtertype, on the material's
// one sampler ( repeat, trilinear ): constant returns zero outside [0, 1], closest reads the
// texel itself at mip zero. Gradients keep their size, as a fold only flips their direction.
// https://github.com/AcademySoftwareFoundation/MaterialX/blob/main/documents/Specification/MaterialX.StandardNodes.md#texture-nodes
float4 SampleMaterialGraphTexture2D( Texture2D<float4> texture, SamplerState sampler, float2 uv, float2 dx, float2 dy, uint immediate ) {
    uint2 modes = uint2( immediate >> GraphSampleAddressUShift, immediate >> GraphSampleAddressVShift ) & GraphSampleAddressMask;
    bool closest = ( immediate & GraphSampleClosestBit ) != 0;

    if ( modes.x == GraphAddressPeriodic && modes.y == GraphAddressPeriodic && !closest ) {
        return texture.SampleGrad( sampler, uv, dx, dy );
    }

    bool outsideU = modes.x == GraphAddressConstant && ( uv.x < 0.0 || uv.x > 1.0 );
    bool outsideV = modes.y == GraphAddressConstant && ( uv.y < 0.0 || uv.y > 1.0 );

    if ( outsideU || outsideV ) {
        return 0;
    }

    float2 size;
    texture.GetDimensions( size.x, size.y );
    float2 halfTexel = 0.5 / max( size, 1.0 );
    float2 addressed = float2( AddressMaterialGraphCoordinate( uv.x, modes.x, halfTexel.x ), AddressMaterialGraphCoordinate( uv.y, modes.y, halfTexel.y ) );

    if ( closest ) {
        int2 texel = min( int2( floor( frac( addressed ) * size ) ), int2( size ) - 1 );
        return texture.Load( int3( texel, 0 ) );
    }

    return texture.SampleGrad( sampler, addressed, dx, dy );
}

// Trilinear value noise in [0, 1].
float MaterialGraphNoise( float3 position ) {
    float3 cell = floor( position );
    float3 f = position - cell;
    float3 u = f * f * ( 3.0 - 2.0 * f );
    float result = 0;
    [unroll]
    for ( uint corner = 0; corner < 8; ++corner ) {
        float3 offset = float3( corner & 1u, ( corner >> 1u ) & 1u, ( corner >> 2u ) & 1u );
        float3 weight = lerp( 1.0 - u, u, offset );
        result += MaterialGraphHash( cell + offset ) * weight.x * weight.y * weight.z;
    }
    return result;
}

// Worley F1: the distance to the nearest of one jittered point per cell.
float MaterialGraphVoronoi( float3 position ) {
    float3 cell = floor( position );
    float nearest = 8.0;
    [unroll]
    for ( int z = -1; z <= 1; ++z ) {
        [unroll]
        for ( int y = -1; y <= 1; ++y ) {
            [unroll]
            for ( int x = -1; x <= 1; ++x ) {
                float3 neighbor = cell + float3( x, y, z );
                float3 jitter = float3( MaterialGraphHash( neighbor ), MaterialGraphHash( neighbor + 17.0 ), MaterialGraphHash( neighbor + 31.0 ) );
                nearest = min( nearest, length( neighbor + jitter - position ) );
            }
        }
    }
    return nearest;
}

float4 GetMaterialGraphComponentMask( uint width ) {
    return float4( width > 0 ? 1.0 : 0.0, width > 1 ? 1.0 : 0.0, width > 2 ? 1.0 : 0.0, width > 3 ? 1.0 : 0.0 );
}

// One register: a value and its screen-space derivatives.
struct MaterialGraphRegister {
    float4 mValue;
    float4 mDx;
    float4 mDy;
};

// A noise result as a register: scalars splatted, vectors padded with zeros.
float4 GetMaterialXNoiseRegister( float3 value, uint immediate ) {
    uint width = ( immediate >> GraphNoiseWidthShift ) & GraphNoiseWidthMask;
    return width == 1 ? value.xxxx : float4( width == 2 ? float3( value.xy, 0 ) : value, 0 );
}

// One operation of the interpreter. Compiled materials call it with constant operations
// and registers, so the switch folds away and both paths compute exactly the same thing.
// Slang has to copy it in and fold it: the optimizer behind it copies every call into every
// caller before it folds anything, millions of instructions with a whole switch per node.
[ForceInline]
MaterialGraphRegister ExecuteMaterialGraphOperation( uint operation, uint immediate, uint textureSlot, float4 literal,
    MaterialGraphRegister ra, MaterialGraphRegister rb, MaterialGraphRegister rc, MaterialGraphInputs input, SamplerState sampler ) {
    float4 a = ra.mValue;
    float4 ax = ra.mDx;
    float4 ay = ra.mDy;
    float4 b = rb.mValue;
    float4 bx = rb.mDx;
    float4 by = rb.mDy;
    float4 c = rc.mValue;
    float4 cx = rc.mDx;
    float4 cy = rc.mDy;
    float4 value = 0;
    float4 dx = 0;
    float4 dy = 0;

    switch ( operation ) {
        case GraphOpLiteral:
            value = literal;
            break;

        case GraphOpInput:
            switch ( immediate ) {
                case GraphInputUV0:
                    value = float4( input.mUV, 0, 0 );
                    dx = float4( input.mUvDx, 0, 0 );
                    dy = float4( input.mUvDy, 0, 0 );
                    break;
                case GraphInputUV1:
                    value = float4( input.mUV1, 0, 0 );
                    dx = float4( input.mUvDx, 0, 0 );
                    dy = float4( input.mUvDy, 0, 0 );
                    break;
                case GraphInputWorldPosition:
                    value = float4( input.mWorldPosition, 0 );
                    dx = float4( input.mPositionDx, 0 );
                    dy = float4( input.mPositionDy, 0 );
                    break;
                case GraphInputWorldNormal:
                case GraphInputSceneNormal:
                    value = float4( input.mWorldNormal, 0 );
                    dx = float4( input.mNormalDx, 0 );
                    dy = float4( input.mNormalDy, 0 );
                    break;
                case GraphInputTangent:
                    value = float4( input.mTangent, 0 );
                    break;
                case GraphInputVertexColor:
                    value = input.mVertexColor;
                    break;
                case GraphInputCameraVector:
                    value = float4( input.mCameraVector, 0 );
                    break;
                case GraphInputTime:
                    value = input.mTime.xxxx;
                    break;
                case GraphInputScreenPosition:
                    value = float4( input.mScreenPosition, 0, 0 );
                    break;
                case GraphInputSceneColor:
                case GraphInputParticleColor:
                    value = input.mInputColor;
                    break;
                case GraphInputSceneDepth:
                    value = input.mDepth.xxxx;
                    break;
                case GraphInputParticleAge:
                    value = input.mParticleAge.xxxx;
                    break;
                case GraphInputDensity:
                    value = input.mDensity.xxxx;
                    break;
                case GraphInputStrandPosition:
                    value = input.mStrand.xxxx;
                    break;
                case GraphInputStrandRandom:
                    value = input.mStrand.yyyy;
                    break;
                case GraphInputStrandLength:
                    value = input.mStrand.zzzz;
                    break;
                case GraphInputHeight:
                    value = input.mWorldPosition.yyyy;
                    dx = input.mPositionDx.yyyy;
                    dy = input.mPositionDy.yyyy;
                    break;
                case GraphInputObjectPosition: {
                    float3x3 worldToObject = GetMaterialGraphWorldToObjectLinear( input );
                    value = float4( GetMaterialGraphObjectPosition( input ), 0 );
                    dx = float4( mul( worldToObject, input.mPositionDx ), 0 );
                    dy = float4( mul( worldToObject, input.mPositionDy ), 0 );
                    break;
                }
                case GraphInputObjectNormal:
                    value = float4( GetMaterialGraphObjectNormal( input ), 0 );
                    dx = float4( mul( input.mNormalDx, ( float3x3 )input.mObjectToWorld ), 0 );
                    dy = float4( mul( input.mNormalDy, ( float3x3 )input.mObjectToWorld ), 0 );
                    break;
            }
            break;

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
            dx = value * ( bx * log( max( a, GraphSafeEpsilon ) ) + b * ax / max( a, GraphSafeEpsilon ) );
            dy = value * ( by * log( max( a, GraphSafeEpsilon ) ) + b * ay / max( a, GraphSafeEpsilon ) );
            break;
        case GraphOpMinimum:
            value = min( a, b );
            dx = select( a < b, ax, bx );
            dy = select( a < b, ay, by );
            break;
        case GraphOpMaximum:
            value = max( a, b );
            dx = select( a > b, ax, bx );
            dy = select( a > b, ay, by );
            break;
        case GraphOpAbsolute:
            value = abs( a );
            dx = sign( a ) * ax;
            dy = sign( a ) * ay;
            break;
        case GraphOpFloor:
            value = floor( a );
            break;
        case GraphOpFraction:
            value = frac( a );
            dx = ax;
            dy = ay;
            break;
        case GraphOpSaturate:
            value = saturate( a );
            dx = select( a > 0 && a < 1, ax, 0 );
            dy = select( a > 0 && a < 1, ay, 0 );
            break;
        case GraphOpOneMinus:
            value = 1.0 - a;
            dx = -ax;
            dy = -ay;
            break;
        case GraphOpSine:
            value = sin( a );
            dx = cos( a ) * ax;
            dy = cos( a ) * ay;
            break;
        case GraphOpCosine:
            value = cos( a );
            dx = -sin( a ) * ax;
            dy = -sin( a ) * ay;
            break;
        case GraphOpClamp:
            value = clamp( a, b, c );
            dx = select( a < b, bx, select( a > c, cx, ax ) );
            dy = select( a < b, by, select( a > c, cy, ay ) );
            break;
        case GraphOpLerp:
            value = lerp( a, b, c );
            dx = lerp( ax, bx, c ) + ( b - a ) * cx;
            dy = lerp( ay, by, c ) + ( b - a ) * cy;
            break;
        case GraphOpStep:
            value = step( a, b );
            break;
        case GraphOpSmoothStep:
            value = smoothstep( a, b, c );
            break;
        case GraphOpSelect:
            value = a.x > 0.5 ? b : c;
            dx = a.x > 0.5 ? bx : cx;
            dy = a.x > 0.5 ? by : cy;
            break;

        case GraphOpDot: {
            float4 mask = GetMaterialGraphComponentMask( immediate );
            value = dot( a * mask, b ).xxxx;
            dx = ( dot( ax * mask, b ) + dot( a * mask, bx ) ).xxxx;
            dy = ( dot( ay * mask, b ) + dot( a * mask, by ) ).xxxx;
            break;
        }
        case GraphOpCross:
            value = float4( cross( a.xyz, b.xyz ), 0 );
            dx = float4( cross( ax.xyz, b.xyz ) + cross( a.xyz, bx.xyz ), 0 );
            dy = float4( cross( ay.xyz, b.xyz ) + cross( a.xyz, by.xyz ), 0 );
            break;
        case GraphOpNormalize:
        case GraphOpLength: {
            float4 mask = GetMaterialGraphComponentMask( immediate );
            float4 v = a * mask;
            float magnitude = max( length( v ), GraphSafeEpsilon );
            if ( operation == GraphOpLength ) {
                value = magnitude.xxxx;
                dx = ( dot( v, ax ) / magnitude ).xxxx;
                dy = ( dot( v, ay ) / magnitude ).xxxx;
            }
            else {
                value = v / magnitude;
                dx = ( ax * mask - value * dot( value, ax ) ) / magnitude;
                dy = ( ay * mask - value * dot( value, ay ) ) / magnitude;
            }
            break;
        }
        case GraphOpComponent:
            value = a[immediate & 3].xxxx;
            dx = ax[immediate & 3].xxxx;
            dy = ay[immediate & 3].xxxx;
            break;
        case GraphOpAppend: {
            uint first = immediate & 15u;
            uint second = ( immediate >> 4 ) & 15u;
            [unroll]
            for ( uint k = 0; k < 4; ++k ) {
                bool fromSecond = k >= first && k < first + second;
                bool inside = k < first + second;
                value[k] = inside ? ( fromSecond ? b[k - first] : a[k] ) : 0;
                dx[k] = inside ? ( fromSecond ? bx[k - first] : ax[k] ) : 0;
                dy[k] = inside ? ( fromSecond ? by[k - first] : ay[k] ) : 0;
            }
            break;
        }
        case GraphOpSwizzle: {
            uint count = immediate >> 8;
            [unroll]
            for ( uint k = 0; k < 4; ++k ) {
                uint component = count == 1 ? ( immediate & 3u ) : ( ( immediate >> ( 2 * k ) ) & 3u );
                value[k] = k < count || count == 1 ? a[component] : 0;
                dx[k] = k < count || count == 1 ? ax[component] : 0;
                dy[k] = k < count || count == 1 ? ay[component] : 0;
            }
            break;
        }
        case GraphOpConvert: {
            uint from = immediate & 15u;
            uint to = ( immediate >> 4 ) & 15u;
            bool color = ( ( immediate >> 8 ) & 1u ) != 0;
            if ( to == 1 ) {
                value = a.xxxx;
                dx = ax.xxxx;
                dy = ay.xxxx;
            }
            else {
                // A scalar is already splatted; vectors keep their components and pad zeros.
                float4 keep = from == 1 ? float4( 1, 1, 1, 1 ) : GetMaterialGraphComponentMask( min( from, to ) );
                value = a * keep;
                dx = ax * keep;
                dy = ay * keep;
                if ( color && from < 4 ) {
                    value.a = 1;
                    dx.a = 0;
                    dy.a = 0;
                }
            }
            break;
        }
        case GraphOpTransform: {
            float3 tangent;
            float3 bitangent;
            float3 normal;
            GetMaterialGraphFrame( input, tangent, bitangent, normal );
            uint fromSpace = immediate >> 8;
            uint toSpace = immediate & 0xFFu;
            float3 v = a.xyz;
            if ( fromSpace == GraphSpaceTangent && toSpace == GraphSpaceWorld ) {
                v = tangent * v.x + bitangent * v.y + normal * v.z;
            }
            else if ( fromSpace == GraphSpaceWorld && toSpace == GraphSpaceTangent ) {
                v = float3( dot( v, tangent ), dot( v, bitangent ), dot( v, normal ) );
            }
            value = float4( v, 0 );
            break;
        }

        case GraphOpTexture2D:
        case GraphOpTextureCube: {
            uint texture = textureSlot;
            value = float4( 1, 1, 1, 1 );
            if ( texture != ~0u ) {
                texture = NonUniformResourceIndex( texture );
                // Explicit gradients work in raster, compute and ray shaders;
                // non-raster callers supply their footprint, or mip zero.
                value = operation == GraphOpTexture2D ?
                    SampleMaterialGraphTexture2D( materialGraphTextures[texture], sampler, a.xy, ax.xy, ay.xy, immediate ) :
                    materialGraphCubes[texture].SampleGrad( sampler, a.xyz, ax.xyz, ay.xyz );
            }
            if ( ( immediate & GraphColorTextureBit ) != 0 ) {
                value.rgb = pow( max( value.rgb, 0 ), GraphGamma.xxx );
            }
            break;
        }
        case GraphOpNormalMap: {
            float3 tangent;
            float3 bitangent;
            float3 normal;
            GetMaterialGraphFrame( input, tangent, bitangent, normal );
            float3 mapped = a.xyz * 2.0 - 1.0;
            mapped.xy *= b.x;
            value = float4( normalize( tangent * mapped.x + bitangent * mapped.y + normal * mapped.z ), 0 );
            break;
        }
        case GraphOpNoise:
            value = MaterialGraphNoise( a.xyz * b.x ).xxxx;
            break;
        case GraphOpVoronoi:
            value = MaterialGraphVoronoi( a.xyz * b.x ).xxxx;
            break;

        // MaterialX's noise library; patterns carry no gradients, like the noises above.
        case GraphOpMaterialXNoise:
            value = GetMaterialXNoiseRegister( MxPerlin( a.xyz, immediate & GraphNoiseDimensionMask ), immediate );
            break;
        case GraphOpMaterialXFractal:
            value = GetMaterialXNoiseRegister( MxFractal( a.xyz, immediate & GraphNoiseDimensionMask,
                ( immediate >> GraphNoiseOctavesShift ) & GraphNoiseOctavesMask, b.x, c.x ), immediate );
            break;
        case GraphOpMaterialXCellNoise:
            value = GetMaterialXNoiseRegister( MxCellNoise( a.xyz, immediate & GraphNoiseDimensionMask,
                ( ( immediate >> GraphNoiseWidthShift ) & GraphNoiseWidthMask ) > 1 ), immediate );
            break;
        case GraphOpMaterialXWorley:
            value = GetMaterialXNoiseRegister( MxWorley( a.xyz, b.x, immediate & GraphNoiseDimensionMask,
                ( immediate >> GraphNoiseWidthShift ) & GraphNoiseWidthMask, ( immediate & GraphNoiseSolidBit ) != 0 ), immediate );
            break;

        // Colour conversions: piecewise functions, so their screen derivatives are forward
        // differences along the argument's own, f( a + da ) - f( a ), exact to first order.
        case GraphOpHsvToRgb:
            value = float4( MaterialGraphHsvToRgb( a.xyz ), 0 );
            dx = float4( MaterialGraphHsvToRgb( a.xyz + ax.xyz ), 0 ) - value;
            dy = float4( MaterialGraphHsvToRgb( a.xyz + ay.xyz ), 0 ) - value;
            break;
        case GraphOpRgbToHsv:
            value = float4( MaterialGraphRgbToHsv( a.xyz ), 0 );
            dx = float4( MaterialGraphRgbToHsv( a.xyz + ax.xyz ), 0 ) - value;
            dy = float4( MaterialGraphRgbToHsv( a.xyz + ay.xyz ), 0 ) - value;
            break;
    }

    MaterialGraphRegister result;
    result.mValue = value;
    result.mDx = dx;
    result.mDy = dy;
    return result;
}

// The constant fields: what a graph with no program, or an output it does not decide, reads.
MaterialGraphResult BeginMaterialGraphResult( MaterialGraphBinding binding, uint requestedOutputs ) {
    MaterialGraphResult result;
    result.mMask = binding.mConstantMask & requestedOutputs;
    result.mColorOpacity = binding.mColorOpacity;
    result.mSurface = binding.mSurface;
    result.mEmission = binding.mEmission;
    result.mNormal = binding.mNormal;
    result.mLayers = binding.mLayers;
    result.mLobes = binding.mLobes;
    result.mFuzzColor = binding.mFuzzColor;
    return result;
}

MaterialGraphInstruction LoadMaterialGraphInstruction( Pointer code, uint index ) {
    return LoadBufferValue<MaterialGraphInstruction>( code, index * sizeof( MaterialGraphInstruction ) );
}

// The interpreter: runs any program, one instruction per loop iteration.
MaterialGraphResult InterpretMaterialGraph( MaterialGraphBinding binding, MaterialGraphInputs input,
    SamplerState sampler, uint requestedOutputs = GraphAllOutputs ) {
    MaterialGraphResult result = BeginMaterialGraphResult( binding, requestedOutputs );

    // Constant graphs never allocate executable code. Default material records
    // also take this path, without reading an instruction or sampling a texture.
    if ( binding.mProgram == 0 ) {
        return result;
    }

    uint4 header = LoadBufferValue<uint4>( binding.mProgram, 0 );
    Pointer codeAddress = binding.mProgram + sizeof( uint4 );
    MaterialGraphRegister registers[GraphRegisterCount] = {};

    [loop]
    for ( uint index = 0; index < header.x; ++index ) {
        MaterialGraphInstruction instruction = LoadMaterialGraphInstruction( codeAddress, index );
        uint operation = instruction.mOperation.x & GraphOpcodeMask;
        uint packed = instruction.mOperation.y;
        uint immediate = instruction.mOperation.w;

        // Each instruction knows the outputs it feeds: depth, shadow and selection passes
        // evaluate opacity only and skip unrelated shading work.
        if ( ( ( instruction.mOperation.x >> GraphOutputMaskShift ) & requestedOutputs ) == 0 ) {
            continue;
        }

        uint destination = min( packed & GraphFieldMask, GraphRegisterCount - 1 );
        uint s0 = min( ( packed >> 16 ) & GraphFieldMask, GraphRegisterCount - 1 );
        uint s1 = min( packed >> 24, GraphRegisterCount - 1 );
        uint s2 = min( instruction.mOperation.z & GraphFieldMask, GraphRegisterCount - 1 );

        if ( operation == GraphOpStore ) {
            StoreMaterialGraphOutput( result, immediate, registers[s0].mValue );
            continue;
        }

        registers[destination] = ExecuteMaterialGraphOperation( operation, immediate, instruction.mOperation.z, instruction.mValue,
            registers[s0], registers[s1], registers[s2], input, sampler );
    }

    return result;
}

// Generated code for materials marked Compiled ( replaced at run time ).
#include "CompiledMaterials.slang"

// A compiled material runs its generated function; everything else, and shapes this build
// of the shader does not know yet, runs on the interpreter with the same result.
MaterialGraphResult EvaluateMaterialGraph( MaterialGraphBinding binding, MaterialGraphInputs input,
    SamplerState sampler, uint requestedOutputs = GraphAllOutputs ) {
    uint shape = binding.mConnectedMask >> GraphCompiledShapeShift;
    MaterialGraphResult result;

    if ( shape != 0 && EvaluateCompiledMaterialGraph( shape, binding, input, sampler, requestedOutputs, result ) ) {
        return result;
    }

    return InterpretMaterialGraph( binding, input, sampler, requestedOutputs );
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
