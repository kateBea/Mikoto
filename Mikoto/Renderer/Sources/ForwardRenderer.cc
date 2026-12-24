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

#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Logging/Logger.hh>

#include <Material/PostProcessMaterial.hh>
#include <Material/SkyboxMaterial.hh>
#include <Material/SurfaceMaterial.hh>

#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/ForwardRenderer/ForwardPipeline.hh>
#include <Renderer/ForwardRenderer/ForwardRenderer.hh>
#include <Renderer/ForwardRenderer/Passes/PostProcessModule.hh>
#include <Renderer/Rhi/GpuDevice.hh>

#include <Scene/Component.hh>
#include <Scene/SceneCamera.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    // Passes that draw meshes; armature-only mode hides them and restores each one's state after.
    // The view features add theirs ( IViewFeature::GetSurfacePasses ).
    static constexpr eastl::array<core::cstr, 6> kSurfacePasses{
        "Terrain_RenderGeometry", "WaterSimulation_Render", "Grass_Render", "Hair_Render", "Hair_Splat", "Hair_Depth"
    };

    static constexpr core::cstr kWireframePass{ "WireframePass" };
    static constexpr core::cstr kInfiniteGridPass{ "InfiniteGrid" };
    static constexpr core::cstr kSelectionPass{ "ObjectSelection_Render" };
    static constexpr core::cstr kPrefilterPass{ "PrefilterPass" };
    static constexpr core::cstr kIrradiancePass{ "IrradiancePass" };

    // An active post-process material with its own chromatic aberration replaces the renderer-wide one.
    static auto HasChromaticAberrationMaterial( const scene::World *scene ) -> bool {
        if ( !scene ) {
            return false;
        }

        for ( const auto [entity, tag, component]: scene->GetRegistry().view<scene::TagComponent, scene::PostProcessMaterialComponent>().each() ) {
            const auto handle{ component.GetMaterial() };
            const auto *material{ dynamic_cast<const material::PostProcessMaterial *>( handle.GetPtr() ) };

            if ( tag.IsActive() && material && material->IsChromaticAberrationEnabled() ) {
                return true;
            }
        }

        return false;
    }

    // The statistics overlay: editor viewports and the Game preview, never captures or thumbnails.
    static auto IsInfoOverlayShown( const SceneViewOptions &view ) -> bool {
        return view.mInfoOverlay && ( view.mEditorOverlays || view.mOutputForPreview );
    }

    // The overlay's GPU pass list takes per-pass timestamps on one frame in this many. On some GPUs a
    // timestamp keeps passes from overlapping, so sampling leaves that cost on one frame in 30, and
    // the list still refreshes about twice a second at 60 fps.
    static constexpr core::u32 kInfoOverlayPassTimingInterval{ 30 };

    static auto IsMeshletView( const FinalImageType type ) -> bool {
        return type == FinalImageType::eMeshlets || type == FinalImageType::eMeshletsIndexed;
    }

    // The shadow-path output is the shaded image with the forward pass's shadow diagnosis
    // over it; the cascade tint is a renderer setting that works under any output.
    static auto GetShadowDebugView( const SceneRenderSettings &settings ) -> ShadowDebugView {
        if ( settings.mView.mFinalImage == FinalImageType::eShadowPath ) {
            return ShadowDebugView::eShadowPath;
        }

        return settings.mVisualizeCascades ? ShadowDebugView::eCascades : ShadowDebugView::eOff;
    }

    static auto GetReflectionProbeDebugView( FinalImageType type ) -> ReflectionProbeDebugView {
        switch ( type ) {
            case FinalImageType::eReflectionProbes: return ReflectionProbeDebugView::eReflections;
            case FinalImageType::eReflectionProbeCoverage: return ReflectionProbeDebugView::eCoverage;
            default: return ReflectionProbeDebugView::eNone;
        }
    }

    static auto GetLuminanceView( const FinalImageType type ) -> LuminanceView {
        switch ( type ) {
            case FinalImageType::eLuminance: return LuminanceView::eLuminance;
            case FinalImageType::eLightness: return LuminanceView::eLightness;
            case FinalImageType::eLightnessDifference: return LuminanceView::eDifference;
            default: return LuminanceView::eOff;
        }
    }

    // DLSS ray-reconstruction input previews need the guide images.
    static auto IsReconstructionGuideView( const FinalImageType type ) -> bool {
        return type >= FinalImageType::eDlssNoisyColor && type <= FinalImageType::eDlssRoughness;
    }

    static auto SetPassEnabled( FrameGraph &graph, const core::cstr pass, const bool enabled ) -> void {
        if ( !graph.IsPassPresent( pass ) ) {
            return;
        }

        if ( enabled ) {
            graph.EnablePass( pass );
        }
        else {
            graph.DisablePass( pass );
        }
    }

    ForwardRenderer::ForwardRenderer( const SceneRendererCreateInfo &createInfo )
        : mDevice{ createInfo.mDevice } {
        auto settings{ mSettings };
        settings.mResolution = createInfo.mResolution;
        settings.mMultisampling = createInfo.mMultisampling;
        ApplySettings( settings );

        // A state without a graph until Initialize().
        mState = eastl::make_shared<WorldViewState>( RenderGraphKey{ .mResolution = mSettings.mResolution } );
    }

    // Graph state.

    auto ForwardRenderer::HasRayTracingPipelines() const -> bool {
        return mDevice->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines ) &&
               mDevice->IsFeatureRequested( rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines );
    }

    auto ForwardRenderer::HasRayQueries() const -> bool {
        return mDevice->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::RayQueries ) &&
               mDevice->IsFeatureRequested( rhi::GpuFeatureSupportFlagsBits::RayQueries );
    }

    auto ForwardRenderer::GetRequestedTraceDimensions() const -> eastl::optional<core::uint2> {
        const auto viewport{ GetRenderDimensions( mSettings.mResolution ) };
        const auto &denoiser{ mSettings.mDenoiser };

        if ( !mSettings.mRayTracing.mPathTracingEnabled || !denoiser.mEnabled ||
             denoiser.mBackend != DenoiserBackend::eDlss || denoiser.mDlssInputResolution == DlssInputResolution::eNative ) {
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

    auto ForwardRenderer::MakeGraphKey( const SceneRequirements &requirements, const core::uint2 traceDimensions ) const -> RenderGraphKey {
        const auto &settings{ mSettings };
        const auto &denoiser{ settings.mDenoiser };
        const auto &rayTracing{ settings.mRayTracing };
        const bool denoised{ denoiser.mEnabled &&
            ( rayTracing.mPathTracingEnabled || rayTracing.mGlobalIlluminationEnabled || rayTracing.mReflectionsEnabled ) };
        const bool reconstructionGuides{ denoiser.mReconstructionGuides ||
            ( denoiser.mEnabled && denoiser.mBackend == DenoiserBackend::eDlss && rayTracing.mPathTracingEnabled ) };

        // ReSTIR and the radiance cache work on DLSS RR's input in compute passes that trace with ray queries.
        const bool restir{ rayTracing.mPathTracingEnabled && reconstructionGuides && HasRayQueries() };

        RenderGraphKey key{
            .mResolution = settings.mResolution,
            .mTraceDimensions = traceDimensions,
            .mMultisampling = settings.mMultisampling,
            .mShadowQuality = settings.mShadowQuality,
            .mCascadedShadows = settings.mCascadedShadowsEnabled,
            .mRayTracingPipelines = HasRayTracingPipelines(),
            .mPathTracing = rayTracing.mPathTracingEnabled,
            .mRayQueryCompute = rayTracing.mRayQueryComputeEnabled && HasRayQueries(),
            .mOpenPbrOracle = rayTracing.mOpenPbrOracleEnabled,
            .mPathAovs = rayTracing.mPathTracingEnabled && rayTracing.mPathAovsEnabled,
            .mAdaptiveSampling = rayTracing.mPathTracingEnabled && rayTracing.mAdaptiveSamplingEnabled,
            .mRestirDirect = restir && rayTracing.mRestirDirectEnabled,
            .mRestirIndirect = restir && rayTracing.mRestirIndirectMode == RestirIndirectMode::eFirstBounce,
            .mRestirPaths = restir && rayTracing.mRestirIndirectMode == RestirIndirectMode::ePaths,
            // ReSTIR PT ends the input's paths after their first bounce: no path would reach the cache.
            .mRadianceCache = restir && rayTracing.mRadianceCacheEnabled && rayTracing.mRestirIndirectMode != RestirIndirectMode::ePaths,
            .mPathGuiding = rayTracing.mPathTracingEnabled && rayTracing.mPathGuidingEnabled,
            .mDisplayEncoding = settings.mDisplay.mEncoding,
            .mOcclusionCulling = settings.mOcclusionCullingEnabled,
            .mVisibilityBuffer = settings.mVisibilityBufferEnabled,
            .mDepthOfField = settings.mDepthOfFieldQuality != DepthOfFieldQuality::eOff && !rayTracing.mPathTracingEnabled,
            .mAmbientOcclusion = settings.mAmbientOcclusion.mMethod,
            .mGtaoDenoisePasses = settings.mAmbientOcclusion.mGtao.mDenoisePasses,
            .mScreenSpaceReflections = settings.mScreenSpaceReflections.mEnabled,
            .mScreenSpaceReflectionsHalfResolution = settings.mScreenSpaceReflections.mHalfResolution,
            .mCloudsTraceResolution = settings.mClouds.mTraceResolution,
            .mCloudFieldResolution = settings.mClouds.mFieldResolution,
            .mCloudShadowMapResolution = settings.mClouds.mShadowMapResolution,
            .mDenoiser = denoised,
            .mDenoiserBackend = denoiser.mBackend,
            .mReconstructionGuides = reconstructionGuides,
            .mMeshletView = IsMeshletView( settings.mView.mFinalImage ),
            .mSceneRadianceOutput = settings.mSceneRadianceOutput,
            .mInfoOverlay = IsInfoOverlayShown( settings.mView ),
            .mEnvironment = requirements.mEnvironment,
            .mSubsurface = requirements.mSubsurface,
            .mFog = requirements.mFog,
            .mCloudVolumes = requirements.mCloudVolumes,
            .mCloudLighting = requirements.mCloudLighting,
            .mWaterRefractionPlanes = requirements.mWaterRefractionPlanes,
            .mTerrainVirtualTexture = requirements.mTerrainVirtualTexture,
            .mGameUiLayers = requirements.mGameUiLayers,
            .mTransparency = {
                .mOrderIndependent = settings.mTransparency.mMethod == TransparencyMethod::eOrderIndependent &&
                    settings.mMultisampling == rhi::Multisampling::eMsaaX1 && !rayTracing.mPathTracingEnabled,
                .mCellSize = settings.mTransparency.mCellSize,
                .mSlices = settings.mTransparency.mSlices,
                .mColored = settings.mTransparency.mColored,
            },
            .mShaderRevision = RenderSystem::Get().GetShaderRevision(),
        };

        // Backend options count only for the backend in use.
        if ( denoiser.mBackend == DenoiserBackend::eNrd ) {
            key.mNrdType = denoiser.mType;
        }
        else if ( denoiser.mBackend == DenoiserBackend::eOidn ) {
            key.mOidnQuality = denoiser.mOidnQuality;
        }
        else if ( denoiser.mBackend == DenoiserBackend::eDlss ) {
            key.mDlssInputResolution = denoiser.mDlssInputResolution;
            key.mDlssPreset = denoiser.mDlssPreset;
            key.mDlssHandOff = denoiser.mHandOffSamples > 0;
        }

        return key;
    }

    auto ForwardRenderer::CreateRenderState( const RenderGraphKey &key ) -> eastl::shared_ptr<WorldViewState> {
        MKT_BEGIN_PROFILER();

        auto state{ eastl::make_shared<WorldViewState>( key ) };
        auto &geometry{ state->mGeometryManagement };

        // Camera occlusion trims raster draw streams, never the tracing or shadow geometry.
        geometry.SetOcclusionCullingEnabled( key.mOcclusionCulling && !key.mPathTracing );

        // Path tracing keeps the forward guide passes; the visibility buffer is a raster optimization.
        state->mRenderPrepass.SetVisibilityBufferEnabled( key.mVisibilityBuffer && !key.mPathTracing );
        state->mPostEffectsPasses.SetGtaoSettings( mSettings.mAmbientOcclusion.mGtao );
        state->mPostEffectsPasses.SetCortaoSettings( mSettings.mAmbientOcclusion.mCortao );
        state->mPostEffectsPasses.SetSsaoSettings( mSettings.mAmbientOcclusion.mSsao );

        const auto denoiser{ GetFrameDenoiserSettings() };
        state->mDenoiserModule.SetSettings( denoiser );

        if ( state->mPathTracing ) {
            state->mPathTracing->GetRayTracingModule().SetDenoiserSettings( denoiser );
        }

        if ( state->mRayTracingPass ) {
            state->mRayTracingPass->SetDenoiserSettings( denoiser );
        }

        state->mTransparencyModule.SetLayout( key.mTransparency );
        state->mShadowMapping.SetShadowMapsQuality( key.mShadowQuality );
        state->mShadowMapping.SetCascadedShadowsEnabled( key.mCascadedShadows );
        state->mShadowMapping.SetShadowMappDistance( mSettings.mShadowDistance );
        state->mShadowMapping.SetSoftShadowsEnabled( mSettings.mSoftShadowsEnabled );

        // Hybrid overlays attach the viewport's single-sample depth even when raster MSAA is set.
        state->mGeometryShading.SetMultisampling( key.mPathTracing ? rhi::Multisampling::eMsaaX1 : key.mMultisampling );
        state->mGeometryShading.SetEnvironmentAllocated( key.mEnvironment,
            key.mSceneRadianceOutput ? GeometryShadingModule::kCaptureSkyboxSize : GeometryShadingModule::kSkyboxSize );

        // Mesh draw registration captures geometry references: bind consumers first.
        state->mMousePickingModule.SetGeometryManager( geometry );

        for ( auto *mask: { &state->mMousePickingModule.GetMaskPass(), &state->mSceneOutlines.GetMaskPass(), &state->mSelectionOutline.GetMaskPass() } ) {
            mask->SetGeometryManager( geometry );
            mask->SetDrawers( { &state->mTerrainModule, &state->mWaterSimulation, &state->mHairModule } );
        }

        state->mCloudsModule.SetGeometryManager( geometry );
        geometry.SetAccelerationBuildInputEnabled( key.mRayTracingPipelines );

        if ( state->mRayTracingPass ) {
            state->mRayTracingPass->SetGeometryManager( geometry );
            state->mRayTracingPass->SetTerrain( &state->mTerrainModule );
            state->mRayTracingPass->SetWater( &state->mWaterSimulation );
            state->mRayTracingPass->SetGrass( &state->mGrassModule );
            state->mRayTracingPass->SetHair( &state->mHairModule );
        }

        if ( state->mPathTracing ) {
            state->mPathTracing->GetRayTracingModule().SetGeometryManager( geometry );
            state->mPathTracing->GetRayTracingModule().SetTerrain( &state->mTerrainModule );
            state->mPathTracing->GetRayTracingModule().SetWater( &state->mWaterSimulation );
            state->mPathTracing->GetRayTracingModule().SetGrass( &state->mGrassModule );
            state->mPathTracing->GetRayTracingModule().SetHair( &state->mHairModule );
        }

        const auto finalImage{ mSettings.mView.mFinalImage };
        state->mDebugPasses.SetMeshletDebugViewEnabled( key.mMeshletView, finalImage == FinalImageType::eMeshlets );

        state->mFrameGraph = FrameGraph::Create( mDevice, RenderSystem::Get().GetShaderLibrary() );
        RegisterForwardPipeline( *state, mSettings, mDevice );
        return state;
    }

    auto ForwardRenderer::ActivateRenderState( eastl::shared_ptr<WorldViewState> state ) -> void {
        ConfigureForwardExecutionPolicies( *state->mFrameGraph );
        mState = eastl::move( state );
        mHasSceneOutput = false;
    }

    auto ForwardRenderer::UpdateRenderState( const eastl::optional<RenderGraphKey> &key ) -> bool {
        MKT_BEGIN_PROFILER();

        if ( mPendingRenderState ) {
            if ( mPendingRenderState->mCompilation.wait_for( std::chrono::seconds{ 0 } ) != std::future_status::ready ) {
                return false;
            }

            auto pending{ eastl::move( mPendingRenderState ) };

            try {
                pending->mCompilation.get();
            } catch ( const std::exception &error ) {
                mFailedKey = pending->mState->mKey;
                mRenderStateError = error.what();
                MKT_CORE_LOGGER_ERROR( "Cannot rebuild scene render targets: {}. Keeping the previous targets.", error.what() );
                return mState->mFrameGraph != nullptr;
            }

            // Settings can change while compiling: never publish a graph for an old key.
            if ( !key || pending->mState->mKey != *key ) {
                return false;
            }

            ActivateRenderState( eastl::move( pending->mState ) );
            mRenderStateError.clear();
            return true;
        }

        if ( !key || ( mState->mFrameGraph && mState->mKey == *key ) || mFailedKey == key ) {
            return mState->mFrameGraph != nullptr;
        }

        try {
            // Registration stays on the render thread. Its callbacks hold the new modules;
            // the worker captures no renderer or scene pointer.
            auto pending{ eastl::make_unique<PendingRenderState>() };
            pending->mState = CreateRenderState( *key );
            pending->mCompilation = std::async( std::launch::async, [state = pending->mState] {
                state->mFrameGraph->Compile();
            } );
            mPendingRenderState = eastl::move( pending );
            mFailedKey.reset();
        } catch ( const std::exception &error ) {
            mFailedKey = *key;
            mRenderStateError = error.what();
            MKT_CORE_LOGGER_ERROR( "Cannot prepare scene render targets: {}. Keeping the previous targets.", error.what() );
            return mState->mFrameGraph != nullptr;
        }

        return false;
    }

    auto ForwardRenderer::Initialize() -> void {
        MKT_BEGIN_PROFILER();

        // While DLSS is still preparing, start at viewport size; a later frame rebuilds.
        const auto traceDimensions{ GetRequestedTraceDimensions().value_or( GetRenderDimensions( mSettings.mResolution ) ) };
        auto state{ CreateRenderState( MakeGraphKey( GetSceneRequirements( nullptr ), traceDimensions ) ) };
        state->mFrameGraph->Compile();
        ActivateRenderState( eastl::move( state ) );
    }

    auto ForwardRenderer::Shutdown() -> void {
        MKT_BEGIN_PROFILER();

        // The device and shader library must outlive any pending compilation.
        // Destroying the future joins its worker before releasing either graph.
        mPendingRenderState.reset();
        ClearMaterialRequirementCache();
        mState->mFrameGraph = nullptr;
        mState->mGeometryShading.SetSkyboxMaterial( material::MaterialHandle::CreateEmpty() );
        mState->mSkyboxMaterial.Reset();
        mState->mSkyboxTextures = {};
        mState->mSkyboxStateInitialized = false;
        mState->mMousePickingModule.Invalidate();
        mEnvironment = {};
        mInputs = {};
        mLastRenderedScene = nullptr;
        mViewPrepared = false;
        mHasSceneOutput = false;
        mDevice = nullptr;
    }

    // Scene requirements.

    auto ForwardRenderer::ClearMaterialRequirementCache() -> void {
        // Release cache-owned material and scene-geometry references when the renderer
        // switches scenes or shuts down.
        mRequirementBindings.clear();
        mMaterialRequirements.clear();
        mRequirementCache.reset();
        mRequirementScene = nullptr;
        mRequirementChangesRevision = 0;
        mRequirementFrame = 0;
    }

    auto ForwardRenderer::GetSubsurfaceRequirement( const scene::World *scene ) -> bool {
        const auto cache{ scene ? scene->GetGeometryCache() : nullptr };

        if ( mRequirementScene != scene || mRequirementCache != cache ) {
            ClearMaterialRequirementCache();
            mRequirementScene = scene;
            mRequirementCache = cache;
        }

        if ( !scene ) {
            return false;
        }

        const auto &changes{ scene->GetGeometryChanges() };
        bool membershipChanged{};
        const auto pending{ changes->GetChangesSince( mRequirementChangesRevision, membershipChanged ) };

        for ( const auto &change: pending ) {
            membershipChanged |= change.mMembership;
        }

        mRequirementChangesRevision = changes->GetRevision();

        if ( membershipChanged ) {
            // A moved object or camera cannot change which materials need the allocation.
            // Binding edits come through here; source edits use the material revisions below.
            const auto frame{ ++mRequirementFrame };

            for ( const auto [entity, component]: scene->GetRegistry().view<scene::MaterialComponent>().each() ) {
                const auto index{ entt::to_entity( entity ) };

                if ( index >= mRequirementBindings.size() ) {
                    mRequirementBindings.resize( core::usize{ index } + 1 );
                }

                auto &binding{ mRequirementBindings[index] };
                binding.mLastSeen = frame;
                const auto &source{ component.GetMaterialReference() };

                if ( binding.mEntity == entity && binding.mSource == source.GetPtr() ) {
                    continue;
                }

                // Full entity handles tell a recycled index apart. Owning one handle per
                // unique source also prevents pointer-identity reuse.
                if ( binding.mSource ) {
                    --mMaterialRequirements.at( binding.mSource ).mBindings;
                }

                binding.mEntity = entity;
                binding.mSource = source.GetPtr();

                if ( source ) {
                    auto [entry, inserted]{ mMaterialRequirements.try_emplace( source.GetPtr() ) };

                    if ( inserted ) {
                        entry->second.mSource = source;
                    }

                    ++entry->second.mBindings;
                }
            }

            // Removed components no longer appear in the walk above.
            for ( auto &binding: mRequirementBindings ) {
                if ( binding.mEntity != entt::null && binding.mLastSeen != frame ) {
                    if ( binding.mSource ) {
                        --mMaterialRequirements.at( binding.mSource ).mBindings;
                    }

                    binding = {};
                }
            }
        }

        bool needsSubsurface{};

        for ( auto entry{ mMaterialRequirements.begin() }; entry != mMaterialRequirements.end(); ) {
            auto &requirement{ entry->second };

            if ( requirement.mBindings == 0 ) {
                entry = mMaterialRequirements.erase( entry );
                continue;
            }

            const auto *surface{ dynamic_cast<const material::SurfaceMaterial *>( requirement.mSource.GetPtr() ) };

            if ( surface && !surface->IsRevision( requirement.mRevision ) ) {
                requirement.mRevision = surface->GetRevision();
                requirement.mNeedsSubsurface = ( surface->GetFeatures() & material::kOpenPbrFeatureSubsurface ) != 0 &&
                                              surface->GetModel() == material::SurfaceModel::eOpenPbr && !surface->IsTransparent();
            }

            needsSubsurface |= requirement.mNeedsSubsurface;
            ++entry;
        }

        return needsSubsurface;
    }

    auto ForwardRenderer::GetSceneRequirements( const scene::World *scene ) -> SceneRequirements {
        MKT_BEGIN_PROFILER();

        const bool pathTracing{ mSettings.mRayTracing.mPathTracingEnabled };
        const auto *skybox{ dynamic_cast<const material::SkyboxMaterial *>( mEnvironment.mSkybox.GetPtr() ) };
        const auto *registry{ scene ? &scene->GetRegistry() : nullptr };
        const bool landscapes{ registry && !registry->view<scene::LandscapeComponent>().empty() };

        // The path tracer reads the clouds' density as a medium; it needs their raster lighting
        // products only for grass on terrain.
        const auto clouds{ registry && mSettings.mClouds.mEnabled
            ? glm::min( core::as<core::u32>( registry->view<scene::CloudComponent>().size() ), kMaxCloudVolumes ) : 0u };

        return SceneRequirements{
            .mEnvironment = skybox && skybox->HasRequiredTextures(),
            .mSubsurface = GetSubsurfaceRequirement( pathTracing ? nullptr : scene ),
            .mFog = registry && !pathTracing && !registry->view<scene::FogComponent>().empty(),
            .mCloudVolumes = clouds,
            .mCloudLighting = clouds != 0 && ( !pathTracing || landscapes ),
            .mWaterRefractionPlanes = core::as<core::u32>( WaterRefractionModule::GetPlanes( scene ).size() ),
            .mTerrainVirtualTexture = TerrainVirtualTexture::IsRequired( pathTracing ? nullptr : scene ),
            // Kept once needed: menus open and close, and each change would rebuild the graph.
            .mGameUiLayers = mState->mKey.mGameUiLayers || GameUiModule::RequiresLayers( mInputs.mUiTarget ),
        };
    }

    // Frame preparation.

    auto ForwardRenderer::PrepareView( const ViewInputs &inputs ) -> void {
        MKT_BEGIN_PROFILER();

        mViewPrepared = false;

        if ( inputs.mWorld != mInputs.mWorld ) {
            mInputs.mWorld = inputs.mWorld;
            InvalidateSceneOutput();
        }

        mInputs = inputs;
        mEnvironment = GetSceneEnvironment( inputs.mWorld );

        const auto *scene{ inputs.mWorld };

        // Camera-relative rendering: when the world's origin moves, everything
        // drawn moves at once. Histories that reproject world positions start over, and the
        // world's caches of world-space data are rebuilt. Motion vectors stay correct: the
        // previous frame's camera and objects were both in the old origin's space.
        if ( scene && scene->GetOriginRevision() != mOriginRevision ) {
            mOriginRevision = scene->GetOriginRevision();
            scene->GetRenderState()->SynchronizeOrigin( mOriginRevision );
            mState->mIndirectIlluminationModule.ResetHistory();
            mState->mCloudsModule.ResetHistory();
            mState->mVolumeModule.ResetHistory();
            ResetPathAccumulation();

            if ( mState->mRayTracingPass ) {
                mState->mRayTracingPass->ResetAccumulation();
                mState->mRayTracingPass->ResetReconstructionHistory();
            }
        }

        // Video frames change what the path tracer accumulates.
        if ( const auto revision{ mState->mMediaPlayer.PrepareFrame( inputs.mCamera ? scene : nullptr ) }; revision != mVideoRevision ) {
            ResetPathAccumulation();
            mVideoRevision = revision;
        }

        const auto requirements{ GetSceneRequirements( scene ) };

        if ( scene && inputs.mCamera ) {
            // Off-screen geometry can still reach rays or be bent into view; keep it
            // resident until those paths provide their own demands.
            const auto *sky{ scene->GetSkyLight() };
            const bool skyRays{ sky && sky->IsEnabled() && sky->IsOcclusionEnabled() && HasRayTracingPipelines() };
            scene->UpdateStreamingView( this, *inputs.mCamera,
                mSettings.mRayTracing.mPathTracingEnabled || skyRays || requirements.mWaterRefractionPlanes != 0 );
        }

        // A graph still compiling keeps the last image of the same world. While DLSS
        // prepares its input size, the key is unknown and the current graph stays.
        eastl::optional<RenderGraphKey> key{};

        if ( const auto traceDimensions{ GetRequestedTraceDimensions() } ) {
            key = MakeGraphKey( requirements, *traceDimensions );
        }

        if ( !UpdateRenderState( key ) ) {
            return;
        }

        BindView();
        ApplyFrameSettings( mEnvironment );

        // The world's own graph prepares first: this view imports the storages it sizes.
        for ( const auto &feature: mState->mFeatures ) {
            feature->PrepareWorldGraph();
        }

        mState->mHairModule.PrepareWorldGraph();
        mState->mWaterSimulation.PrepareWorldGraph();
        mState->mGeometryManagement.PrepareWorldGraph( RenderSystem::Get().GetFrameIndex() );

        for ( const auto &feature: mState->mFeatures ) {
            feature->PrepareFrame( *mState->mFrameGraph );
        }

        mState->mFrameGraph->PrepareResources(
            [this]( FGResourcePreparationContext &context, core::Blackboard &blackboard ) {
                mState->mGeometryManagement.PrepareWorld( context, blackboard );
            } );

        mState->mRenderPrepass.PrepareWorld();
        mViewPrepared = true;
    }

    // Gives every module this frame's world and camera.
    auto ForwardRenderer::BindView() -> void {
        MKT_BEGIN_PROFILER();

        auto &state{ *mState };
        const auto *scene{ mInputs.mWorld };
        const auto *camera{ mInputs.mCamera };

        if ( scene != mLastRenderedScene ) {
            state.mMousePickingModule.Invalidate();
            mLastRenderedScene = scene;
        }

        if ( scene ) {
            RenderSystem::Get()->SetReportedScene( scene->GetName() );
        }

        state.mMousePickingModule.SetScene( scene );
        state.mMousePickingModule.SetCamera( camera );

        for ( auto *outlines: { &state.mSceneOutlines, &state.mSelectionOutline } ) {
            outlines->GetMaskPass().SetScene( scene );
            outlines->GetMaskPass().SetCamera( camera );
        }

        state.SetWorldState( scene ? scene->GetRenderState() : core::Ref<WorldRenderState>{} );
        state.SetCamera( camera );

        state.mGuiModule.SetScene( scene );
        state.mGameUiModule.SetView( mInputs.mUiTarget, scene, camera );
        state.mRenderPrepass.SetScene( scene );
        state.mDecalModule.SetScene( scene );
        state.mReflectionProbeModule.SetScene( scene );
        state.mWaterSimulation.SetScene( scene );
        state.mPostEffectsPasses.SetScene( scene );
        state.mGeometryManagement.SetScene( scene );
        state.mDebugOverlayModule.SetScene( scene );
        state.mDebugPasses.SetScene( scene );
        state.mTerrainModule.SetScene( scene );
        state.mGrassModule.SetScene( scene );
        state.mGrassModule.SetTerrain( &state.mTerrainModule );
        state.mHairModule.SetScene( scene );
        state.mTextRendering.SetScene( scene );

        for ( const auto &feature: state.mFeatures ) {
            feature->SetScene( scene );
        }

        state.mDisplayEffectsModule.SetScene( scene );
        state.mGeometryShading.SetScene( scene );

        // Shadow maps serve raster-lit terrain and clipped water backgrounds; a traced
        // world with neither skips them.
        const bool landscapes{ scene && scene->HasAny<scene::LandscapeComponent>() };
        state.mShadowMapping.SetScene( state.mKey.mPathTracing && !landscapes && state.mKey.mWaterRefractionPlanes == 0 ? nullptr : scene );

        // World rendering, picking and canvas projection share the camera snapshot.
        state.mAtmosModule.SetCamera( camera );
        state.mGuiModule.SetCamera( camera );

        if ( camera ) {
            const auto [viewportWidth, viewportHeight]{ camera->GetViewPort() };
            state.mDebugPasses.SetDisplayAspect( viewportHeight > 0.0f ? viewportWidth / viewportHeight : 0.0f );
        }
        state.mCameraPass.SetCamera( camera );
        state.mRenderPrepass.SetCamera( camera );
        state.mDecalModule.SetCamera( camera );
        state.mTextRendering.SetCamera( camera );

        for ( const auto &feature: state.mFeatures ) {
            feature->SetCamera( camera );
        }

        state.mShadowMapping.SetCamera( camera );
        state.mDebugOverlayModule.SetCamera( camera );
        state.mPostEffectsPasses.SetCamera( camera );
        state.mGeometryManagement.SetCamera( camera );
        state.mDisplayEffectsModule.SetCamera( camera );
        state.mDepthOfFieldModule.SetCamera( camera );
        state.mWaterSimulation.SetCamera( camera );
        state.mTerrainModule.SetCamera( camera );
        state.mGrassModule.SetCamera( camera );
        state.mHairModule.SetCamera( camera );
        state.mTransparencyModule.SetCamera( camera );
        state.mIndirectIlluminationModule.SetCamera( camera );
    }

    auto ForwardRenderer::GetEnvironmentScale() const -> core::f32 {
        return mEnvironment.mLightingEnabled ? mEnvironment.mIntensity : 0.0f;
    }

    auto ForwardRenderer::GetFrameDenoiserSettings() const -> DenoiserSettings {
        auto denoiser{ mSettings.mDenoiser };
        const auto &rayTracing{ mSettings.mRayTracing };
        denoiser.mValidation = mSettings.mView.mFinalImage == FinalImageType::eDenoiserValidation;
        denoiser.mEnabled &= rayTracing.mPathTracingEnabled || rayTracing.mGlobalIlluminationEnabled || rayTracing.mReflectionsEnabled;
        return denoiser;
    }

    // Pushes this frame's look, environment and settings into the modules.
    auto ForwardRenderer::ApplyFrameSettings( const SceneEnvironment &environment ) -> void {
        MKT_BEGIN_PROFILER();

        auto &state{ *mState };
        const auto look{ mInputs.mCamera ? mInputs.mCamera->GetLook() : scene::CameraLook{} };
        const auto background{ GetSceneBackground( look.mClearFlags ) };

        // Camera look.
        state.mGeometryShading.SetClearColor( rhi::Color{ look.mClearColor } );
        state.mGeometryShading.SetSkyboxBlur( look.mSkyboxBlur );
        state.mGeometryShading.SetRenderBackground( background );
        state.mAtmosModule.SetSkyVisible( background != SceneBackgroundType::eClearColor );

        state.mGeometryShading.SetGamma( look.mGamma );
        state.mCameraPass.SetGamma( look.mGamma );
        state.mPostEffectsPasses.SetGamma( look.mGamma );

        state.mGeometryShading.SetExposure( look.mExposure );
        state.mCameraPass.SetExposure( look.mExposure );
        state.mPostEffectsPasses.SetExposure( look.mExposure );
        state.mTonemapModule.SetExposure( look.mExposure );

        // World environment.
        state.mTonemapModule.SetToneMapping( environment.mToneMapper );
        state.mTonemapModule.SetDisplayOutput( mSettings.mDisplay );
        state.mGeometryShading.SetAmbientScale( environment.mIntensity );
        state.mGeometryShading.SetEnvironmentLightingEnabled( environment.mLightingEnabled );
        SetSkyboxMaterial( environment.mSkybox );

        // Quality settings that need no new graph.
        state.mShadowMapping.SetSoftShadowsEnabled( mSettings.mSoftShadowsEnabled );
        state.mShadowMapping.SetShadowMappDistance( mSettings.mShadowDistance );
        auto aberration{ mSettings.mChromaticAberration };
        aberration.mEnabled = aberration.mEnabled && !HasChromaticAberrationMaterial( mInputs.mWorld );
        state.mTonemapModule.SetChromaticAberration( aberration );
        state.mDepthOfFieldModule.SetQuality( mSettings.mDepthOfFieldQuality, mSettings.mVisualizeDepthOfField );
        state.mPostEffectsPasses.GetBloomSettings() = mSettings.mBloom;
        state.mPostEffectsPasses.SetInfiniteGridSettings( mSettings.mInfiniteGrid );
        const auto &occlusion{ mSettings.mAmbientOcclusion };
        state.mPostEffectsPasses.SetGtaoSettings( occlusion.mGtao );
        state.mPostEffectsPasses.SetCortaoSettings( occlusion.mCortao );
        state.mPostEffectsPasses.SetSsaoSettings( occlusion.mSsao );
        state.mGeometryShading.SetEnableSsao( occlusion.mMethod != AmbientOcclusionMethod::eNone );
        state.mGeometryShading.SetSsaoIntensity( occlusion.GetIntensity() );

        state.mGeometryManagement.SetCullingDebugCamera( mSettings.mVisualizeFrustum ? mInputs.mCullingDebugCamera : nullptr );
        state.mGeometryManagement.SetFrustumCullingEnabled( mSettings.mFrustumCullingEnabled );
        ApplyViewOptions();
    }

    auto ForwardRenderer::ApplyViewOptions() -> void {
        auto &state{ *mState };
        auto &graph{ *state.mFrameGraph };
        const auto &view{ mSettings.mView };
        const auto finalImage{ view.mFinalImage };

        // Output selection and the debug views it needs.
        state.mPresentationModule.SetFinalImageTarget( finalImage );
        state.mCameraPass.SetShadowDebugView( GetShadowDebugView( mSettings ) );
        state.mTonemapModule.SetLuminanceView( GetLuminanceView( finalImage ) );
        state.mDebugPasses.SetMeshletDebugViewEnabled( IsMeshletView( finalImage ), finalImage == FinalImageType::eMeshlets );
        state.mDebugPasses.SetOverdrawDebugViewEnabled( finalImage == FinalImageType::eOverdraw );
        state.mDebugOverlayModule.SetPostProcessVolumeDebugEnabled( finalImage == FinalImageType::ePostProcessVolumes );

        const bool aoDebug{ finalImage == FinalImageType::eRayTracedAmbientOcclusion };

        if ( state.mRayTracingPass ) {
            state.mRayTracingPass->SetAmbientOcclusionDebug( aoDebug );
        }

        if ( state.mPathTracing ) {
            state.mPathTracing->GetRayTracingModule().SetAmbientOcclusionDebug( aoDebug );
        }

        // The wireframe pass serves both the overlay and the wireframe output.
        SetPassEnabled( graph, kWireframePass, finalImage == FinalImageType::eWireframe || view.mWireframeOverlay );
        state.mGeometryShading.SetMergeWireframeToFinalOutput( view.mWireframeOverlay );
        SetPassEnabled( graph, kInfiniteGridPass, view.mInfiniteGrid );

        // Outlines: the scene's own in every view, the selection where the editor names one.
        state.mReflectionProbeModule.SetDebug( GetReflectionProbeDebugView( finalImage ), view.mSelection );
        state.mSceneOutlines.GetSet().SetComponents( mInputs.mWorld );
        state.mSelectionOutline.GetSet().SetSelection( mInputs.mWorld, view.mSelection,
            { .mColor = mSettings.mSelectionOutlineColor, .mWidth = mSettings.mSelectionOutlineWidth } );

        // Editor overlays.
        const bool infoOverlay{ IsInfoOverlayShown( view ) };
        state.mDebugPasses.SetInfoOverlayEnabled( infoOverlay );
        state.mDebugPasses.SetInfoOverlayCorner( view.mInfoOverlayCorner );
        graph.GetGpuProfiler().SetPassSampling( infoOverlay ? kInfoOverlayPassTimingInterval : 0u );
        state.mDebugOverlayModule.GetPhysicsSettings() = view.mPhysicsDebug;
        state.mDebugOverlayModule.GetSceneVolumeSettings() = view.mSceneVolumes;

        state.mMousePickingModule.SetDropHover( view.mHoverHighlight );

        const auto armatureMode{ view.mEditorOverlays ? view.mArmatureDebugMode : ArmatureDebugMode::eDisabled };
        const bool meshesVisible{ armatureMode != ArmatureDebugMode::eArmatureOnly };
        state.mDebugPasses.SetArmatureMode( armatureMode );
        state.mGeometryManagement.SetMeshesVisible( meshesVisible );

        if ( state.mRayTracingPass ) {
            state.mRayTracingPass->SetMeshesVisible( meshesVisible );
        }

        if ( state.mPathTracing ) {
            state.mPathTracing->GetRayTracingModule().SetMeshesVisible( meshesVisible );
        }

        // Armature-only hides the procedural draws and restores each one's state after;
        // simulations, background, grid, lights and UI keep running.
        const auto hide = [&]( core::cstr name ) {
            if ( !graph.IsPassPresent( name ) ) {
                return;
            }

            if ( !meshesVisible ) {
                if ( !state.mArmatureMeshesHidden ) {
                    state.mArmatureHiddenPasses[name] = graph.GetNodeControl().mNodes.at( name ).mIsAlive;
                }

                graph.DisablePass( name );
            }
            else if ( state.mArmatureMeshesHidden && state.mArmatureHiddenPasses[name] ) {
                graph.EnablePass( name );
            }
        };

        for ( const auto name: kSurfacePasses ) {
            hide( name );
        }

        for ( const auto &feature: state.mFeatures ) {
            for ( const auto name: feature->GetSurfacePasses() ) {
                hide( name );
            }
        }

        state.mArmatureMeshesHidden = !meshesVisible;

        // The G-buffer geometry pass is optional in path tracing: material previews,
        // raster-lit terrain and post-process materials reading normals need it.
        const bool materialPreview{ finalImage == FinalImageType::eGBuffer_Color || finalImage == FinalImageType::eGBuffer_Emissive ||
                                    finalImage == FinalImageType::eGBuffer_Normals || finalImage == FinalImageType::eGBuffer_Position ||
                                    GetReflectionProbeDebugView( finalImage ) != ReflectionProbeDebugView::eNone };
        const auto *scene{ mInputs.mWorld };
        const bool landscapeReceiver{ scene && scene->HasAny<scene::LandscapeComponent>() };
        const bool postProcessNormals{ state.mPostEffectsPasses.GetSceneNormalsRequired( scene ) };
        state.mRenderPrepass.SetGBufferGeometryEnabled( !state.mKey.mPathTracing || materialPreview || landscapeReceiver || postProcessNormals );
    }

    auto ForwardRenderer::SetSkyboxMaterial( material::MaterialHandle material ) -> void {
        MKT_BEGIN_PROFILER();

        auto &state{ *mState };
        auto *skybox{ material ? core::checked_cast<material::SkyboxMaterial *>( material.GetPtr() ) : nullptr };

        if ( skybox && !skybox->HasRequiredTextures() ) {
            material = material::MaterialHandle::CreateEmpty();
            skybox = nullptr;
        }

        eastl::array<rhi::TextureHandle, 6> textures{};
        const auto type{ skybox ? skybox->GetType() : material::SkyboxType::eEquirectangular };

        if ( skybox ) {
            if ( type == material::SkyboxType::eEquirectangular ) {
                textures[0] = skybox->GetEquirectangular();
            }
            else {
                for ( core::usize face{}; face < textures.size(); ++face ) {
                    textures[face] = skybox->GetFace( static_cast<material::SkyboxFace>( face ) );
                }
            }
        }

        // Rebuild the expensive maps only when their inputs change, including edits to the
        // same material. Ambient strength and camera clear flags do not change them.
        if ( state.mSkyboxStateInitialized && material == state.mSkyboxMaterial && type == state.mSkyboxType &&
             textures == state.mSkyboxTextures && ( !material || material->GetGraph()->GetRevision() == state.mSkyboxGraphRevision ) ) {
            return;
        }

        state.mSkyboxStateInitialized = true;
        state.mSkyboxMaterial = material;
        state.mSkyboxGraphRevision = material ? material->GetGraph()->GetRevision() : 0;
        state.mSkyboxType = type;
        state.mSkyboxTextures = textures;

        auto &graph{ *state.mFrameGraph };

        if ( material.IsEmpty() ) {
            // Derived maps belong to the previous environment. Keep them dormant until a
            // valid replacement schedules regeneration.
            state.mGeometryShading.SetSkyboxMaterial( material::MaterialHandle::CreateEmpty() );
            state.mGeometryShading.SetSkyboxPassesEnabled( graph, false );
            graph.DisablePass( kPrefilterPass );
            graph.DisablePass( kIrradiancePass );
            return;
        }

        // These passes sleep after every run; waking them runs them once more.
        state.mGeometryShading.SetSkyboxMaterial( material );
        graph.EnablePass( kPrefilterPass );
        graph.EnablePass( kIrradiancePass );
        state.mGeometryShading.SetSkyboxPassesEnabled( graph, true );
    }

    auto ForwardRenderer::GetEnvironmentFaces() const -> eastl::array<rhi::TextureHandle, 6> {
        eastl::array<rhi::TextureHandle, 6> textures{};

        if ( mState->mSkyboxType == material::SkyboxType::eCubeFaces ) {
            constexpr material::SkyboxFace faces[]{ material::SkyboxFace::eRight, material::SkyboxFace::eLeft,
                material::SkyboxFace::eTop, material::SkyboxFace::eBottom, material::SkyboxFace::eBack, material::SkyboxFace::eFront };

            for ( core::u32 face{}; face < rhi::kMaxCubeFaces; ++face ) {
                textures[face] = mState->mSkyboxTextures[static_cast<core::usize>( faces[face] )];
            }
        }

        return textures;
    }

    auto ForwardRenderer::Render() -> void {
        MKT_BEGIN_PROFILER();

        if ( !mViewPrepared || !mState->mFrameGraph ) {
            return;
        }

        auto &state{ *mState };
        const auto *scene{ mInputs.mWorld };
        const auto environmentScale{ GetEnvironmentScale() };

        // Here, on the state that renders: a rebuilt state may have replaced the prepared one.
        state.mPresentationModule.SetRadianceTarget( mInputs.mRadianceTarget, mInputs.mRadianceTargetInitialized );
        state.mGeometryManagement.SetStaticActorsOnly( mInputs.mStaticActorsOnly );

        if ( state.mVolumeModule.Prepare( scene, mInputs.mCamera, environmentScale ) ) {
            if ( state.mPathTracing ) {
                state.mPathTracing->GetRayTracingModule().ResetAccumulation();
            }

            if ( state.mRayTracingPass ) {
                state.mRayTracingPass->ResetAccumulation();
            }
        }

        if ( state.mRayTracingPass ) {
            state.mRayTracingPass->SetVolumeCount( state.mVolumeModule.GetCount() );
        }

        const auto environment{ state.mSkyboxType == material::SkyboxType::eEquirectangular
            ? state.mSkyboxTextures[0] : rhi::TextureHandle::CreateEmpty() };

        if ( state.mKey.mPathTracing ) {
            if ( !PreparePathTracingFrame( environment, environmentScale ) ) {
                return;
            }
        }
        else {
            PrepareRasterFrame( environment, environmentScale );
        }

        // Takes effect from this frame; scheduling is rebuilt every Execute().
        state.mFrameGraph->SetAsyncComputeEnabled( mSettings.mAsyncComputeEnabled );
        state.mFrameGraph->SetReadBarrierMergingEnabled( mSettings.mReadBarrierMergingEnabled );
        state.mFrameGraph->SetBarrierGroupingEnabled( mSettings.mBarrierGroupingEnabled );
        state.mFrameGraph->SetPassReorderingEnabled( mSettings.mPassReorderingEnabled );
        state.mFrameGraph->SetWorkloadBatchingEnabled( mSettings.mWorkloadBatchingEnabled );
        state.mFrameGraph->SetFineGrainedBarriersEnabled( mSettings.mFineGrainedBarriersEnabled );
        state.mGeometryManagement.ExecuteWorldGraph( RenderSystem::Get().GetFrameIndex() );

        if ( !mCaptureFile.IsEmpty() && state.mCaptureModule.Arm( *state.mFrameGraph, mCaptureFile ) ) {
            mCaptureFile = {};
        }

        if ( mReferenceCaptureRequested ) {
            mReferenceCaptureRequested = false;

            if ( !state.mReferenceCapture.Arm( *state.mFrameGraph ) ) {
                MKT_CORE_LOGGER_ERROR( "Reference capture is already in flight." );
            }
        }

        state.mFrameGraph->Execute();

        if ( !state.mKey.mPathTracing ) {
            state.mWaterSimulation.CommitSimulation();
        }

        state.mFrameGraph->ExecuteReadbacks();

        // The path tracer's automatic sample budget fills the GPU frame time the profiler measured.
        if ( state.mPathTracing ) {
            if ( const auto &timing{ state.mFrameGraph->GetGpuProfiler().GetSnapshot() }; timing.mHasTiming ) {
                state.mPathTracing->GetRayTracingModule().SetMeasuredFrameTime( timing.mFrameMilliseconds, timing.mSubmission );
            }
        }

        mHasSceneOutput = true;
    }

    auto ForwardRenderer::PreparePathTracingFrame( const rhi::TextureHandle &environment, const core::f32 environmentScale ) -> bool {
        const auto *camera{ mInputs.mCamera };

        if ( !camera ) {
            return false;
        }

        auto &state{ *mState };
        auto &pathTracing{ *state.mPathTracing };
        const auto *scene{ mInputs.mWorld };
        const auto look{ camera->GetLook() };

        const bool atmosphereChanged{ state.mAtmosModule.Prepare( scene, *state.mFrameGraph ) };
        PrepareSurfaceEnvironmentFrame( atmosphereChanged );

        // Fog volumes and clouds are the specialized path tracer's volume feature
        // ( PathShaderSpecialization ). Clouds are traced through their own density, so a change
        // there restarts accumulation as a volume change does.
        const auto clouds{ state.mKey.mCloudVolumes ? state.mCloudsModule.GetCloudCount() : 0u };
        pathTracing.GetRayTracingModule().SetVolumeCount( state.mVolumeModule.GetCount() + clouds );

        if ( state.mKey.mCloudVolumes && state.mCloudsModule.HasDensityChanged() ) {
            pathTracing.GetRayTracingModule().ResetAccumulation();
        }

        const auto &atmosphere{ state.mFrameGraph->GetOrCreate<AtmosphereModuleInfo>() };
        pathTracing.SetAtmosphere( state.mAtmosModule.IsEnabled() ? &state.mAtmosModule.GetData() : nullptr,
            { state.mFrameGraph->GetTexture( atmosphere.mTransmittance ),
                state.mFrameGraph->GetTexture( atmosphere.mMultipleScattering ),
                state.mFrameGraph->GetTexture( atmosphere.mSkyView ) } );
        pathTracing.SetBackground( GetSceneBackground( look.mClearFlags ), look.mSkyboxBlur );
        pathTracing.SetEnvironmentFaces( GetEnvironmentFaces() );

        // A distant cloud must not disable denoising for every visible solid: raygen rejects
        // only primary segments that hit a medium. A sampled lens still has no single
        // surface guide for the whole view.
        auto denoiser{ mSettings.mDenoiser };
        denoiser.mValidation = mSettings.mView.mFinalImage == FinalImageType::eDenoiserValidation;
        denoiser.mEnabled &= denoiser.mBackend != DenoiserBackend::eNrd ||
                             !( camera->GetDepthOfFieldSettings().mEnabled && !camera->IsOrthographic() );
        pathTracing.GetRayTracingModule().SetDenoiserSettings( denoiser );
        pathTracing.GetRayTracingModule().SetShutterOpen( mInputs.mShutterOpen );
        pathTracing.Prepare( scene, camera, mSettings.mRayTracing, environment, environmentScale, look.mExposure, look.mGamma );
        state.mDenoiserModule.SetSettings( denoiser );
        state.mDenoiserModule.Prepare( scene, camera, pathTracing.GetRayTracingModule() );
        return true;
    }

    auto ForwardRenderer::PrepareRasterFrame( const rhi::TextureHandle &environment, const core::f32 environmentScale ) -> void {
        MKT_BEGIN_PROFILER();

        auto &state{ *mState };
        const auto *scene{ mInputs.mWorld };
        const auto *camera{ mInputs.mCamera };

        state.mShadowMapping.SetScene( scene );
        state.mIndirectIlluminationModule.SetSettings( mSettings.mScreenSpaceReflections );
        state.mTransparencyModule.SetSettings( mSettings.mTransparency );
        state.mIndirectIlluminationModule.Prepare( scene, camera, state.mRayTracingPass && mSettings.mRayTracing.mReflectionsEnabled );

        const bool atmosphereChanged{ state.mAtmosModule.Prepare( scene, *state.mFrameGraph ) };

        if ( auto *rayTracing{ state.mRayTracingPass.get() } ) {
            const auto &atmosphere{ state.mFrameGraph->GetOrCreate<AtmosphereModuleInfo>() };
            const auto look{ camera ? camera->GetLook() : scene::CameraLook{} };
            rayTracing->SetAtmosphere( state.mAtmosModule.IsEnabled() ? &state.mAtmosModule.GetData() : nullptr,
                { state.mFrameGraph->GetTexture( atmosphere.mTransmittance ),
                    state.mFrameGraph->GetTexture( atmosphere.mMultipleScattering ),
                    state.mFrameGraph->GetTexture( atmosphere.mSkyView ) } );
            rayTracing->SetEnvironmentFaces( GetEnvironmentFaces() );

            auto raySettings{ mSettings.mRayTracing };

            if ( const auto *sky{ scene ? scene->GetSkyLight() : nullptr };
                 raySettings.mAmbientOcclusionEnabled && sky && sky->IsEnabled() && sky->IsOcclusionEnabled() ) {
                // Honor the renderer's AO selection. Animated geometry resets progressive
                // history, so a sky light must not slip raw visibility samples into raster.
                raySettings.mUseCosineWeightedAoSampling = true;
                raySettings.mAoMaxDistance = sky->GetOcclusionDistance();
                raySettings.mAoSamplesPerFrame = sky->GetOcclusionSamplesPerFrame();
            }

            auto denoiser{ mSettings.mDenoiser };
            denoiser.mValidation = mSettings.mView.mFinalImage == FinalImageType::eDenoiserValidation;
            rayTracing->SetDenoiserSettings( denoiser );
            rayTracing->Prepare( scene, camera, raySettings, environment, environmentScale, look.mExposure, look.mGamma );
            state.mDenoiserModule.SetSettings( denoiser );
            state.mDenoiserModule.Prepare( scene, camera, *rayTracing );
        }

        PrepareSurfaceEnvironmentFrame( atmosphereChanged );
    }

    auto ForwardRenderer::PrepareSurfaceEnvironmentFrame( const bool atmosphereChanged ) -> void {
        auto &state{ *mState };
        const auto *scene{ mInputs.mWorld };
        const bool atmosphereEnabled{ state.mAtmosModule.IsEnabled() };

        if ( state.mKey.mCloudVolumes ) {
            state.mCloudsModule.SetSettings( mSettings.mClouds );
            state.mCloudsModule.Prepare( scene, mInputs.mCamera, atmosphereEnabled ? &state.mAtmosModule.GetData() : nullptr,
                scene && scene->GetAtmosphereSettings().mAerialPerspective );
        }

        state.mGeometryShading.SetAtmosphereEnabled( atmosphereEnabled );

        if ( atmosphereEnabled ) {
            // The atmosphere owns image-based lighting until the source changes back:
            // never project an unrelated panorama over its generated cubemap.
            state.mGeometryShading.SetEnvironmentLightingEnabled( true );
            state.mGeometryShading.SetAmbientScale( mEnvironment.mIntensity );
            state.mGeometryShading.SetSkyboxPassesEnabled( *state.mFrameGraph, false );
            SetPassEnabled( *state.mFrameGraph, kPrefilterPass, atmosphereChanged );
            SetPassEnabled( *state.mFrameGraph, kIrradiancePass, atmosphereChanged );
        }
        else if ( atmosphereChanged ) {
            // Both sources share the filtered targets: restore the map after leaving the
            // atmosphere, even if its asset did not change.
            state.mSkyboxStateInitialized = false;
            SetSkyboxMaterial( state.mSkyboxMaterial );
            state.mGeometryShading.SetEnvironmentLightingEnabled(
                scene && scene->GetEnvironmentLightingSource() == scene::EnvironmentLightingSource::eEnvironmentMap );
        }
    }

    // Settings and output.

    auto ForwardRenderer::ApplySettings( SceneRenderSettings settings ) -> void {
        settings.Sanitize();

        const bool rayTracing{ HasRayTracingPipelines() };
        settings.mRayTracing.mPathTracingEnabled &= rayTracing;
        settings.mRayTracing.mShadowsEnabled &= rayTracing;
        settings.mRayTracing.mReflectionsEnabled &= rayTracing;
        settings.mRayTracing.mGlobalIlluminationEnabled &= rayTracing;
        settings.mRayTracing.mAmbientOcclusionEnabled &= rayTracing;

        // The highest supported sample count no greater than requested; support can have gaps.
        const auto maximum{ mDevice->GetMaxSceneMultisampling() };

        if ( core::as<core::u32>( settings.mMultisampling ) > core::as<core::u32>( maximum ) ) {
            settings.mMultisampling = maximum;
        }

        while ( settings.mMultisampling != rhi::Multisampling::eMsaaX1 && !mDevice->SupportsSceneMultisampling( settings.mMultisampling ) ) {
            settings.mMultisampling = core::as<rhi::Multisampling>( core::as<core::u32>( settings.mMultisampling ) - 1 );
        }

        // Guide images are an output choice; the denoiser then needs its guide passes.
        settings.mDenoiser.mReconstructionGuides = IsReconstructionGuideView( settings.mView.mFinalImage );
        mSettings = settings;
    }

    auto ForwardRenderer::GetSettings() const -> SceneRenderSettings {
        return mSettings;
    }

    auto ForwardRenderer::GetFinalImage() -> rhi::TextureHandle {
        MKT_BEGIN_PROFILER();

        if ( !mHasSceneOutput || !mState->mFrameGraph || ( mState->mPathTracing && !mState->mPathTracing->IsReady() ) ) {
            return rhi::TextureHandle::CreateEmpty();
        }

        return mState->mPresentationModule.GetFinalImage( *mState->mFrameGraph );
    }

    auto ForwardRenderer::GetRenderResolution() const -> rhi::RenderResolution {
        return mState->mTargetResolution;
    }

    auto ForwardRenderer::IsPreparing() const -> bool {
        return mPendingRenderState != nullptr;
    }

    auto ForwardRenderer::IsRenderAvailable() const -> bool {
        return mState->mFrameGraph != nullptr;
    }

    auto ForwardRenderer::ResetPathAccumulation() -> void {
        if ( mState->mPathTracing ) {
            mState->mPathTracing->ResetAccumulation();
            mState->mPathTracing->GetRayTracingModule().ResetReconstructionHistory();
        }

        ++mSettings.mDenoiser.mResetRevision;
    }

    auto ForwardRenderer::InvalidateSceneOutput() -> void {
        mHasSceneOutput = false;
        CancelPick();
        ResetPathAccumulation();

        if ( mState->mRayTracingPass ) {
            mState->mRayTracingPass->ResetAccumulation();
            mState->mRayTracingPass->ResetReconstructionHistory();
        }
    }

    // IScenePicking.

    auto ForwardRenderer::RequestPick( const ReadPixelViewportInfo &viewport, eastl::span<const core::u64> behind ) -> bool {
        return mHasSceneOutput && mState->mFrameGraph && mState->mFrameGraph->IsPassPresent( kSelectionPass ) &&
               mLastRenderedScene && mState->mMousePickingModule.RequestPixel( viewport, behind );
    }

    auto ForwardRenderer::GetPickResult() -> eastl::optional<core::u32> {
        return mState->mMousePickingModule.GetPickResult();
    }

    auto ForwardRenderer::CancelPick() -> void {
        mState->mMousePickingModule.CancelPendingPick();
    }

    auto ForwardRenderer::ReadSelectionRectangle( const ReadPixelViewportInfo &first, const ReadPixelViewportInfo &last ) const -> eastl::vector<core::u32> {
        return mState->mMousePickingModule.ReadRectangle( first, last );
    }

    // ISceneDiagnostics.

    auto ForwardRenderer::GetStatistics() const -> FrameGraphStatistics {
        return mState->mFrameGraph ? mState->mFrameGraph->GetStatistics() : FrameGraphStatistics{};
    }

    auto ForwardRenderer::GetShadowDiagnostics() const -> const ShadowDiagnostics & {
        return mState->mShadowMapping.GetDiagnostics();
    }

    auto ForwardRenderer::GetDecalDiagnostics() const -> DecalDiagnostics {
        return mState->mDecalModule.GetDiagnostics();
    }

    auto ForwardRenderer::GetSharedMaterialCount() const -> core::usize {
        return mState->mGeometryManagement.GetSharedMaterialCount();
    }

    auto ForwardRenderer::GetPhysicsDebugLineCount() const -> core::u32 {
        return mState->mDebugOverlayModule.GetPhysicsLineCount();
    }

    auto ForwardRenderer::GetDroppedPhysicsDebugLineCount() const -> core::usize {
        return mState->mDebugOverlayModule.GetDroppedPhysicsLineCount();
    }

    auto ForwardRenderer::GetPathSampleCount() const -> core::u32 {
        return mState->mPathTracing ? mState->mPathTracing->GetSampleCount() : 0u;
    }

    auto ForwardRenderer::IsDenoiserActive() const -> bool {
        return mState->mDenoiserModule.IsActive();
    }

    auto ForwardRenderer::GetPathShaderState() const -> PathShaderState {
        if ( mState->mPathTracing ) {
            return mState->mPathTracing->GetRayTracingModule().GetShaderState();
        }

        return mState->mRayTracingPass ? mState->mRayTracingPass->GetShaderState() : PathShaderState::eUniversal;
    }

    auto ForwardRenderer::GetRenderStateError() const -> const eastl::string & {
        return mRenderStateError;
    }

    auto ForwardRenderer::GetRayTracingError() const -> const eastl::string & {
        static const eastl::string empty{};

        if ( const auto &error{ mState->mDenoiserModule.GetError() }; !error.empty() ) {
            return error;
        }

        if ( mState->mPathTracing ) {
            return mState->mPathTracing->GetError();
        }

        return mState->mRayTracingPass ? mState->mRayTracingPass->GetError() : empty;
    }

    auto ForwardRenderer::GetTraceDimensions() const -> core::uint2 {
        return mState->mTraceDimensions;
    }

    auto ForwardRenderer::GetStatisticsRows() const -> eastl::vector<InfoOverlayRow> {
        if ( !mState || !mState->mFrameGraph ) {
            return {};
        }

        return mState->mDebugPasses.BuildInfoOverlay( *mState->mFrameGraph );
    }

    // ISceneCapture.

    auto ForwardRenderer::RequestCapture( const filesystem::Path &file ) -> bool {
        if ( !mCaptureFile.IsEmpty() ) {
            return false;
        }

        mCaptureFile = file;
        return true;
    }

    auto ForwardRenderer::RequestReferenceCapture() -> bool {
        if ( mReferenceCaptureRequested ) {
            return false;
        }

        mReferenceCaptureRequested = true;
        return true;
    }

    auto ForwardRenderer::TakeReferenceCapture() -> eastl::optional<ReferenceImage> {
        return mState ? mState->mReferenceCapture.Take() : eastl::optional<ReferenceImage>{};
    }

    // IGraphInspection.

    auto ForwardRenderer::GetNodeControl() const -> const FGNodeControl & {
        static const FGNodeControl empty{};
        return mState->mFrameGraph ? mState->mFrameGraph->GetNodeControl() : empty;
    }

    auto ForwardRenderer::GetPassStatistics() const -> const ankerl::unordered_dense::map<eastl::string, FGNodeStatistics> & {
        static const ankerl::unordered_dense::map<eastl::string, FGNodeStatistics> empty{};
        return mState->mFrameGraph ? mState->mFrameGraph->GetStatisticsManager().GetStatistics() : empty;
    }

    auto ForwardRenderer::GetGpuProfiler() const -> GpuQueryProfiler * {
        return mState->mFrameGraph ? MKT_ADDRESSOF( mState->mFrameGraph->GetGpuProfiler() ) : nullptr;
    }
}// namespace mikoto::renderer
