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
            const auto operation{ static_cast<MaterialGraphOperation>( instruction.mOperation.x ) };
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
            const auto &operation{ program.mInstructions[index].mOperation };
            const auto outputs{ ( operation.y >> kMaterialGraphOutputMaskShift ) & kMaterialGraphFieldMask };

            // An instruction feeding no requested output is skipped, as the interpreter skips it.
            append( "\n    if ( ( requestedOutputs & %uu ) != 0 ) {\n", outputs );

            if ( static_cast<MaterialGraphOperation>( operation.x ) == MaterialGraphOperation::eStore ) {
                append( "        StoreMaterialGraphOutput( result, %uu, r[%u].mValue );\n", operation.w, Register( operation.y, kMaterialGraphSource0Shift ) );
            }
            else {
                append( "        MaterialGraphInstruction i = LoadMaterialGraphInstruction( code, %u );\n", index );
                append( "        r[%u] = ExecuteMaterialGraphOperation( %uu, %uu, i.mOperation.z, i.mValue, r[%u], r[%u], r[%u], input, sampler );\n",
                    Register( operation.y, kMaterialGraphDestinationShift ), operation.x, operation.w, Register( operation.y, kMaterialGraphSource0Shift ),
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

        eastl::string module{ "// Compiled materials ( phase 23e ), written by the renderer from the materials marked Compiled.\n"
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
}// namespace mikoto::material::graph
