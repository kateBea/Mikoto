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
#include <Core/SystemStats.hh>
#include <Core/WorkStatus.hh>

#include <Logging/Logger.hh>

#include <Memory/Allocator.hh>
#include <Memory/HeapAllocator.hh>

#include <Filesystem/FileService.hh>
#include <Filesystem/FileSystem.hh>

#include <Assets/Utility.hh>
#include <Assets/AssetModel.hh>
#include <Assets/ImportedModel.hh>
#include <Assets/MeshCombiner.hh>
#include <Assets/MeshCook.hh>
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
#include <Renderer/VirtualGeometry/VirtualMeshBuilder.hh>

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

            // Vertices that are still in the file come without joints once nothing binds them.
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

    auto MeshFactory::ImportModel( const ModelLoadDescription& description ) -> ModelHandle {
        MKT_BEGIN_PROFILER();

        auto loadInfo{ description };
        const core::WorkScope work{ "Reading", loadInfo.mFile->GetPath().GetFilename() };
        const Path settingsPath{ string::Format( "{}.mktimport", loadInfo.mFile->GetPath().GetC_Str() ) };

        if ( settingsPath.Exists() ) {
            loadInfo.mImportConfig = ImportConfiguration::Load( loadInfo.mFile->GetPath() );
        }

        const auto& options{ loadInfo.mImportConfig };
        loadInfo.mExtractTextures &= options.mImportTextures && options.mImportMaterials;

        if ( options.mImportSkeletons && ( !options.mImportTranslation || !options.mImportRotation || !options.mImportScale ) ) {
            MKT_THROW_RUNTIME_ERROR( "Skeleton import requires authored transforms. Disable skeletons before stripping transforms." );
        }

        const auto progress{ eastl::make_shared<ModelImportProgress>( loadInfo.mFile->GetPath() ) };

        {
            const std::lock_guard lock{ mImportsMutex };
            mImports.push_back( progress );
        }

        const auto forget{ [&]() {
            const std::lock_guard lock{ mImportsMutex };
            mImports.erase( eastl::remove( mImports.begin(), mImports.end(), progress ), mImports.end() );
        } };

        try {
            auto model{ RunImport( loadInfo, *progress ) };
            forget();
            return model;
        }
        catch ( ... ) {
            forget();
            throw;
        }
    }

    auto MeshFactory::RunImport( const ModelLoadDescription& loadInfo, ModelImportProgress& progress ) -> ModelHandle {
        MKT_BEGIN_PROFILER();

        // A cook made from the same files and settings skips importing and optimizing.
        const auto& options{ loadInfo.mImportConfig };
        const auto& source{ loadInfo.mFile->GetPath() };
        const auto cookKey{ GetModelCookKey( source, options, loadInfo.mExtractTextures ) };
        const auto cookPath{ GetModelCookPath( source ) };

        if ( auto cooked{ ReadCookedModel( cookPath, cookKey ) } ) {
            MKT_CORE_LOGGER_DEBUG( "Using the cooked model for {}", source.GetC_Str() );
            progress.SetStage( ModelImportStage::eUploading );
            return ConstructModel( *cooked, source, options, loadInfo.mExtractTextures && !loadInfo.mDeferTextures );
        }

        auto cooked{ CookModel( loadInfo, cookKey, progress ) };
        progress.SetStage( ModelImportStage::eUploading );
        return ConstructModel( cooked, source, options, loadInfo.mExtractTextures && !loadInfo.mDeferTextures );
    }

    auto MeshFactory::SetImportMemory( const core::u64 bytes ) -> void {
        mImportMemory = bytes;
    }

    auto MeshFactory::GetImports() const -> eastl::vector<ModelImportStatus> {
        const std::lock_guard lock{ mImportsMutex };
        eastl::vector<ModelImportStatus> imports{};

        for ( const auto& import: mImports ) {
            imports.push_back( import->GetStatus() );
        }

        return imports;
    }

    auto MeshFactory::CancelImport( const Path& model ) -> void {
        const std::lock_guard lock{ mImportsMutex };

        for ( const auto& import: mImports ) {
            if ( import->GetStatus().mModel.GetAbsolute() == model.GetAbsolute() ) {
                import->Cancel();
            }
        }
    }

    // Better to say now what doesn't fit than when the drive is full or the computer stands still.
    static auto CheckRoom( const Path& cook, const ImportedModel& model, const ImportConfiguration& options, const core::u64 availableMemory ) -> void {
        static constexpr core::f64 kGigabyte{ 1024.0 * 1024.0 * 1024.0 };
        static constexpr core::f64 kMillion{ 1'000'000.0 };
        const auto toGigabytes{ []( const core::u64 bytes ) { return core::as<core::f64>( bytes ) / kGigabyte; } };

        if ( !model.mGeometry ) {
            return;
        }

        core::u64 triangles{};
        core::u64 clusters{};
        core::u64 whole{};

        for ( core::usize node{}; node < model.mData.mMeshNodes.size(); ++node ) {
            const auto size{ model.mGeometry->GetSize( node ) };
            triangles += size.mTriangles;
            clusters += EstimateClusterBytes( size );
            whole += EstimateWholeBytes( size );
        }

        const bool isKeptWhole{ !options.mVirtualGeometry || !options.mStandIn.mIsUsed };

        if ( isKeptWhole && triangles > kLargeModelTriangles && whole > availableMemory ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "This model has {:.0f} million triangles. Kept whole it needs about {:.0f} GB of memory, and {:.0f} GB are free. "
                                                     "Right-click it in the Content Browser, switch on Virtual geometry and switch off Keep full mesh.",
                core::as<core::f64>( triangles ) / kMillion, toGigabytes( whole ), toGigabytes( availableMemory ) ) );
        }

        const auto free{ GetFreeDriveSpace( cook ) };

        if ( options.mVirtualGeometry && free != 0 && free < clusters ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "The clusters of this model need about {:.1f} GB on the drive of {}, where {:.1f} GB are free.",
                toGigabytes( clusters ), cook.GetC_Str(), toGigabytes( free ) ) );
        }
    }

    auto MeshFactory::CookModel( const ModelLoadDescription& description, const core::u64 key, ModelImportProgress& progress ) -> CookedModel {
        MKT_BEGIN_PROFILER();

        // The rest is left to the system and to what else is running.
        static constexpr core::f64 kImportMemoryShare{ 0.6 };

        const auto& options{ description.mImportConfig };
        const auto& source{ description.mFile->GetPath() };
        const auto cookPath{ GetModelCookPath( source ) };
        const bool isGltf{ description.mFile->IsExtension( "gltf" ) || description.mFile->IsExtension( "glb" ) };
        MKT_CORE_LOGGER_DEBUG( "Using the {} importer for {}", isGltf ? "glTF" : "Assimp", source.GetC_Str() );

        ImportedModel imported{};
        ( isGltf ? mGltfImporter : mAssimpImporter )->Import( description, imported );
        ApplyImportConfiguration( imported.mData, options );
        FindFileLevels( imported.mData );

        const bool keepsBlocks{ options.mVirtualGeometry && options.mBuildingBlocks };
        const auto memory{ mImportMemory.load() };
        const auto availableMemory{ core::GetMemoryState().mAvailable };
        MeshCookDescription cook{
            .mSource = source,
            .mIsVirtual = options.mVirtualGeometry,
            .mStandIn = options.mStandIn,
            .mProgress = &progress,
            .mMemory = memory != 0 ? memory : static_cast<core::u64>( core::as<core::f64>( availableMemory ) * kImportMemoryShare ),
        };

        CheckRoom( cookPath, imported, options, availableMemory );

        // Joining meshes works on all of them.
        if ( options.mCombineMeshes || keepsBlocks ) {
            if ( imported.mGeometry ) {
                ReadAllMeshes( imported.mData, *imported.mGeometry );
                imported.mGeometry.reset();
            }

            cook.mBlocks = CombineMeshes( imported.mData, keepsBlocks );
        }

        CookedModel cooked{ .mData = eastl::move( imported.mData ) };

        if ( IsEmptyImport( cooked.mData ) ) {
            return cooked;
        }

        ModelPagesWriter pages{ cookPath };
        cook.mGeometry = imported.mGeometry.get();
        cook.mPages = &pages;
        progress.SetStage( ModelImportStage::eClusters );
        CookMeshes( cooked, eastl::move( cook ) );
        progress.SetStage( ModelImportStage::eSaving );

        if ( !pages.Finish() ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Cannot write the clusters of {}", source.GetC_Str() ) );
        }

        WriteCookedModel( cookPath, key, source, cooked );
        return cooked;
    }

    auto MeshFactory::CreateModel( eastl::string_view name, eastl::vector<MeshNodeDescription> nodes ) -> ModelHandle {
        MKT_BEGIN_PROFILER();

        CookedModel model{};
        model.mData.mName = name;
        model.mData.mMeshNodes = eastl::move( nodes );
        model.mData.mMaterials.emplace_back();
        CookMeshes( model, {} );
        return ConstructModel( model, {}, {}, false );
    }

    auto MeshFactory::ConstructModel( CookedModel& model, const Path& source, const ImportConfiguration& options, bool loadTextures ) -> ModelHandle {
        MKT_BEGIN_PROFILER();
        const memory::AllocationScope memoryOwner{ "Assets/Models" };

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

        for ( auto& material: data.mMaterials ) {
            material.mBecomesAnime = options.mAnimeMaterials;
        }

        // Collision geometry is static, but must use the same imported rest pose
        // as skinning. Raw POSITION values need not be in the mesh node's units.
        eastl::vector<eastl::vector<core::float4x4>> restModels( modelDescription.mRigs.empty() ? 
            ( modelDescription.mSkeleton ? 1 : 0 ) : modelDescription.mRigs.size() );

        for ( core::usize rig{}; rig < restModels.size(); ++rig ) {
            const auto* skeleton{ ( modelDescription.mRigs.empty() ? modelDescription.mSkeleton.get() : 
                modelDescription.mRigs[rig].mSkeleton.get() )->GetOzzSkeleton() };

            ozz::animation::LocalToModelJob job{};
            ozz::vector<ozz::math::Float4x4> matrices( skeleton->num_joints() );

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

            if ( !model.mRenderData[geometrySource] ) {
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

            result->SetWantsImpostor( options.mImpostor.mBakesOnImport && !Impostor::IsCurrent( source ) );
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
