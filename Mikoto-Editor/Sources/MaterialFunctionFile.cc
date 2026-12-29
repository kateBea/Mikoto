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

#include <filesystem>
#include <fstream>

#include <Core/Exception.hh>
#include <Core/YamlParser.hh>

#include <Filesystem/FileSystem.hh>

#include <Material/Graph/MaterialPaths.hh>

#include <Application/MaterialFunctionFile.hh>

namespace mikoto::editor {
    auto ReadMaterialFunction( const filesystem::Path &path ) -> eastl::optional<material::graph::MaterialDocument> {
        try {
            auto data{ core::YamlParser::ParseFile( path.GetC_Str() ) };
            material::graph::ResolveGraphPaths( data, path.GetPathTyped<std::filesystem::path>().parent_path() );
            auto document{ material::graph::MaterialDocument::Read( data ) };

            if ( document && document->IsFunction() ) {
                return document;
            }
        }
        catch ( const std::exception & ) {
        }

        return eastl::nullopt;
    }

    auto WriteMaterialFunction( const material::graph::MaterialDocument &function, const filesystem::Path &path ) -> filesystem::Path {
        auto file{ std::filesystem::u8path( path.GetC_Str() ) };

        if ( file.extension().empty() ) {
            file += std::string{ "." } + std::string{ filesystem::kMikotoMaterialFunctionExtension.data(), filesystem::kMikotoMaterialFunctionExtension.size() };
        }

        // Paths inside the function are saved relative to it.
        auto data{ function.Write() };
        material::graph::RelativizeGraphPaths( data, std::filesystem::absolute( file ).parent_path() );

        std::ofstream stream{ file };
        stream << core::YamlParser::Write( data );
        stream.flush();

        if ( !stream ) {
            MKT_THROW_RUNTIME_ERROR( "Could not save the material function." );
        }

        return filesystem::Path{ file };
    }
}// namespace mikoto::editor
