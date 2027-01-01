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

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <FrameGraph/CommandContext.hh>

#include <Graphics/Forward/ViewFrame.hh>
#include <Graphics/Modules/Geometry/PrepassModule.hh>
#include <Graphics/Modules/PostProcessing/TemporalModule.hh>
#include <Graphics/Modules/RayTracing/Denoiser.hh>
#include <Graphics/Modules/RayTracing/PathTracingModule.hh>
#include <Graphics/Modules/Surfaces/GeometryShadingModule.hh>

#include <Math/Math.hh>

namespace mikoto::graphics {

    using namespace core;
    using namespace rhi;

    // =================================================
    // Denoising
    // =================================================

    static constexpr u32 kGroupSide{ 8 };

    // A still view changes over to OIDN's picture within this many frames, so nothing pops.
    static constexpr u32 kStillBlendFrames{ 8 };

    static auto CreateFrameDenoiser( const DenoiserBackend backend ) -> eastl::unique_ptr<IFrameDenoiser> {
        switch ( backend ) {
            case DenoiserBackend::eNrd:
                return eastl::make_unique<NrdDenoiser>();
            case DenoiserBackend::eDlss:
                return eastl::make_unique<DlssDenoiser>();
            case DenoiserBackend::eOidn:
                return eastl::make_unique<OidnDenoiser>();
            case DenoiserBackend::eAutomatic:
                break;
        }

        MKT_THROW_RUNTIME_ERROR( "The automatic denoiser was not resolved." );
    }

    auto DenoiserSettings::Sanitize() -> void {
        if ( as<u32>( mDlssInputResolution ) > as<u32>( DlssInputResolution::eMaximum ) ) {
            mDlssInputResolution = DlssInputResolution::eNative;
        }

        if ( mDlssPreset != RayReconstructionPreset::eDefault && mDlssPreset != RayReconstructionPreset::eD &&
             mDlssPreset != RayReconstructionPreset::eE && mDlssPreset != RayReconstructionPreset::eF ) {
            mDlssPreset = RayReconstructionPreset::eDefault;
        }

        if ( as<u32>( mBackend ) > as<u32>( DenoiserBackend::eAutomatic ) ) {
            mBackend = DenoiserBackend::eAutomatic;
        }

        if ( as<u32>( mComparison ) > as<u32>( DenoiserComparison::eDlss ) ) {
            mComparison = DenoiserComparison::eOff;
        }

        if ( as<u32>( mOidnQuality ) > as<u32>( OidnQuality::eHigh ) ) {
            mOidnQuality = OidnQuality::eHigh;
        }

        if ( mType != DenoiserType::eReblur && mType != DenoiserType::eRelax ) {
            mType = DenoiserType::eReblur;
        }

        mHistoryFrames = glm::clamp( mHistoryFrames, 1u, 63u );
        mFastHistoryFrames = glm::clamp( mFastHistoryFrames, 1u, mHistoryFrames );
        mAtrousIterations = glm::clamp( mAtrousIterations, 2u, 8u );
        mDisocclusionThreshold = glm::clamp( mDisocclusionThreshold, 0.001f, 0.1f );
        mComparisonLine = glm::clamp( mComparisonLine, 0.0f, 1.0f );
        mHandOffSamples = glm::min( mHandOffSamples, kMaxHandOffSamples );
    }

    auto DenoiserSettings::Uses( const DenoiserBackend backend ) const -> bool {
        if ( !mEnabled ) {
            return false;
        }

        switch ( backend ) {
            case DenoiserBackend::eNrd:
                return mBackend == backend || mComparison == DenoiserComparison::eNrd;
            case DenoiserBackend::eDlss:
                return mBackend == backend || mComparison == DenoiserComparison::eDlss;
            case DenoiserBackend::eOidn:
                return mBackend == backend || mComparison == DenoiserComparison::eOidn || mHandOffSamples > 0;
            case DenoiserBackend::eAutomatic:
                return mBackend == backend;
        }

        return false;
    }

    auto DenoiserSettings::HasMemory() const -> bool {
        return Uses( DenoiserBackend::eNrd ) || Uses( DenoiserBackend::eDlss );
    }

    DenoiserModule::DenoiserModule( const RenderResolution resolution )
        : DenoiserModule{ GetRenderDimensions( resolution ), GetRenderDimensions( resolution ) } {
    }

    DenoiserModule::DenoiserModule( const uint2 inputSize, const uint2 outputSize )
        : mInputSize{ inputSize },
          mOutputSize{ outputSize } {
    }

    auto DenoiserModule::SetSettings( DenoiserSettings settings ) -> void {
        settings.Sanitize();
        mSettings = settings;

        for ( auto &active: mDenoisers ) {
            active.mDenoiser->SetSettings( settings );
        }
    }

    auto DenoiserModule::Find( const DenoiserBackend backend ) const -> const IFrameDenoiser * {
        for ( const auto &active: mDenoisers ) {
            if ( active.mBackend == backend ) {
                return active.mDenoiser.get();
            }
        }

        return nullptr;
    }

    auto DenoiserModule::GetError() const -> const eastl::string & {
        static const eastl::string empty{};

        for ( const auto &active: mDenoisers ) {
            if ( const auto &error{ active.mDenoiser->GetError() }; !error.empty() ) {
                return error;
            }
        }

        return empty;
    }

    auto DenoiserModule::GetOutput() const -> FGTextureHandle {
        return mOutput;
    }

    auto DenoiserModule::IsActive() const -> bool {
        const auto *denoiser{ Find( mSettings.mBackend ) };
        return mSettings.mEnabled && denoiser && denoiser->HasOutput();
    }

    auto DenoiserModule::RegisterPasses( FrameGraph &graph, IGpuDevice &device, const bool pathTracing ) -> void {
        const auto &rays{ graph.GetData<RayTracingInfo>() };
        mOutput = pathTracing ? rays.mDirect : rays.mTracedIndirect;

        if ( !mSettings.mEnabled || !rays.mSignals.mColor.mHandle ) {
            return;
        }

        // Raster's indirect light is denoised where it is traced, and spread over the picture after.
        mFrame = DenoiserFrame{
            .mSignals = rays.mSignals,
            .mGuides = rays.mGuides,
            .mLightChange = rays.mLightChange,
            .mInputSize = mInputSize,
            .mOutputSize = pathTracing ? mOutputSize : mInputSize,
            .mIsPathTracing = pathTracing,
        };

        if ( pathTracing ) {
            mOutput = graph.Create( FGTextureDescription{}
                .SetName( "Denoiser_Output" )
                .SetWidth( mFrame.mOutputSize.x )
                .SetHeight( mFrame.mOutputSize.y )
                .SetFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
                .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess | TextureUsageFlagsBits::CopySource ) );
        }

        if ( mSettings.Uses( DenoiserBackend::eOidn ) || mSettings.mComparison == DenoiserComparison::eAccumulated ) {
            RegisterAccumulation( graph );
        }

        for ( const auto backend: { DenoiserBackend::eNrd, DenoiserBackend::eDlss, DenoiserBackend::eOidn } ) {
            // DLSS works on whole pictures only.
            if ( !mSettings.Uses( backend ) || ( backend == DenoiserBackend::eDlss && !pathTracing ) ) {
                continue;
            }

            auto &active{ mDenoisers.push_back() };
            active.mBackend = backend;
            active.mDenoiser = CreateFrameDenoiser( backend );
            active.mDenoiser->SetSettings( mSettings );
            active.mDenoiser->Initialize( graph, device, mFrame );
        }

        RegisterCompose( graph );
    }

    auto DenoiserModule::RegisterAccumulation( FrameGraph &graph ) -> void {
        mFrame.mAccumulated = graph.Create( FGTextureDescription{}
            .SetName( "Denoiser_Accumulated" )
            .SetWidth( mInputSize.x )
            .SetHeight( mInputSize.y )
            .SetFormat( Format::eRGBA32_FLOAT )
            .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess ) );

        const auto pipeline{ graph.CreateCompute( "Denoiser_AccumulatePipeline", "Denoiser_Accumulate_Comp.slang" ) };

        graph.AddTask( FGTask::Compute( "Denoiser_Accumulate", kPassGroup )
            .Reads( mFrame.mSignals.mColor )
            .Writes( mFrame.mAccumulated )
            .Executes( [this, pipeline]( ComputeContext &context, Blackboard &blackboard ) {
                // A finished picture stays as it is.
                if ( !blackboard.Get<RayTracingInfo>().mTraceOutputsReady || mView.mAccumulationWeight <= 0.0f ) {
                    return;
                }

                struct Parameters {
                    u32 mSource{};
                    u32 mAccumulation{};
                    u32 mWidth{};
                    u32 mHeight{};
                    f32 mWeight{};
                };

                context.Bind( pipeline );
                context.SetParameters( Parameters{
                    .mSource = context.GetSRV( mFrame.mSignals.mColor ),
                    .mAccumulation = context.GetUAV( mFrame.mAccumulated ),
                    .mWidth = mInputSize.x,
                    .mHeight = mInputSize.y,
                    .mWeight = mView.mAccumulationWeight,
                } );
                context.DispatchThreads( mInputSize, kGroupSide );
            } ) );
    }

    auto DenoiserModule::GetComparedPicture() const -> FGTextureHandle {
        const auto getOutput{ [this]( const DenoiserBackend backend ) {
            const auto *denoiser{ Find( backend ) };
            return denoiser && denoiser->HasOutput() ? denoiser->GetOutput() : FGTextureHandle{};
        } };

        switch ( mSettings.mComparison ) {
            case DenoiserComparison::eOff:
                return {};
            case DenoiserComparison::eNoisy:
                return mFrame.mSignals.mColor;
            case DenoiserComparison::eAccumulated:
                return mFrame.mAccumulated;
            case DenoiserComparison::eNrd:
                return getOutput( DenoiserBackend::eNrd );
            case DenoiserComparison::eOidn:
                return getOutput( DenoiserBackend::eOidn );
            case DenoiserComparison::eDlss:
                return getOutput( DenoiserBackend::eDlss );
        }

        return {};
    }

    auto DenoiserModule::RegisterCompose( FrameGraph &graph ) -> void {
        const auto sampler{ graph.Create( FGSamplerDescription{}
            .SetName( "Denoiser_ComposeSampler" )
            .SetFilter( SamplerFilter::eLinear )
            .SetWrap( SamplerWrapMode::eClampToEdge ) ) };

        const auto pipeline{ graph.CreateCompute( "Denoiser_ComposePipeline", "Denoiser_Compose_Comp.slang" ) };

        auto task{ FGTask::Compute( "Denoiser_Compose", kPassGroup ) };
        task.Reads( mFrame.mSignals.mColor )
            .Writes( mOutput );

        if ( mFrame.mAccumulated.mHandle ) {
            task.Reads( mFrame.mAccumulated );
        }

        for ( const auto &active: mDenoisers ) {
            if ( active.mDenoiser->GetOutput().mHandle ) {
                task.Reads( active.mDenoiser->GetOutput() );
            }
        }

        graph.AddTask( task.Executes( [this, sampler, pipeline]( ComputeContext &context, Blackboard &blackboard ) {
            if ( !blackboard.Get<RayTracingInfo>().mTraceOutputsReady ) {
                return;
            }

            // A denoiser that is still starting up leaves the noisy picture.
            const auto *denoiser{ Find( mSettings.mBackend ) };
            const auto *still{ Find( DenoiserBackend::eOidn ) };
            const auto noisy{ mFrame.mAccumulated.mHandle ? mFrame.mAccumulated : mFrame.mSignals.mColor };
            const auto picture{ denoiser && denoiser->HasOutput() ? denoiser->GetOutput() : noisy };
            const auto compared{ GetComparedPicture() };
            const bool isStill{ mStillFrames != 0 && still && still->HasOutput() };

            struct Parameters {
                u32 mPicture{};
                u32 mStill{};
                u32 mCompared{};
                u32 mOutput{};
                u32 mSampler{};
                u32 mWidth{};
                u32 mHeight{};
                f32 mStillWeight{};
                f32 mLine{};
            };

            context.Bind( pipeline );
            context.SetParameters( Parameters{
                .mPicture = context.GetSRV( picture ),
                .mStill = isStill ? context.GetSRV( still->GetOutput() ) : 0,
                .mCompared = compared.mHandle ? context.GetSRV( compared ) : 0,
                .mOutput = context.GetUAV( mOutput ),
                .mSampler = context.GetSampler( sampler ),
                .mWidth = mFrame.mOutputSize.x,
                .mHeight = mFrame.mOutputSize.y,
                .mStillWeight = isStill ? as<f32>( mStillFrames ) / as<f32>( kStillBlendFrames ) : 0.0f,
                .mLine = compared.mHandle ? mSettings.mComparisonLine : 0.0f,
            } );
            context.DispatchThreads( mFrame.mOutputSize, kGroupSide );
        } ) );
    }

    auto DenoiserModule::Prepare( const ViewFrame &frame, const TemporalModule &temporal, const RayTracingModule &rays ) -> void {
        SetSettings( frame.mDenoiser );

        mView.mWorld = frame.mWorld;
        mView.mCamera = frame.mCamera;
        mView.mExposure = frame.mExposure;
        mView.mFilmShift = temporal.GetFilmShift();
        mView.mRays = MKT_ADDRESSOF( rays );
        mView.mAccumulationWeight = rays.GetAccumulationWeight();

        // A still view hands over to OIDN once enough samples are in.
        const bool isHandingOver{ mFrame.mIsPathTracing && mSettings.mBackend != DenoiserBackend::eOidn && mSettings.mHandOffSamples > 0 &&
                                  rays.GetSampleProgress().mSamples >= mSettings.mHandOffSamples };
        mStillFrames = isHandingOver ? glm::min( mStillFrames + 1, kStillBlendFrames ) : 0;
        mView.mFiltersStillPicture = isHandingOver || mSettings.mBackend == DenoiserBackend::eOidn || mSettings.mComparison == DenoiserComparison::eOidn;

        for ( auto &active: mDenoisers ) {
            active.mDenoiser->Prepare( mView );
        }
    }

    // =================================================
    // Path tracing
    // =================================================

    PathTracingModule::PathTracingModule( rhi::RenderResolution resolution )
        : mRayTracing{ resolution } {
    }

    PathTracingModule::PathTracingModule( core::uint2 dimensions )
        : mRayTracing{ dimensions } {
    }

    auto PathTracingModule::GetRayTracingModule() -> RayTracingModule& {
        return mRayTracing;
    }

    auto PathTracingModule::Prepare( const ViewFrame &frame, const TemporalModule &temporal, const RayTracingSurroundings &surroundings ) -> void {
        mRayTracing.Prepare( frame, temporal, surroundings );
    }

    auto PathTracingModule::RegisterSceneComposite( FrameGraph &graph, FGTextureHandle source, rhi::RenderResolution viewportResolution ) -> void {
        MKT_BEGIN_PROFILER();

        const auto [width, height]{ rhi::InferDimensions( viewportResolution ) };
        auto &info{ graph.GetOrCreate<PathTracingInfo>() };
        info.mSceneColor = graph.Create( FGTextureDescription{}
            .SetName( "PathTracing_SceneColor" )
            .SetWidth( width )
            .SetHeight( height )
            .SetFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource |
                           rhi::TextureUsageFlagsBits::CopySource ) );
        info.mSceneSampler = graph.Create( FGSamplerDescription{}
            .SetName( "PathTracing_SceneSampler" )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eClampToEdge ) );
        info.mSceneComposite = graph.Create( FGPipelineDescription{}
            .SetName( "PathTracing_SceneComposite" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .AddColorFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "FullQuad_Frag.slang", FGStageType::ePixel ) );

        auto &lighting{ graph.GetOrCreate<GeomShadingModuleInfo>() };
        lighting.mColorImage = info.mSceneColor;
        lighting.mRasterColorImage = info.mSceneColor;
        lighting.mRasterDepthImage = graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget;

        // Never draw into the tracer's accumulation or a denoiser output. This
        // copy is rebuilt each frame, so particles/text/wind cannot leave trails
        // or contaminate later samples. Fullscreen sampling also handles differing
        // trace/viewport extents without native API blits or hidden barriers.
        graph.AddTask( FGTask::Raster( "PathTracing_SceneComposite", kPassGroup )
            .Reads( source )
            .ColorAttachment( info.mSceneColor )
            .Executes( [viewportResolution, source]( RasterContext &context, core::Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<PathTracingInfo>() };
                const auto [width, height]{ rhi::InferDimensions( viewportResolution ) };
                struct Parameters {
                    core::u32 mSource{};
                    core::u32 mSampler{};
                } parameters{
                    .mSource = context.GetSRV( source ),
                    .mSampler = context.GetSampler( info.mSceneSampler ),
                };

                context.SetParameters( parameters );
                context.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ core::as<core::i32>( width ), core::as<core::i32>( height ) } )
                    .AddRenderTarget( info.mSceneColor, rhi::Color{}, rhi::LoadOp::eClear ) );
                context.SetViewport( rhi::ViewportState{}
                    .AddViewportAndScissorRect( rhi::Viewport{ core::as<core::f32>( width ), core::as<core::f32>( height ) } ) );
                context.Bind( info.mSceneComposite );
                context.Draw( 3 );
                context.EndRender();
            } ) );
    }

    auto PathTracingModule::ResetAccumulation() -> void {
        mRayTracing.ResetAccumulation();
    }

    auto PathTracingModule::IsReady() const -> bool {
        return mRayTracing.IsReady();
    }

    auto PathTracingModule::GetSampleCount() const -> core::u32 {
        return mRayTracing.GetSampleCount();
    }

    auto PathTracingModule::GetError() const -> const eastl::string& {
        return mRayTracing.GetError();
    }

}// namespace mikoto::graphics
