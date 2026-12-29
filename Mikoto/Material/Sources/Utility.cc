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
#include <functional>

#include <Core/Exception.hh>

#include <Filesystem/CacheDirectories.hh>

#include <Math/Random.hh>

#include <Material/Utility.hh>
#include <Material/TerrainMaterial.hh>
#include <Material/TextMaterial.hh>
#include <Material/VideoMaterial.hh>
#include <Material/VolumeMaterial.hh>
#include <Material/SkyboxMaterial.hh>
#include <Particles/ParticleMaterial.hh>
#include <Material/PostProcessMaterial.hh>

namespace mikoto::material {
    using namespace core;
    using namespace filesystem;
    using namespace renderer::rhi;

    auto LoadMaterial( filesystem::FileHandle file ) -> MaterialHandle {
        MKT_BEGIN_PROFILER();

        if ( !file ) {
            MKT_THROW_INVALID_ARGUMENT( "Material file is null." );
        }

        // The factory chooses the concrete type; that object owns deserialization.
        // Name the file when it is not a material: an empty or truncated file otherwise only reports a missing key.
        const auto root{ core::YamlParser::Parse( file->GetContentsString() ) };
        if ( !root.IsMap() || !root["Type"] || !root["Type"].IsScalar() ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Material file '{}' is empty or has no material type.", file->GetPath().GetPath() ) );
        }

        const auto type{ root["Type"].as<std::string>() };
        MaterialHandle material{};

        if ( type == "TerrainMaterial" ) {
            material = core::Ref<TerrainMaterial>::New();
        }
        else if ( type == "SurfaceMaterial" || type == "PhysicalMaterial" ) {
            material = core::Ref<SurfaceMaterial>::New();
        }
        else if ( type == "VolumeMaterial" ) {
            material = core::Ref<VolumeMaterial>::New();
        }
        else if ( type == "ParticleMaterial" ) {
            material = core::Ref<particles::ParticleMaterial>::New();
        }
        else if ( type == "TextMaterial" ) {
            material = core::Ref<TextMaterial>::New();
        }
        else if ( type == "SkyboxMaterial" ) {
            material = core::Ref<SkyboxMaterial>::New();
        }
        else if ( type == "PostProcessMaterial" ) {
            material = core::Ref<PostProcessMaterial>::New();
        }
        else if ( type == VideoMaterial::kType ) {
            material = core::Ref<VideoMaterial>::New();
        }
        else {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Material file '{}' has unsupported type '{}'.", file->GetPath().GetPath(), type ) );
        }

        material->Deserialize( file );
        return material;
    }

    auto GetMaterialSourcePath( const IMaterial& material ) -> const filesystem::Path& {
        if ( const auto* value{ dynamic_cast<const TerrainMaterial*>( &material ) } ) {
            return value->GetSourcePath();
        }
        if ( const auto* value{ dynamic_cast<const VolumeMaterial*>( &material ) } ) {
            return value->GetSourcePath();
        }
        if ( const auto* value{ dynamic_cast<const SurfaceMaterial*>( &material ) } ) {
            return value->GetSourcePath();
        }

        if ( const auto* value{ dynamic_cast<const particles::ParticleMaterial*>( &material ) } ) {
            return value->GetSourcePath();
        }

        if ( const auto* value{ dynamic_cast<const TextMaterial*>( &material ) } ) {
            return value->GetSourcePath();
        }

        if ( const auto* value{ dynamic_cast<const SkyboxMaterial*>( &material ) } ) {
            return value->GetSourcePath();
        }

        if ( const auto* value{ dynamic_cast<const PostProcessMaterial*>( &material ) } ) {
            return value->GetSourcePath();
        }

        if ( const auto* value{ dynamic_cast<const VideoMaterial*>( &material ) } ) {
            return value->GetSourcePath();
        }

        MKT_THROW_RUNTIME_ERROR( "Unsupported material type." );
    }

    auto GetMaterialAssetDirectory( const filesystem::Path& ownerFile ) -> filesystem::Path {
        const auto directory{ ownerFile.IsEmpty() ? std::filesystem::current_path() :
            ownerFile.ToAbsolute().GetPathTyped<std::filesystem::path>().parent_path() };
        for ( auto parent{ directory }; !parent.empty(); parent = parent.parent_path() ) {
            const auto folder{ parent.filename() };
            const bool isPlaySnapshot{ filesystem::Path{ folder }.GetPath() == filesystem::CacheDirectories::kPlayFolder &&
                                       filesystem::Path{ parent.parent_path().filename() }.GetPath() == filesystem::CacheDirectories::kWorkFolder };

            if ( isPlaySnapshot || folder == "Assets" || folder == "assets" ) {
                return filesystem::Path{ parent / "Materials" };
            }
            if ( std::filesystem::is_directory( parent / "Assets" ) ) {
                return filesystem::Path{ parent / "Assets" / "Materials" };
            }
            if ( parent == parent.root_path() ) {
                break;
            }
        }
        return filesystem::Path{ directory / "Assets" / "Materials" };
    }

    auto GetMaterialSavePath( const IMaterial& material, const filesystem::Path& ownerFile ) -> filesystem::Path {
        const auto& source{ GetMaterialSourcePath( material ) };
        bool companion{};
        if ( !source.IsEmpty() ) {
            // Only relocate folders generated by the old world serializer.
            // A deliberately chosen material file elsewhere keeps its identity.
            for ( auto parent{ source.ToAbsolute().GetPathTyped<std::filesystem::path>().parent_path() };
                  !parent.empty(); parent = parent.parent_path() ) {
                if ( parent.extension() == ".materials" ) {
                    companion = true;
                    break;
                }
                if ( parent == parent.root_path() ) {
                    break;
                }
            }
            if ( !companion ) {
                return source;
            }
        }

        const auto directory{ GetMaterialAssetDirectory( ownerFile ).GetPathTyped<std::filesystem::path>() };
        // The source identity preserves sharing across worlds while distinguishing
        // old Material_0 files belonging to different prefab companion folders.
        if ( companion ) {
            const auto absolute{ source.ToAbsolute().GetPathTyped<std::filesystem::path>() };
            const auto relative{ absolute.lexically_relative( directory.parent_path() ) };
            const auto identity{ std::hash<std::filesystem::path>{}( relative.empty() ? absolute : relative ) };
            const auto name{ string::Format( "Material_{}.mktmtl", identity ) };
            return filesystem::Path{ directory / name.c_str() };
        }
        for ( ;; ) {
            const auto name{ string::Format( "{}.mktmtl", core::as<core::u64>( math::random::Guid{} ) ) };
            const filesystem::Path path{ directory / name.c_str() };
            // The common folder can contain many worlds' assets. A fresh material
            // must never overwrite one merely because the engine GUID repeated.
            if ( !path.Exists() ) {
                return path;
            }
        }
    }

    auto CloneMaterial( const IMaterial& material ) -> MaterialHandle {
        if ( const auto* value{ dynamic_cast<const TerrainMaterial*>( &material ) } ) {
            return core::Ref<TerrainMaterial>::New( *value );
        }
        if ( const auto* value{ dynamic_cast<const VolumeMaterial*>( &material ) } ) {
            return VolumeMaterialHandle::New( *value );
        }

        if ( const auto* value{ dynamic_cast<const SurfaceMaterial*>( &material ) } ) {
            return SurfaceMaterialHandle::New( *value );
        }

        if ( const auto* value{ dynamic_cast<const particles::ParticleMaterial*>( &material ) } ) {
            return particles::ParticleMaterialHandle::New( *value );
        }

        if ( const auto* value{ dynamic_cast<const TextMaterial*>( &material ) } ) {
            return core::Ref<TextMaterial>::New( *value );
        }

        if ( const auto* value{ dynamic_cast<const SkyboxMaterial*>( &material ) } ) {
            return core::Ref<SkyboxMaterial>::New( *value );
        }

        if ( const auto* value{ dynamic_cast<const PostProcessMaterial*>( &material ) } ) {
            return core::Ref<PostProcessMaterial>::New( *value );
        }

        if ( const auto* value{ dynamic_cast<const VideoMaterial*>( &material ) } ) {
            return core::Ref<VideoMaterial>::New( *value );
        }

        MKT_THROW_RUNTIME_ERROR( "Unsupported material type." );
    }
}// namespace mikoto::material
