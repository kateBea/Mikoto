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
#include <Core/Profiler.hh>

#include <Memory/HeapAllocator.hh>

#include <Logging/Logger.hh>

#include <Material/SkyboxMaterial.hh>

#include <Scene/SceneCamera.hh>
#include <Scene/World.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/RenderContext.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Rhi/Utility.hh>
#include <Renderer/CompatibilityRenderer/CompatibilityFeature.hh>
#include <Renderer/CompatibilityRenderer/CompatibilityRenderer.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityBloomModule.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityCanvasModule.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityEnvironmentModule.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityFrameModule.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityGeometryModule.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityMeshArena.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityPostProcessModule.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilitySelectionModule.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityUserShaderModule.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityShadowModule.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityTextModule.hh>
#include <Renderer/ForwardRenderer/Passes/GameUiModule.hh>
#include <Renderer/Postprocess/SceneBloom.hh>

namespace mikoto::renderer {
    static constexpr eastl::string_view kScenePass{ "Compatibility.Scene" };
    static constexpr eastl::string_view kOutputPass{ "Compatibility.Output" };

    // Material textures: trilinear, anisotropic, repeating.
    static constexpr core::f32 kMaterialMipLevels{ 32.0f };
    static constexpr core::f32 kMaterialAnisotropy{ 8.0f };

    struct CompatibilityRenderer::Passes {
        CompatibilityMeshArena mMeshes{};
        CompatibilityFrameModule mFrame{};
        CompatibilityEnvironmentModule mEnvironment{};
        CompatibilityGeometryModule mGeometry{};
        CompatibilityShadowModule mShadows{};
        CompatibilityCanvasModule mCanvas{};
        CompatibilityTextModule mText{};
        CompatibilityBloomModule mBloom{};
        CompatibilityUserShaderModule mUserShaders{};
        CompatibilitySelectionModule mSelection{};
        CompatibilityPostProcessModule mPostProcess{};
        eastl::optional<GameUiModule> mGameUi{};// of the view's size
        eastl::vector<eastl::unique_ptr<ICompatibilityFeature>> mFeatures{ CompatibilityFeatureRegistry::Create() };
    };

    CompatibilityRenderer::CompatibilityRenderer( const SceneRendererCreateInfo &createInfo )
        : mDevice{ createInfo.mDevice },
          mGpuView{ RenderSystem::Get()->GetContext()->GetGpuProfiler().AddView( createInfo.mName ) },
          mFlags{ createInfo.mFlags } {
        mSettings.mQuality = createInfo.mQuality;
    }

    CompatibilityRenderer::~CompatibilityRenderer() = default;

    auto CompatibilityRenderer::Initialize() -> void {
        MKT_BEGIN_PROFILER();

        if ( mPasses ) {
            return;
        }

        mPasses = eastl::make_unique<Passes>();
        mPasses->mSelection.SetDevice( mDevice );
    }

    auto CompatibilityRenderer::Shutdown() -> void {
        // The graph's callbacks point into the modules: it goes first.
        mGraph.reset();
        mPasses.reset();
        mTargets = {};
        mGraphKey = {};
        mFailedKey.reset();
        mHasSceneOutput = false;
        mViewPrepared = false;
        mInputs = {};
        mEnvironment = {};
    }

    auto CompatibilityRenderer::GetGraphKey() const -> GraphKey {
        const auto [width, height]{ rhi::InferDimensions( mSettings.mQuality.mResolution, 0 ) };

        return GraphKey{
            .mSize = { width, height },
            .mShadowResolution = CompatibilityShadowModule::GetResolution( mSettings.mQuality.mShadowQuality ),
            // The only smoothing there is here, so it stands in for all the others.
            .mSmaa = mSettings.mQuality.mAntiAliasing != AntiAliasing::eNone,
            .mBloom = mSettings.mQuality.mBloom,
            .mAberration = mSettings.mChromaticAberration.IsActive(),
            .mEffects = mInputs.mWorld && ScreenEffects::HasAny( *mInputs.mWorld ),
            .mGameUiLayers = mGraphKey.mGameUiLayers || GameUiModule::RequiresLayers( mInputs.mUiTarget ),
        };
    }

    auto CompatibilityRenderer::BuildGraph( const GraphKey &key ) -> void {
        MKT_BEGIN_PROFILER();

        mGraph.reset();
        mHasSceneOutput = false;
        mPasses->mSelection.Cancel();

        auto graph{ FrameGraph::Create( mDevice, RenderSystem::Get().GetShaderLibrary() ) };
        graph->SetGpuProfiler( RenderSystem::Get()->GetContext()->GetGpuProfiler(), mGpuView );

        if ( graph->IsBindless() ) {
            MKT_CORE_LOGGER_WARN( "The compatibility renderer runs on a bindless device; it still binds fixed slots." );
        }

        mGraph = eastl::move( graph );
        mTargets = CompatibilityTargets{
            .mSize = { .mWidth = key.mSize.x, .mHeight = key.mSize.y },
            .mShadowResolution = key.mShadowResolution,
            .mSmaaEnabled = key.mSmaa,
            .mAberrationEnabled = key.mAberration,
            .mBloomEnabled = key.mBloom,
        };

        auto &graphRef{ *mGraph };
        auto &passes{ *mPasses };
        const auto sceneTarget{ rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource };

        mTargets.mSceneColor = graphRef.Create( FGTextureDescription{}
            .SetName( "Compatibility.SceneColor" )
            .SetWidth( key.mSize.x )
            .SetHeight( key.mSize.y )
            .SetFormat( kCompatibilitySceneFormat )
            .SetUsage( sceneTarget ) );
        mTargets.mSceneDepth = graphRef.Create( FGTextureDescription{}
            .SetName( "Compatibility.SceneDepth" )
            .SetWidth( key.mSize.x )
            .SetHeight( key.mSize.y )
            .SetFormat( kCompatibilityDepthFormat )
            .SetUsage( rhi::TextureUsageFlagsBits::DepthTarget | rhi::TextureUsageFlagsBits::ShaderResource ) );
        mTargets.mClampSampler = graphRef.Create( FGSamplerDescription{}
            .SetName( "Compatibility.ClampSampler" )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eClampToEdge ) );
        mTargets.mMaterialSampler = graphRef.Create( FGSamplerDescription{}
            .SetName( "Compatibility.MaterialSampler" )
            .SetMipLevels( kMaterialMipLevels )
            .SetMaxAnisotropy( kMaterialAnisotropy )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eRepeat ) );

        passes.mMeshes.Register( graphRef, mTargets );
        passes.mGeometry.Register( graphRef, passes.mMeshes );
        passes.mEnvironment.Register( graphRef, mTargets );
        passes.mShadows.Register( graphRef, mTargets, passes.mGeometry, passes.mEnvironment );
        passes.mText.Register( graphRef, mTargets );
        passes.mUserShaders.Register( graphRef );

        for ( const auto &feature: passes.mFeatures ) {
            feature->Register( graphRef );
        }

        RegisterScenePass();

        if ( key.mEffects ) {
            passes.mUserShaders.RegisterEffects( graphRef, mTargets, material::PostProcessStage::eBeforeToneMapping, mTargets.mSceneColor, kCompatibilitySceneFormat );
        }

        if ( key.mBloom ) {
            passes.mBloom.Register( graphRef, mTargets );
        }

        passes.mPostProcess.Register( graphRef, mTargets );

        const auto display{ CompatibilityPostProcessModule::GetDisplay( mTargets ) };

        if ( key.mEffects ) {
            passes.mUserShaders.RegisterEffects( graphRef, mTargets, material::PostProcessStage::eAfterToneMapping, display, kCompatibilityOutputFormat );
        }

        passes.mCanvas.Register( graphRef, mTargets, display );
        passes.mText.RegisterScreenText( graphRef, mTargets, display );
        passes.mGameUi.emplace( key.mSize );
        passes.mGameUi->RegisterUploadPass( graphRef );
        passes.mGameUi->RegisterRenderPass( graphRef, display, mTargets.mSceneDepth, key.mGameUiLayers );
        passes.mSelection.Register( graphRef, mTargets, display,
            passes.mGeometry, passes.mEnvironment, passes.mFrame );
        RegisterOutput();
        graphRef.Compile();
        mGraphKey = key;
    }

    auto CompatibilityRenderer::RegisterScenePass() -> void {
        auto task{ FGTask::Raster( kScenePass, kPassGroup ) };
        CompatibilityEnvironmentModule::DeclareReads( task, mTargets );
        mPasses->mGeometry.DeclareMeshReads( task );
        mPasses->mText.DeclareReads( task );
        mPasses->mUserShaders.DeclareReads( task );

        for ( const auto &feature: mPasses->mFeatures ) {
            feature->DeclareReads( task );
        }

        mGraph->AddTask( task
            .Samples( mTargets.mShadowMap )
            .DepthAttachment( mTargets.mSceneDepth )
            .ColorAttachment( mTargets.mSceneColor )
            .Executes( [this]( RasterContext &context ) {
                const auto &frame{ mPasses->mFrame.GetConstants() };

                // Sky and meshes share the HDR targets, cleared once to transparent: the tone
                // mapper shows the clear color where nothing was drawn.
                BeginCompatibilityTarget( context, mTargets.mSceneColor, mTargets.mSceneDepth, mTargets.mSize );

                if ( mSceneView.mDrawSky ) {
                    mPasses->mEnvironment.DrawSkybox( context, mTargets, frame );
                }

                if ( mSceneView.mDrawGeometry ) {
                    mPasses->mGeometry.DrawScene( context, mTargets, mPasses->mEnvironment, frame, mSceneView.mShadowed );
                }

                mPasses->mUserShaders.DrawScene( context, mTargets );

                for ( const auto &feature: mPasses->mFeatures ) {
                    feature->Draw( context, { .mTargets = mTargets, .mEnvironment = mPasses->mEnvironment, .mFrame = frame } );
                }

                mPasses->mText.DrawWorldText( context, mTargets );

                context.EndRender();
            } ) );
    }

    auto CompatibilityRenderer::RegisterOutput() -> void {
        const auto display{ CompatibilityPostProcessModule::GetDisplay( mTargets ) };
        auto task{ FGTask::Raster( kOutputPass, kOutputPassGroup ) };

        // Leaves every image the viewport may show ready to sample outside the graph.
        task.Samples( mTargets.mToneMapped ).Samples( display ).Samples( mTargets.mOutline ).Samples( mTargets.mSelection );
        mGraph->MarkOutput( mTargets.mToneMapped );
        mGraph->MarkOutput( display );
        mGraph->MarkOutput( mTargets.mOutline );
        mGraph->MarkOutput( mTargets.mSelection );

        mGraph->AddTask( task
            .KeepAlive()
            .Executes( []( RasterContext & ) {
            } ) );
    }

    auto CompatibilityRenderer::GetBloom() -> BloomSettings {
        const BloomSettings project{ mSettings.mBloom, mSettings.mQuality.mBloom };
        return GetViewBloom( mInputs.mWorld, mInputs.mCamera, project, mVolumes ).value_or( project );
    }

    auto CompatibilityRenderer::PrepareFrame() -> bool {
        auto &passes{ *mPasses };
        auto &graph{ *mGraph };
        const auto *scene{ mInputs.mWorld };
        const auto *camera{ mInputs.mCamera };
        const bool drawScene{ camera && scene };
        const auto &view{ mSettings.mView };
        const auto look{ camera ? camera->GetLook() : scene::CameraLook{} };
        const auto background{ GetSceneBackground( look.mClearFlags ) };

        passes.mEnvironment.Prepare( graph, scene, dynamic_cast<const material::SkyboxMaterial *>( mEnvironment.mSkybox.GetPtr() ),
            mEnvironment.mIntensity,
            background == SceneBackgroundType::ePrefilterMap ? look.mSkyboxBlur : 0.0f );
        passes.mEnvironment.PrepareProbes( scene, camera->GetPosition(), mSettings.mRayTracing.mIndirectLighting != IndirectLighting::eEnvironment );
        const auto &environment{ passes.mEnvironment.GetEnvironment() };
        bool shadowed{};

        if ( drawScene ) {
            scene->UpdateStreamingView( this, *camera, false );
            auto &selection{ passes.mSelection.GetSelection() };
            auto &outlines{ passes.mSelection.GetSceneOutlines() };
            selection.SetSelection( scene, view.mSelection, { .mColor = mSettings.mSelectionOutlineColor, .mWidth = mSettings.mSelectionOutlineWidth, .mFade = mSettings.mSelectionOutlineFade } );
            outlines.SetComponents( scene );
            passes.mGeometry.SetLevelsOfDetail( mSettings.mQuality.mLodError, { mTargets.mSize.mWidth, mTargets.mSize.mHeight }, view.mForcedLod );
            passes.mGeometry.Prepare( *scene, *camera, view.mHoverHighlight, selection, outlines, passes.mMeshes );
            shadowed = passes.mShadows.Prepare( *scene, *camera, passes.mGeometry.GetDrawCount(), mSettings, mTargets.mShadowResolution );
        }
        else {
            passes.mGeometry.Clear();
            passes.mShadows.Clear();
        }

        // Uploads this frame's new meshes; meshes left unused go after a while.
        passes.mMeshes.Prepare( graph );
        passes.mFrame.Prepare( scene, camera, environment.mParameters, passes.mEnvironment.GetAtmosphere(), passes.mShadows.GetMatrices(),
            passes.mShadows.GetLightIndex(), passes.mEnvironment.GetProbes() );

        passes.mCanvas.Prepare( graph, drawScene ? scene : nullptr, camera, mTargets );
        passes.mText.Prepare( graph, drawScene ? scene : nullptr, camera, mTargets.mSize );
        passes.mGameUi->SetView( mInputs.mUiTarget, drawScene ? scene : nullptr, camera );

        for ( const auto &feature: passes.mFeatures ) {
            feature->Prepare( graph, drawScene ? scene : nullptr, camera );
        }

        // No metering here: an automatic camera shows its manual exposure.
        const auto exposure{ GetExposureScale( scene::GetViewExposure( scene, camera ),
            camera ? camera->GetDepthOfFieldSettings().mAperture : scene::DepthOfFieldSettings{}.mAperture ) };
        const auto bloom{ GetBloom() };
        passes.mUserShaders.Prepare( graph, drawScene ? scene : nullptr, camera, { mTargets.mSize.mWidth, mTargets.mSize.mHeight }, exposure );

        if ( mTargets.mBloomEnabled ) {
            passes.mBloom.Prepare( graph, bloom, exposure );
        }

        const auto &aberration{ mSettings.mChromaticAberration };
        passes.mPostProcess.SetSettings( {
            .mClearColor = rhi::Color{ look.mClearColor },
            .mExposure = exposure,
            .mToneMapper = core::as<core::i32>( mEnvironment.mToneMapper ),
            .mBloomStrength = GetBloomStrength( bloom ),
            .mBloomRemainder = GetBloomRemainder( bloom ),
            .mAberrationIntensity = aberration.mIntensity,
            .mAberrationStartOffset = aberration.mStartOffset,
        } );

        mSceneView = SceneView{
            .mDrawSky = camera && background != SceneBackgroundType::eClearColor && environment.mHasSky,
            .mDrawGeometry = drawScene,
            .mShadowed = shadowed,
        };

        SetPassEnabled( graph, CompatibilityShadowModule::kPass, shadowed );

        const bool drawOutline{ drawScene && passes.mGeometry.HasOutlines() };
        const bool drawIds{ drawScene && ( drawOutline || passes.mSelection.NeedsIds() ) };
        SetPassEnabled( graph, CompatibilitySelectionModule::kSelectionPass, drawIds );
        SetPassEnabled( graph, CompatibilitySelectionModule::kOutlinePass, drawOutline );

        mFinalTarget = drawOutline ? mTargets.mOutline : CompatibilityPostProcessModule::GetDisplay( mTargets );
        return drawScene && passes.mSelection.NeedsIds();
    }

    auto CompatibilityRenderer::PrepareView( const ViewInputs &inputs ) -> void {
        MKT_BEGIN_PROFILER();
        const memory::AllocationScope memoryOwner{ "Renderer/Views" };

        if ( inputs.mWorld != mInputs.mWorld ) {
            mInputs.mWorld = inputs.mWorld;
            InvalidateSceneOutput();
        }

        mInputs = inputs;
        mEnvironment = GetSceneEnvironment( inputs.mWorld );
        mViewPrepared = true;
    }

    auto CompatibilityRenderer::Render() -> void {
        MKT_BEGIN_PROFILER();
        const memory::AllocationScope memoryOwner{ "Renderer/Views" };

        if ( !mViewPrepared || !mPasses ) {
            return;
        }

        const auto key{ GetGraphKey() };

        if ( !key.mSize.x || !key.mSize.y ) {
            return;
        }

        if ( !mGraph || key != mGraphKey ) {
            if ( mFailedKey && *mFailedKey == key ) {
                return;
            }

            try {
                BuildGraph( key );
                mFailedKey.reset();
            } catch ( const std::exception &error ) {
                mGraph.reset();
                mFailedKey = key;
                MKT_CORE_LOGGER_ERROR( "Cannot build the compatibility renderer's frame graph: {}", error.what() );
                return;
            }
        }

        const bool readIds{ PrepareFrame() };

        mGraph->Execute();
        mGraph->ExecuteReadbacks();

        if ( readIds ) {
            mPasses->mSelection.SetImage( mGraph->GetTexture( mTargets.mSelection ) );
        }

        mHasSceneOutput = true;
    }

    auto CompatibilityRenderer::SetFlags( const SceneRendererFlags flags ) -> void {
        mFlags = flags;
    }

    auto CompatibilityRenderer::GetFlags() const -> SceneRendererFlags {
        return mFlags;
    }

    auto CompatibilityRenderer::SetQuality( const QualityDescription &quality ) -> void {
        auto settings{ mSettings };
        settings.mQuality = quality;
        ApplySettings( settings );
    }

    auto CompatibilityRenderer::GetQuality() const -> QualityDescription {
        return mSettings.mQuality;
    }

    auto CompatibilityRenderer::ApplySettings( SceneRenderSettings settings ) -> void {
        settings.Sanitize();

        if ( settings.mQuality.mResolution != mSettings.mQuality.mResolution ) {
            CancelPick();
        }

        mSettings = settings;
    }

    auto CompatibilityRenderer::GetSettings() const -> SceneRenderSettings {
        return mSettings;
    }

    // Only the tone-mapped image exists here; other selections show it too.
    auto CompatibilityRenderer::GetFinalImage() -> rhi::TextureHandle {
        return mHasSceneOutput && mGraph ? mGraph->GetTexture( mFinalTarget ) : rhi::TextureHandle{};
    }

    auto CompatibilityRenderer::GetRenderResolution() const -> rhi::RenderResolution {
        return mSettings.mQuality.mResolution;
    }

    auto CompatibilityRenderer::IsPreparing() const -> bool {
        return false;
    }

    auto CompatibilityRenderer::IsRenderAvailable() const -> bool {
        return mPasses != nullptr;
    }

    auto CompatibilityRenderer::ResetPathAccumulation() -> void {
    }

    auto CompatibilityRenderer::InvalidateSceneOutput() -> void {
        mHasSceneOutput = false;
        CancelPick();
    }

    // Only the frontmost actor can be picked here.
    auto CompatibilityRenderer::RequestPick( const ReadPixelViewportInfo &viewport, eastl::span<const core::u64> ) -> bool {
        return mPasses && mGraph && mPasses->mSelection.Request( viewport, mTargets.mSize );
    }

    auto CompatibilityRenderer::GetPickResult() -> eastl::optional<core::u32> {
        return mPasses ? mPasses->mSelection.GetPickResult() : eastl::optional<core::u32>{};
    }

    auto CompatibilityRenderer::CancelPick() -> void {
        if ( mPasses ) {
            mPasses->mSelection.Cancel();
        }
    }

    auto CompatibilityRenderer::ReadSelectionRectangle( const ReadPixelViewportInfo& first,
        const ReadPixelViewportInfo& last ) const -> eastl::vector<core::u32> {
        return mPasses ? mPasses->mSelection.ReadRectangle( first, last ) : eastl::vector<core::u32>{};
    }

    auto CompatibilityRenderer::GetStatistics() const -> FrameGraphStatistics {
        return mGraph ? mGraph->GetStatistics() : FrameGraphStatistics{};
    }

    auto CompatibilityRenderer::GetShadowDiagnostics() const -> const ShadowDiagnostics& {
        static const ShadowDiagnostics empty{};
        return mPasses ? mPasses->mShadows.GetDiagnostics() : empty;
    }

    auto CompatibilityRenderer::GetRayTracingError() const -> const eastl::string& {
        static const eastl::string empty{};
        return empty;
    }

    auto CompatibilityRenderer::GetTraceDimensions() const -> core::uint2 {
        return rhi::GetRenderDimensions( GetRenderResolution() );
    }

    auto CompatibilityRenderer::GetNodeControl() const -> const FGNodeControl & {
        static const FGNodeControl empty{};
        return mGraph ? mGraph->GetNodeControl() : empty;
    }

    auto CompatibilityRenderer::GetPassStatistics() const
        -> const ankerl::unordered_dense::map<eastl::string, FGNodeStatistics> & {
        static const ankerl::unordered_dense::map<eastl::string, FGNodeStatistics> empty{};
        return mGraph ? mGraph->GetStatisticsManager().GetStatistics() : empty;
    }

    auto CompatibilityRenderer::GetGpuView() const -> core::u32 {
        return mGpuView;
    }
}// namespace mikoto::renderer
