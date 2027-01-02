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

#include <chrono>
#include <exception>

#include <EASTL/memory.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/TimeService.hh>
#include <Core/Types.hh>

#include <Graphics/Core/RenderContext.hh>
#include <Graphics/Core/RenderSystem.hh>
#include <Graphics/Core/WorldRenderState.hh>
#include <Graphics/Forward/ForwardRenderer.hh>
#include <Graphics/Modules/Lighting/ProbeVolumes.hh>
#include <Graphics/Modules/PostProcessing/PostProcessModule.hh>

#include <Logging/Logger.hh>

#include <Material/PostProcessMaterial.hh>
#include <Material/SkyboxMaterial.hh>
#include <Material/SurfaceMaterial.hh>

#include <Memory/HeapAllocator.hh>

#include <Rhi/GpuDevice.hh>

#include <Scene/Camera.hh>
#include <Scene/Component.hh>
#include <Scene/SceneCamera.hh>
#include <Scene/World.hh>

namespace mikoto::graphics {

    // =================================================
    // The modules of a view
    // =================================================

    auto GetDenoiserInputSize( const RenderGraphKey &key ) -> core::uint2 {
        return key.mHalfResolutionIndirect ? GetIndirectDimensions( key.mTraceDimensions, true ) : key.mTraceDimensions;
    }

    WorldViewState::WorldViewState( const RenderGraphKey &key )
        : mKey{ key },
          mTargetResolution{ key.mResolution },
          mTraceDimensions{ key.mTraceDimensions } {
        if ( key.mPathTracing ) {
            mPathTracing = eastl::make_unique<PathTracingModule>( mTraceDimensions );
        }
        else if ( key.mTracesRays ) {
            mRayTracingPass = eastl::make_unique<RayTracingModule>( mTargetResolution );
        }

        // Who draws with whom. Modules of one view live as long as each other.
        mImpostorModule.SetGeometryManager( mGeometryManagement );
        mCloudsModule.SetGeometryManager( mGeometryManagement );
        mMousePickingModule.SetGeometryManager( mGeometryManagement );

        for ( auto *mask: { &mMousePickingModule.GetMaskPass(), &mSceneOutlines.GetMaskPass(), &mHighlights.GetMaskPass() } ) {
            mask->SetGeometryManager( mGeometryManagement );
            mask->SetDrawers( { &mTerrainModule, &mWaterSimulation, &mHairModule } );
        }

        if ( auto *rays{ GetRays() } ) {
            rays->SetGeometryManager( mGeometryManagement );
            rays->SetTerrain( &mTerrainModule );
            rays->SetWater( &mWaterSimulation );
            rays->SetGrass( &mGrassModule );
            rays->SetHair( &mHairModule );
        }
    }

    auto WorldViewState::GetRays() const -> RayTracingModule * {
        return mPathTracing ? MKT_ADDRESSOF( mPathTracing->GetRayTracingModule() ) : mRayTracingPass.get();
    }

    WorldViewState::~WorldViewState() = default;

    // =================================================
    // What a scene needs
    // =================================================

    auto SceneRequirementScanner::Clear() -> void {
        // Release cache-owned material and scene-geometry references when the renderer
        // switches scenes or shuts down.
        mBindings.clear();
        mMaterials.clear();
        mCache.reset();
        mScene = nullptr;
        mChangesRevision = 0;
    }

    auto SceneRequirementScanner::ScanMaterials( const scene::World *scene ) -> MaterialRequirements {
        const auto cache{ scene ? scene->GetGeometryCache() : nullptr };

        if ( mScene != scene || mCache != cache ) {
            Clear();
            mScene = scene;
            mCache = cache;
        }

        if ( !scene ) {
            return {};
        }

        const auto &changes{ scene->GetGeometryChanges() };
        bool isReset{};
        const auto pending{ changes->GetChangesSince( mChangesRevision, isReset ) };

        const auto unbind{ [this]( MaterialRequirementBinding &binding ) {
            if ( binding.mSource ) {
                --mMaterials.at( binding.mSource ).mBindings;
            }

            binding = {};
        } };

        // Full entity handles tell a recycled index apart. Owning one handle per unique
        // source also prevents pointer-identity reuse.
        const auto bind{ [&]( const entt::entity entity, const scene::MaterialComponent *component ) {
            const auto index{ entt::to_entity( entity ) };

            if ( index >= mBindings.size() ) {
                mBindings.resize( core::usize{ index } + 1 );
            }

            auto &binding{ mBindings[index] };

            if ( !component ) {
                if ( binding.mEntity == entity ) {
                    unbind( binding );
                }

                return;
            }

            const auto &source{ component->GetMaterialReference() };

            if ( binding.mEntity == entity && binding.mSource == source.GetPtr() ) {
                return;
            }

            unbind( binding );
            binding.mEntity = entity;
            binding.mSource = source.GetPtr();

            if ( source ) {
                auto [entry, inserted]{ mMaterials.try_emplace( source.GetPtr() ) };

                if ( inserted ) {
                    entry->second.mSource = source;
                }

                ++entry->second.mBindings;
            }
        } };

        const auto &registry{ scene->GetRegistry() };

        if ( isReset ) {
            for ( auto &binding: mBindings ) {
                unbind( binding );
            }

            for ( const auto [entity, component]: registry.view<scene::MaterialComponent>().each() ) {
                bind( entity, &component );
            }
        }
        else {
            // A moved object cannot change which materials need the allocation. Edits of the
            // materials themselves show in their revisions below.
            for ( const auto &change: pending ) {
                if ( change.mMembership ) {
                    bind( change.mEntity, registry.valid( change.mEntity ) ? registry.try_get<scene::MaterialComponent>( change.mEntity ) : nullptr );
                }
            }
        }

        mChangesRevision = changes->GetRevision();

        MaterialRequirements requirements{};

        for ( auto entry{ mMaterials.begin() }; entry != mMaterials.end(); ) {
            auto &requirement{ entry->second };

            if ( requirement.mBindings == 0 ) {
                entry = mMaterials.erase( entry );
                continue;
            }

            const auto *surface{ dynamic_cast<const material::SurfaceMaterial *>( requirement.mSource.GetPtr() ) };

            if ( surface && !surface->IsRevision( requirement.mRevision ) ) {
                requirement.mRevision = surface->GetRevision();
                // As UsesScreenSubsurface in base/Material_Helpers.slang.
                requirement.mNeedsSubsurface = ( surface->GetFeatures() & material::kOpenPbrFeatureSubsurface ) != 0 &&
                                              ( surface->GetFeatures() & material::kOpenPbrFeatureThinWalled ) == 0 &&
                                              surface->GetModel() == material::SurfaceModel::eOpenPbr && !surface->IsTransparent();
                requirement.mNeedsBehindHair = surface->GetModel() == material::SurfaceModel::eAnime && surface->GetAnime().mShowsThroughHair;
                requirement.mPathFeatures = RayTracingModule::GetMaterialFeatures( PackMaterialInfo( *surface ) ) |
                    ( surface->GetGraph()->GetProgram().mHeader.mOptions.w != 0 ? kPathFeatureMaterialGraph : 0u );
            }

            requirements.mSubsurface |= requirement.mNeedsSubsurface;
            requirements.mBehindHair |= requirement.mNeedsBehindHair;
            requirements.mPathFeatures |= requirement.mPathFeatures;
            ++entry;
        }

        return requirements;
    }

    // Half floats have steps of 6e-8 at their finest, and shader light of 1 is 10,000 nits. At this EV100, grey
    // lies fifty steps up; each stop below halves them, and the shadows of a moonlit scene turn into bands.
    static constexpr core::f32 kDarkestHalfFloatEv{ -2.0f };

    static auto IsDarkView( const scene::World *world, const scene::Camera *camera ) -> bool {
        if ( !world || !camera ) {
            return false;
        }

        return scene::GetDarkestEv( scene::GetViewExposure( world, camera ), camera->GetDepthOfFieldSettings().mAperture ) < kDarkestHalfFloatEv;
    }

    // What a scene has beside its materials that needs code of its own where rays are traced.
    static auto GetPathFeatures( const scene::World &scene ) -> core::u32 {
        const auto &registry{ scene.GetRegistry() };
        const auto has{ [&registry]<typename Component>( eastl::type_identity<Component> ) { return !registry.view<Component>().empty(); } };
        const bool hasWeather{ has( eastl::type_identity<scene::WeatherComponent>{} ) };
        const bool hasVolumes{ hasWeather || has( eastl::type_identity<scene::FogComponent>{} ) || has( eastl::type_identity<scene::SmokeComponent>{} ) || has( eastl::type_identity<scene::CloudComponent>{} ) };

        core::u32 features{};
        features |= has( eastl::type_identity<scene::LandscapeComponent>{} ) ? kPathFeatureTerrain : 0u;
        features |= has( eastl::type_identity<scene::GroomComponent>{} ) ? kPathFeatureHair : 0u;
        features |= has( eastl::type_identity<scene::WaterRenderComponent>{} ) ? kPathFeatureWater | kPathFeatureTransmission : 0u;
        features |= scene.GetSkySource() == scene::SkyLightSource::eAtmosphere ? kPathFeatureAtmosphere : 0u;
        features |= hasVolumes ? kPathFeatureVolumes : 0u;
        features |= hasWeather ? kPathFeatureWeather : 0u;
        return features;
    }

    auto SceneRequirementScanner::Scan( const ViewInputs &inputs, const SceneEnvironment &environment, const SceneRenderSettings &settings, const RenderGraphKey &current ) -> SceneRequirements {
        MKT_BEGIN_PROFILER();

        const auto *scene{ inputs.mWorld };
        const bool pathTracing{ settings.mRayTracing.mPathTracingEnabled };
        const auto *skybox{ dynamic_cast<const material::SkyboxMaterial *>( environment.mSkybox.GetPtr() ) };
        const auto *registry{ scene ? &scene->GetRegistry() : nullptr };
        const bool landscapes{ registry && !registry->view<scene::LandscapeComponent>().empty() };

        // The path tracer reads the clouds' density as a medium; it needs their raster lighting
        // products only for grass on terrain.
        const auto clouds{ registry && settings.mClouds.mEnabled
            ? glm::min( core::as<core::u32>( registry->view<scene::CloudComponent>().size() ), kMaxCloudVolumes ) : 0u };

        const auto materials{ ScanMaterials( scene ) };
        auto *probeVolumes{ scene ? scene->GetRenderState()->FindExtension<ProbeVolumeWorld>() : nullptr };

        return SceneRequirements{
            .mEnvironment = skybox && skybox->HasRequiredTextures(),
            .mSubsurface = !pathTracing && materials.mSubsurface,
            .mBehindHair = !pathTracing && materials.mBehindHair,
            .mFog = registry && !pathTracing && !( registry->view<scene::FogComponent>().empty() && registry->view<scene::WeatherComponent>().empty() ),
            .mWeather = registry && !registry->view<scene::WeatherComponent>().empty(),
            .mSmoke = registry && !pathTracing && !registry->view<scene::SmokeComponent>().empty(),
            .mHaze = scene && scene->GetSkySource() == scene::SkyLightSource::eAtmosphere && scene->GetAtmosphereSettings().mAerialPerspective,
            .mCloudVolumes = clouds,
            .mCloudLighting = clouds != 0 && ( !pathTracing || landscapes ),
            .mWaterRefractionPlanes = core::as<core::u32>( WaterRefractionModule::GetPlanes( scene ).size() ),
            .mTerrainVirtualTexture = TerrainVirtualTexture::IsRequired( pathTracing ? nullptr : scene ),
            .mProbeBake = probeVolumes && probeVolumes->GetBake(),

            // Kept once needed, too: post-process volumes come and go.
            .mDarkView = current.mFullFloatLight || IsDarkView( scene, inputs.mCamera ),
            
            // Kept once needed: menus open and close, and each change would rebuild the graph.
            .mGameUiLayers = current.mGameUiLayers || GameUiModule::RequiresLayers( inputs.mUiTarget ),
            
            // Pictures that light a scene leave them out.
            .mUserShaders = settings.mSceneRadianceOutput ? UserShaderRequirements{} : UserShaderModule::GetRequirements( scene ),
            .mPathFeatures = materials.mPathFeatures | ( scene ? GetPathFeatures( *scene ) : 0u ),
        };
    }

    // =================================================
    // Building the graph
    // =================================================

    static auto HasRayTracingPipelines( const rhi::IGpuDevice &device ) -> bool {
        return device.IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines ) &&
               device.IsFeatureRequested( rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines );
    }

    static auto CanDrawClusters( const rhi::IGpuDevice &device ) -> bool {
        return device.IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::MeshShaders ) &&
               device.IsFeatureRequested( rhi::GpuFeatureSupportFlagsBits::MeshShaders );
    }

    static auto CanComputeClusters( const rhi::IGpuDevice &device ) -> bool {
        return CanDrawClusters( device ) && device.IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::BufferInt64Atomics );
    }

    static auto HasRayQueries( const rhi::IGpuDevice &device ) -> bool {
        return device.IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::RayQueries ) &&
               device.IsFeatureRequested( rhi::GpuFeatureSupportFlagsBits::RayQueries );
    }

    // From here on the pipelines of a graph are worth storing at once.
    static constexpr std::chrono::seconds kLongBuild{ 5 };

    // Shaders that were built before are ready within this time, and no other picture has to stand in for them.
    static constexpr std::chrono::milliseconds kStandInDelay{ 1000 };

    // How many frames a scene must have asked for the same features before their shaders are built.
    static constexpr core::u32 kSettleFrames{ 30 };



    static auto GetGraphFlags( const SceneRendererFlags flags ) -> FrameGraphFlags {
        if ( !flags.Has( SceneRendererFlagsBits::EnableDebugInfo ) ) {
            return FrameGraphFlagsBits::None;
        }

        return FrameGraphFlagsBits::EnableDebugResources | FrameGraphFlagsBits::EnableStatistics |
               FrameGraphFlagsBits::EnableDebugNames | FrameGraphFlagsBits::EnableHooks;
    }

    // An output that the graph has no images for is the finished image.
    static auto WithoutMissingOutput( SceneRenderSettings settings, const SceneRendererFlags flags ) -> SceneRenderSettings {
        if ( !flags.Has( SceneRendererFlagsBits::EnableDebugInfo ) ) {
            settings.mView.mFinalImage = FinalImageType::eTonemap_Output;
        }

        return settings;
    }

    static auto GetMeshletDebugMode( const FinalImageType type ) -> MeshletDebugMode {
        switch ( type ) {
            case FinalImageType::eMeshlets: return MeshletDebugMode::eMeshlets;
            case FinalImageType::eMeshletsIndexed: return MeshletDebugMode::eMeshletsIndexed;
            case FinalImageType::eLevelsOfDetail: return MeshletDebugMode::eLevelsOfDetail;
            default: return MeshletDebugMode::eOff;
        }
    }

    // DLSS ray-reconstruction input previews need the guide images.
    static auto IsDenoiserGuideView( const FinalImageType type ) -> bool {
        return type >= FinalImageType::eDenoiserColor && type <= FinalImageType::eDenoiserRoughness;
    }

    // This view's denoiser settings with everything decided that depends on the device and on what is traced.
    static auto GetFrameDenoiserSettings( rhi::IGpuDevice &device, const SceneRenderSettings &settings ) -> DenoiserSettings {
        auto denoiser{ settings.mDenoiser };
        const auto rayTracing{ GetRayTracingSetup( settings ) };
        const bool pathTracing{ rayTracing.mPathTracingEnabled };
        denoiser.mValidation = settings.mView.mFinalImage == FinalImageType::eDenoiserValidation;
        denoiser.mShowsGuides = pathTracing && IsDenoiserGuideView( settings.mView.mFinalImage );
        denoiser.mEnabled &= pathTracing || rayTracing.TracesIndirectLight() || rayTracing.mReflectionsEnabled || rayTracing.SamplesLamps();

        const auto withoutDlss{ MIKOTO_ENABLE_NRD ? DenoiserBackend::eNrd : DenoiserBackend::eOidn };

        if ( denoiser.mBackend == DenoiserBackend::eAutomatic ) {
            const auto support{ device.GetDenoiserInputSizes( rhi::DenoiserDescription{
                .mType = rhi::ImageDenoiserType::eDlssRayReconstruction,
                .mOutputSize = GetRenderDimensions( settings.mQuality.mResolution ),
            } ).mSupport };
            denoiser.mBackend = support == rhi::DenoiserSupport::eAvailable ? DenoiserBackend::eDlss : withoutDlss;
        }

        // DLSS works on whole pictures, and indirect light over raster shading is only a part of one.
        if ( !pathTracing ) {
            denoiser.mHandOffSamples = 0;

            if ( denoiser.mBackend == DenoiserBackend::eDlss ) {
                denoiser.mBackend = withoutDlss;
            }

            if ( denoiser.mComparison == DenoiserComparison::eDlss ) {
                denoiser.mComparison = DenoiserComparison::eOff;
            }

            // Sampled lamps are nothing but noise without a denoiser that gathers frames.
            if ( MIKOTO_ENABLE_NRD && rayTracing.SamplesLamps() ) {
                denoiser.mEnabled = true;
                denoiser.mBackend = DenoiserBackend::eNrd;
            }
        }

        if ( !MIKOTO_ENABLE_OIDN || device.GetGraphicsApi() != rhi::GraphicsAPI::eVulkan ) {
            denoiser.mHandOffSamples = 0;
        }

        return denoiser;
    }

    static auto WithoutRays( SceneRenderSettings settings ) -> SceneRenderSettings {
        auto &rays{ settings.mRayTracing };
        rays.mPathTracingEnabled = false;
        settings.mQuality.mRayTracedShadows = false;
        rays.mReflectionsEnabled = false;
        rays.mAmbientOcclusionEnabled = false;
        rays.mIndirectLighting = rays.mIndirectLighting == IndirectLighting::eRayTraced ? IndirectLighting::eEnvironment : rays.mIndirectLighting;

        auto &image{ settings.mView.mFinalImage };
        image = image == FinalImageType::eRayTracedAmbientOcclusion ? FinalImageType::eTonemap_Output : image;
        return settings;
    }

    // Probe volumes and the shaders of a project ask for rays whatever the settings say.
    static auto WithoutRays( RenderGraphKey key ) -> RenderGraphKey {
        key.mTracesRays = false;
        key.mTracedOcclusion = false;
        key.mPathFeatures = 0;
        key.mProbeBake = false;
        return key;
    }

    ViewStateBuilder::ViewStateBuilder( const SceneRendererCreateInfo &createInfo, const core::u32 gpuView )
        : mDevice{ createInfo.mDevice },
          mGpuView{ gpuView },
          mFeatures{ createInfo.mFeatures },
          mState{ eastl::make_shared<WorldViewState>( RenderGraphKey{ .mResolution = createInfo.mQuality.mResolution, .mFlags = createInfo.mFlags } ) } {
    }

    auto ViewStateBuilder::Start( const ViewRequest &request ) -> void {
        MKT_BEGIN_PROFILER();

        const auto start{ [&]( const SceneRenderSettings &settings ) {
            mSettings = settings;

            // While DLSS is still preparing, start at viewport size; a later frame rebuilds.
            const auto traceDimensions{ GetTraceDimensions().value_or( GetRenderDimensions( mSettings.mQuality.mResolution ) ) };
            const auto requirements{ mScanner.Scan( {}, request.mEnvironment, mSettings, mState->mKey ) };

            auto state{ CreateState( MakeKey( requirements, traceDimensions, request.mFlags ), request.mInputs.mWorld ) };
            state->mFrameGraph->Compile();
            mState = eastl::move( state );
        } };

        // There is no picture yet that could stay, so settings that can't be built start without rays.
        const auto requested{ WithoutMissingOutput( request.mSettings, request.mFlags ) };

        try {
            start( requested );
        } catch ( const std::exception &error ) {
            mError = error.what();
            MKT_CORE_LOGGER_ERROR( "Cannot prepare scene render targets: {}. Starting without ray tracing.", error.what() );
            start( WithoutRays( requested ) );
        }
    }

    auto ViewStateBuilder::Update( const ViewRequest &request ) -> bool {
        if ( !Choose( request ) ) {
            return false;
        }

        // The next key asks for our own anti-aliasing instead.
        if ( const auto &error{ mState->mTemporal.GetNetworkError() }; !mHasDlaaFailed && !error.empty() ) {
            MKT_CORE_LOGGER_ERROR( "DLAA stopped, TAA takes over: {}", error );
            mHasDlaaFailed = true;
        }

        return true;
    }

    auto ViewStateBuilder::Shutdown() -> void {
        // The device and shader library must outlive any pending compilation.
        // Destroying the future joins its worker before releasing either graph.
        mBuild = {};
        mStandInBuild = {};

        mState->mFrameGraph = nullptr;
        mState->mSkyboxMaterial.Reset();
        mState->mSkyboxTextures = {};
        mState->mSkyboxStateInitialized = false;
        mState->mMousePickingModule.Invalidate();
        mState->mGeometryShading.SetSkyboxMaterial( material::MaterialHandle::CreateEmpty() );
        mState->mHasOutput = false;

        mScanner.Clear();
        mDevice = nullptr;
    }

    auto ViewStateBuilder::RetryDlaa() -> void {
        mHasDlaaFailed = false;
    }

    auto ViewStateBuilder::GetState() const -> WorldViewState & {
        return *mState;
    }

    auto ViewStateBuilder::GetSettings() const -> const SceneRenderSettings & {
        return mSettings;
    }

    auto ViewStateBuilder::IsBuilding() const -> bool {
        return mBuild.mCompilation.valid() || ( mIsStandingIn && !mBuild.mFailedKey );
    }

    auto ViewStateBuilder::GetError() const -> const eastl::string & {
        return mError;
    }

    auto ViewStateBuilder::GetTraceDimensions() const -> eastl::optional<core::uint2> {
        const auto viewport{ GetRenderDimensions( mSettings.mQuality.mResolution ) };
        const auto denoiser{ GetFrameDenoiserSettings( *mDevice, mSettings ) };

        if ( !denoiser.mEnabled || denoiser.mBackend != DenoiserBackend::eDlss || denoiser.mDlssInputResolution == DlssInputResolution::eNative ) {
            return viewport;
        }

        const auto sizes{ mDevice->GetDenoiserInputSizes( rhi::DenoiserDescription{
            .mType = rhi::ImageDenoiserType::eDlssRayReconstruction,
            .mOutputSize = viewport,
        } ) };

        if ( sizes.mSupport == rhi::DenoiserSupport::ePreparing ) {
            return eastl::nullopt;
        }

        if ( sizes.mSupport != rhi::DenoiserSupport::eAvailable ) {
            return viewport;
        }

        switch ( denoiser.mDlssInputResolution ) {
            case DlssInputResolution::eMinimum:
                return sizes.mMinimum;
            case DlssInputResolution::eMaximum:
                return sizes.mMaximum;
            default:
                return sizes.mOptimal;
        }
    }

    auto ViewStateBuilder::MakeKey( const SceneRequirements &requirements, const core::uint2 traceDimensions, const SceneRendererFlags flags ) const -> RenderGraphKey {
        const auto &settings{ mSettings };
        const auto denoiser{ GetFrameDenoiserSettings( *mDevice, mSettings ) };
        const auto rayTracing{ GetRayTracingSetup( settings ) };
        const bool denoised{ denoiser.mEnabled };

        // The path tracer averages its own samples, and captures want every picture for itself.
        const bool needsSmoothing{ !rayTracing.mPathTracingEnabled && !settings.mSceneRadianceOutput };
        const bool dlaa{ needsSmoothing && settings.mQuality.mAntiAliasing == AntiAliasing::eDlaa && !mHasDlaaFailed && GetDlaaSupport( *mDevice ) == rhi::DenoiserSupport::eAvailable };
        
        // Ours stands in for the network where that doesn't run, and until it is there.
        const bool temporal{ needsSmoothing && ( settings.mQuality.mAntiAliasing == AntiAliasing::eTemporal || settings.mQuality.mAntiAliasing == AntiAliasing::eDlaa ) };

        // ReSTIR and the radiance cache work on the denoisers' frame, in compute passes that trace with ray queries.
        const bool hasIndirectRays{ !rayTracing.mPathTracingEnabled && HasRayTracingPipelines( *mDevice ) &&
                                    ( rayTracing.TracesIndirectLight() || rayTracing.mReflectionsEnabled ) };
        const bool sampledLamps{ !rayTracing.mPathTracingEnabled && rayTracing.SamplesLamps() && denoised && denoiser.HasMemory() && HasRayTracingPipelines( *mDevice ) && HasRayQueries( *mDevice ) };
        const bool restir{ rayTracing.mPathTracingEnabled && ( denoised || denoiser.mShowsGuides ) && HasRayQueries( *mDevice ) };

        const bool showsOcclusion{ settings.mView.mFinalImage == FinalImageType::eRayTracedAmbientOcclusion };
        const bool tracesRays{ !rayTracing.mPathTracingEnabled && HasRayTracingPipelines( *mDevice ) &&
                               ( rayTracing.mShadowsEnabled || rayTracing.mReflectionsEnabled || rayTracing.mAmbientOcclusionEnabled || showsOcclusion ||
                                 rayTracing.mIndirectLighting == IndirectLighting::eRayTraced || requirements.mProbeBake || requirements.mUserShaders.mNeedsRays ) };

        const bool canUseClusters{ settings.mVirtualGeometryEnabled && GetShadingPath( settings ) == ShadingPath::eDeferred && !rayTracing.mPathTracingEnabled && CanDrawClusters( *mDevice ) };

        RenderGraphKey key{
            .mResolution = settings.mQuality.mResolution,
            .mTraceDimensions = traceDimensions,
            .mMultisampling = settings.mQuality.GetSceneMultisampling(),
            .mTemporal = temporal,
            .mTemporalQuality = temporal && !dlaa ? settings.mTemporalAntiAliasing.mQuality : TemporalQuality{},
            .mDlaa = dlaa,
            .mSmaa = needsSmoothing && settings.mQuality.mAntiAliasing == AntiAliasing::eSmaa,
            .mMotionBlur = needsSmoothing && settings.mMotionBlur.mEnabled && settings.mMotionBlur.mShutterAngle > 0.0f,
            .mShadowQuality = settings.mQuality.mShadowQuality,
            .mCascadedShadows = settings.mQuality.mCascadedShadowsEnabled,
            .mShadowMethod = rayTracing.mPathTracingEnabled ? ShadowMethod::eConventional : settings.mShadowMethod,
            .mSunRays = !rayTracing.mPathTracingEnabled && rayTracing.mShadowsEnabled && HasRayTracingPipelines( *mDevice ) && HasRayQueries( *mDevice ),
            .mRayTracingPipelines = HasRayTracingPipelines( *mDevice ),
            .mTracesRays = tracesRays,
            .mTracedOcclusion = showsOcclusion || ( tracesRays && rayTracing.mAmbientOcclusionEnabled ),
            .mPathFeatures = tracesRays || rayTracing.mPathTracingEnabled ? requirements.mPathFeatures : 0u,

            // OIDN needs noise that differs from pixel to pixel.
            .mHalfResolutionIndirect = ( hasIndirectRays || sampledLamps ) && rayTracing.mIndirectQuality != IndirectLightingQuality::eBest &&
                !denoiser.Uses( DenoiserBackend::eOidn ),
            .mPathTracing = rayTracing.mPathTracingEnabled,
            .mRayQueryCompute = rayTracing.mRayQueryComputeEnabled && HasRayQueries( *mDevice ),
            .mOpenPbrOracle = rayTracing.mOpenPbrOracleEnabled,
            .mPathAovs = rayTracing.mPathTracingEnabled && rayTracing.mPathAovsEnabled,
            .mAdaptiveSampling = rayTracing.mPathTracingEnabled && rayTracing.mAdaptiveSamplingEnabled,
            .mRestirDirect = ( restir && rayTracing.mRestirDirectEnabled ) || sampledLamps,

            // Raster's indirect light always resamples where a denoiser with a memory follows: others take what
            // neighbors share for detail.
            .mRestirIndirect = ( restir && rayTracing.mRestirIndirectMode == RestirIndirectMode::eFirstBounce ) ||
                ( hasIndirectRays && rayTracing.TracesIndirectLight() && denoised && denoiser.HasMemory() && HasRayQueries( *mDevice ) ),
            .mRestirPaths = restir && rayTracing.mRestirIndirectMode == RestirIndirectMode::ePaths,
            .mIndirectLighting = rayTracing.mPathTracingEnabled ? IndirectLighting::eEnvironment
                : rayTracing.mIndirectLighting == IndirectLighting::eRayTraced && !HasRayQueries( *mDevice ) ? IndirectLighting::eProbeVolumes : rayTracing.mIndirectLighting,
            .mProbeBake = requirements.mProbeBake && !rayTracing.mPathTracingEnabled && !settings.mSceneRadianceOutput && HasRayQueries( *mDevice ) && HasRayTracingPipelines( *mDevice ),
            
            // ReSTIR PT ends the input's paths after their first bounce: no path would reach the cache.
            .mRadianceCache = ( restir && rayTracing.mRadianceCacheEnabled && rayTracing.mRestirIndirectMode != RestirIndirectMode::ePaths ) ||
                ( ( hasIndirectRays || rayTracing.mIndirectLighting == IndirectLighting::eRayTraced ) && !rayTracing.mPathTracingEnabled && HasRayQueries( *mDevice ) ),
            .mPathGuiding = rayTracing.mPathTracingEnabled && rayTracing.mPathGuidingEnabled,
            .mDisplayEncoding = settings.mDisplay.mEncoding,
            .mFullFloatLight = requirements.mDarkView,
            .mOcclusionCulling = settings.mOcclusionCullingEnabled,
            .mVirtualGeometry = canUseClusters,
            .mPlantClusters = canUseClusters && settings.mPlantClustersEnabled,
            .mComputeClusters = canUseClusters && settings.mComputeClustersEnabled && CanComputeClusters( *mDevice ),
            .mMaskClusters = canUseClusters || ( rayTracing.mPathTracingEnabled && rayTracing.mClustersEnabled && CanDrawClusters( *mDevice ) ),
            .mShadingPath = rayTracing.mPathTracingEnabled ? ShadingPath::eForward : GetShadingPath( settings ),
            
            // The path tracer has a real lens, unless a denoiser needs a sharp picture to follow.
            .mDepthOfField = settings.mQuality.mDepthOfField != DepthOfFieldQuality::eOff && ( !rayTracing.mPathTracingEnabled || denoiser.HasMemory() ),
            .mAmbientOcclusion = settings.mQuality.mAmbientOcclusion,
            .mGtaoDenoisePasses = settings.mAmbientOcclusion.mGtao.mDenoisePasses,
            .mScreenSpaceReflections = settings.mScreenSpaceReflections.mEnabled,
            .mScreenSpaceReflectionsHalfResolution = settings.mScreenSpaceReflections.mHalfResolution,
            .mCloudsTraceResolution = settings.mClouds.mTraceResolution,
            .mCloudFieldResolution = settings.mClouds.mFieldResolution,
            .mCloudShadowMapResolution = settings.mClouds.mShadowMapResolution,
            .mDenoiser = denoised,
            .mDenoiserBackend = denoiser.mBackend,
            .mDenoiserComparison = denoiser.mComparison,
            .mDenoiserHandOff = denoiser.mHandOffSamples > 0,
            .mLightChange = denoiser.Uses( DenoiserBackend::eNrd ) && HasRayQueries( *mDevice ),
            .mShowsGuides = denoiser.mShowsGuides,
            .mFlags = flags,
            .mMeshletView = GetMeshletDebugMode( settings.mView.mFinalImage ),
            .mSceneRadianceOutput = settings.mSceneRadianceOutput,
            .mOverlays = settings.mView.mInfoOverlay || settings.mView.mGpuOverlay != GpuOverlayDetail::eOff,
            .mEnvironment = requirements.mEnvironment,
            .mSubsurface = requirements.mSubsurface,
            .mBehindHair = requirements.mBehindHair,
            .mFog = requirements.mFog,
            .mSmoke = requirements.mSmoke,
            .mWeather = requirements.mWeather,
            .mFogQuality = requirements.mFog || requirements.mSmoke ? settings.mFogQuality : FogQuality::eMedium,
            .mGlassBehindAir = ( requirements.mFog || requirements.mSmoke || requirements.mHaze ) && !rayTracing.mPathTracingEnabled &&
                settings.mQuality.GetSceneMultisampling() != rhi::Multisampling::eMsaaX1,
            .mCloudVolumes = requirements.mCloudVolumes,
            .mCloudLighting = requirements.mCloudLighting,
            .mWaterRefractionPlanes = requirements.mWaterRefractionPlanes,
            .mTerrainVirtualTexture = requirements.mTerrainVirtualTexture,
            .mGameUiLayers = requirements.mGameUiLayers,
            .mTransparency = {
                .mOrderIndependent = settings.mTransparency.mMethod == TransparencyMethod::eOrderIndependent &&
                    settings.mQuality.GetSceneMultisampling() == rhi::Multisampling::eMsaaX1 && !rayTracing.mPathTracingEnabled,
                .mCellSize = settings.mTransparency.mCellSize,
                .mSlices = settings.mTransparency.mSlices,
                .mColored = settings.mTransparency.mColored,
            },
            .mShaderRevision = RenderSystem::Get().GetShaderRevision(),
            .mUserShaders = requirements.mUserShaders,
        };

        // Options count only for the denoisers in use.
        if ( denoiser.Uses( DenoiserBackend::eNrd ) ) {
            key.mNrdType = denoiser.mType;
        }

        if ( denoiser.Uses( DenoiserBackend::eOidn ) ) {
            key.mOidnQuality = denoiser.mOidnQuality;
        }

        if ( denoiser.Uses( DenoiserBackend::eDlss ) ) {
            key.mDlssInputResolution = denoiser.mDlssInputResolution;
            key.mDlssPreset = denoiser.mDlssPreset;
        }

        return key;
    }

    auto ViewStateBuilder::CreateState( const RenderGraphKey &key, const scene::World *scene ) const -> eastl::shared_ptr<WorldViewState> {
        MKT_BEGIN_PROFILER();
        const memory::AllocationScope memoryOwner{ "Renderer/Views" };

        auto state{ eastl::make_shared<WorldViewState>( key ) };
        state->mFrameGraph = RenderSystem::Get()->CreateFrameGraph( GetGraphFlags( key.mFlags ) );
        state->mFrameGraph->GetOrCreate<GeomShadingModuleInfo>().mLightFormat = key.mFullFloatLight ? rhi::Format::eRGBA32_FLOAT : rhi::Format::eRGBA16_FLOAT;
        state->mFrameGraph->SetGpuProfiler( RenderSystem::Get()->GetContext()->GetGpuProfiler(), mGpuView );

        // Which passes there are depends on these, too.
        const auto denoiser{ GetFrameDenoiserSettings( *mDevice, mSettings ) };
        state->mDenoiserModule.SetSettings( denoiser );
        state->mUserShaders.SetWorld( scene );

        if ( auto *rays{ state->GetRays() } ) {
            rays->SetDenoiserSettings( denoiser );
        }

        for ( const auto &factory: mFeatures ) {
            if ( auto feature{ factory( key.mResolution ) } ) {
                state->mFeatures.push_back( eastl::move( feature ) );
            }
        }

        RegisterForwardPipeline( *state, mSettings, mDevice );
        return state;
    }

    auto ViewStateBuilder::UpdateState( const RenderGraphKey &key, const scene::World *scene, RenderStateBuild &build ) -> bool {
        MKT_BEGIN_PROFILER();

        const bool isInUse{ mState->mFrameGraph && mState->mKey == key };

        if ( build.mCompilation.valid() ) {
            if ( build.mCompilation.wait_for( std::chrono::seconds{ 0 } ) != std::future_status::ready ) {
                return isInUse;
            }

            auto state{ eastl::move( build.mState ) };

            try {
                build.mCompilation.get();
            } catch ( const std::exception &error ) {
                build.mFailedKey = state->mKey;
                mError = error.what();
                MKT_CORE_LOGGER_ERROR( "Cannot rebuild scene render targets: {}. Keeping the previous targets.", error.what() );
                return isInUse;
            }

            // Settings can change while compiling: never publish a graph for an old key.
            if ( isInUse || state->mKey != key ) {
                return isInUse;
            }

            mState = eastl::move( state );
            return true;
        }

        if ( isInUse || build.mFailedKey == key ) {
            return isInUse;
        }

        try {
            // Registration stays on the render thread. Its callbacks hold the new modules;
            // the worker captures no renderer or scene pointer.
            build.mState = CreateState( key, scene );
            build.mStart = std::chrono::steady_clock::now();
            build.mFailedKey.reset();
            build.mCompilation = std::async( std::launch::async, [state = build.mState, device = mDevice, start = build.mStart] {
                state->mFrameGraph->Compile();

                if ( std::chrono::steady_clock::now() - start > kLongBuild ) {
                    device->SavePipelines();
                }
            } );
        } catch ( const std::exception &error ) {
            build.mState.reset();
            build.mFailedKey = key;
            mError = error.what();
            MKT_CORE_LOGGER_ERROR( "Cannot prepare scene render targets: {}. Keeping the previous targets.", error.what() );
        }

        return false;
    }

    auto ViewStateBuilder::FindKey( const ViewRequest &request ) -> eastl::optional<RenderGraphKey> {
        const auto requirements{ mScanner.Scan( request.mInputs, request.mEnvironment, mSettings, mState->mKey ) };
        const auto traceDimensions{ GetTraceDimensions() };
        return traceDimensions ? eastl::make_optional( MakeKey( requirements, *traceDimensions, request.mFlags ) ) : eastl::nullopt;
    }

    auto ViewStateBuilder::ChoosePathFeatures( core::u32 needed ) -> eastl::optional<core::u32> {
        if ( !mSettings.mRayTracing.mShaderSpecializationEnabled ) {
            return kPathFeaturesAll;
        }

        // Once a scene is traced, it says itself what it needs.
        if ( mState->mHasOutput && mState->mKey.UsesRays() ) {
            needed |= mState->GetRays()->GetPathFeatures();
        }

        // Shaders that can do more than that serve as well, except for those that can do everything.
        for ( const auto *state: { mState.get(), mBuild.mState.get() } ) {
            if ( state && state->mKey.UsesRays() && state->mKey.mPathFeatures != kPathFeaturesAll && ( needed & ~state->mKey.mPathFeatures ) == 0 ) {
                return state->mKey.mPathFeatures;
            }
        }

        // While a scene loads, more come in with every object. A build is too long to begin with some of them.
        mSettledFrames = needed == mNeededFeatures ? mSettledFrames + 1 : 0;
        mNeededFeatures = needed;
        return mSettledFrames < kSettleFrames ? eastl::nullopt : eastl::make_optional( needed );
    }

    auto ViewStateBuilder::Choose( const ViewRequest &request ) -> bool {
        MKT_BEGIN_PROFILER();

        const auto requested{ WithoutMissingOutput( request.mSettings, request.mFlags ) };
        mSettings = requested;
        auto key{ FindKey( request ) };

        // While DLSS prepares its input size, the current graph stays.
        if ( !key ) {
            mSettings = mIsStandingIn ? WithoutRays( requested ) : requested;
            return mState->mFrameGraph != nullptr;
        }

        const bool usesRays{ key->UsesRays() };
        const auto features{ usesRays ? ChoosePathFeatures( key->mPathFeatures ) : eastl::make_optional( 0u ) };
        key->mPathFeatures = features.value_or( key->mPathFeatures );

        if ( features && UpdateState( *key, request.mInputs.mWorld, mBuild ) ) {
            mIsStandingIn = false;
            mError.clear();

            // It has done its part; a build still under way ends on its own.
            if ( mStandInBuild.mCompilation.valid() && mStandInBuild.mCompilation.wait_for( std::chrono::seconds{ 0 } ) == std::future_status::ready ) {
                mStandInBuild = {};
            }

            return true;
        }

        const bool hasFailed{ mBuild.mFailedKey == key };

        if ( !usesRays ) {
            // A graph that can't be built leaves the one before in place.
            return hasFailed && mState->mFrameGraph;
        }

        // The shaders in use miss only something that came into the scene: better than no rays at all.
        auto current{ mState->mKey };
        current.mPathFeatures = key->mPathFeatures;

        if ( mState->mFrameGraph && current == *key ) {
            mIsStandingIn = false;
            return true;
        }

        const bool isLate{ mBuild.mCompilation.valid() && std::chrono::steady_clock::now() - mBuild.mStart > kStandInDelay };

        if ( features && !mIsStandingIn && !hasFailed && !isLate ) {
            return false;
        }

        mSettings = WithoutRays( requested );
        key = FindKey( request );
        mIsStandingIn = key && UpdateState( WithoutRays( *key ), request.mInputs.mWorld, mStandInBuild );
        return mIsStandingIn;
    }

    auto ViewStateBuilder::GetPathShaderState() const -> PathShaderState {
        if ( mBuild.mCompilation.valid() && mBuild.mState && mBuild.mState->mKey.UsesRays() ) {
            return PathShaderState::eBuilding;
        }

        if ( mIsStandingIn ) {
            return mBuild.mFailedKey ? PathShaderState::eFailed : PathShaderState::eBuilding;
        }

        return mState->mKey.UsesRays() && mState->mKey.mPathFeatures != kPathFeaturesAll ? PathShaderState::eSpecialized : PathShaderState::eUniversal;
    }

    // =================================================
    // Picking, captures and numbers
    // =================================================

    static constexpr core::cstr kSelectionPass{ "ObjectSelection_Render" };

    ViewPicking::ViewPicking( const ViewStateBuilder &states )
        : mStates{ states } {
    }

    auto ViewPicking::RequestPick( const ReadPixelViewportInfo &viewport, eastl::span<const core::u64> behind ) -> bool {
        auto &state{ mStates.GetState() };

        return state.mHasOutput && state.mFrameGraph && state.mFrameGraph->IsPassPresent( kSelectionPass ) &&
               state.mMousePickingModule.RequestPixel( viewport, behind );
    }

    auto ViewPicking::GetPickResult() -> eastl::optional<core::u32> {
        return mStates.GetState().mMousePickingModule.GetPickResult();
    }

    auto ViewPicking::CancelPick() -> void {
        mStates.GetState().mMousePickingModule.CancelPendingPick();
    }

    auto ViewPicking::ReadSelectionRectangle( const ReadPixelViewportInfo &first, const ReadPixelViewportInfo &last ) const -> eastl::vector<core::u32> {
        return mStates.GetState().mMousePickingModule.ReadRectangle( first, last );
    }

    ViewCapture::ViewCapture( const ViewStateBuilder &states )
        : mStates{ states } {
    }

    auto ViewCapture::Arm() -> void {
        auto &state{ mStates.GetState() };

        // A capture waits for a graph that can take it.
        if ( !state.mKey.mFlags.Has( SceneRendererFlagsBits::EnableCaptures ) ) {
            return;
        }

        if ( !mRequest.mFile.IsEmpty() && state.mCaptureModule.Arm( *state.mFrameGraph, mRequest ) ) {
            mRequest = {};
        }

        if ( mIsReferenceRequested ) {
            mIsReferenceRequested = false;

            if ( !state.mReferenceCapture.Arm( *state.mFrameGraph ) ) {
                MKT_CORE_LOGGER_ERROR( "Reference capture is already in flight." );
            }
        }
    }

    auto ViewCapture::RequestCapture( const CaptureRequest &request ) -> bool {
        if ( !mRequest.mFile.IsEmpty() ) {
            return false;
        }

        mRequest = request;
        return true;
    }

    auto ViewCapture::RequestReferenceCapture() -> bool {
        if ( mIsReferenceRequested ) {
            return false;
        }

        mIsReferenceRequested = true;
        return true;
    }

    auto ViewCapture::TakeReferenceCapture() -> eastl::optional<ReferenceImage> {
        return mStates.GetState().mReferenceCapture.Take();
    }

    ViewDiagnostics::ViewDiagnostics( const ViewStateBuilder &states, const core::u32 gpuView )
        : mStates{ states }, mGpuView{ gpuView } {
    }

    auto ViewDiagnostics::Read() const -> ViewStatistics {
        const auto &state{ mStates.GetState() };
        const auto *rays{ state.GetRays() };

        ViewStatistics statistics{
            .mGraphError = mStates.GetError(),
            .mSharedMaterials = state.mGeometryManagement.GetSharedMaterialCount(),
            .mSurfaces = state.mSurfaces.GetStatistics(),
            .mDecals = state.mDecalModule.GetDiagnostics(),
            .mLightGrid = state.mRenderPrepass.GetLightStatistics(),
            .mShadows = state.mShadowMapping.GetDiagnostics(),
            .mPhysicsLines = state.mDebugOverlayModule.GetPhysicsLineCount(),
            .mDroppedPhysicsLines = state.mDebugOverlayModule.GetDroppedPhysicsLineCount(),
            .mTraceSize = state.mTraceDimensions,
            .mPathSamples = state.mPathTracing ? rays->GetSampleCount() : 0u,
            .mIsDenoiserActive = state.mDenoiserModule.IsActive(),
            .mPathShaders = mStates.GetPathShaderState(),
            .mRayTracingError = state.mDenoiserModule.GetError(),
        };

        if ( statistics.mRayTracingError.empty() && rays ) {
            statistics.mRayTracingError = rays->GetError();
        }

        if ( !state.mFrameGraph ) {
            return statistics;
        }

        const auto &graph{ *state.mFrameGraph };
        statistics.mGraph = graph.GetStatistics();
        statistics.mLightMeter = state.mLightMeter.GetReading( graph );

        if ( const auto *view{ graph.TryGetData<GeometryViewInfo>() }; view && view->mClusters ) {
            statistics.mClusters = view->mClusters->GetWorldStatistics();
        }

        if ( const auto *post{ graph.TryGetData<PostProcessModuleInfo>() } ) {
            statistics.mMeteredEv = post->mMeteredEv;
        }

        if ( state.mKey.mDepthOfField ) {
            statistics.mFocus = state.mDepthOfFieldModule.GetReading();
        }

        return statistics;
    }

    auto ViewDiagnostics::GetRows() const -> eastl::vector<InfoOverlayRow> {
        const auto &state{ mStates.GetState() };
        return state.mFrameGraph ? state.mOverlayModule.BuildInfoRows( *state.mFrameGraph ) : eastl::vector<InfoOverlayRow>{};
    }

    auto ViewDiagnostics::GetGpuView() const -> core::u32 {
        return mGpuView;
    }

    // =================================================
    // The renderer
    // =================================================


    /** Passes whose results reach no output of the graph ( MarkGraphOutputs ) never run. */
    static auto GetOptimizations( const SceneRenderSettings &settings ) -> FGOptimizations {
        auto optimizations{ FGOptimizationBits::CullPasses | FGOptimizationBits::ShareMemory };

        const auto add{ [&optimizations]( const bool isWanted, const FGOptimizations optimization ) {
            if ( isWanted ) {
                optimizations |= optimization;
            }
        } };

        add( settings.mAsyncComputeEnabled, FGOptimizationBits::AsyncCompute );
        add( settings.mPassReorderingEnabled, FGOptimizationBits::ReorderPasses );
        add( settings.mWorkloadBatchingEnabled, FGOptimizationBits::GroupWorkloads );

        if ( !settings.mFineGrainedBarriersEnabled ) {
            add( true, FGOptimizationBits::SkipCoveredBarriers );
            add( settings.mBarrierGroupingEnabled, FGOptimizationBits::GroupBarriers );
            add( settings.mReadBarrierMergingEnabled, FGOptimizationBits::MergeReads );
        }

        return optimizations;
    }

    static auto ShowsDebugOutput( const SceneViewOptions &view ) -> bool {
        return view.mFinalImage != FinalImageType::eTonemap_Output && view.mFinalImage != FinalImageType::ePostProcessAfterToneMapping;
    }

    ForwardRenderer::ForwardRenderer( const SceneRendererCreateInfo &createInfo )
        : ForwardRenderer{ createInfo, RenderSystem::Get()->GetContext()->GetGpuProfiler().AddView( createInfo.mName ) } {
    }

    ForwardRenderer::ForwardRenderer( const SceneRendererCreateInfo &createInfo, const core::u32 gpuView )
        : mDevice{ createInfo.mDevice },
          mFlags{ createInfo.mFlags },
          mStates{ createInfo, gpuView },
          mPicking{ mStates },
          mCapture{ mStates },
          mDiagnostics{ mStates, gpuView } {
        SetQuality( createInfo.mQuality );
    }

    auto ForwardRenderer::Initialize() -> void {
        mStates.Start( GetRequest() );
    }

    auto ForwardRenderer::Shutdown() -> void {
        MKT_BEGIN_PROFILER();

        mStates.Shutdown();
        mInputs = {};
        mEnvironment = {};
        mIsPrepared = false;
        mDevice = nullptr;
    }

    auto ForwardRenderer::GetRequest() const -> ViewRequest {
        return ViewRequest{
            .mSettings = mSettings,
            .mFlags = mFlags,
            .mInputs = mInputs,
            .mEnvironment = mEnvironment,
        };
    }

    auto ForwardRenderer::FollowOrigin() -> void {
        const auto *scene{ mInputs.mWorld };

        if ( !scene || scene->GetOriginRevision() == mOriginRevision ) {
            return;
        }

        // Camera-relative rendering: when the world's origin moves, everything
        // drawn moves at once. Histories that reproject world positions start over, and the
        // world's caches of world-space data are rebuilt. Motion vectors stay correct: the
        // previous frame's camera and objects were both in the old origin's space.
        auto &state{ mStates.GetState() };
        mOriginRevision = scene->GetOriginRevision();
        scene->GetRenderState()->SynchronizeOrigin( mOriginRevision );

        state.mIndirectIlluminationModule.ResetHistory();
        state.mCloudsModule.ResetHistory();
        state.mAir.ResetHistory();
        state.mTemporal.ResetHistory();
        state.mSunShadows.ResetHistory();
        state.mGeometryShading.ResetHistory();
        ResetPathAccumulation();

        if ( state.mRayTracingPass ) {
            state.mRayTracingPass->ResetAccumulation();
            state.mRayTracingPass->ForgetLastFrame();
        }
    }

    auto ForwardRenderer::PrepareView( const ViewInputs &inputs ) -> void {
        MKT_BEGIN_PROFILER();
        const memory::AllocationScope memoryOwner{ "Renderer/Views" };

        if ( inputs.mWorld != mInputs.mWorld ) {
            InvalidateSceneOutput();
        }

        mInputs = inputs;
        mEnvironment = GetSceneEnvironment( inputs.mWorld );

        const auto *scene{ inputs.mWorld };
        FollowOrigin();

        // Video frames change what the path tracer accumulates.
        if ( const auto revision{ mStates.GetState().mMediaPlayer.PrepareFrame( inputs.mCamera ? scene : nullptr ) }; revision != mVideoRevision ) {
            ResetPathAccumulation();
            mVideoRevision = revision;
        }

        // A graph still compiling keeps the last image of the same world.
        mIsPrepared = mStates.Update( GetRequest() );

        if ( scene && inputs.mCamera ) {
            // Off-screen geometry can still reach rays or be bent into view; keep it
            // resident until those paths provide their own demands.
            const auto *sky{ scene->GetSkyLight() };
            const bool skyRays{ sky && sky->IsEnabled() && sky->IsOcclusionEnabled() && HasRayTracingPipelines( *mDevice ) };
            scene->UpdateStreamingView( this, *inputs.mCamera,
                mSettings.mRayTracing.mPathTracingEnabled || skyRays || !WaterRefractionModule::GetPlanes( scene ).empty() );
        }
    }

    auto ForwardRenderer::MakeFrame( const WorldViewState &state ) -> ViewFrame {
        const auto &settings{ mStates.GetSettings() };
        const auto *world{ mInputs.mWorld };
        const auto *camera{ mInputs.mCamera };

        ViewFrame frame{
            .mIndex = RenderSystem::Get()->GetFrameIndex(),
            .mWorld = world,
            .mCamera = camera,
            .mKey = state.mKey,
            .mSettings = settings,
            .mInputs = mInputs,
            .mEnvironment = mEnvironment,
            .mLook = camera ? camera->GetLook() : scene::CameraLook{},

            // The graph in use can still be one from before the flags changed.
            .mFinalImage = WithoutMissingOutput( settings, state.mKey.mFlags ).mView.mFinalImage,
            .mArmatureMode = settings.mView.mArmatureDebugMode,
            .mRayTracing = GetRayTracingSetup( settings ),
            .mDenoiser = GetFrameDenoiserSettings( *mDevice, settings ),
        };

        frame.mBackground = GetSceneBackground( frame.mLook.mClearFlags );
        frame.mShowsMeshes = frame.mArmatureMode != ArmatureDebugMode::eArmatureOnly;

        // Exposure and focus were measured in an earlier picture of this graph.
        frame.mCameraExposure = GetExposureScale( scene::GetViewExposure( world, camera ),
            camera ? camera->GetDepthOfFieldSettings().mAperture : scene::DepthOfFieldSettings{}.mAperture );
        mExposure = GetSeenExposure( frame.mCameraExposure );
        frame.mExposure = mExposure;

        mFocus.Update( world, camera, state.mFocusMeter.GetDistance( *state.mFrameGraph, camera ), core::TimeService::Get()->GetTime() );
        frame.mFocusDistance = mFocus.GetDistance();

        // Rays would meet the coarse version of meshes that keep only a stand-in, so they take the clusters then in any case.
        frame.mRayTracing.mClustersEnabled |= world && world->GetRenderState()->GetGeometry().mHasStandIns;
        frame.mRaysMeetClusters = frame.mRayTracing.mClustersEnabled && VirtualRayGeometry::IsSupported();

        // Path tracing traces full meshes, unless rays meet clusters, and its guides must show the same surface.
        const bool tracesFullMeshes{ state.mKey.mPathTracing && !frame.mRaysMeetClusters };
        frame.mLodError = tracesFullMeshes ? 0.0f : settings.mQuality.mLodError;

        return frame;
    }

    // An automatic view's exposure is only known a few frames late, which is soon enough for all who ask here. Until
    // then, and while its graph is built anew, the last one holds.
    auto ForwardRenderer::GetSeenExposure( const core::f32 configured ) const -> core::f32 {
        if ( scene::GetViewExposure( mInputs.mWorld, mInputs.mCamera ).mMode != scene::ExposureMode::eAutomatic ) {
            return configured;
        }

        // Reflections are seen in the world's own picture.
        if ( mStates.GetSettings().mSceneRadianceOutput && mInputs.mWorld ) {
            const auto shown{ mInputs.mWorld->GetRenderState()->GetExposure() };
            return shown > 0.0f ? shown : configured;
        }

        const auto *post{ mStates.GetState().mFrameGraph ? mStates.GetState().mFrameGraph->GetBlackboard().TryGet<PostProcessModuleInfo>() : nullptr };

        if ( post && post->mMeteredExposure ) {
            return *post->mMeteredExposure;
        }

        return mExposure > 0.0f ? mExposure : configured;
    }

    auto ForwardRenderer::Render() -> void {
        MKT_BEGIN_PROFILER();
        const memory::AllocationScope memoryOwner{ "Renderer/Views" };

        auto &state{ mStates.GetState() };

        if ( !mIsPrepared || !state.mFrameGraph || ( state.mKey.mPathTracing && !mInputs.mCamera ) ) {
            return;
        }

        const auto frame{ MakeFrame( state ) };
        auto &graph{ *state.mFrameGraph };

        if ( frame.mWorld ) {
            RenderSystem::Get()->SetReportedScene( frame.mWorld->GetName() );

            // Reflections are seen with the exposure of the world's own picture.
            if ( !frame.mSettings.mSceneRadianceOutput ) {
                frame.mWorld->GetRenderState()->SetExposure( frame.mExposure );
            }
        }

        PrepareForwardPipeline( state, frame );
        mCapture.Arm();

        // Takes effect from this frame, without compiling anew.
        graph.SetOptimizations( GetOptimizations( frame.mSettings ) );

        state.mGeometryManagement.ExecuteWorldGraph( frame.mIndex );
        state.mVolumeModule.ExecuteWorldGraph( frame.mIndex );
        graph.Execute( frame.mIndex );

        if ( !state.mKey.mPathTracing ) {
            state.mWaterSimulation.CommitSimulation();
        }

        graph.ExecuteReadbacks();
        state.mTextureRequests.Update();

        // The path tracer's automatic sample budget fills the GPU frame time the profiler measured.
        if ( state.mPathTracing ) {
            const auto &capture{ RenderSystem::Get()->GetContext()->GetGpuProfiler().GetCapture() };

            if ( const auto *view{ capture.FindView( mDiagnostics.GetGpuView() ) } ) {
                state.GetRays()->SetMeasuredFrameTime( view->mMilliseconds, capture.mFrame );
            }
        }

        state.mHasOutput = true;
    }

    auto ForwardRenderer::SetFlags( const SceneRendererFlags flags ) -> void {
        mFlags = flags;
    }

    auto ForwardRenderer::GetFlags() const -> SceneRendererFlags {
        return mFlags;
    }

    auto ForwardRenderer::GetType() const -> SceneRendererType {
        return SceneRendererType::eForwardPlus;
    }

    auto ForwardRenderer::SetQuality( const QualityDescription &quality ) -> void {
        auto settings{ mSettings };
        settings.mQuality = quality;
        ApplySettings( settings );
    }

    auto ForwardRenderer::GetQuality() const -> QualityDescription {
        return mSettings.mQuality;
    }

    auto ForwardRenderer::ApplySettings( SceneRenderSettings settings ) -> void {
        settings.Sanitize();

        if ( ShowsDebugOutput( settings.mView ) && !mFlags.Has( SceneRendererFlagsBits::EnableDebugInfo ) && settings.mView.mFinalImage != mSettings.mView.mFinalImage ) {
            MKT_CORE_LOGGER_INFO( "This view was made without debug outputs and shows the finished image." );
        }

        const bool rayTracing{ HasRayTracingPipelines( *mDevice ) };
        settings.mRayTracing.mPathTracingEnabled &= rayTracing;
        settings.mQuality.mRayTracedShadows &= rayTracing;
        settings.mRayTracing.mReflectionsEnabled &= rayTracing;

        if ( !rayTracing && settings.mRayTracing.mIndirectLighting == IndirectLighting::eRayTraced ) {
            settings.mRayTracing.mIndirectLighting = IndirectLighting::eProbeVolumes;
        }

        settings.mRayTracing.mAmbientOcclusionEnabled &= rayTracing;

        // The highest supported sample count no greater than requested; support can have gaps.
        const auto maximum{ mDevice->GetMaxSceneMultisampling() };

        if ( core::as<core::u32>( settings.mQuality.mMultisampling ) > core::as<core::u32>( maximum ) ) {
            settings.mQuality.mMultisampling = maximum;
        }

        while ( settings.mQuality.mMultisampling != rhi::Multisampling::eMsaaX1 && !mDevice->SupportsSceneMultisampling( settings.mQuality.mMultisampling ) ) {
            settings.mQuality.mMultisampling = core::as<rhi::Multisampling>( core::as<core::u32>( settings.mQuality.mMultisampling ) - 1 );
        }

        // Choosing it again tries again.
        if ( settings.mQuality.mAntiAliasing != mSettings.mQuality.mAntiAliasing ) {
            mStates.RetryDlaa();
        }

        mSettings = settings;
    }

    auto ForwardRenderer::GetSettings() const -> SceneRenderSettings {
        return mSettings;
    }

    auto ForwardRenderer::GetFinalImage() -> rhi::TextureHandle {
        MKT_BEGIN_PROFILER();

        if ( !mStates.GetState().mHasOutput || !mStates.GetState().mFrameGraph || ( mStates.GetState().mPathTracing && !mStates.GetState().mPathTracing->IsReady() ) ) {
            return rhi::TextureHandle::CreateEmpty();
        }

        return mStates.GetState().mPresentationModule.GetFinalImage( *mStates.GetState().mFrameGraph );
    }

    auto ForwardRenderer::GetRenderResolution() const -> rhi::RenderResolution {
        return mStates.GetState().mTargetResolution;
    }

    auto ForwardRenderer::IsPreparing() const -> bool {
        return mStates.IsBuilding();
    }

    auto ForwardRenderer::IsRenderAvailable() const -> bool {
        return mStates.GetState().mFrameGraph != nullptr;
    }

    auto ForwardRenderer::ResetPathAccumulation() -> void {
        if ( mStates.GetState().mPathTracing ) {
            mStates.GetState().mPathTracing->ResetAccumulation();
            mStates.GetState().mPathTracing->GetRayTracingModule().ForgetLastFrame();
        }

        ++mSettings.mDenoiser.mResetRevision;
    }

    auto ForwardRenderer::InvalidateSceneOutput() -> void {
        mStates.GetState().mHasOutput = false;
        mPicking.CancelPick();
        ResetPathAccumulation();

        if ( mStates.GetState().mRayTracingPass ) {
            mStates.GetState().mRayTracingPass->ResetAccumulation();
            mStates.GetState().mRayTracingPass->ForgetLastFrame();
        }
    }

    auto ForwardRenderer::GetPicking() -> IScenePicking * {
        return mStates.GetState().mKey.mFlags.Has( SceneRendererFlagsBits::EnablePicking ) ? MKT_ADDRESSOF( mPicking ) : nullptr;
    }

    auto ForwardRenderer::GetCapture() -> ISceneCapture * {
        return mStates.GetState().mKey.mFlags.Has( SceneRendererFlagsBits::EnableCaptures ) ? MKT_ADDRESSOF( mCapture ) : nullptr;
    }

    auto ForwardRenderer::GetDiagnostics() const -> const ISceneDiagnostics * {
        return MKT_ADDRESSOF( mDiagnostics );
    }

    auto ForwardRenderer::GetGraphInspection() const -> const IGraphInspection * {
        return MKT_ADDRESSOF( mDiagnostics );
    }
}// namespace mikoto::graphics
