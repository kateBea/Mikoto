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

#include <cstdio>
#include <initializer_list>
#include <string>
#include <mutex>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <ankerl/unordered_dense.h>

#include <Material/Graph/MaterialCodegen.hh>

namespace mikoto::material::graph {
    static constexpr core::u64 kHashOffset{ 14695981039346656037ull };
    static constexpr core::u64 kHashPrime{ 1099511628211ull };
    static constexpr core::usize kLineCapacity{ 256 };

    // FNV-1a over 32-bit words.
    static auto HashWord( core::u64 hash, core::u32 word ) -> core::u64 {
        return ( hash ^ word ) * kHashPrime;
    }

    auto HashProgramShape( const MaterialGraphProgram &program ) -> core::u64 {
        auto hash{ kHashOffset };

        for ( const auto &instruction: program.mInstructions ) {
            hash = HashWord( hash, instruction.mOperation.x );
            hash = HashWord( hash, instruction.mOperation.y );
            hash = HashWord( hash, instruction.mOperation.w );

            // Samples keep their texture slot in .z: the payload patches it, so it is not shape.
            const auto operation{ instruction.GetOperation() };
            const bool sample{ operation == MaterialGraphOperation::eTexture2D || operation == MaterialGraphOperation::eTextureCube };
            hash = HashWord( hash, sample ? 0u : instruction.mOperation.z );
        }

        return hash;
    }

    auto GetCompiledMaterialName( const MaterialGraphProgram &program ) -> eastl::string {
        eastl::array<char, kLineCapacity> name{};
        std::snprintf( name.data(), name.size(), "EvaluateMaterialGraph_%016llx", static_cast<unsigned long long>( HashProgramShape( program ) ) );
        return name.data();
    }

    // Register indices clamp as the interpreter clamps them.
    MKT_NODISCARD static auto Register( core::u32 packed, core::u32 shift ) -> core::u32 {
        return eastl::min( ( packed >> shift ) & kMaterialGraphFieldMask, kMaterialGraphRegisterCount - 1 );
    }

    auto GenerateMaterialSlang( const MaterialGraphProgram &program ) -> eastl::string {
        eastl::string code{};
        eastl::array<char, kLineCapacity> line{};
        const auto append{ [&]( const char *format, auto... arguments ) {
            std::snprintf( line.data(), line.size(), format, arguments... );
            code += line.data();
        } };

        append( "// Generated from a material graph by Mikoto; regenerate instead of editing.\n" );
        append( "MaterialGraphResult %s( MaterialGraphBinding binding, MaterialGraphInputs input,\n", GetCompiledMaterialName( program ).c_str() );
        code += "    SamplerState sampler, uint requestedOutputs = GraphAllOutputs ) {\n"
                "    MaterialGraphResult result = BeginMaterialGraphResult( binding, requestedOutputs );\n\n"
                "    if ( binding.mProgram == 0 ) {\n"
                "        return result;\n"
                "    }\n\n"
                "    Pointer code = binding.mProgram + sizeof( uint4 );\n"
                "    MaterialGraphRegister r[GraphRegisterCount] = {};\n";

        for ( core::u32 index{}; index < program.mInstructions.size(); ++index ) {
            const auto &instruction{ program.mInstructions[index] };
            const auto &operation{ instruction.mOperation };
            const auto opcode{ static_cast<core::u32>( instruction.GetOperation() ) };

            // An instruction feeding no requested output is skipped, as the interpreter skips it.
            append( "\n    if ( ( requestedOutputs & %uu ) != 0 ) {\n", instruction.GetOutputs() );

            if ( instruction.GetOperation() == MaterialGraphOperation::eStore ) {
                append( "        StoreMaterialGraphOutput( result, %uu, r[%u].mValue );\n", operation.w, Register( operation.y, kMaterialGraphSource0Shift ) );
            }
            else {
                append( "        MaterialGraphInstruction i = LoadMaterialGraphInstruction( code, %u );\n", index );
                append( "        r[%u] = ExecuteMaterialGraphOperation( %uu, %uu, i.mOperation.z, i.mValue, r[%u], r[%u], r[%u], input, sampler );\n",
                    Register( operation.y, kMaterialGraphDestinationShift ), opcode, operation.w, Register( operation.y, kMaterialGraphSource0Shift ),
                    Register( operation.y, kMaterialGraphSource1Shift ), Register( operation.z, kMaterialGraphSource2Shift ) );
            }

            code += "    }\n";
        }

        code += "\n    return result;\n}\n";
        return code;
    }
    struct CompiledShapes {
        std::mutex mMutex{};
        ankerl::unordered_dense::map<core::u64, core::u32> mNumbers{};
        eastl::vector<MaterialGraphProgram> mPrograms{};// In number order; number = index + 1.
        core::u64 mRevision{};
    };

    static auto GetCompiledShapes() -> CompiledShapes & {
        static CompiledShapes shapes{};
        return shapes;
    }

    auto RegisterCompiledShape( const MaterialGraphProgram &program ) -> void {
        if ( program.mInstructions.empty() ) {
            return;
        }

        auto &shapes{ GetCompiledShapes() };
        const std::lock_guard lock{ shapes.mMutex };

        if ( shapes.mNumbers.contains( program.mShapeHash ) || shapes.mPrograms.size() >= kMaterialGraphMaxCompiledShapes ) {
            return;
        }

        shapes.mPrograms.push_back( program );
        shapes.mNumbers.emplace( program.mShapeHash, core::as<core::u32>( shapes.mPrograms.size() ) );
        ++shapes.mRevision;
    }

    auto FindCompiledShape( core::u64 shapeHash ) -> core::u32 {
        auto &shapes{ GetCompiledShapes() };
        const std::lock_guard lock{ shapes.mMutex };
        const auto found{ shapes.mNumbers.find( shapeHash ) };
        return found != shapes.mNumbers.end() ? found->second : 0u;
    }

    auto GetCompiledShapesRevision() -> core::u64 {
        auto &shapes{ GetCompiledShapes() };
        const std::lock_guard lock{ shapes.mMutex };
        return shapes.mRevision;
    }

    auto GenerateCompiledMaterialsModule() -> eastl::string {
        auto &shapes{ GetCompiledShapes() };
        eastl::vector<MaterialGraphProgram> programs{};
        {
            const std::lock_guard lock{ shapes.mMutex };
            programs = shapes.mPrograms;
        }

        eastl::string module{ "// Compiled materials, written by the renderer from the materials marked Compiled.\n"
                              "// This file is generated: it is replaced at run time and its default declares no shapes.\n"
                              "#ifndef MIKOTO_COMPILED_MATERIALS_SLANG\n#define MIKOTO_COMPILED_MATERIALS_SLANG\n\n" };

        for ( const auto &program: programs ) {
            module += GenerateMaterialSlang( program );
            module += '\n';
        }

        module += "// Runs shape @p shape, numbered by the engine from 1; false when this build of the shader does not know it.\n"
                  "bool EvaluateCompiledMaterialGraph( uint shape, MaterialGraphBinding binding, MaterialGraphInputs input,\n"
                  "    SamplerState sampler, uint requestedOutputs, out MaterialGraphResult result ) {\n"
                  "    switch ( shape ) {\n";

        eastl::array<char, kLineCapacity> line{};

        for ( core::usize i{}; i < programs.size(); ++i ) {
            std::snprintf( line.data(), line.size(), "        case %zuu:\n            result = %s( binding, input, sampler, requestedOutputs );\n            return true;\n",
                i + 1, GetCompiledMaterialName( programs[i] ).c_str() );
            module += line.data();
        }

        module += "        default:\n"
                  "            result = BeginMaterialGraphResult( binding, requestedOutputs );\n"
                  "            return false;\n"
                  "    }\n"
                  "}\n\n#endif// MIKOTO_COMPILED_MATERIALS_SLANG\n";
        return module;
    }
    // =================================================
    // Readable function bodies ( GenerateFunctionSlang )
    // =================================================

    static constexpr core::cstr kComponentNames{ "xyzw" };
    static constexpr core::u32 kComponentMask{ 3u };
    static constexpr core::u32 kSwizzleBits{ 2u };
    static constexpr core::u32 kSpaceShift{ 8u };
    static constexpr core::u32 kSpaceMask{ 0xFFu };

    static auto GetSlangType( ValueType type ) -> eastl::string_view {
        switch ( type ) {
            case ValueType::eBool: return "bool";
            case ValueType::eInt: return "int";
            case ValueType::eFloat2: return "float2";
            case ValueType::eFloat3: return "float3";
            case ValueType::eFloat4:
            case ValueType::eColor: return "float4";
            case ValueType::eTexture2D: return "Texture2D";
            case ValueType::eTextureCube: return "TextureCube";
            case ValueType::eClosure: return "MaterialGraphResult";
            default: return "float";
        }
    }

    // A Slang identifier from a pin name: letters, digits and underscores, not starting with a digit.
    static auto ToIdentifier( eastl::string_view name, eastl::string_view fallback ) -> eastl::string {
        eastl::string identifier{};

        for ( const char character: name ) {
            const bool letter{ ( character >= 'a' && character <= 'z' ) || ( character >= 'A' && character <= 'Z' ) || character == '_' };
            const bool digit{ character >= '0' && character <= '9' };
            identifier.push_back( letter || digit ? character : '_' );
        }

        if ( identifier.empty() ) {
            identifier = eastl::string{ fallback };
        }

        if ( identifier.front() >= '0' && identifier.front() <= '9' ) {
            identifier.insert( identifier.begin(), '_' );
        }

        return identifier;
    }

    // A float literal that always reads as a float ( "1.0", not "1" ).
    static auto FormatFloat( core::f32 value ) -> eastl::string {
        eastl::array<char, kLineCapacity> text{};
        std::snprintf( text.data(), text.size(), "%.7g", static_cast<double>( value ) );
        eastl::string result{ text.data() };

        if ( result.find_first_of( ".eEn" ) == eastl::string::npos ) {
            result += ".0";
        }

        return result;
    }

    static auto FormatConstant( const Value &value ) -> eastl::string {
        switch ( value.mType ) {
            case ValueType::eBool: return value.mBoolean ? "true" : "false";
            case ValueType::eInt: {
                eastl::array<char, kLineCapacity> text{};
                std::snprintf( text.data(), text.size(), "%d", value.mInteger );
                return text.data();
            }
            default: break;
        }

        const auto count{ GetComponentCount( value.mType ) };

        if ( count <= 1 ) {
            return FormatFloat( value.mNumber.x );
        }

        eastl::string result{ GetSlangType( value.mType ) };
        result += "( ";

        for ( core::u32 component{}; component < count; ++component ) {
            result += FormatFloat( value.mNumber[component] );
            result += component + 1 < count ? ", " : " )";
        }

        return result;
    }

    static auto GetInputExpression( MaterialInput input ) -> eastl::string_view {
        switch ( input ) {
            case MaterialInput::eUV0: return "input.mUV";
            case MaterialInput::eUV1: return "input.mUV1";
            case MaterialInput::eWorldPosition: return "input.mWorldPosition";
            case MaterialInput::eWorldNormal:
            case MaterialInput::eSceneNormal: return "input.mWorldNormal";
            case MaterialInput::eTangent: return "input.mTangent";
            case MaterialInput::eVertexColor: return "input.mVertexColor";
            case MaterialInput::eCameraVector: return "input.mCameraVector";
            case MaterialInput::eTime: return "input.mTime";
            case MaterialInput::eScreenPosition: return "input.mScreenPosition";
            case MaterialInput::eSceneColor:
            case MaterialInput::eParticleColor: return "input.mInputColor";
            case MaterialInput::eSceneDepth: return "input.mDepth";
            case MaterialInput::eParticleAge: return "input.mParticleAge";
            case MaterialInput::eDensity: return "input.mDensity";
            case MaterialInput::eStrandPosition: return "input.mStrand.x";
            case MaterialInput::eStrandRandom: return "input.mStrand.y";
            case MaterialInput::eStrandLength: return "input.mStrand.z";
            case MaterialInput::eHeight: return "input.mWorldPosition.y";
            case MaterialInput::eObjectPosition: return "GetMaterialGraphObjectPosition( input )";
            case MaterialInput::eObjectNormal: return "GetMaterialGraphObjectNormal( input )";
            default: return "0.0";
        }
    }

    static auto GetSpaceName( core::u32 space ) -> eastl::string_view {
        switch ( static_cast<MaterialSpace>( space ) ) {
            case MaterialSpace::eTangent: return "GraphSpaceTangent";
            case MaterialSpace::eWorld: return "GraphSpaceWorld";
            default: return "GraphSpaceView";
        }
    }

    // The first @p count component names, "xyz" for three.
    static auto GetComponents( core::u32 count ) -> eastl::string {
        return eastl::string{ kComponentNames, count };
    }

    static auto Call( eastl::string_view function, std::initializer_list<eastl::string_view> arguments ) -> eastl::string {
        eastl::string result{ function };
        result += "( ";
        core::usize index{};

        for ( const auto argument: arguments ) {
            result.append( argument.data(), argument.size() );
            result += ++index < arguments.size() ? ", " : " )";
        }

        return result;
    }

    // An implicit link conversion written out ( the interpreter's GraphOpConvert ).
    static auto Convert( const eastl::string &value, ValueType from, ValueType to ) -> eastl::string {
        const auto fromCount{ GetComponentCount( from ) };
        const auto toCount{ GetComponentCount( to ) };

        if ( fromCount == 0 || toCount == 0 || fromCount == toCount ) {
            return fromCount == toCount ? value : eastl::string{ "( " } + eastl::string{ GetSlangType( to ) } + " )" + value;
        }

        if ( toCount == 1 ) {
            return value + ".x";
        }

        if ( fromCount == 1 ) {
            return eastl::string{ "( " } + eastl::string{ GetSlangType( to ) } + " )" + value;
        }

        if ( toCount < fromCount ) {
            return value + "." + GetComponents( toCount );
        }

        // Wider: zeros, or an opaque alpha for colours.
        eastl::string result{ GetSlangType( to ) };
        result += "( " + value;

        for ( core::u32 component{ fromCount }; component < toCount; ++component ) {
            result += to == ValueType::eColor && component == 3 ? ", 1.0" : ", 0.0";
        }

        return result + " )";
    }

    auto GenerateFunctionSlang( eastl::string_view name, const MaterialInterface &interface, const MaterialIR &ir ) -> eastl::string {
        const auto function{ ToIdentifier( name, "MaterialFunction" ) };
        const auto &instructions{ ir.mInstructions };
        eastl::vector<eastl::string> names( instructions.size() );
        eastl::string body{};

        for ( core::usize index{}; index < instructions.size(); ++index ) {
            const auto &instruction{ instructions[index] };
            const auto argument{ [&]( core::usize slot ) -> eastl::string_view {
                return slot < instruction.mArguments.size() ? eastl::string_view{ names[instruction.mArguments[slot]] } : eastl::string_view{ "0.0" };
            } };
            const auto a{ argument( 0 ) };
            const auto b{ argument( 1 ) };
            const auto c{ argument( 2 ) };
            const auto immediate{ instruction.mImmediate };
            const auto width{ GetComponentCount( instruction.mType ) };
            eastl::string expression{};

            switch ( instruction.mOp ) {
                // Leaves are written where they are used.
                case IROp::eConstant:
                    names[index] = FormatConstant( instruction.mConstant );
                    continue;
                case IROp::eInput:
                    names[index] = eastl::string{ GetInputExpression( static_cast<MaterialInput>( immediate ) ) };
                    continue;
                case IROp::eParameter:
                    names[index] = immediate < ir.mParameters.size() ? ToIdentifier( ir.mParameters[immediate].mName, "Input" ) : eastl::string{ "0.0" };
                    continue;
                case IROp::eTexture: {
                    const auto found{ eastl::find_if( ir.mParameters.begin(), ir.mParameters.end(), [&]( const IRParameter &entry ) {
                        return entry.mTextureSlot == immediate;
                    } ) };

                    if ( found != ir.mParameters.end() ) {
                        names[index] = ToIdentifier( found->mName, "Texture" );
                    }
                    else {
                        const auto path{ immediate < ir.mTextures.size() ? eastl::string{ ir.mTextures[immediate].GetC_Str() } : eastl::string{} };
                        names[index] = "materialGraphTextures[" + eastl::string{ std::to_string( immediate ).c_str() } + "] /* " + path + " */";
                    }

                    continue;
                }

                case IROp::eAdd: expression = eastl::string{ a } + " + " + eastl::string{ b }; break;
                case IROp::eSubtract: expression = eastl::string{ a } + " - " + eastl::string{ b }; break;
                case IROp::eMultiply: expression = eastl::string{ a } + " * " + eastl::string{ b }; break;
                case IROp::eDivide: expression = eastl::string{ a } + " / " + eastl::string{ b }; break;
                case IROp::ePower: expression = Call( "pow", { a, b } ); break;
                case IROp::eMinimum: expression = Call( "min", { a, b } ); break;
                case IROp::eMaximum: expression = Call( "max", { a, b } ); break;
                case IROp::eAbsolute: expression = Call( "abs", { a } ); break;
                case IROp::eFloor: expression = Call( "floor", { a } ); break;
                case IROp::eFraction: expression = Call( "frac", { a } ); break;
                case IROp::eSaturate: expression = Call( "saturate", { a } ); break;
                case IROp::eOneMinus: expression = "1.0 - " + eastl::string{ a }; break;
                case IROp::eSine: expression = Call( "sin", { a } ); break;
                case IROp::eCosine: expression = Call( "cos", { a } ); break;
                case IROp::eClamp: expression = Call( "clamp", { a, b, c } ); break;
                case IROp::eLerp: expression = Call( "lerp", { a, b, c } ); break;
                case IROp::eStep: expression = Call( "step", { a, b } ); break;
                case IROp::eSmoothStep: expression = Call( "smoothstep", { a, b, c } ); break;
                case IROp::eSelect: {
                    const bool scalar{ GetComponentCount( instructions[instruction.mArguments[0]].mType ) <= 1 };
                    expression = eastl::string{ a } + ( scalar ? "" : ".x" ) + " > 0.5 ? " + eastl::string{ b } + " : " + eastl::string{ c };
                    break;
                }
                case IROp::eDot: expression = Call( "dot", { a, b } ); break;
                case IROp::eCross: expression = Call( "cross", { a, b } ); break;
                case IROp::eHsvToRgb: expression = Call( "MaterialGraphHsvToRgb", { a } ); break;
                case IROp::eRgbToHsv: expression = Call( "MaterialGraphRgbToHsv", { a } ); break;
                case IROp::eNormalize: expression = Call( "normalize", { a } ); break;
                case IROp::eLength: expression = Call( "length", { a } ); break;
                case IROp::eComponent: expression = eastl::string{ a } + "." + kComponentNames[immediate & kComponentMask]; break;
                case IROp::eAppend: {
                    eastl::string arguments{};

                    for ( core::usize slot{}; slot < instruction.mArguments.size(); ++slot ) {
                        arguments += ( slot > 0 ? ", " : "" ) + names[instruction.mArguments[slot]];
                    }

                    expression = eastl::string{ GetSlangType( instruction.mType ) } + "( " + arguments + " )";
                    break;
                }
                case IROp::eSwizzle: {
                    eastl::string components{};

                    for ( core::u32 component{}; component < width; ++component ) {
                        components.push_back( kComponentNames[( immediate >> ( kSwizzleBits * component ) ) & kComponentMask] );
                    }

                    expression = eastl::string{ a } + "." + components;
                    break;
                }
                case IROp::eConvert:
                    expression = Convert( eastl::string{ a }, instructions[instruction.mArguments[0]].mType, instruction.mType );
                    break;
                case IROp::eTransform:
                    expression = Call( "MaterialGraphTransform", { a, GetSpaceName( immediate >> kSpaceShift ), GetSpaceName( immediate & kSpaceMask ), "input" } );
                    break;
                case IROp::eSample2D:
                    expression = Call( ( immediate & kSampleLinearData ) != 0 ? "SampleMaterialTexture2DLinear" : "SampleMaterialTexture2D",
                        { a, b, "sampler", std::to_string( immediate & kSampleAddressing ).c_str() } );
                    break;
                case IROp::eSampleCube:
                    expression = Call( ( immediate & kSampleLinearData ) != 0 ? "SampleMaterialTextureCubeLinear" : "SampleMaterialTextureCube", { a, b, "sampler" } );
                    break;
                case IROp::eNormalMap: expression = Call( "MaterialGraphNormalMap", { a, b, "input" } ); break;
                case IROp::eNoise: expression = "MaterialGraphNoise( " + eastl::string{ a } + " * " + eastl::string{ b } + " )"; break;
                case IROp::eVoronoi: expression = "MaterialGraphVoronoi( " + eastl::string{ a } + " * " + eastl::string{ b } + " )"; break;
                case IROp::eMaterialXNoise:
                case IROp::eMaterialXFractal:
                case IROp::eMaterialXCellNoise:
                case IROp::eMaterialXWorley: {
                    const auto dimensions{ eastl::string{ std::to_string( immediate & kMaterialXNoiseDimensionMask ).c_str() } };
                    const auto components{ ( immediate >> kMaterialXNoiseWidthShift ) & kMaterialXNoiseWidthMask };
                    const auto octaves{ eastl::string{ std::to_string( ( immediate >> kMaterialXNoiseOctavesShift ) & kMaterialXNoiseOctavesMask ).c_str() } };
                    const auto count{ eastl::string{ std::to_string( components ).c_str() } };
                    const bool solid{ ( immediate & kMaterialXNoiseSolidBit ) != 0 };

                    switch ( instruction.mOp ) {
                        case IROp::eMaterialXNoise: expression = Call( "MxPerlin", { a, dimensions } ); break;
                        case IROp::eMaterialXFractal: expression = Call( "MxFractal", { a, dimensions, octaves, b, c } ); break;
                        case IROp::eMaterialXCellNoise: expression = Call( "MxCellNoise", { a, dimensions, components > 1 ? "true" : "false" } ); break;
                        default: expression = Call( "MxWorley", { a, b, dimensions, count, solid ? "true" : "false" } ); break;
                    }

                    expression += "." + GetComponents( glm::max( width, 1u ) );
                    break;
                }
                case IROp::eOpenPbr: {
                    eastl::string arguments{};

                    for ( const auto value: instruction.mArguments ) {
                        arguments += ( arguments.empty() ? "" : ", " ) + names[value];
                    }

                    for ( const auto value: instruction.mExtra ) {
                        arguments += ", " + names[value];
                    }

                    expression = "MaterialOpenPbr( " + arguments + " )";
                    break;
                }
                case IROp::eEmission: expression = Call( "MaterialEmission", { a, b } ); break;
                case IROp::eVolume: expression = Call( "MaterialVolume", { a, b } ); break;
                case IROp::eMixClosure: expression = Call( "MixMaterialClosures", { a, b, c } ); break;
                case IROp::eAddClosure: expression = Call( "AddMaterialClosures", { a, b } ); break;
                default: expression = "/* " + eastl::string{ GetOpName( instruction.mOp ) } + " */ 0.0"; break;
            }

            names[index] = "v" + eastl::string{ std::to_string( index ).c_str() };
            body += "    " + eastl::string{ GetSlangType( instruction.mType ) } + " " + names[index] + " = " + expression + ";\n";
        }

        // Signature: the interface inputs, then the built-in inputs and the sampler.
        eastl::string code{ "// Generated from a material function by Mikoto, for reading: materials inline functions.\n" };
        const bool single{ ir.mOutputs.size() == 1 };
        const auto resultType{ single ? eastl::string{ GetSlangType( instructions[ir.mOutputs.front().mValue].mType ) } : function + "Outputs" };

        if ( !single ) {
            code += "struct " + resultType + " {\n";

            for ( const auto &output: ir.mOutputs ) {
                code += "    " + eastl::string{ GetSlangType( instructions[output.mValue].mType ) } + " " + ToIdentifier( output.mName, "Output" ) + ";\n";
            }

            code += "};\n\n";
        }

        code += resultType + " " + function + "( ";

        for ( const auto &pin: interface.mInputs ) {
            code += eastl::string{ GetSlangType( pin.mType ) } + " " + ToIdentifier( pin.mName, "Input" ) + ", ";
        }

        code += "MaterialGraphInputs input, SamplerState sampler ) {\n";
        code += body;

        if ( single ) {
            code += "\n    return " + names[ir.mOutputs.front().mValue] + ";\n}\n";
            return code;
        }

        code += "\n    " + resultType + " result;\n";

        for ( const auto &output: ir.mOutputs ) {
            code += "    result." + ToIdentifier( output.mName, "Output" ) + " = " + names[output.mValue] + ";\n";
        }

        code += "    return result;\n}\n";
        return code;
    }
}// namespace mikoto::material::graph
