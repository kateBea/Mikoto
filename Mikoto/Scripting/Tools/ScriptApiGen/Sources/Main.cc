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

// MikotoScriptApiGen <ScriptApi.yaml> <output folder>
// Writes every generated scripting file ( ScriptApiWriters.hh ). The build runs it when the schema
// or the generator changes.

#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

#include "../ScriptApiSchema.hh"
#include "../ScriptApiWriters.hh"

namespace mikoto::scriptgen {

    using WriterFunction = auto ( * )( const Schema &, std::ostream & ) -> void;

    struct Output {
        const char *mFile{};
        WriterFunction mWriter{};
    };

    static constexpr Output kOutputs[]{
        { "MikotoScriptAbi.g.hh", &WriteAbiHeader },
        { "ScriptApiImplementation.g.hh", &WriteEngineDeclarations },
        { "ScriptApi.g.cc", &WriteEngineThunks },
        { "LuaScriptApi.g.hh", &WriteLuaHeader },
        { "LuaScriptApi.g.cc", &WriteLua },
        { "LuauTypes.g.cc", &WriteLuauTypesSource },
        { "mikoto.d.luau", &WriteLuauTypes },
        { "ScriptApi.g.cs", &WriteCSharp },
        { "MikotoScriptApi.g.hh", &WriteNative },
        { "AnimatableProperties.g.cc", &WriteAnimatableProperties },
        { "ScriptingApi.md", &WriteMarkdown },
    };

    static auto Run( const std::filesystem::path &schemaPath, const std::filesystem::path &folder ) -> void {
        const auto schema{ Schema::Load( schemaPath ) };
        std::filesystem::create_directories( folder );

        for ( const auto &output: kOutputs ) {
            std::ofstream file{ folder / output.mFile, std::ios::binary };

            if ( !file ) {
                throw std::runtime_error( "cannot write " + ( folder / output.mFile ).string() );
            }

            output.mWriter( schema, file );
        }
    }

}// namespace mikoto::scriptgen

auto main( int count, char **arguments ) -> int {
    static constexpr int kArgumentCount{ 3 };

    if ( count != kArgumentCount ) {
        std::cerr << "usage: MikotoScriptApiGen <ScriptApi.yaml> <output folder>\n";
        return 1;
    }

    try {
        mikoto::scriptgen::Run( arguments[1], arguments[2] );
    } catch ( const std::exception &error ) {
        std::cerr << "MikotoScriptApiGen: " << error.what() << "\n";
        return 1;
    }

    return 0;
}
