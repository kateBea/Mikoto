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

#include <EASTL/utility.h>
#include <EASTL/array.h>
#include <EASTL/memory.h>
#include <EASTL/string.h>
#include <EASTL/span.h>
#include <EASTL/sort.h>
#include <EASTL/vector.h>
#include <EASTL/string_view.h>
#include <EASTL/unordered_map.h>
#include <EASTL/numeric_limits.h>

#include <glm/gtc/quaternion.hpp>
#include <glm/gtx/matrix_decompose.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <ozz/base/maths/simd_math.h>
#include <ozz/base/containers/vector.h>
#include <ozz/animation/runtime/local_to_model_job.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Profiler.hh>
#include <Core/Exception.hh>

#include <Logging/Logger.hh>

#include <Memory/Allocator.hh>

#include <Filesystem/FileService.hh>

#include <Assets/Utility.hh>
#include <Assets/AssetModel.hh>
#include <Assets/MeshFactory.hh>
#include <Assets/GLTFImporter.hh>
#include <Assets/Impostor.hh>
#include <Assets/MeshOptimizer.hh>
#include <Assets/ModelCook.hh>
#include <Assets/AssimpImporter.hh>
#include <Assets/ImageProcessing.hh>
#include <Assets/TextureCook.hh>
#include <Assets/ModelUploadBatch.hh>
#include <Assets/AssetRegistryService.hh>

#include <Animation/Utility.hh>
#include <Animation/SkinningPalette.hh>

#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/MeshRenderData.hh>

namespace mikoto::asset {

    using namespace mikoto::core;
    using namespace mikoto::renderer;
    using namespace mikoto::material;
    using namespace mikoto::animation;
    using namespace mikoto::filesystem;
    using namespace mikoto::renderer::rhi;

    // Both importer backends apply the same retained-content policy before GPU allocation.
    static auto ApplyImportConfiguration( ModelDataDescription& data, const ImportConfiguration& options ) -> void {
        if ( !options.mImportAnimations ) {
            data.mAnimations.clear();

            for ( auto& rig: data.mRigs ) {
                rig.mAnimations.clear();
            }
        }

        if ( !options.mImportSkeletons ) {
            data.mSkeleton.reset();
            data.mRigs.clear();
            data.mAnimations.clear();

            for ( auto& mesh: data.mMeshNodes ) {
                mesh.mTransform *= mesh.mSkinBinding.mBindPoseTransform;
                mesh.mSkinBinding = {};

                for ( auto& vertex: mesh.mVertices ) {
                    vertex.mJoints0 = vertex.mJoints1 = core::uint4{};
                    vertex.mWeights0 = vertex.mWeights1 = core::float4{};
                }
            }
        }

        if ( !options.mImportCameras ) {
            for ( auto& node: data.mMeshNodes ) {
                node.mCamera.reset();
            }

            // Metadata nodes are appended after geometry, so removing them never
            // changes a mesh primitive's canonical geometry index.
            eastl::erase_if( data.mMeshNodes, []( const auto& node ) {
                return !node.mHasGeometry && !node.mIsPunctualLight;
            } );
        }

        if ( !options.mImportMesh ) {
            // Mesh import options retain independent light and camera instances.
            eastl::erase_if( data.mMeshNodes, []( const auto& node ) {
                return !node.mIsPunctualLight && !node.mCamera;
            } );

            for ( auto& node: data.mMeshNodes ) {
                node.mHasGeometry = false;
                node.mGeometrySourceIndex = -1;
                node.mVertices.clear();
                node.mIndices.clear();
            }
        }

        if ( !options.mImportMaterials ) {
            data.mMaterials.clear();
            data.mMaterials.emplace_back();

            for ( auto& mesh: data.mMeshNodes ) {
                mesh.MaterialIndex = 0;
            }
        }

        if ( !options.mImportTextures || !options.mImportMaterials ) {
            data.mTextures.clear();

            for ( auto& material: data.mMaterials ) {
                material.mTextureBindings.clear();
            }
        }

        if ( !options.mImportTranslation || !options.mImportRotation || !options.mImportScale ) {
            for ( auto& mesh: data.mMeshNodes ) {
                core::float3 scale{}, translation{}, skew{};
                core::float4 perspective{};
                core::quat rotation{};

                if ( !glm::decompose( mesh.mTransform, scale, rotation, translation, skew, perspective ) || glm::length( skew ) > 1e-5f ) {
                    MKT_THROW_RUNTIME_ERROR( "Cannot strip transform channels from a singular or sheared mesh." );
                }

                mesh.mTransform = glm::translate( core::float4x4{ 1 }, options.mImportTranslation ? translation : core::float3{} ) *
                                  glm::mat4_cast( options.mImportRotation ? rotation : core::quat{ 1, 0, 0, 0 } ) *
                                  glm::scale( core::float4x4{ 1 }, options.mImportScale ? scale : core::float3{ 1 } );
            }
        }
    }

    MeshFactory::MeshFactory( const MeshFactoryCreateInfo& createInfo )
        : mDevice{ createInfo.mDevice } {
    }

    static auto IsEmptyImport( const ModelDataDescription& data ) -> bool {
        return data.mMeshNodes.empty() && data.mRigs.empty() && !data.mSkeleton;
    }

    // Index of the node whose vertices and indices a node draws; aliases point at their canonical node.
    static auto GetGeometrySource( const MeshNodeDescription& node, const core::usize index ) -> core::usize {
        return node.mGeometrySourceIndex < 0 ? index : static_cast<core::usize>( node.mGeometrySourceIndex );
    }

    // Whether a node's mesh can join others: skinned meshes, and those attached to a rig, move on their own.
    static auto IsCombinable( const MeshNodeDescription& node ) -> bool {
        return node.mHasGeometry && node.mSkinBinding.mJoints.empty() && !node.mSkinBinding.mIsRigidAttachment &&
               !node.mIsPunctualLight && !node.mCamera;
    }

    // Appends a mesh in the model's space: the combined node has no transform of its own.
    static auto AppendMesh( const MeshNodeDescription& geometry, const core::float4x4& transform, MeshNodeDescription& combined ) -> void {
        const auto first{ static_cast<core::u32>( combined.mVertices.size() ) };
        const core::float3x3 linear{ transform };

        // Normals follow the inverse transpose, so uneven scales keep them perpendicular.
        const auto normalTransform{ glm::transpose( glm::inverse( linear ) ) };
        combined.mVertices.reserve( combined.mVertices.size() + geometry.mVertices.size() );

        for ( auto vertex: geometry.mVertices ) {
            vertex.mPosition = core::float3{ transform * core::float4{ vertex.mPosition, 1.0f } };
            const auto normal{ normalTransform * vertex.mNormals };
            const auto length{ glm::length( normal ) };
            vertex.mNormals = length > 0.0f ? normal / length : vertex.mNormals;
            combined.mVertices.push_back( vertex );
        }

        // A mirroring transform turns triangles over: swap two corners to face them back.
        const bool isMirrored{ glm::determinant( linear ) < 0.0f };
        combined.mIndices.reserve( combined.mIndices.size() + geometry.mIndices.size() );

        for ( core::usize triangle{}; triangle + 2 < geometry.mIndices.size(); triangle += 3 ) {
            const auto a{ geometry.mIndices[triangle] };
            const auto b{ geometry.mIndices[triangle + 1] };
            const auto c{ geometry.mIndices[triangle + 2] };
            combined.mIndices.push_back( first + a );
            combined.mIndices.push_back( first + ( isMirrored ? c : b ) );
            combined.mIndices.push_back( first + ( isMirrored ? b : c ) );
        }
    }

    /** Joins the meshes that share a material. The combined ones come first; what can't join follows in its old order. */
    static auto CombineMeshes( ModelDataDescription& data ) -> void {
        MKT_BEGIN_PROFILER();

        auto& nodes{ data.mMeshNodes };
        eastl::vector<MeshNodeDescription> result{};
        eastl::vector<core::i32> combinedByMaterial( eastl::max<core::usize>( data.mMaterials.size(), 1 ), -1 );

        for ( core::usize index{}; index < nodes.size(); ++index ) {
            const auto& node{ nodes[index] };

            // Joined meshes get levels of their own.
            if ( !IsCombinable( node ) || node.mLevelOf >= 0 ) {
                continue;
            }

            const auto material{ eastl::min<core::usize>( node.MaterialIndex, combinedByMaterial.size() - 1 ) };

            if ( combinedByMaterial[material] < 0 ) {
                combinedByMaterial[material] = static_cast<core::i32>( result.size() );
                auto& combined{ result.emplace_back() };
                combined.mName = string::Format( "{} {}", data.mName, material );
                combined.MaterialIndex = static_cast<core::u32>( material );
            }

            AppendMesh( nodes[GetGeometrySource( node, index )], node.mTransform, result[combinedByMaterial[material]] );
        }

        // Where each node's geometry went. The first kept node that draws a mesh owns it from now on.
        eastl::vector<core::i32> owners( nodes.size(), -1 );

        for ( core::usize index{}; index < nodes.size(); ++index ) {
            if ( IsCombinable( nodes[index] ) || nodes[index].mLevelOf >= 0 ) {
                continue;
            }

            auto kept{ nodes[index] };

            if ( kept.mHasGeometry ) {
                const auto source{ GetGeometrySource( kept, index ) };

                if ( owners[source] < 0 ) {
                    owners[source] = static_cast<core::i32>( result.size() );
                    kept.mGeometrySourceIndex = -1;
                    kept.mVertices = nodes[source].mVertices;
                    kept.mIndices = nodes[source].mIndices;
                }
                else {
                    kept.mGeometrySourceIndex = owners[source];
                }
            }

            result.push_back( eastl::move( kept ) );
        }

        nodes = eastl::move( result );
    }

    // "Tree_LOD2_Bark": level 2 of "Tree_Bark".
    struct LevelName {
        eastl::string mBase{};
        core::i32 mLevel{ -1 };
    };

    static auto ParseLevelName( const eastl::string& name ) -> LevelName {
        static constexpr eastl::string_view kMark{ "_lod" };
        eastl::string lower{ name };
        lower.make_lower();
        const auto mark{ lower.rfind( kMark.data() ) };
        const auto digits{ mark == eastl::string::npos ? name.size() : mark + kMark.size() };
        auto end{ digits };
        core::i32 level{};

        while ( end < name.size() && name[end] >= '0' && name[end] <= '9' && end - digits < 2 ) {
            level = level * 10 + ( name[end] - '0' );
            ++end;
        }

        return end > digits ? LevelName{ name.substr( 0, mark ) + name.substr( end ), level } : LevelName{ name };
    }

    /** Coarser versions a file brings along, by name. They stop being meshes of their own. */
    static auto FindFileLevels( ModelDataDescription& data ) -> void {
        MKT_BEGIN_PROFILER();

        auto& nodes{ data.mMeshNodes };
        ankerl::unordered_dense::map<eastl::string, core::i32> finest{};
        eastl::vector<LevelName> names( nodes.size() );

        const auto getKey{ []( const eastl::string& base, core::u32 material ) {
            return string::Format( "{}|{}", base, material );
        } };

        for ( core::usize index{}; index < nodes.size(); ++index ) {
            if ( !nodes[index].mHasGeometry ) {
                continue;
            }

            names[index] = ParseLevelName( nodes[index].mName );

            if ( names[index].mLevel == 0 ) {
                finest.try_emplace( getKey( names[index].mBase, nodes[index].MaterialIndex ), static_cast<core::i32>( index ) );
                finest.try_emplace( names[index].mBase, static_cast<core::i32>( index ) );
            }
        }

        for ( core::usize index{}; index < nodes.size(); ++index ) {
            if ( names[index].mLevel <= 0 || !nodes[index].mSkinBinding.mJoints.empty() ) {
                continue;
            }

            // A level in a material its full mesh doesn't have ( an old crossed card ) hides behind the first part.
            auto found{ finest.find( getKey( names[index].mBase, nodes[index].MaterialIndex ) ) };
            found = found != finest.end() ? found : finest.find( names[index].mBase );

            if ( found != finest.end() ) {
                nodes[index].mLevelOf = found->second;
            }
        }
    }

    /** What the file's levels of one node are made of, in the node's own space. */
    struct FileLevels {
        eastl::vector<eastl::vector<VertexDescription_Std430Alignment>> mVertices{};
        eastl::vector<renderer::MeshLevelSource> mLevels{};
    };

    static auto GatherFileLevels( const ModelDataDescription& data, const core::usize node ) -> FileLevels {
        const auto& nodes{ data.mMeshNodes };
        eastl::vector<core::usize> found{};

        for ( core::usize index{}; index < nodes.size(); ++index ) {
            if ( nodes[index].mLevelOf == static_cast<core::i32>( node ) && nodes[index].MaterialIndex == nodes[node].MaterialIndex ) {
                found.push_back( index );
            }
        }

        eastl::sort( found.begin(), found.end(), [&]( const core::usize left, const core::usize right ) {
            return ParseLevelName( nodes[left].mName ).mLevel < ParseLevelName( nodes[right].mName ).mLevel;
        } );

        FileLevels levels{};
        levels.mVertices.reserve( found.size() );

        for ( const auto index: found ) {
            const auto& geometry{ nodes[GetGeometrySource( nodes[index], index )] };
            auto& vertices{ levels.mVertices.emplace_back( geometry.mVertices ) };

            // Files lay their levels out side by side at times: only turn and size count.
            const auto turn{ glm::inverse( core::float3x3{ nodes[node].mTransform } ) * core::float3x3{ nodes[index].mTransform } };

            if ( turn != core::float3x3{ 1.0f } ) {
                const auto normalTurn{ glm::transpose( glm::inverse( turn ) ) };

                for ( auto& vertex: vertices ) {
                    vertex.mPosition = turn * vertex.mPosition;
                    const auto normal{ normalTurn * vertex.mNormals };
                    vertex.mNormals = glm::dot( normal, normal ) > 0.0f ? glm::normalize( normal ) : vertex.mNormals;
                }
            }

            levels.mLevels.push_back( renderer::MeshLevelSource{
                .mVertices = { vertices.data(), vertices.size() },
                .mIndices = { geometry.mIndices.data(), geometry.mIndices.size() },
            } );
        }

        return levels;
    }

    /** Optimizes every mesh and builds its render data, in parallel: the work a cooked model saves. */
    static auto CookGeometry( CookedModel& model, const bool isVirtual ) -> void {
        MKT_BEGIN_PROFILER();

        auto& nodes{ model.mData.mMeshNodes };

        RunImportJobs( nodes.size(), [&]( core::usize index ) {
            auto& mesh{ nodes[index] };

            if ( mesh.mHasGeometry && GetGeometrySource( mesh, index ) == index ) {
                OptimizeMesh( mesh );
            }
        } );

        // A mesh is skinned when the first node drawing it has joints.
        eastl::vector<core::ubyte> used( nodes.size() );
        eastl::vector<core::ubyte> skinned( nodes.size() );

        for ( core::usize index{}; index < nodes.size(); ++index ) {
            const auto& node{ nodes[index] };
            const auto source{ GetGeometrySource( node, index ) };

            if ( node.mHasGeometry && node.mLevelOf < 0 && source < nodes.size() && !used[source] ) {
                used[source] = true;
                skinned[source] = !node.mSkinBinding.mJoints.empty();
            }
        }

        model.mRenderData.clear();
        model.mRenderData.resize( nodes.size() );

        RunImportJobs( nodes.size(), [&]( core::usize index ) {
            const auto& mesh{ nodes[index] };

            // Empty primitives are reported by ConstructModel.
            if ( !used[index] || mesh.mVertices.empty() || mesh.mIndices.empty() ) {
                return;
            }

            const auto& materials{ model.mData.mMaterials };
            const bool isCutout{ mesh.MaterialIndex < materials.size() && materials[mesh.MaterialIndex].mAlphaMode != material::AlphaMode::eOpaque };
            const auto levels{ GatherFileLevels( model.mData, index ) };

            model.mRenderData[index] = core::Ref<renderer::MeshRenderData>::New(
                eastl::span<const VertexDescription_Std430Alignment>{ mesh.mVertices.data(), mesh.mVertices.size() },
                eastl::span<const core::u32>{ mesh.mIndices.data(), mesh.mIndices.size() }, skinned[index] != 0,
                isCutout ? renderer::MeshKind::eCards : renderer::MeshKind::eSolid,
                eastl::span<const renderer::MeshLevelSource>{ levels.mLevels.data(), levels.mLevels.size() } );

            if ( isVirtual && !skinned[index] ) {
                model.mRenderData[index]->SetVirtualMesh( renderer::BuildVirtualMesh( { mesh.mVertices.data(), mesh.mVertices.size() }, { mesh.mIndices.data(), mesh.mIndices.size() }, isCutout ) );
            }
        } );

        // Their geometry is part of the full mesh's now.
        for ( core::usize index{}; index < nodes.size(); ++index ) {
            if ( nodes[index].mLevelOf >= 0 && !used[index] ) {
                nodes[index].mVertices.clear();
                nodes[index].mIndices.clear();
            }
        }
    }

    auto MeshFactory::ImportModel( const ModelLoadDescription& description ) -> ModelHandle {
        MKT_BEGIN_PROFILER();

        auto loadInfo{ description };
        const Path settingsPath{ string::Format( "{}.mktimport", loadInfo.mFile->GetPath().GetC_Str() ) };

        if ( settingsPath.Exists() ) {
            loadInfo.mImportConfig = ImportConfiguration::Load( loadInfo.mFile->GetPath() );
        }

        const auto& options{ loadInfo.mImportConfig };
        loadInfo.mExtractTextures &= options.mImportTextures && options.mImportMaterials;

        if ( options.mImportSkeletons && ( !options.mImportTranslation || !options.mImportRotation || !options.mImportScale ) ) {
            MKT_THROW_RUNTIME_ERROR( "Skeleton import requires authored transforms. Disable skeletons before stripping transforms." );
        }

        // A cook made from the same files and settings skips importing and optimizing.
        const auto& source{ loadInfo.mFile->GetPath() };
        const auto cookKey{ GetModelCookKey( source, options, loadInfo.mExtractTextures ) };
        const auto cookPath{ GetModelCookPath( source ) };

        if ( auto cooked{ ReadCookedModel( cookPath, cookKey ) } ) {
            MKT_CORE_LOGGER_DEBUG( "Using the cooked model for {}", source.GetC_Str() );
            return ConstructModel( *cooked, source, options, loadInfo.mExtractTextures && !loadInfo.mDeferTextures );
        }

        CookedModel cooked{};

        if ( loadInfo.mFile->IsExtension( "gltf" ) || loadInfo.mFile->IsExtension( "glb" ) ) {
            MKT_CORE_LOGGER_DEBUG( "Using GLTF Importer for {}", source.GetC_Str() );
            mGltfImporter->Import( loadInfo, cooked.mData );
        }
        else {
            MKT_CORE_LOGGER_DEBUG( "Using Assimp Importer for {}", source.GetC_Str() );
            mAssimpImporter->Import( loadInfo, cooked.mData );
        }

        ApplyImportConfiguration( cooked.mData, options );

        FindFileLevels( cooked.mData );

        if ( options.mCombineMeshes ) {
            CombineMeshes( cooked.mData );
        }

        if ( !IsEmptyImport( cooked.mData ) ) {
            CookGeometry( cooked, options.mVirtualGeometry );
            WriteCookedModel( cookPath, cookKey, source, cooked );
        }

        return ConstructModel( cooked, source, options, loadInfo.mExtractTextures && !loadInfo.mDeferTextures );
    }

    auto MeshFactory::CreateModel( eastl::string_view name, eastl::vector<MeshNodeDescription> nodes ) -> ModelHandle {
        MKT_BEGIN_PROFILER();

        CookedModel model{};
        model.mData.mName = name;
        model.mData.mMeshNodes = eastl::move( nodes );
        model.mData.mMaterials.emplace_back();
        CookGeometry( model, false );
        return ConstructModel( model, {}, {}, false );
    }

    auto MeshFactory::ConstructModel( CookedModel& model, const Path& source, const ImportConfiguration& options, bool loadTextures ) -> ModelHandle {
        MKT_BEGIN_PROFILER();

        auto& data{ model.mData };

        if ( IsEmptyImport( data ) ) {
            MKT_CORE_LOGGER_ERROR( "Model import produced no meshes: {}. See the preceding importer error.",
                source.GetC_Str() );
            return ModelHandle::CreateEmpty();
        }

        ModelCreateDescription modelDescription{};
        modelDescription
            .SetPath( source )
            .SetName( data.mName )
            .SetAnimations( eastl::move( data.mAnimations ) )
            .SetSkeleton( eastl::move( data.mSkeleton ) );

        modelDescription.mRigs = eastl::move( data.mRigs );

        // Collision geometry is static, but must use the same imported rest pose
        // as skinning. Raw POSITION values need not be in the mesh node's units.
        eastl::vector<eastl::vector<core::float4x4>> restModels( modelDescription.mRigs.empty() ? 
            ( modelDescription.mSkeleton ? 1 : 0 ) : modelDescription.mRigs.size() );

        for ( core::usize rig{}; rig < restModels.size(); ++rig ) {
            const auto* skeleton{ ( modelDescription.mRigs.empty() ? modelDescription.mSkeleton.get() : modelDescription.mRigs[rig].mSkeleton.get() )->GetOzzSkeleton() };
            ozz::vector<ozz::math::Float4x4> matrices( skeleton->num_joints() );
            ozz::animation::LocalToModelJob job{};
            job.skeleton = skeleton;
            job.input = skeleton->joint_rest_poses();
            job.output = ozz::make_span( matrices );

            if ( !job.Run() ) {
                MKT_THROW_RUNTIME_ERROR( "Cannot evaluate the imported skeleton's rest pose for collision geometry." );
            }

            auto& models{ restModels[rig] };
            models.resize( matrices.size() );

            for ( core::usize joint{}; joint < matrices.size(); ++joint ) {
                for ( core::usize column{}; column < 4; ++column ) {
                    ozz::math::StorePtrU( matrices[joint].cols[column], &models[joint][column][0] );
                }
            }
        }

        const auto directory{ source.GetDirectory().GetPathTyped<std::filesystem::path>() };

        // The upload owner records all commands.
        // CPU jobs only fill private image slots.
        ModelUploadBatch uploads{ *mDevice };

        // Logical paths must survive without a resident image, including save
        // and later reload from a different scene or preview consumer.
        for ( auto& material: data.mMaterials ) {
            for ( auto& [path, map]: material.mTextureBindings ) {
                path = filesystem::Path{ ( directory / path.GetPathTyped<std::filesystem::path>() ).lexically_normal() }.GetAbsolute();
            }
        }

        if ( loadTextures ) {
            struct TextureWork {
                filesystem::Path mPath{};
                TextureKind mKind{};
                ImageHandle mImage{};
                renderer::rhi::TextureHandle mTexture{};
            };

            eastl::vector<TextureWork> textures{};
            eastl::unordered_map<eastl::string, core::usize> unique{};
            eastl::vector<eastl::pair<PBRMap*, core::usize>> bindings{};

            for ( auto& material: data.mMaterials ) {
                for ( auto& [relativePath, map]: material.mTextureBindings ) {
                    const filesystem::Path path{ ( directory / relativePath.GetPathTyped<std::filesystem::path>() ).lexically_normal() };

                    // A file used as color and as data becomes two textures.
                    const auto kind{ material::GetTextureKind( map.mMapType ) };
                    const auto key{ string::Format( "{}|{}", path.GetAbsolute(), static_cast<core::u32>( kind ) ) };
                    const auto [entry, added]{ unique.try_emplace( key, textures.size() ) };

                    if ( added ) {
                        textures.push_back( { path, kind } );
                    }

                    bindings.emplace_back( &map, entry->second );
                }
            }

            const bool compress{ AssetRegistryService::Get()->IsTextureCompressionEnabled() };

            // Bound decoded-image residency as well as worker count; a whole large scene's
            // uncompressed textures must not accumulate before uploads start.
            constexpr core::usize window{ 4 };

            for ( core::usize begin{}; begin < textures.size(); begin += window ) {
                const core::usize count{ eastl::min( window, textures.size() - begin ) };
                RunImportJobs( count, [&]( core::usize offset ) {
                    auto& texture{ textures[begin + offset] };
                    texture.mImage = LoadTextureImage( texture.mPath, texture.mKind, compress );

                    if ( texture.mImage->mIsPreview ) {
                        AssetRegistryService::Get()->RefineTexture( texture.mPath, texture.mKind );
                    }
                } );

                for ( core::usize offset{}; offset < count; ++offset ) {
                    auto& texture{ textures[begin + offset] };
                    const auto image{ PrepareImageForUpload( texture.mImage, *mDevice ) };
                    auto desc{ renderer::rhi::TextureCreateDescription{}
                        .SetMipCount( image->mMipCount )
                        .SetWidth( core::as<core::i32>( image->mWidth ) )
                        .SetHeight( core::as<core::i32>( image->mHeight ) )
                        .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
                        .SetMultisampling( renderer::rhi::Multisampling::eMsaaX1 )
                        .SetUsage( renderer::rhi::TextureUsageFlagsBits::ShaderResource |
                                       renderer::rhi::TextureUsageFlagsBits::CopyDest )
                        .SetFormat( GetTextureFormat( image->mFormat, texture.mKind ) ) };

                    texture.mTexture = mDevice->CreateTexture( desc );
                    uploads.Write( texture.mTexture, image->mBufferSpan->GetData(), image->mBufferSpan->GetSize() );

                    // I no longer needs this image
                    texture.mImage.Reset();
                }
            }

            for ( const auto& [map, index]: bindings ) {
                map->mTexture = textures[index].mTexture;
            }
        }

        for ( auto& mesh: model.mRenderData ) {
            if ( mesh ) {
                mesh->SetLodSettings( options.mLods );
            }
        }

        core::u32 meshIndex{ 0 };

        for ( auto& meshNode: data.mMeshNodes ) {
            auto meshCreateInfo{ MeshCreateDescription{}
                .SetName( meshNode.mName )
                .SetTransform( meshNode.mTransform ) };
            meshCreateInfo.mHasGeometry = meshNode.mHasGeometry;
            meshCreateInfo.mCamera = meshNode.mCamera;

            if ( meshNode.mIsPunctualLight ) {
                meshCreateInfo.mPunctualLight = PunctualLightDescription{
                    .mLightIntensity = meshNode.mLightIntensity,
                    .mLightColor = meshNode.mLightColor,
                    .mLightType = meshNode.mLightType,
                    .mLightRange = meshNode.mLightRange,
                    .mInnerConeAngle = meshNode.mInnerConeAngle,
                    .mOuterConeAngle = meshNode.mOuterConeAngle,
                };
            }

            // Light/camera-only entries retain authored data without allocating
            // empty buffers, creating a material, or cooking collision geometry.
            if ( !meshNode.mHasGeometry ) {
                modelDescription.AddMesh( meshIndex++, meshCreateInfo );
                continue;
            }

            // A level shows the mesh it belongs to, which picks the level by itself.
            const auto shown{ meshNode.mLevelOf < 0 ? core::usize{ meshIndex } : static_cast<core::usize>( meshNode.mLevelOf ) };

            if ( shown >= data.mMeshNodes.size() ) {
                MKT_THROW_RUNTIME_ERROR( "Model level belongs to a node that does not exist." );
            }

            const auto geometrySource{ GetGeometrySource( data.mMeshNodes[shown], shown ) };
            const auto materialIndex{ data.mMeshNodes[shown].MaterialIndex };
            meshCreateInfo.mIsLevel = meshNode.mLevelOf >= 0;

            if ( geometrySource >= data.mMeshNodes.size() ) {
                MKT_THROW_RUNTIME_ERROR( "Model node draws geometry that does not exist." );
            }

            const auto& sourceMesh{ data.mMeshNodes[geometrySource] };

            if ( sourceMesh.mVertices.empty() || sourceMesh.mIndices.empty() || !model.mRenderData[geometrySource] ) {
                MKT_THROW_RUNTIME_ERROR( "Model contains an empty primitive." );
            }

            meshCreateInfo.SetMaterial( data.mMaterials[materialIndex] );
            meshCreateInfo.mMaterialSourceIndex = materialIndex;
            meshCreateInfo.mRenderData = model.mRenderData[geometrySource];

            eastl::vector<core::float4x4> collisionPalette( meshNode.mSkinBinding.mJoints.size() );

            if ( !collisionPalette.empty() && ( meshNode.mSkinBinding.mRigIndex >= restModels.size() ||
                                                  !BuildSkinningPalette( meshNode.mSkinBinding, restModels[meshNode.mSkinBinding.mRigIndex], collisionPalette ) ) ) {
                MKT_THROW_RUNTIME_ERROR( "Cannot build the mesh's rest-pose collision palette." );
            }

            // An unskinned mesh rests where its vertices are, unless the file places it once more.
            if ( !collisionPalette.empty() || meshNode.mSkinBinding.mBindPoseTransform != core::float4x4{ 1.0f } ) {
                meshCreateInfo.mRestPositions.reserve( sourceMesh.mVertices.size() );

                for ( const auto& vertex: sourceMesh.mVertices ) {
                    meshCreateInfo.mRestPositions.push_back( collisionPalette.empty()
                        ? core::float3{ meshNode.mSkinBinding.mBindPoseTransform * core::float4{ vertex.mPosition, 1.0f } }
                        : SkinVertexPosition( { vertex.mPosition, vertex.mJoints0, vertex.mWeights0, vertex.mJoints1, vertex.mWeights1 }, collisionPalette ) );
                }
            }

            if ( !meshNode.mSkinBinding.mJoints.empty() ) {
                meshCreateInfo.mSkinningVertices.reserve( sourceMesh.mVertices.size() );

                for ( const auto& vertex: sourceMesh.mVertices ) {
                    meshCreateInfo.mSkinningVertices.push_back( { vertex.mPosition, vertex.mJoints0, vertex.mWeights0, vertex.mJoints1, vertex.mWeights1 } );
                }
            }

            meshCreateInfo.mSkinBinding = eastl::move( meshNode.mSkinBinding );
            modelDescription.AddMesh( meshIndex++, meshCreateInfo );
        }

        uploads.Finish();
        auto result{ ModelHandle::New( eastl::move( modelDescription ) ) };
        const bool hasImpostors{ mDevice->IsGraphicsApi( renderer::rhi::GraphicsAPI::eVulkan ) || mDevice->IsGraphicsApi( renderer::rhi::GraphicsAPI::eD3D12 ) };

        if ( options.mImpostor.mIsEnabled && hasImpostors && !source.IsEmpty() ) {
            if ( auto impostor{ Impostor::Load( source ) } ) {
                impostor->CreateTextures( *mDevice );
                result->SetImpostor( eastl::move( impostor ), options.mImpostor.mScreenHeight );
            }
        }

        return result;
    }

    auto MeshFactory::Initialize() -> void {
        MKT_BEGIN_PROFILER();
        mGltfImporter = eastl::make_unique<GLTFImporter>( mDevice );
        mAssimpImporter = eastl::make_unique<AssimpImporter>( mDevice );

        mIsInitialized = true;
    }

    auto MeshFactory::Shutdown() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        if ( !mIsInitialized ) {
            return;
        }

        mGltfImporter = nullptr;
        mAssimpImporter = nullptr;

        MKT_CORE_LOGGER_INFO( "Shutting down AssetRegistryService..." );
    }
}// namespace mikoto::asset
