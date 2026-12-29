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


#include <cmath>
#include <cstring>
#include <filesystem>
#include <string_view>

#include <ankerl/unordered_dense.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>
#include <Core/YamlParser.hh>

#include <Filesystem/File.hh>

#include <Logging/Logger.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/FarGroves.hh>
#include <Scene/World.hh>
#include <Scene/WorldPartition.hh>

namespace mikoto::scene {
    using namespace mikoto::core;

    static constexpr i32 kGrovesVersion{ 1 };
    static constexpr usize kMaximumGrovesBytes{ 1024ull * 1024 * 1024 };

    // With the cells' extension, so that packaging finds the models' paths in it.
    static constexpr std::string_view kGrovesFile{ "groves.mktcell" };

    static auto GetGrovesFile( const filesystem::Path &directory ) -> std::filesystem::path {
        return directory.GetPathTyped<std::filesystem::path>() / kGrovesFile;
    }

    // Every mesh of a hierarchy that is drawn, with its actor's place in the world.
    template<typename Visitor>
    static auto VisitMeshes( const World &world, const u64 root, Visitor &&visit ) -> void {
        eastl::vector<u64> pending{ root };

        while ( !pending.empty() ) {
            const auto *actor{ world.FindByID( pending.back() ) };
            pending.pop_back();

            if ( !actor ) {
                continue;
            }

            const auto *mesh{ world.GetRegistry().try_get<MeshComponent>( actor->Get() ) };

            if ( mesh && !mesh->GetModelPath().IsEmpty() && !mesh->IsShadowOnly() && !mesh->IsDecalMesh() && !mesh->IsSkinned() ) {
                visit( *mesh, actor->GetComponent<TransformComponent>() );
            }

            for ( const auto child: actor->GetComponent<RelationComponent>().GetChildren() ) {
                pending.push_back( child );
            }
        }
    }

    auto FarGroves::Collect( const World &world, const eastl::span<const u64> roots, const f64 cellSize ) -> FarGroves {
        MKT_BEGIN_PROFILER();

        const auto across{ glm::max( std::round( cellSize / kGroveSize ), 1.0 ) };
        const auto groveSize{ cellSize / across };

        FarGroves result{};
        ankerl::unordered_dense::map<u64, usize> places{};
        ankerl::unordered_dense::map<eastl::string, u32> models{};

        for ( const auto root: roots ) {
            const auto *actor{ world.FindByID( root ) };

            if ( !actor ) {
                continue;
            }

            const auto position{ actor->GetComponent<TransformComponent>().GetWorldPosition() };
            const auto coordinates{ CellCoordinates::Of( position, groveSize ) };
            const auto [place, isNew]{ places.try_emplace( coordinates.GetKey(), result.mGroves.size() ) };

            if ( isNew ) {
                result.mGroves.push_back( FarGrove{
                    .mCell = CellCoordinates::Of( position, cellSize ).GetKey(),
                    .mX = coordinates.mX,
                    .mZ = coordinates.mZ,
                    .mOrigin = { ( coordinates.mX + 0.5 ) * groveSize, position.y, ( coordinates.mZ + 0.5 ) * groveSize },
                } );
            }

            auto &grove{ result.mGroves[place->second] };
            grove.mRoots.push_back( root );

            VisitMeshes( world, root, [&]( const MeshComponent &mesh, const TransformComponent &transform ) {
                const auto [model, isUnseen]{ models.try_emplace( eastl::string{ mesh.GetModelPath().GetC_Str() }, as<u32>( result.mModels.size() ) ) };

                if ( isUnseen ) {
                    result.mModels.push_back( mesh.GetModelPath() );
                }

                const auto matrix{ glm::transpose( transform.GetWorldTransform() ) };
                const float3 offset{ transform.GetWorldPosition() - grove.mOrigin };
                grove.mMeshes.push_back( FarMesh{
                    .mPlace = { float4{ float3{ matrix[0] }, offset.x }, float4{ float3{ matrix[1] }, offset.y }, float4{ float3{ matrix[2] }, offset.z } },
                    .mModel = model->second,
                    .mMeshIndex = as<u32>( glm::max( mesh.GetMeshIndex(), 0 ) ),
                } );
            } );
        }

        return result;
    }

    auto FarGroves::Save( const filesystem::Path &directory ) const -> void {
        const filesystem::Path file{ GetGrovesFile( directory ) };
        yaml::Node document{};
        document["Version"] = kGrovesVersion;
        document["RelativeAssetPaths"] = true;

        for ( const auto &model: mModels ) {
            yaml::Node entry{};
            entry["ModelPath"] = model.GetC_Str();
            document["Models"].push_back( entry );
        }

        for ( const auto &grove: mGroves ) {
            yaml::Node entry{};
            entry["Cell"] = grove.mCell;
            entry["X"] = grove.mX;
            entry["Z"] = grove.mZ;

            for ( i32 axis{}; axis < 3; ++axis ) {
                entry["Origin"].push_back( grove.mOrigin[axis] );
            }

            entry["Meshes"] = yaml::Binary{ reinterpret_cast<const unsigned char *>( grove.mMeshes.data() ), grove.mMeshes.size() * sizeof( FarMesh ) };
            document["Groves"].push_back( entry );
        }

        World::ConvertSceneAssetPaths( document, file, true );

        yaml::Emitter emitter{};
        emitter << document;
        filesystem::FileHandle::New( file, true )->Write( eastl::string_view{ emitter.c_str(), emitter.size() } );
    }

    auto FarGroves::Load( const filesystem::Path &directory ) -> FarGroves {
        MKT_BEGIN_PROFILER();

        const auto path{ GetGrovesFile( directory ) };
        std::error_code error{};

        if ( !std::filesystem::is_regular_file( path, error ) ) {
            return {};
        }

        try {
            const filesystem::Path file{ path };
            auto document{ core::YamlParser::Parse( filesystem::FileHandle::New( file )->GetDecodedContents( kMaximumGrovesBytes ) ) };

            if ( document["Version"].as<i32>( 0 ) != kGrovesVersion ) {
                return {};
            }

            if ( document["RelativeAssetPaths"].as<bool>( false ) ) {
                World::ConvertSceneAssetPaths( document, file.ToAbsolute(), false );
            }

            FarGroves result{};

            for ( const auto &model: document["Models"] ) {
                result.mModels.push_back( filesystem::Path{ model["ModelPath"].as<std::string>().c_str() } );
            }

            for ( const auto &entry: document["Groves"] ) {
                auto &grove{ result.mGroves.emplace_back() };
                grove.mCell = entry["Cell"].as<u64>();
                grove.mX = entry["X"].as<i32>();
                grove.mZ = entry["Z"].as<i32>();

                for ( i32 axis{}; axis < 3; ++axis ) {
                    grove.mOrigin[axis] = entry["Origin"][axis].as<f64>();
                }

                const auto bytes{ entry["Meshes"].as<yaml::Binary>() };
                grove.mMeshes.resize( bytes.size() / sizeof( FarMesh ) );
                std::memcpy( grove.mMeshes.data(), bytes.data(), grove.mMeshes.size() * sizeof( FarMesh ) );

                for ( const auto &mesh: grove.mMeshes ) {
                    if ( mesh.mModel >= result.mModels.size() ) {
                        MKT_THROW_RUNTIME_ERROR( "A mesh names a model that isn't there." );
                    }
                }
            }

            return result;
        } catch ( const std::exception &failure ) {
            MKT_CORE_LOGGER_ERROR( "World partition: {} is unreadable: {}", path.generic_string(), failure.what() );
            return {};
        }
    }

    auto FarGroves::GetPicturePath( const filesystem::Path &directory, const FarGrove &grove ) -> filesystem::Path {
        const auto name{ string::Format( "grove_{}_{}", grove.mX, grove.mZ ) };
        return filesystem::Path{ directory.GetPathTyped<std::filesystem::path>() / std::filesystem::u8path( name.c_str() ) };
    }
}
