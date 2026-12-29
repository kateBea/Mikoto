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

#ifndef MIKOTO_ASSETS_ASSET_REGISTRY_SERVICE_HH
#define MIKOTO_ASSETS_ASSET_REGISTRY_SERVICE_HH

#include <filesystem>
#include <mutex>
#include <type_traits>

#include <ankerl/unordered_dense.h>

#include <EASTL/utility.h>
#include <EASTL/tuple.h>
#include <EASTL/atomic.h>
#include <EASTL/vector.h>
#include <EASTL/string.h>
#include <EASTL/optional.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/type_traits.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Service.hh>
#include <Core/Profiler.hh>
#include <Core/Resource.hh>
#include <Core/Exception.hh>
#include <Core/Singleton.hh>

#include <Logging/Assert.hh>
#include <Logging/Logger.hh>

#include <Threading/TaskService.hh>

#include <Filesystem/FileSystem.hh>

#include <Assets/Asset.hh>
#include <Assets/AssetModel.hh>
#include <Assets/MeshFactory.hh>
#include <Assets/FontFactory.hh>
#include <Assets/AssetTexture.hh>
#include <Assets/TextureRefiner.hh>
#include <Particles/ParticleEffect.hh>
#include <Assets/AssetStreamingSystem.hh>
#include <Assets/ResidencySystem.hh>

#include <Material/Graph/MaterialDocument.hh>
#include <Material/Graph/MaterialParameterCollection.hh>
#include <Material/SkyboxMaterial.hh>
#include <Material/SurfaceMaterial.hh>
#include <Particles/ParticleMaterial.hh>
#include <Material/PostProcessMaterial.hh>

#include <Audio/AudioClip.hh>
#include <Audio/AudioDevice.hh>

#include <Renderer/Text/Font.hh>
#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/Texture.hh>
#include <Renderer/Rhi/GpuDevice.hh>

namespace mikoto::asset {

    /** Settings of the asset registry. */
    struct AssetRegistryServiceDescription {
        filesystem::Path mShadersPath{};
        bool mCompressTextures{ false };

        /** Zero uses the hardware-derived shared model/texture import budget. */
        core::u32 mTextureCompressionWorkerCount{};
    };

    /**
     * This service will ultimately be scoped, we cannot tie this to the application
     * Every project will load its own, when we load a new project we load its asset service
     * and free everything from before
     */
    class AssetRegistryService final : public core::ServiceBase, public core::Singleton<AssetRegistryService> {
    public:
        explicit AssetRegistryService( const AssetRegistryServiceDescription& options );

        auto Shutdown() -> void override;
        auto Initialize() -> void override;

        /**
         * The one way to load: Load streams in the background, LoadNow imports on the calling
         * thread for the few callers that need the result at once, and Create registers an
         * asset that was generated rather than imported. The first load of a path defines its
         * cached import settings. Backend resources come from the handle (GetResource).
         */
        template<AssetClass T, typename... Args>
        auto Load( AssetRef<T> reference, Args&&... args ) -> AssetHandle<T> {
            auto description{ [&] {
                // Arguments are either a whole description or settings that follow the path.
                if constexpr ( requires { MakeDescription<T>( eastl::forward<Args>( args )... ); } ) {
                    return MakeDescription<T>( eastl::forward<Args>( args )... );
                } else {
                    return MakeDescription<T>( reference.GetPath(), eastl::forward<Args>( args )... );
                }
            }() };

            SetDescriptionPath( description, reference.GetPath() );

            return Load<T>( eastl::move( description ) );
        }

        template<AssetClass T>
        auto Load( typename T::Description description ) -> AssetHandle<T> {
            const auto path{ DescriptionPath( description ) };
            if ( path.IsEmpty() ) {
                return {};
            }

            const auto id{ RegisterMetadata( path, T::kType ) };
            const auto metadata{ FindMetadata( id ) };
            const auto reservation{ metadata ? metadata->GetMemoryUsage() : AssetMemoryUsage{} };
            const auto priority{ description.mPriority };
            const auto variant{ GetVariant( description ) };

            auto handle{ mStreamingSystem->GetRegistry<T>().Request( path,
                [this, description = eastl::move( description )]() mutable { 
                    return Import<T>( description ); 
                },
                [this, id, priority, reservation]( auto job ) {
                    mStreamingSystem->Enqueue( eastl::move( job ), priority, id, reservation );
                }, variant ) };

            mStreamingSystem->Promote( id, priority );
            return handle;
        }

        /** Starts waiting loads and evicts what hasn't been used. Called once per frame. */
        auto UpdateStreaming() -> void;
        auto SetCompressTextures( bool enabled ) -> void;
        auto SetResidencySettings( const ResidencySettings &settings ) -> void;

        /** Compresses a texture better in the background, for the next time it is loaded. */
        auto RefineTexture( const filesystem::Path &source, TextureKind kind ) -> void;

        /** Reads the file again the next time someone asks for the model. */
        auto ReloadModel( const AssetRef<Model>& reference ) -> void;

        /** Reads the file again the next time someone asks for the texture. */
        auto ReloadTexture( const filesystem::Path& path ) -> void;

        /** Reads the file again the next time someone asks for the script. */
        auto ReloadScriptSource( const filesystem::Path& path ) -> void;

        /** Writes an asset to its file and drops cached copies, so later loads read the new file.
         * Holders see their handle unload and load again.
         * @return What the asset's own Save returns ( a success flag, or nothing ).
         */
        template<typename T>
        auto Save( const T &asset, const filesystem::Path &path ) -> decltype( asset.Save( path ) ) {
            if constexpr ( std::is_void_v<decltype( asset.Save( path ) )> ) {
                asset.Save( path );
                mStreamingSystem->GetRegistry<T>().Invalidate( path );
            } else {
                const auto result{ asset.Save( path ) };
                mStreamingSystem->GetRegistry<T>().Invalidate( path );
                return result;
            }
        }

        template<typename T>
        MKT_NODISCARD auto TryGet( const AssetHandle<T>& handle ) const -> const T* {
            return handle.GetIfReady().GetPtr();
        }

        template<typename T>
        MKT_NODISCARD auto GetState( const AssetHandle<T>& handle ) const -> AssetState {
            return handle.GetState();
        }

        template<typename T>
        MKT_NODISCARD auto GetProgress( const AssetHandle<T>& handle ) const -> core::f32 {
            return handle.GetProgress();
        }

        template<typename T>
        MKT_NODISCARD auto IsLoaded( AssetRef<T> reference ) const -> bool {
            return mStreamingSystem->GetRegistry<T>().GetLoadState( reference.GetPath() ) == AssetState::eReady;
        }

        MKT_NODISCARD auto GetMetadata( AssetID id ) const -> const AssetMetadata *;
        MKT_NODISCARD auto FindMetadata( AssetID id ) const -> eastl::optional<AssetMetadata>;

        MKT_NODISCARD auto GetRegisteredScripts() const -> eastl::vector<AssetMetadata>;

        MKT_NODISCARD auto GetLoadingProgress() const -> AssetLoadingProgress;
        MKT_NODISCARD auto GetStreamingStatistics() const -> AssetStreamingStatistics;
        MKT_NODISCARD auto GetResidencySettings() const -> ResidencySettings;
        MKT_NODISCARD auto GetResidencyStatistics() const -> ResidencyStatistics;

        /**
         * Asks for a texture at a size and says whether there is anything left to wait for, for pictures
         * taken once: thumbnails, impostors. True as well when loading it failed.
         */
        MKT_NODISCARD auto IsTextureSettled( const AssetHandle<Texture> &texture, core::u32 size ) -> bool;

        MKT_NODISCARD auto IsTextureCompressionEnabled() const -> bool;

        /** The models loaded since the last call that want pictures and have none ( Model::WantsImpostor ). */
        MKT_NODISCARD auto TakeModelsWithoutPictures() -> eastl::vector<filesystem::Path>;

        /** Whether TextureLoadDescription::mIsStreamed does anything: it takes cooked files, Vulkan or D3D12. */
        MKT_NODISCARD auto CanStreamTextures() const -> bool;

        MKT_NODISCARD auto GetDummyTexture() -> renderer::rhi::TextureHandle;

        /** Loads on the calling thread and returns the result. */
        template<AssetClass T, typename... Args>
        MKT_NODISCARD auto LoadNow( Args&&... args ) -> AssetHandle<T> {
            auto description{ MakeDescription<T>( eastl::forward<Args>( args )... ) };
            const auto path{ DescriptionPath( description ) };

            if ( path.IsEmpty() ) {
                return {};
            }

            RegisterMetadata( path, T::kType );

            return mStreamingSystem->GetRegistry<T>().LoadHandle( path, [this, &description] {
                return Import<T>( description );
            }, GetVariant( description ) );
        }

        template<AssetClass T>
        MKT_NODISCARD auto Create( AssetRef<T> reference, core::Ref<T> asset ) -> AssetHandle<T> {
            if ( reference.GetPath().IsEmpty() || !asset ) {
                return {};
            }

            RegisterMetadata( reference.GetPath(), T::kType );
            const auto variant{ GetVariant( *asset ) };

            return mStreamingSystem->GetRegistry<T>().LoadHandle( reference.GetPath(), [&asset] {
                return asset;
            }, variant );
        }

        /** A material function ( .mfunc ) for Function Call nodes, reloaded when its file changes.
         * @return Null when the file is missing or is not a material function.
         */
        MKT_NODISCARD auto LoadMaterialFunction( eastl::string_view path ) -> const material::graph::MaterialDocument*;

        /** The graph document of the material file at @p path, for material instances. It reads
         * only the graph, follows the parent's own parent, and rejects cycles.
         * @return Nullopt when the file is missing, is not a material, or closes a cycle.
         */
        MKT_NODISCARD auto LoadMaterialParent( eastl::string_view path ) -> eastl::optional<material::graph::MaterialDocument>;

        /** A material parameter collection ( .mpc ), reloaded when its file changes.
         * @return Null when the file is missing or is not a collection.
         */
        MKT_NODISCARD auto LoadParameterCollection( eastl::string_view path ) -> const material::graph::ParameterCollection*;

        MKT_NODISCARD auto SerializeMaterial( material::MaterialHandle material ) const -> bool;
        MKT_NODISCARD auto SerializeMaterial( material::MaterialHandle material, filesystem::Path& path ) const -> bool;
        MKT_NODISCARD auto SerializeMaterial( material::MaterialHandle material, filesystem::FileHandle file ) const -> bool;

        MKT_NODISCARD auto DeSerializeMaterial( filesystem::FileHandle file ) const -> material::MaterialHandle;
        MKT_NODISCARD auto DeSerializeMaterial( const filesystem::Path& file ) const -> material::MaterialHandle;

        MKT_NODISCARD auto CreateMaterial( const material::SkyboxMaterialDescription& desc) -> material::MaterialHandle;
        MKT_NODISCARD auto CreateMaterial( const material::SurfaceMaterialDescription& spec) -> material::MaterialHandle;
        MKT_NODISCARD auto CreateMaterial( const particles::ParticleMaterialDescription& desc ) -> material::MaterialHandle;
        MKT_NODISCARD auto CreateMaterial( const material::PostProcessMaterialDescription& desc) -> material::MaterialHandle;

        MKT_NODISCARD auto SaveAssetMetadata( const AssetMetadata& metadata ) -> bool;
        MKT_NODISCARD auto LoadAssetMetadata( const filesystem::Path& path, AssetType type ) -> AssetMetadata;

    private:
        // [Internal types]

        // Resource compilers
        struct MaterialFunctionEntry {
            std::filesystem::file_time_type mWriteTime{};
            material::graph::MaterialDocument mDocument{};
        };

        // Material graphs by file, reread when the file changes ( instance parents ).
        struct MaterialGraphFile {
            std::filesystem::file_time_type mWriteTime{};
            eastl::string mType{};
            yaml::Node mGraph{};
        };

        struct ParameterCollectionEntry {
            std::filesystem::file_time_type mWriteTime{};
            material::graph::ParameterCollection mCollection{};
        };

    private:
        // [Internal usage]
        auto LoadDummyAssets() -> void;
        auto RecordModelMetadata( const ModelHandle& model ) -> void;

        // A load by path starts from the asset's kDefaultDescription when it has one.
        template<AssetClass T>
        MKT_NODISCARD auto MakeDescription( const filesystem::Path &path ) -> typename T::Description {
            typename T::Description description{};

            if constexpr ( requires { T::kDefaultDescription; } ) {
                description = T::kDefaultDescription;
            }

            SetDescriptionPath( description, path );
            return description;
        }

        template<AssetClass T>
        MKT_NODISCARD auto MakeDescription( const filesystem::Path &path, renderer::rhi::TextureDimension dimension ) -> typename T::Description {
            auto description{ MakeDescription<T>( path ) };
            description.mDimension = dimension;
            return description;
        }

        template<AssetClass T>
        MKT_NODISCARD auto MakeDescription( const filesystem::Path &path, TextureKind kind ) -> typename T::Description {
            auto description{ MakeDescription<T>( path ) };
            description.mKind = kind;
            return description;
        }

        // Which of a file's variants a description or an asset is; most types have one.
        template<typename Value>
        MKT_NODISCARD static auto GetVariant( const Value &value ) -> core::u32 {
            if constexpr ( requires { value.GetVariant(); } ) {
                return value.GetVariant();
            }

            return 0;
        }

        template<AssetClass T>
        MKT_NODISCARD auto Import( const typename T::Description &source ) -> core::Ref<T> {
            // What names a missing file goes on without it.
            if ( const auto path{ DescriptionPath( source ) }; !path.Exists() ) {
                MKT_CORE_LOGGER_ERROR( "'{}' is missing.", path.GetC_Str() );
                return {};
            }

            auto description{ source };

            if constexpr ( requires { description.mFile; } ) {
                if ( !description.mFile && !description.mPath.IsEmpty() ) {
                    description.mFile = filesystem::FileHandle::New( description.mPath );
                }
            }

            return ImportAsset( description );
        }

        // One importer per asset class, chosen by its description's type.
        MKT_NODISCARD auto ImportAsset( const ModelLoadDescription &description ) -> core::Ref<Model>;
        MKT_NODISCARD auto ImportAsset( const ScriptLoadDescription &description ) -> core::Ref<ScriptSource>;
        MKT_NODISCARD auto ImportAsset( const TextureLoadDescription &description ) -> core::Ref<Texture>;
        MKT_NODISCARD auto ImportAsset( const AudioLoadDescription &description ) -> core::Ref<AudioClip>;
        MKT_NODISCARD auto ImportAsset( const VideoLoadDescription &description ) -> core::Ref<VideoClip>;
        MKT_NODISCARD auto ImportAsset( const FontLoadDescription &description ) -> core::Ref<Font>;
        MKT_NODISCARD auto ImportAsset( const MaterialLoadDescription &description ) -> core::Ref<Material>;
        MKT_NODISCARD auto ImportAsset( const AnimationLoadDescription &description ) -> core::Ref<Animation>;
        MKT_NODISCARD auto ImportAsset( const SkeletonLoadDescription &description ) -> core::Ref<Skeleton>;
        MKT_NODISCARD auto ImportAsset( const particles::ParticleEffectLoadDescription &description ) -> core::Ref<particles::ParticleEffect>;
        MKT_NODISCARD auto ImportAsset( const SkyboxLoadDescription &description ) -> core::Ref<Skybox>;
        MKT_NODISCARD auto ImportAsset( const SpriteLoadDescription &description ) -> core::Ref<Sprite>;

        MKT_NODISCARD auto LoadModel( const filesystem::Path &uri ) -> ModelHandle;
        MKT_NODISCARD auto LoadModel( const ModelLoadDescription &description ) -> ModelHandle;
        MKT_NODISCARD auto LoadScript( const ScriptLoadDescription &description ) -> core::Ref<ScriptSource>;

        MKT_NODISCARD auto LoadTexture( const TextureLoadDescription &description ) -> renderer::rhi::TextureHandle;
        MKT_NODISCARD auto LoadTexture( const filesystem::Path &uri, renderer::rhi::TextureDimension dimension ) -> renderer::rhi::TextureHandle;

        MKT_NODISCARD auto LoadAudio( const asset::AudioLoadDescription &description ) -> audio::AudioHandle;

        MKT_NODISCARD auto LoadFont( const filesystem::Path &uri ) -> renderer::FontHandle;
        MKT_NODISCARD auto LoadFont( const asset::FontLoadDescription &description ) -> renderer::FontHandle;

        MKT_NODISCARD auto LoadMaterial( const filesystem::Path &uri ) -> material::MaterialHandle;
        MKT_NODISCARD auto RegisterMetadata( const filesystem::Path &path, AssetType type ) -> AssetID;
        MKT_NODISCARD auto CreateTextureResource( const TextureLoadDescription& description ) -> renderer::rhi::TextureHandle;

        /** A texture that starts small; empty when its file has nothing to stream. */
        MKT_NODISCARD auto CreateStreamedTexture( const TextureLoadDescription& description ) -> core::Ref<Texture>;
        MKT_NODISCARD auto LoadParticleEffect( const particles::ParticleEffectLoadDescription& description ) -> core::Ref<particles::ParticleEffect>;

        template<typename Description>
        MKT_NODISCARD static auto DescriptionPath( const Description &description ) -> filesystem::Path {
            if ( !description.mPath.IsEmpty() ) {
                return description.mPath;
            }

            // We check if description supports getting its mFile
            if constexpr ( requires { description.mFile; } ) {
                return description.mFile ? description.mFile->GetPath() : filesystem::Path{};
            }

            return {};
        }

        template<typename Description>
        static auto SetDescriptionPath( Description& description, const filesystem::Path& path ) -> void {
            const auto existing{ DescriptionPath( description ) };
            if ( !existing.IsEmpty() && GetHashedAssetID( existing ) != GetHashedAssetID( path ) ) {
                MKT_THROW_RUNTIME_ERROR( "Load description and asset reference name different sources." );
            }

            description.mPath = path;
        }

        template<AssetClass T>
        MKT_NODISCARD static auto MakeDescription( const typename T::Description &description ) -> typename T::Description {
            return description;
        }

    private:
        static inline const filesystem::Path kDefaultAssetsPath{ "Assets/Materials" };
        static inline const filesystem::Path kMaterialsDefaultPath{ "Assets/Materials" };

        static inline const filesystem::Path kDummyTexturePath{ "Resources/Textures/texture.png" };

        // Devices
        audio::AudioDevice* mAudioDevice{ nullptr };
        renderer::rhi::IGpuDevice* mGpuDevice{ nullptr };

        // Asset factories
        eastl::unique_ptr<MeshFactory> mMeshFactory{};
        eastl::unique_ptr<FontFactory> mFontFactory{};
        eastl::unique_ptr<AssetStreamingSystem> mStreamingSystem{};
        eastl::unique_ptr<ResidencySystem> mResidencySystem{};
        TextureRefiner mTextureRefiner{};

        // Entries stay allocated while cached, so returned pointers outlive later lookups.
        std::mutex mParameterCollectionsMutex{};
        ankerl::unordered_dense::map<eastl::string, eastl::unique_ptr<ParameterCollectionEntry>> mParameterCollections{};
        eastl::vector<eastl::unique_ptr<ParameterCollectionEntry>> mRetiredCollections{};

        std::mutex mMaterialParentsMutex{};
        ankerl::unordered_dense::map<eastl::string, MaterialGraphFile> mMaterialParents{};

        std::mutex mMaterialFunctionsMutex{};
        ankerl::unordered_dense::map<eastl::string, eastl::unique_ptr<MaterialFunctionEntry>> mMaterialFunctions{};

        // Place holder texture
        renderer::rhi::TextureHandle mFallbackTexture{};

        std::mutex mWithoutPicturesMutex{};
        eastl::vector<filesystem::Path> mWithoutPictures{};

        // Asset metadata
        mutable std::mutex mMetadataMutex{};
        eastl::unordered_map<AssetID, AssetMetadata> mMetadata{};
        eastl::unordered_map<eastl::string, AssetID> mMetadataPaths{};

        core::u32 mTextureCompressionWorkerCount{};
        eastl::atomic<bool> mIsTextureCompressionEnabled{ false };
    };

}// namespace mikoto

#endif// MIKOTO_ASSETS_ASSET_REGISTRY_SERVICE_HH
