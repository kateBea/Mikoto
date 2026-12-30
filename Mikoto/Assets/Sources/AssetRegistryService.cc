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
#include <system_error>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/sort.h>
#include <EASTL/unique_ptr.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Profiler.hh>
#include <Core/Exception.hh>
#include <Core/Singleton.hh>
#include <Core/YamlParser.hh>

#include <Memory/HeapAllocator.hh>

#include <Logging/Logger.hh>

#include <Threading/TaskService.hh>

#include <Filesystem/CacheDirectories.hh>
#include <Filesystem/File.hh>
#include <Filesystem/FileSystem.hh>
#include <Filesystem/FileService.hh>
#include <Filesystem/FileWatcherService.hh>

#include <Assets/Utility.hh>
#include <Assets/AssetModel.hh>
#include <Assets/MeshFactory.hh>
#include <Assets/FontFactory.hh>
#include <Assets/ImageProcessing.hh>
#include <Assets/TextureCook.hh>
#include <Assets/TextureUploader.hh>
#include <Assets/AssetRegistryService.hh>

#include <Material/Utility.hh>
#include <Material/Graph/MaterialGraphState.hh>
#include <Material/Graph/MaterialPaths.hh>

#include <Audio/AudioDevice.hh>
#include <Audio/AudioService.hh>

#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Particles/ParticleEmitter.hh>

namespace mikoto::asset {

    // The side of a compressed block.
    static constexpr core::u32 kBlockTexels{ 4 };

    using namespace mikoto::core;
    using namespace mikoto::audio;
    using namespace mikoto::material;
    using namespace mikoto::renderer;
    using namespace mikoto::renderer::rhi;

    MKT_NODISCARD static auto GetMetadataPath( const filesystem::Path& source ) -> filesystem::Path {
        return filesystem::CacheDirectories::GetEntry( filesystem::CacheKind::eMetadata, source, ".mktmeta" );
    }

    auto AssetRegistryService::SaveAssetMetadata( const AssetMetadata& metadata ) -> bool {
        try {
            yaml::Node node;
            node["Version"] = 1;
            node["ID"] = metadata.GetID();
            node["Source"] = filesystem::CacheDirectories::GetKey( metadata.GetPath() ).c_str();
            node["Type"] = static_cast<core::u32>( metadata.GetType() );
            node["Revision"] = metadata.GetSourceRevision();
            node["CpuBytes"] = metadata.GetMemoryUsage().mCpuBytes;
            node["GpuBytes"] = metadata.GetMemoryUsage().mGpuBytes;

            for ( const auto dependency: metadata.GetDependencies() ) {
                node["Dependencies"].push_back( dependency );
            }

            const auto text{ core::YamlParser::Write( node ) };

            if ( !filesystem::ReplaceFileContents( GetMetadataPath( metadata.GetPath() ), text.data(), text.size() ) ) {
                MKT_THROW_RUNTIME_ERROR( "Cannot write the metadata file." );
            }

            return true;
        } catch ( const std::exception& error ) {
            MKT_CORE_LOGGER_WARN( "Asset metadata for '{}': {}", metadata.GetPath().GetC_Str(), error.what() );
            return false;
        }
    }

    auto AssetRegistryService::LoadAssetMetadata( const filesystem::Path& source, AssetType type ) -> AssetMetadata {
        AssetMetadata result{};
        result.SetType( type );
        result.SetPath( filesystem::Path{ source.GetAbsolute() } );

        const auto cached{ GetMetadataPath( source ) };
        const bool hasCachedMetadata{ cached.Exists() };

        // Read older metadata without modifying the source directory. Identity is
        // normalized to AssetRef's path hash below; old dependency IDs are discarded.
        const filesystem::Path input{ hasCachedMetadata ? cached : filesystem::Path{ source.GetAbsolute() + ".mktmeta" } };

        if ( input.Exists() ) {
            const auto node{ core::YamlParser::Parse( filesystem::File{ input }.GetContentsString() ) };

            if ( node["Version"].as<core::u32>( 0 ) != 1 || !node["ID"] || !node["ID"].as<AssetID>() ) {
                MKT_THROW_RUNTIME_ERROR( "Invalid asset metadata identity." );
            }

            result.SetID( node["ID"].as<AssetID>() );
            result.SetSourceRevision( node["Revision"].as<core::u64>( 0 ) );
            result.SetMemoryUsage( { node["CpuBytes"].as<core::usize>( 0 ), node["GpuBytes"].as<core::usize>( 0 ) } );

            if ( const auto dependencies{ node["Dependencies"] }; dependencies && dependencies.IsSequence() ) {
                for ( const auto& entry: dependencies ) {
                    result.AddDependency( entry.as<AssetID>() );
                }
            }

            result.SetPersistent( hasCachedMetadata );
        }

        const auto pathID{ GetHashedAssetID( source ) };

        if ( result.GetID() != pathID ) {
            result.SetID( pathID );
            result.SetDependencies( {} );
            result.SetPersistent( false );
        }

        const auto native{ source.GetPathTyped<std::filesystem::path>() };
        std::error_code error{};
        const auto time{ std::filesystem::last_write_time( native, error ) };
        const auto size{ error ? 0 : std::filesystem::file_size( native, error ) };

        // Nothing is known about a file that is missing.
        if ( error ) {
            return result;
        }

        const auto revision{ static_cast<core::u64>( time.time_since_epoch().count() ) ^ static_cast<core::u64>( size ) };
        // Reusing an old payload estimate after an edit can under-admit work.
        // Keep identity, but discard stale import-derived data until reimport.
        if ( result.GetSourceRevision() != revision ) {
            result.SetMemoryUsage( {} );
            result.SetDependencies( {} );
            result.SetSourceRevision( revision );
            result.SetPersistent( SaveAssetMetadata( result ) );
        } else if ( !result.IsPersistent() ) {
            result.SetPersistent( SaveAssetMetadata( result ) );
        }

        return result;
    }


    AssetRegistryService::AssetRegistryService( const AssetRegistryServiceDescription& options )
        : mTextureCompressionWorkerCount{ options.mTextureCompressionWorkerCount },
          mIsTextureCompressionEnabled{ options.mCompressTextures } {
    }

    auto AssetRegistryService::Initialize() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        if ( mIsInitialized ) {
            return;
        }

        MKT_CORE_LOGGER_INFO( "Initializing AssetRegistryService..." );

        // Configure the shared import budget before factories or the streamer
        // can start jobs. An already-running pool cannot be resized safely.
        SetTextureCompressionWorkerCount( mTextureCompressionWorkerCount );
        MKT_CORE_LOGGER_INFO( "Texture compression workers: {}", GetTextureCompressionWorkerCount() );

        mGpuDevice = renderer::RenderSystem::Get()->GetGpuDevice();
        mAudioDevice = audio::AudioService::Get()->GetDevice();

        // Model importer library
        MeshFactoryCreateInfo meshFactoryCreateInfo{
            .mDevice = mGpuDevice,
        };

        mMeshFactory = eastl::make_unique<MeshFactory>( meshFactoryCreateInfo );

        if ( mMeshFactory ) {
            mMeshFactory->Initialize();
        }

        // Font factory
        FontFactoryCreateInfo fontFactoryCreateInfo{
            .mDevice = mGpuDevice,
        };

        mFontFactory = eastl::make_unique<FontFactory>( fontFactoryCreateInfo );

        if ( mFontFactory ) {
            mFontFactory->Initialize();
        }

        // Asset streamer setup
        AssetStreamingSettings streamingSettings{
            // ...
        };
        mStreamingSystem = eastl::make_unique<AssetStreamingSystem>();
        if ( mStreamingSystem ) {
            mStreamingSystem->Initialize();
        }

        mResidencySystem = eastl::make_unique<ResidencySystem>( *mGpuDevice, renderer::RenderSystem::Get()->GetMemoryShares() );
        mTextureRefiner.Initialize();

        // Material graph compiler
        material::graph::MaterialGraphState::SetFunctionResolver( [this]( eastl::string_view path ) {
            return LoadMaterialFunction( path );
        } );
        material::graph::MaterialGraphState::SetParentResolver( [this]( eastl::string_view path ) {
            return LoadMaterialParent( path );
        } );
        material::graph::SetCollectionResolver( [this]( eastl::string_view path ) {
            return LoadParameterCollection( path );
        } );

        LoadDummyAssets();

        mIsInitialized = true;
    }

    auto AssetRegistryService::RegisterMetadata( const filesystem::Path& path, AssetType type ) -> AssetID {
        const filesystem::Path absolute{ path.GetAbsolute() };
        const std::lock_guard lock{ mMetadataMutex };

        if ( const auto found{ mMetadataPaths.find( absolute.GetAbsolute() ) }; found != mMetadataPaths.end() ) {
            return found->second;
        }

        // A missing file only has an identity, until there is one.
        if ( !absolute.Exists() ) {
            return GetHashedAssetID( absolute );
        }

        auto metadata{ LoadAssetMetadata( absolute, type ) };

        if ( const auto found{ mMetadata.find( metadata.GetID() ) }; found != mMetadata.end() && found->second.GetPath() != absolute ) {
            // A moved sidecar preserves identity. A copied sidecar beside another
            // existing source is ambiguous and must not alias unrelated assets.
            if ( found->second.GetPath().Exists() ) {
                MKT_THROW_RUNTIME_ERROR( "Duplicate asset metadata ID: two source assets share the same identity." );
            }

            mMetadataPaths.erase( found->second.GetPath().GetAbsolute() );
        }

        const auto id{ metadata.GetID() };

        mMetadata[id] = eastl::move( metadata );
        mMetadataPaths[absolute.GetAbsolute()] = id;

        return id;
    }

    auto AssetRegistryService::FindMetadata( AssetID id ) const -> eastl::optional<AssetMetadata> {
        const std::lock_guard lock{ mMetadataMutex };
        const auto entry{ mMetadata.find( id ) };
        return entry == mMetadata.end() ? eastl::optional<AssetMetadata>{} : entry->second;
    }

    auto AssetRegistryService::RecordModelMetadata( const ModelHandle& model ) -> void {
        if ( !model ) {
            return;
        }

        const auto id{ RegisterMetadata( model->GetPath(), AssetType::eModel ) };
        eastl::vector<AssetID> dependencies{};

        for ( core::usize index{}; index < model->GetMeshNodeCount(); ++index ) {
            for ( const auto& [path, binding]: model->GetMeshNode( index ).GetProperties().mTextureBindings ) {
                if ( !path.IsEmpty() ) {
                    dependencies.push_back( RegisterMetadata( path, AssetType::eTexture ) );
                }
            }
        }

        eastl::sort( dependencies.begin(), dependencies.end() );
        dependencies.erase( eastl::unique( dependencies.begin(), dependencies.end() ), dependencies.end() );

        const std::lock_guard lock{ mMetadataMutex };

        auto& metadata{ mMetadata.at( id ) };

        metadata.SetMemoryUsage( model->GetResidentMemoryUsage() );
        metadata.SetDependencies( eastl::move( dependencies ) );
        metadata.SetPersistent( SaveAssetMetadata( metadata ) );
    }

    auto AssetRegistryService::ReloadModel( const AssetRef<Model>& reference ) -> void {
        // One that is still being imported would finish for nothing, and may take an hour.
        MeshFactory::Get()->CancelImport( filesystem::Path{ reference.GetPath().GetAbsolute() } );
        mStreamingSystem->GetRegistry<Model>().Invalidate( reference.GetPath() );
    }

    auto AssetRegistryService::ReloadTexture( const filesystem::Path& path ) -> void {
        mStreamingSystem->GetRegistry<Texture>().Invalidate( path );
    }

    auto AssetRegistryService::UpdateStreaming() -> void {
        if ( mIsInitialized ) {
            // OpenGL resource creation requires the context owned by the engine thread.
            // https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-wglmakecurrent
            mStreamingSystem->Update( mGpuDevice->IsGraphicsApi( renderer::rhi::GraphicsAPI::eOpenGL ) );
            mResidencySystem->Update( mStreamingSystem->GetRegistry<Texture>() );
            mStreamingSystem->SetGpuMemoryShort( renderer::RenderSystem::Get()->GetMemoryShares().IsShort() );
        }
    }

    auto AssetRegistryService::SetResidencySettings( const ResidencySettings &settings ) -> void {
        mResidencySystem->SetSettings( settings );
    }

    auto AssetRegistryService::CanStreamTextures() const -> bool {
        return IsTextureCompressionEnabled() && mResidencySystem->CanStream();
    }

    auto AssetRegistryService::GetResidencySettings() const -> ResidencySettings {
        return mResidencySystem->GetSettings();
    }

    auto AssetRegistryService::IsTextureSettled( const AssetHandle<Texture> &texture, const core::u32 size ) -> bool {
        const auto state{ texture.GetState() };

        if ( state == AssetState::eQueued || state == AssetState::eLoading ) {
            return false;
        }

        auto loaded{ texture.GetIfReady() };

        if ( !loaded ) {
            return true;
        }

        loaded->Request( size );
        return mResidencySystem->IsSettled( *loaded, size );
    }

    auto AssetRegistryService::GetResidencyStatistics() const -> ResidencyStatistics {
        return mResidencySystem->GetStatistics();
    }

    auto AssetRegistryService::GetStreamingStatistics() const -> AssetStreamingStatistics {
        return mStreamingSystem->GetStatistics();
    }

    auto AssetRegistryService::GetLoadingProgress() const -> AssetLoadingProgress {
        return mStreamingSystem->GetLoadingProgress();
    }

    auto AssetRegistryService::Shutdown() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        if ( !mIsInitialized ) {
            return;
        }

        // The Log comes after so we know the service was
        // initialized before attempting to shut it down
        MKT_CORE_LOGGER_INFO( "Shutting down AssetRegistryService..." );


        mTextureRefiner.Shutdown();

        // Its loads write into textures the streaming system owns.
        if ( mResidencySystem ) {
            mResidencySystem->Shutdown();
            mResidencySystem.reset();
        }

        if ( mStreamingSystem ) {
            mStreamingSystem->Shutdown();
            mStreamingSystem.reset();
        }

        mFallbackTexture.Reset();
        {
            const std::lock_guard lock{ mMetadataMutex };
            mMetadata.clear();
            mMetadataPaths.clear();
        }

        if ( mMeshFactory ) {
            mMeshFactory->Shutdown();
            mMeshFactory.reset();
        }

        if ( mFontFactory ) {
            mFontFactory->Shutdown();
            mFontFactory.reset();
        }

        material::graph::MaterialGraphState::SetFunctionResolver( {} );
        material::graph::MaterialGraphState::SetParentResolver( {} );
        material::graph::SetCollectionResolver( {} );
        mParameterCollections.clear();
        mRetiredCollections.clear();
        mMaterialFunctions.clear();
        mMaterialParents.clear();


        mAudioDevice = nullptr;
        mGpuDevice = nullptr;

        mIsInitialized = false;
    }

    auto AssetRegistryService::SetCompressTextures( bool enabled ) -> void {
        if ( mIsTextureCompressionEnabled.exchange( enabled ) == enabled ) {
            return;
        }

        mTextureRefiner.Clear();
        mStreamingSystem->GetRegistry<Sprite>().Clear();
        mStreamingSystem->GetRegistry<Skybox>().Clear();
        mStreamingSystem->GetRegistry<Animation>().Clear();
        mStreamingSystem->GetRegistry<Skeleton>().Clear();
        mStreamingSystem->GetRegistry<Material>().Clear();
        mStreamingSystem->GetRegistry<asset::Model>().Clear();
        mStreamingSystem->GetRegistry<Texture>().Clear();
        mStreamingSystem->GetRegistry<VideoClip>().Clear();

        if ( mIsInitialized ) {
            LoadDummyAssets();
        }
    }

    auto AssetRegistryService::RefineTexture( const filesystem::Path &source, const TextureKind kind ) -> void {
        mTextureRefiner.Add( source, kind );
    }

    auto AssetRegistryService::IsTextureCompressionEnabled() const -> bool {
        return mIsTextureCompressionEnabled.load();
    }

    auto AssetRegistryService::GetDummyTexture() -> renderer::rhi::TextureHandle {
        MKT_BEGIN_PROFILER();
        return mFallbackTexture;
    }

    auto AssetRegistryService::LoadMaterialFunction( eastl::string_view path ) -> const material::graph::MaterialDocument* {
        const std::filesystem::path file{ std::string{ path.data(), path.size() } };
        std::error_code error{};
        const auto writeTime{ std::filesystem::last_write_time( file, error ) };

        if ( error ) {
            return nullptr;
        }

        const std::lock_guard lock{ mMaterialFunctionsMutex };
        auto& entry{ mMaterialFunctions[eastl::string{ path }] };

        if ( entry && entry->mWriteTime == writeTime ) {
            return &entry->mDocument;
        }

        try {
            // Paths inside a function are relative to its file.
            auto data{ core::YamlParser::ParseFile( file.string() ) };
            material::graph::ResolveGraphPaths( data, file.parent_path() );
            auto document{ material::graph::MaterialDocument::Read( data ) };

            if ( const auto version{ data["Version"].as<core::u32>( 0 ) }; !document && version != material::graph::MaterialDocument::kFormatVersion ) {
                MKT_CORE_LOGGER_ERROR( "Material function '{}' is graph version {}; this build reads version {}. Migrate it first.",
                    file.string(), version, material::graph::MaterialDocument::kFormatVersion );
                mMaterialFunctions.erase( eastl::string{ path } );
                return nullptr;
            }

            if ( !document || !document->IsFunction() ) {
                MKT_CORE_LOGGER_ERROR( "'{}' is not a material function.", file.string() );
                mMaterialFunctions.erase( eastl::string{ path } );
                return nullptr;
            }

            entry = eastl::make_unique<MaterialFunctionEntry>( MaterialFunctionEntry{ writeTime, eastl::move( *document ) } );
            return &entry->mDocument;
        }
        catch ( const std::exception& exception ) {
            MKT_CORE_LOGGER_ERROR( "Cannot load material function '{}': {}", file.string(), exception.what() );
            mMaterialFunctions.erase( eastl::string{ path } );
            return nullptr;
        }
    }

    // The domain each material file type renders as.
    static constexpr eastl::array<eastl::pair<eastl::string_view, material::graph::MaterialDomain>, 9> kMaterialFileDomains{ {
        { "SurfaceMaterial", material::graph::MaterialDomain::eSurface },
        { "PhysicalMaterial", material::graph::MaterialDomain::eSurface },
        { "VolumeMaterial", material::graph::MaterialDomain::eVolume },
        { "TerrainMaterial", material::graph::MaterialDomain::eTerrain },
        { "SkyboxMaterial", material::graph::MaterialDomain::eSkybox },
        { "PostProcessMaterial", material::graph::MaterialDomain::ePostProcess },
        { "ParticleMaterial", material::graph::MaterialDomain::eParticle },
        { "TextMaterial", material::graph::MaterialDomain::eText },
        { "VideoMaterial", material::graph::MaterialDomain::eVideo },
    } };

    auto AssetRegistryService::LoadMaterialParent( eastl::string_view path ) -> eastl::optional<material::graph::MaterialDocument> {
        using namespace material::graph;

        // Instances that are each other's parents would recurse forever.
        thread_local eastl::vector<eastl::string> loading{};
        const eastl::string key{ path };

        if ( eastl::find( loading.begin(), loading.end(), key ) != loading.end() ) {
            MKT_CORE_LOGGER_ERROR( "Material instance parents form a cycle through '{}'.", key.c_str() );
            return eastl::nullopt;
        }

        const std::filesystem::path file{ std::filesystem::u8path( key.c_str() ) };
        std::error_code error{};
        const auto writeTime{ std::filesystem::last_write_time( file, error ) };

        if ( error ) {
            return eastl::nullopt;
        }

        MaterialGraphFile entry{};
        {
            const std::lock_guard lock{ mMaterialParentsMutex };

            if ( const auto found{ mMaterialParents.find( key ) }; found != mMaterialParents.end() && found->second.mWriteTime == writeTime ) {
                entry = found->second;
            }
        }

        if ( entry.mType.empty() ) {
            try {
                const auto root{ core::YamlParser::ParseFile( file.string() ) };
                entry = { .mWriteTime = writeTime, .mType = root["Type"].as<std::string>( "" ).c_str(), .mGraph = yaml::Clone( root["Material"]["Graph"] ) };

                // Paths inside the parent's graph are relative to the parent's file.
                ResolveGraphPaths( entry.mGraph, file.parent_path() );
            }
            catch ( const std::exception &exception ) {
                MKT_CORE_LOGGER_ERROR( "Cannot read material '{}': {}", key.c_str(), exception.what() );
                return eastl::nullopt;
            }

            const std::lock_guard lock{ mMaterialParentsMutex };
            mMaterialParents[key] = entry;
        }

        const auto domain{ eastl::find_if( kMaterialFileDomains.begin(), kMaterialFileDomains.end(), [&]( const auto &type ) {
            return type.first == entry.mType;
        } ) };

        if ( domain == kMaterialFileDomains.end() ) {
            return eastl::nullopt;
        }

        // A parent without a graph renders from its settings: an empty graph of its domain.
        if ( !entry.mGraph || !entry.mGraph.IsMap() ) {
            return MaterialDocument::CreateDefault( domain->second );
        }

        if ( entry.mGraph["Parent"] ) {
            loading.push_back( key );
            auto inherited{ LoadMaterialParent( entry.mGraph["Parent"].as<std::string>( "" ).c_str() ) };
            loading.pop_back();
            return inherited;
        }

        if ( IsLegacyGraph( entry.mGraph ) ) {
            auto conversion{ ConvertLegacyGraph( entry.mGraph ) };
            return conversion.mNativeMaterial ? MaterialDocument::CreateDefault( domain->second ) : eastl::move( conversion.mDocument );
        }

        return MaterialDocument::Read( entry.mGraph );
    }

    auto AssetRegistryService::LoadParameterCollection( eastl::string_view path ) -> const material::graph::ParameterCollection* {
        const std::filesystem::path file{ std::filesystem::u8path( std::string{ path.data(), path.size() } ) };
        std::error_code error{};
        const auto writeTime{ std::filesystem::last_write_time( file, error ) };

        if ( error ) {
            return nullptr;
        }

        const std::lock_guard lock{ mParameterCollectionsMutex };
        auto &entry{ mParameterCollections[eastl::string{ path }] };

        // A changed file gets a new entry; the old one stays alive for readers that hold it.
        if ( entry && entry->mWriteTime == writeTime ) {
            return &entry->mCollection;
        }

        try {
            auto collection{ material::graph::ParameterCollection::Read( core::YamlParser::ParseFile( file.string() ) ) };

            if ( !collection ) {
                MKT_CORE_LOGGER_ERROR( "'{}' is not a material parameter collection.", file.string() );
                return entry ? &entry->mCollection : nullptr;
            }

            mRetiredCollections.push_back( eastl::move( entry ) );
            entry = eastl::make_unique<ParameterCollectionEntry>( ParameterCollectionEntry{ writeTime, eastl::move( *collection ) } );
            return &entry->mCollection;
        }
        catch ( const std::exception& exception ) {
            MKT_CORE_LOGGER_ERROR( "Cannot load material parameter collection '{}': {}", file.string(), exception.what() );
            return entry ? &entry->mCollection : nullptr;
        }
    }

    auto AssetRegistryService::SerializeMaterial( material::MaterialHandle material ) const -> bool {
        MKT_BEGIN_PROFILER();
        return false;
    }

    auto AssetRegistryService::SerializeMaterial( material::MaterialHandle material, filesystem::Path& path ) const -> bool {
        MKT_BEGIN_PROFILER();

        if ( !material || path.IsEmpty() ) {
            return false;
        }

        try {
            material->Serialize( path );
            return true;
        } catch ( const std::exception& error ) {
            MKT_CORE_LOGGER_ERROR( "Cannot save material '{}': {}", path.GetC_Str(), error.what() );
            return false;
        }
    }

    auto AssetRegistryService::SerializeMaterial( material::MaterialHandle material, filesystem::FileHandle file ) const -> bool {
        MKT_BEGIN_PROFILER();

        if ( !file ) {
            return false;
        }

        auto path{ file->GetPath() };
        const bool saved{ SerializeMaterial( material, path ) };

        if ( saved ) {
            file->UpdateContentsFromDisk();
        }

        return saved;
    }

    auto AssetRegistryService::DeSerializeMaterial( filesystem::FileHandle file ) const -> material::MaterialHandle {
        MKT_BEGIN_PROFILER();

        if ( !file ) {
            return material::MaterialHandle::CreateEmpty();
        }

        try {
            return material::LoadMaterial( file );
        } catch ( const std::exception& error ) {
            MKT_CORE_LOGGER_ERROR( "Cannot load material '{}': {}", file->GetPath().GetC_Str(), error.what() );
            return material::MaterialHandle::CreateEmpty();
        }
    }

    auto AssetRegistryService::DeSerializeMaterial( const filesystem::Path& file ) const -> material::MaterialHandle {
        MKT_BEGIN_PROFILER();

        if ( file.IsEmpty() ) {
            return material::MaterialHandle::CreateEmpty();
        }

        try {
            return material::LoadMaterial( filesystem::FileHandle::New( file ) );
        } catch ( const std::exception& error ) {
            MKT_CORE_LOGGER_ERROR( "Cannot load material '{}': {}", file.GetC_Str(), error.what() );
            return material::MaterialHandle::CreateEmpty();
        }
    }

    auto AssetRegistryService::CreateMaterial( const particles::ParticleMaterialDescription& desc ) -> material::MaterialHandle {
        MKT_BEGIN_PROFILER();
        return core::Ref<particles::ParticleMaterial>::New( desc ).As<material::IMaterial>();
    }

    auto AssetRegistryService::CreateMaterial( const material::SurfaceMaterialDescription& desc ) -> material::MaterialHandle {
        MKT_BEGIN_PROFILER();
        material::MaterialHandle material{ core::Ref<material::SurfaceMaterial>::New( desc ) };

        if ( material.IsEmpty() ) {
            MKT_CORE_LOGGER_ERROR( "AssetRegistryService::CreateMaterial - Failed to create material" );
        }

        return material;
    }

    auto AssetRegistryService::CreateMaterial( const material::SkyboxMaterialDescription& desc ) -> material::MaterialHandle {
        MKT_BEGIN_PROFILER();
        material::MaterialHandle material{ core::Ref<material::SkyboxMaterial>::New( desc ) };

        if ( material.IsEmpty() ) {
            MKT_CORE_LOGGER_ERROR( "AssetRegistryService::CreateMaterial - Failed to create material" );
        }

        return material;
    }

    auto AssetRegistryService::CreateMaterial( const material::PostProcessMaterialDescription& desc ) -> material::MaterialHandle {
        MKT_BEGIN_PROFILER();
        material::MaterialHandle material{ core::Ref<material::PostProcessMaterial>::New( desc ) };

        if ( material.IsEmpty() ) {
            MKT_CORE_LOGGER_ERROR( "AssetRegistryService::CreateMaterial - Failed to create material" );
        }

        return material;
    }

    auto AssetRegistryService::LoadModel( const filesystem::Path& uri ) -> ModelHandle {
        MKT_BEGIN_PROFILER_NAMED();

        const ModelLoadDescription modelLoadDescription{
            .mFile = filesystem::FileService::Get()->LoadFile( uri ),
            .mExtractTextures = true,
        };

        return LoadModel( modelLoadDescription );
    }

    auto AssetRegistryService::LoadModel( const ModelLoadDescription& description ) -> ModelHandle {
        MKT_BEGIN_PROFILER_NAMED();
        const memory::AllocationScope memoryOwner{ "Assets/Models" };

        if ( description.mFile.IsEmpty() ) {
            return ModelHandle::CreateEmpty();
        }

        const filesystem::Path& path{ description.mFile->GetPath().GetAbsolute() };

        ModelHandle model{
            MeshFactory::Get()->ImportModel( ModelLoadDescription{
                .mFile = description.mFile,
                .mApi = mGpuDevice->GetGraphicsApi(),
                .mExtractTextures = description.mExtractTextures,
                .mDeferTextures = description.mDeferTextures,
                .mImportConfig = description.mImportConfig,
            } )
        };

        if ( !model.IsEmpty() ) {
            filesystem::FileWatcherService::Get()->Watch( path,
                []( const filesystem::Path& pathCallable, filesystem::FileWatchEvent event ) -> void {
                if ( event == filesystem::FileWatchEvent::eModified ) {
                    MKT_CORE_LOGGER_INFO( "Model file at [{}] has been updated", pathCallable.GetC_Str() );
                }
            } );
        }

        RecordModelMetadata( model );

        if ( model && model->WantsImpostor() ) {
            const std::lock_guard lock{ mWithoutPicturesMutex };
            mWithoutPictures.push_back( model->GetPath() );
        }

        return model;
    }

    auto AssetRegistryService::TakeModelsWithoutPictures() -> eastl::vector<filesystem::Path> {
        const std::lock_guard lock{ mWithoutPicturesMutex };
        return eastl::exchange( mWithoutPictures, {} );
    }

    auto AssetRegistryService::GetRegisteredScripts() const -> eastl::vector<AssetMetadata> {
        const std::lock_guard lock{ mMetadataMutex };
        eastl::vector<AssetMetadata> scripts;

        for ( const auto& [id, metadata]: mMetadata ) {
            if ( metadata.GetType() == AssetType::eScript ) {
                scripts.push_back( metadata );
            }
        }

        return scripts;
    }

    auto AssetRegistryService::ReloadScriptSource( const filesystem::Path& path ) -> void {
        mStreamingSystem->GetRegistry<ScriptSource>().Invalidate( filesystem::Path{ path.GetAbsolute() } );
    }

    static auto FillTexture( renderer::rhi::IGpuDevice& device, const renderer::rhi::TextureHandle& texture, const Image& image ) -> void {
        TextureUploader uploads{ device };
        uploads.Write( texture, image );

        // Passes on the compute queue may read it without naming it.
        uploads.Finish();
    }

    auto AssetRegistryService::CreateTextureResource( const TextureLoadDescription& description ) -> renderer::rhi::TextureHandle {
        const filesystem::Path path{ description.mPath.GetAbsolute() };
        const auto source{ LoadTextureImage( path, description.mKind, IsTextureCompressionEnabled() ) };

        if ( source && source->mIsPreview ) {
            RefineTexture( path, description.mKind );
        }

        const auto image{ PrepareImageForUpload( source, *mGpuDevice ) };

        if ( image.IsEmpty() ) {
            return renderer::rhi::TextureHandle::CreateEmpty();
        }

        const auto textureDescription{ DescribeTexture( *image )
            .SetUsage( renderer::rhi::TextureUsageFlagsBits::ShaderResource ) };

        renderer::rhi::TextureHandle texture{ mGpuDevice->CreateTexture( textureDescription ) };

        if ( !texture.IsEmpty() ) {
            FillTexture( *mGpuDevice, texture, *image );
            texture->SetDebugName( string::Format( "Texture: {}", path.GetC_Str() ) );

            filesystem::FileWatcherService::Get()->Watch( path,
                []( const filesystem::Path& pathCallable, filesystem::FileWatchEvent event ) -> void {
                if ( event == filesystem::FileWatchEvent::eModified ) {
                    MKT_CORE_LOGGER_INFO( "Texture file at [{}] has been updated", pathCallable.GetC_Str() );
                }
            } );
        }

        if ( texture ) {
            const auto id{ RegisterMetadata( path, AssetType::eTexture ) };
            const std::lock_guard lock{ mMetadataMutex };
            auto& metadata{ mMetadata.at( id ) };

            // Decode keeps a working copy plus the upload source. This is
            // an admission estimate; driver allocations are reported separately.
            metadata.SetMemoryUsage( { image->mBufferSpan->GetSize() * 2, texture->GetStorageSizeBytes() } );
            metadata.SetPersistent( SaveAssetMetadata( metadata ) );
        }

        return texture;
    }

    auto AssetRegistryService::CreateStreamedTexture( const TextureLoadDescription &description ) -> core::Ref<Texture> {
        const filesystem::Path path{ description.mPath.GetAbsolute() };
        auto cooked{ OpenTextureFile( path, description.mKind ) };

        if ( !cooked ) {
            // Never loaded before: this cooks a preview into the cache.
            ( void )LoadTextureImage( path, description.mKind, true );
            cooked = OpenTextureFile( path, description.mKind );
        }

        if ( !cooked || ( IsBlockCompressed( cooked->mFile.GetFormat() ) && !mGpuDevice->SupportsBCTextureCompression() ) ) {
            return {};
        }

        if ( cooked->mIsPreview ) {
            RefineTexture( path, description.mKind );
        }

        const auto &file{ cooked->mFile };
        const bool hasBlocks{ IsBlockCompressed( file.GetFormat() ) };
        eastl::vector<TextureStreamLevel> levels{};

        for ( core::u32 level{}; level < file.GetLevelCount(); ++level ) {
            const auto width{ file.GetWidth( level ) };
            const auto height{ file.GetHeight( level ) };

            levels.push_back( {
                .mSize = eastl::max( width, height ),
                .mBytes = file.GetBytes( level ),
                .mCanBeFirst = !hasBlocks || ( width % kBlockTexels == 0 && height % kBlockTexels == 0 ),
            } );
        }

        // The first level that is small enough to begin with.
        core::u32 firstLevel{};

        while ( firstLevel < levels.size() && ( levels[firstLevel].mSize > ResidencySystem::kFirstSize || !levels[firstLevel].mCanBeFirst ) ) {
            ++firstLevel;
        }

        // Small already, or no size but its own to start at.
        if ( firstLevel == 0 || firstLevel == levels.size() || !levels.front().mCanBeFirst ) {
            return {};
        }

        auto image{ file.Read( firstLevel ) };
        image->mKind = description.mKind;

        auto resource{ mGpuDevice->CreateTexture( DescribeTexture( *image )
            .SetUsage( renderer::rhi::TextureUsageFlagsBits::ShaderResource ) ) };

        if ( !resource ) {
            return {};
        }

        FillTexture( *mGpuDevice, resource, *image );
        resource->SetDebugName( string::Format( "Texture: {}", path.GetC_Str() ) );

        auto texture{ core::Ref<Texture>::New( eastl::move( resource ), AssetRef<Texture>{ path }, description.mKind ) };
        texture->SetStream( { file.GetWidth(), file.GetHeight() }, eastl::move( levels ), firstLevel );

        return texture;
    }

    auto AssetRegistryService::LoadTexture( const filesystem::Path& uri, renderer::rhi::TextureDimension dimension ) -> renderer::rhi::TextureHandle {
        MKT_BEGIN_PROFILER();
        auto desc{ TextureLoadDescription{}
            .SetPath( uri )
            .SetDimensions( dimension ) };

        return LoadTexture( desc );
    }

    auto AssetRegistryService::LoadTexture( const TextureLoadDescription& description ) -> renderer::rhi::TextureHandle {
        MKT_BEGIN_PROFILER_NAMED();
        const memory::AllocationScope memoryOwner{ "Assets/Textures" };

        if ( description.mPath.IsEmpty() ) {
            return renderer::rhi::TextureHandle::CreateEmpty();
        }

        const filesystem::Path& path{ description.mPath.GetAbsolute() };

        if ( description.mDimension == renderer::rhi::TextureDimension::eTexture2D ) {
            RegisterMetadata( path, AssetType::eTexture );
            return CreateTextureResource( description );
        }

        return renderer::rhi::TextureHandle::CreateEmpty();
    }

    auto AssetRegistryService::LoadAudio( const asset::AudioLoadDescription& description ) -> audio::AudioHandle {
        MKT_BEGIN_PROFILER_NAMED();

        if ( description.mFile.IsEmpty() ) {
            return audio::AudioHandle::CreateEmpty();
        }

        const filesystem::Path& path{ description.mFile->GetPath().GetAbsolute() };

        RegisterMetadata( path, AssetType::eAudio );

        audio::AudioHandle audio{ mAudioDevice->LoadAudio( description.mFile, description.mVolume ) };

        if ( !audio.IsEmpty() ) {
            filesystem::FileWatcherService::Get()->Watch( path,
                []( const filesystem::Path& pathCallable, filesystem::FileWatchEvent event ) -> void {
                if ( event == filesystem::FileWatchEvent::eModified ) {
                    MKT_CORE_LOGGER_INFO( "Audio file at [{}] has been updated", pathCallable.GetC_Str() );
                }
            } );
        }

        return audio;
    }

    auto AssetRegistryService::LoadFont( const filesystem::Path& uri ) -> renderer::FontHandle {
        MKT_BEGIN_PROFILER_NAMED();

        const asset::FontLoadDescription fontLoadDescription{
            .mFile = filesystem::FileService::Get()->LoadFile( uri ),
            .mSize = 24.0f
        };

        return LoadFont( fontLoadDescription );
    }

    auto AssetRegistryService::LoadFont( const asset::FontLoadDescription& description ) -> renderer::FontHandle {
        MKT_BEGIN_PROFILER_NAMED();

        if ( description.mFile.IsEmpty() ) {
            return renderer::FontHandle::CreateEmpty();
        }

        const filesystem::Path path{ description.mFile->GetPath().GetAbsolute() };

        RegisterMetadata( path, AssetType::eFont );

        const auto fontFile{ description.mFile };
        auto fontDesc{ asset::FontLoadDescription{}
            .SetFile( fontFile )
            .SetSize( description.mSize ) };
        fontDesc.mColorFont = description.mColorFont;

        renderer::FontHandle fontHandle{ mFontFactory->LoadFont( fontDesc ) };

        if ( !fontHandle.IsEmpty() ) {
            filesystem::FileWatcherService::Get()->Watch( path,
                []( const filesystem::Path& pathCallable, filesystem::FileWatchEvent event ) -> void {
                if ( event == filesystem::FileWatchEvent::eModified ) {
                    MKT_CORE_LOGGER_INFO( "Font file at [{}] has been updated", pathCallable.GetC_Str() );
                }
            } );
        }

        return fontHandle;
    }

    auto AssetRegistryService::LoadMaterial( const filesystem::Path& uri ) -> material::MaterialHandle {
        MKT_BEGIN_PROFILER();
        const auto path{ uri.GetAbsolute() };
        RegisterMetadata( path, AssetType::eMaterial );
        return DeSerializeMaterial( path );
    }

    auto AssetRegistryService::LoadParticleEffect( const particles::ParticleEffectLoadDescription& description ) -> core::Ref<particles::ParticleEffect> {
        MKT_BEGIN_PROFILER();

        const filesystem::File file{ description.mPath };
        const auto root{ core::YamlParser::Parse( file.GetContentsString() ) };

        if ( !root.IsMap() ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid particle effect asset." );
        }

        if ( const auto effect{ root["ParticleEffect"] } ) {
            return particles::ParticleEffect::Deserialize( effect, description.mPath );
        }

        MKT_THROW_RUNTIME_ERROR( "Missing particle effect data." );
    }

    auto AssetRegistryService::LoadDummyAssets() -> void {
        MKT_BEGIN_PROFILER();

        // Load the checkerboard
        mFallbackTexture = LoadNow<Texture>( kDummyTexturePath, renderer::rhi::TextureDimension::eTexture2D ).GetResource();
    }

    auto AssetRegistryService::LoadScript( const ScriptLoadDescription& description ) -> core::Ref<ScriptSource> {
        const auto& path{ description.mPath };
        const auto extension{ path.GetNormalizedExtension() };

        if ( extension != "lua" && extension != "luau" && extension != "cs" && extension != "cpp" ) {
            MKT_THROW_RUNTIME_ERROR( "Script source assets must be .lua, .luau, .cs or .cpp files." );
        }

        auto source{ core::Ref<ScriptSource>::New( path ) };
        const auto id{ RegisterMetadata( path, AssetType::eScript ) };
        const std::lock_guard lock{ mMetadataMutex };
        mMetadata.at( id ).SetMemoryUsage( source->GetResidentMemoryUsage() );
        return source;
    }

    auto AssetRegistryService::GetMetadata( AssetID id ) const -> const AssetMetadata* {
        thread_local eastl::optional<AssetMetadata> snapshot{};
        snapshot = FindMetadata( id );

        return snapshot ? MKT_ADDRESSOF( *snapshot ) : nullptr;
    }

    auto AssetRegistryService::ImportAsset( const ModelLoadDescription &description ) -> core::Ref<Model> {
        const memory::AllocationScope memoryOwner{ "Assets/Models" };

        return LoadModel( description );
    }

    auto AssetRegistryService::ImportAsset( const ScriptLoadDescription &description ) -> core::Ref<ScriptSource> {
        const memory::AllocationScope memoryOwner{ "Assets/Scripts" };

        return LoadScript( description );
    }

    auto AssetRegistryService::ImportAsset( const TextureLoadDescription &description ) -> core::Ref<Texture> {
        const memory::AllocationScope memoryOwner{ "Assets/Textures" };

        if ( description.mIsStreamed && CanStreamTextures() ) {
            if ( auto texture{ CreateStreamedTexture( description ) } ) {
                return texture;
            }
        }

        auto resource{ LoadTexture( description ) };
        return resource ? core::Ref<Texture>::New( eastl::move( resource ), AssetRef<Texture>{ DescriptionPath( description ) }, description.mKind ) : core::Ref<Texture>{};
    }

    auto AssetRegistryService::ImportAsset( const AudioLoadDescription &description ) -> core::Ref<AudioClip> {
        const memory::AllocationScope memoryOwner{ "Assets/Audio" };

        auto resource{ LoadAudio( description ) };
        return resource ? core::Ref<AudioClip>::New( eastl::move( resource ) ) : core::Ref<AudioClip>{};
    }

    auto AssetRegistryService::ImportAsset( const VideoLoadDescription &description ) -> core::Ref<VideoClip> {
        const memory::AllocationScope memoryOwner{ "Assets/Video" };

        return core::Ref<VideoClip>::New( description );
    }

    auto AssetRegistryService::ImportAsset( const FontLoadDescription &description ) -> core::Ref<Font> {
        const memory::AllocationScope memoryOwner{ "Assets/Fonts" };

        auto resource{ LoadFont( description ) };
        return resource ? core::Ref<Font>::New( eastl::move( resource ) ) : core::Ref<Font>{};
    }

    auto AssetRegistryService::ImportAsset( const MaterialLoadDescription &description ) -> core::Ref<Material> {
        const memory::AllocationScope memoryOwner{ "Assets/Materials" };

        auto resource{ LoadMaterial( description.mPath ) };
        return resource ? core::Ref<Material>::New( eastl::move( resource ) ) : core::Ref<Material>{};
    }

    // Animations come from their own .mktanim file, or from a clip inside a model.
    auto AssetRegistryService::ImportAsset( const AnimationLoadDescription &description ) -> core::Ref<Animation> {
        const memory::AllocationScope memoryOwner{ "Assets/Animations" };

        if ( description.mPath.GetNormalizedExtension() == "mktanim" ) {
            return core::Ref<Animation>::New( description );
        }

        auto model{ LoadNow<Model>( description.mPath ).Get() };
        return core::Ref<Animation>::New( eastl::move( model ), description );
    }

    auto AssetRegistryService::ImportAsset( const SkeletonLoadDescription &description ) -> core::Ref<Skeleton> {
        const memory::AllocationScope memoryOwner{ "Assets/Animations" };

        auto model{ LoadNow<Model>( description.mPath ).Get() };
        return core::Ref<Skeleton>::New( eastl::move( model ), description );
    }

    auto AssetRegistryService::ImportAsset( const particles::ParticleEffectLoadDescription &description ) -> core::Ref<particles::ParticleEffect> {
        const memory::AllocationScope memoryOwner{ "Assets/Particles" };

        return LoadParticleEffect( description );
    }

    auto AssetRegistryService::ImportAsset( const SkyboxLoadDescription &description ) -> core::Ref<Skybox> {
        const memory::AllocationScope memoryOwner{ "Assets/Materials" };

        auto material{ LoadMaterial( description.mPath ) };

        if ( !material || !dynamic_cast<const material::SkyboxMaterial *>( material.GetPtr() ) ) {
            MKT_THROW_RUNTIME_ERROR( "Skybox assets require a skybox material." );
        }

        return core::Ref<Skybox>::New( material.template As<material::SkyboxMaterial>() );
    }

    auto AssetRegistryService::ImportAsset( const SpriteLoadDescription &description ) -> core::Ref<Sprite> {
        const memory::AllocationScope memoryOwner{ "Assets/Textures" };

        return core::Ref<Sprite>::New( LoadNow<Texture>( description.mPath ).Get() );
    }
}// namespace mikoto::asset
