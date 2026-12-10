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

#include <yaml-cpp/yaml.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Filesystem/FileService.hh>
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

    auto TerrainMaterial::ReconstructGraph() -> void {
        // Layer weights, images and blend settings belong to LandscapeComponent.
        // The native source consumes that result; the material does not copy world data.
        mGraph.InitializeFromMaterial( YAML::Node{ YAML::NodeType::Map }, YAML::Node{ YAML::NodeType::Map } );
    }

    auto TerrainMaterial::SynchronizeGraphProperties() -> void {
    }

    auto TerrainMaterial::ApplyGraph() -> void {
        eastl::vector<eastl::string> diagnostics{};
        if ( !mGraph.Apply( diagnostics ) ) {
            eastl::string message{ "Material graph:\n" };
            for ( const auto& diagnostic: diagnostics ) {
                message += diagnostic;
                message += '\n';
            }
            MKT_THROW_RUNTIME_ERROR( message );
        }
    }

    auto TerrainMaterial::GetGraph() -> MaterialGraph* {
        return &mGraph;
    }

    auto TerrainMaterial::GetGraph() const -> const MaterialGraph* {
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

        YAML::Node root{};
        root["Version"] = 2;
        root["Type"] = "TerrainMaterial";
        root["Name"] = GetName().c_str();
        root["Material"]["Graph"] = mGraph.Serialize();

        // Store texture paths relative to this material file, including graph references.
        const auto directory{ filename.ToAbsolute().GetPathTyped<std::filesystem::path>().parent_path() };
        const auto relativize{ [&]( const auto& self, YAML::Node node ) -> void {
            if ( node.IsMap() ) {
                for ( const auto& entry: node ) {
                    if ( entry.first.as<std::string>() == "TexturePath" && !entry.second.as<std::string>().empty() ) {
                        const auto texture{ std::filesystem::absolute( std::filesystem::path{ entry.second.as<std::string>() } ) };
                        const auto relative{ texture.lexically_relative( directory ) };
                        node["TexturePath"] = ( relative.empty() ? texture : relative ).generic_string();
                    }
                    else {
                        self( self, entry.second );
                    }
                }
            }
            else if ( node.IsSequence() ) {
                for ( const auto& entry: node ) {
                    self( self, entry );
                }
            }
        } };

        relativize( relativize, root["Material"] );

        // Publish the complete document before updating the material's source path.
        YAML::Emitter emitter{};
        emitter << root;

        if ( !emitter.good() ) {
            MKT_THROW_RUNTIME_ERROR( "Could not encode material." );
        }

        filesystem::FileHandle file{ filesystem::FileService::Get()->CreateNewFile( filename ) };

        if ( file.IsEmpty() ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot open material file for writing." );
        }

        file->Write( emitter.c_str() );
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
        auto root{ YAML::Load( file->GetContentsString().c_str() ) };

        if ( !root.IsMap() ) {
            MKT_THROW_RUNTIME_ERROR( "Material asset must be a map." );
        }

        const auto version{ root["Version"].as<core::i32>( 0 ) };
        const auto type{ root["Type"].as<std::string>() };

        if ( ( version != 1 && version != 2 ) || !root["Material"].IsMap() ) {
            MKT_THROW_RUNTIME_ERROR( "Unsupported material file version or missing properties." );
        }

        if ( type != "TerrainMaterial" ) {
            MKT_THROW_RUNTIME_ERROR( "Material asset has a different type." );
        }

        // Version 1 paths were relative to the working directory; version 2 uses the file.
        const auto directory{ file->GetDirectory().GetPathTyped<std::filesystem::path>() };
        const auto resolve{ [&]( const auto& self, YAML::Node node ) -> void {
            if ( node.IsMap() ) {
                for ( const auto& entry: node ) {
                    if ( entry.first.as<std::string>() == "TexturePath" && !entry.second.as<std::string>().empty() ) {
                        std::filesystem::path path{ entry.second.as<std::string>() };

                        if ( path.is_relative() && version >= 2 ) {
                            path = directory / path;
                        }

                        node["TexturePath"] = path.lexically_normal().string();
                    }
                    else {
                        self( self, entry.second );
                    }
                }
            }
            else if ( node.IsSequence() ) {
                for ( const auto& entry: node ) {
                    self( self, entry );
                }
            }
        } };

        resolve( resolve, root["Material"] );

        // Restore into a candidate so malformed properties leave this material unchanged.
        auto value{ core::Ref<TerrainMaterial>::New() };
        value->mGraph.Deserialize( root["Material"]["Graph"] );
        value->SetName( root["Name"].as<std::string>( "Material" ).c_str() );

        mSourcePath = file->GetPath();
        mGraph = eastl::move( value->mGraph );
        mName = eastl::move( value->mName );
    }

}
