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

#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/YamlParser.hh>
#include <Filesystem/FileService.hh>
#include <Filesystem/FileSystem.hh>
#include <Material/Graph/MaterialPaths.hh>
#include <Material/TerrainMaterial.hh>

namespace mikoto::material {
    TerrainMaterial::TerrainMaterial( const TerrainMaterial& other )
        : mGraph{ other.mGraph },
          mName{ other.mName },
          mSourcePath{ other.mSourcePath } {
    }

    auto TerrainMaterial::SetName( eastl::string_view name ) -> void {
        mName = name;
    }

    auto TerrainMaterial::GetName() const -> const eastl::string& {
        return mName;
    }

    auto TerrainMaterial::GetSourcePath() const -> const filesystem::Path& {
        return mSourcePath;
    }



    auto TerrainMaterial::ApplyGraph() -> void {
        if ( !mGraph.Apply() ) {
            MKT_THROW_RUNTIME_ERROR( graph::FormatDiagnostics( mGraph ).c_str() );
        }
    }

    auto TerrainMaterial::GetGraph() -> graph::MaterialGraphState * {
        return &mGraph;
    }

    auto TerrainMaterial::GetGraph() const -> const graph::MaterialGraphState * {
        return &mGraph;
    }


    auto TerrainMaterial::SetCompressionEnabled( bool enabled ) -> void {
        if ( enabled ) {
            MKT_THROW_RUNTIME_ERROR( "TerrainMaterial serialization does not support compression." );
        }
    }

    auto TerrainMaterial::IsCompressionEnabled() const -> bool {
        return false;
    }



    auto TerrainMaterial::Serialize( const filesystem::Path& filename ) const -> void {
        MKT_BEGIN_PROFILER();

        yaml::Node root{};
        root["Version"] = kMaterialFileVersion;
        root["Type"] = "TerrainMaterial";
        root["Name"] = GetName().c_str();
        root["Material"]["Graph"] = mGraph.Serialize();

        // Paths are saved relative to this file.
        graph::RelativizeMaterialPaths( root["Material"], filename.ToAbsolute().GetPathTyped<std::filesystem::path>().parent_path() );

        // Publish the complete document before updating the material's source path.
        yaml::Emitter emitter{};
        emitter << root;

        if ( !emitter.good() ) {
            MKT_THROW_RUNTIME_ERROR( "Could not encode material." );
        }

        // Unchanged materials are left alone, so their files keep their time.
        ( void )filesystem::WriteTextIfChanged( filename, emitter.c_str() );
        mSourcePath = filename.ToAbsolute();
    }

    auto TerrainMaterial::Serialize( filesystem::FileHandle file ) const -> void {
        if ( !file ) {
            MKT_THROW_INVALID_ARGUMENT( "Material file is null." );
        }

        Serialize( file->GetPath() );
        file->UpdateContentsFromDisk();
    }

    auto TerrainMaterial::Deserialize( const filesystem::Path& filename ) -> void {
        Deserialize( filesystem::FileHandle::New( filename ) );
    }

    auto TerrainMaterial::Deserialize( filesystem::FileHandle file ) -> void {
        if ( !file ) {
            MKT_THROW_INVALID_ARGUMENT( "Material file is null." );
        }

        MKT_BEGIN_PROFILER();

        // Validate the file envelope before restoring any material state.
        auto root{ core::YamlParser::Parse( file->GetContentsString() ) };

        if ( !root.IsMap() ) {
            MKT_THROW_RUNTIME_ERROR( "Material asset must be a map." );
        }

        const auto type{ root["Type"].as<std::string>() };

        if ( root["Version"].as<core::i32>( 0 ) != kMaterialFileVersion || !root["Material"].IsMap() ) {
            MKT_THROW_RUNTIME_ERROR( "Unsupported material file version or missing properties." );
        }

        if ( type != "TerrainMaterial" ) {
            MKT_THROW_RUNTIME_ERROR( "Material asset has a different type." );
        }

        graph::ResolveMaterialPaths( root["Material"], file->GetDirectory().GetPathTyped<std::filesystem::path>() );

        // Restore into a candidate so malformed properties leave this material unchanged.
        auto value{ core::Ref<TerrainMaterial>::New() };
        value->mGraph.Deserialize( root["Material"]["Graph"] );
        value->SetName( root["Name"].as<std::string>( "Material" ).c_str() );

        mSourcePath = file->GetPath();
        mGraph = eastl::move( value->mGraph );
        mName = eastl::move( value->mName );
    }

}
