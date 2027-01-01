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
#include <cstring>

#include <Core/Exception.hh>
#include <Core/String.hh>

#include <FrameGraph/CommandContext.hh>

#include <Graphics/Modules/RayTracing/Denoiser.hh>
#include <Graphics/Modules/RayTracing/RayTracingModule.hh>
#include <Graphics/Modules/Surfaces/GeometryShadingModule.hh>

#include <Math/Math.hh>

#include <Scene/Camera.hh>

#if MIKOTO_ENABLE_NRD
#include <NRD.h>
#endif

// https://github.com/nvpro-samples/vk_oidn/blob/main/docs/architecture.md

namespace mikoto::graphics {

    using namespace core;
    using namespace rhi;

    // =================================================
    // DLSS
    // =================================================

    static constexpr f32 kFirstFrameMilliseconds{ 1000.0f / 60.0f };

    struct DlssDenoiser::State final {
        DenoiserFrame mFrame{};
        const RayTracingModule *mRays{};

        FGDenoiserHandle mDenoiser{};
        FGTextureHandle mOutput{};
        DenoiserFrameParameters mEvaluation{};

        // What the history was made with.
        const scene::World *mWorld{};
        const scene::Camera *mCamera{};
        float4x4 mProjection{ 1.0f };
        u64 mTopologyRevision{};
        u32 mResetRevision{};
        bool mFollowsClearSurfaces{};
        bool mIsHistoryValid{};

        std::chrono::steady_clock::time_point mLastPreparation{};
        eastl::string mError{};
        bool mIsInitialized{};
        bool mIsReady{};
        bool mHasOutput{};
    };

    DlssDenoiser::DlssDenoiser()
        : mState{ eastl::make_unique<State>() } {
    }

    DlssDenoiser::~DlssDenoiser() = default;

    auto DlssDenoiser::SetSettings( const DenoiserSettings &settings ) -> void {
        mSettings = settings;
    }

    auto DlssDenoiser::GetOutput() const -> FGTextureHandle {
        return mState->mOutput;
    }

    auto DlssDenoiser::HasOutput() const -> bool {
        return mState->mHasOutput;
    }

    auto DlssDenoiser::GetError() const -> const eastl::string & {
        return mState->mError;
    }

    auto DlssDenoiser::Shutdown() -> void {
        mState = eastl::make_unique<State>();
    }

    auto DlssDenoiser::Prepare( const DenoiserView &view ) -> void {
        auto &state{ *mState };
        state.mRays = view.mRays;
        state.mIsReady = false;

        if ( !view.mCamera ) {
            state.mIsHistoryValid = false;
            return;
        }

        // Moving keeps the history. Another scene, camera or projection, and a reset, drop it.
        const auto projection{ view.mCamera->GetProjection() };

        if ( state.mWorld != view.mWorld || state.mCamera != view.mCamera || state.mProjection != projection ||
             state.mTopologyRevision != view.mRays->GetTopologyRevision() || state.mResetRevision != mSettings.mResetRevision ||
             state.mFollowsClearSurfaces != mSettings.mFollowsClearSurfaces ) {
            state.mIsHistoryValid = false;
        }

        state.mWorld = view.mWorld;
        state.mCamera = view.mCamera;
        state.mProjection = projection;
        state.mTopologyRevision = view.mRays->GetTopologyRevision();
        state.mResetRevision = mSettings.mResetRevision;
        state.mFollowsClearSurfaces = mSettings.mFollowsClearSurfaces;

        const auto viewRows{ glm::transpose( view.mCamera->GetViewMatrix() ) };
        const auto projectionRows{ glm::transpose( projection ) };
        std::memcpy( state.mEvaluation.mWorldToView.data(), &viewRows, sizeof( viewRows ) );
        std::memcpy( state.mEvaluation.mViewToClip.data(), &projectionRows, sizeof( projectionRows ) );

        const auto now{ std::chrono::steady_clock::now() };
        const bool isFirst{ state.mLastPreparation == std::chrono::steady_clock::time_point{} };
        state.mEvaluation.mFrameTimeMilliseconds = isFirst ? kFirstFrameMilliseconds
            : std::chrono::duration<f32, std::milli>( now - state.mLastPreparation ).count();
        state.mLastPreparation = now;
        state.mEvaluation.mExposure = view.mExposure;
        state.mIsReady = view.mRays->IsReady();
    }

    auto DlssDenoiser::Initialize( FrameGraph &graph, IGpuDevice &, const DenoiserFrame &frame ) -> void {
        auto &state{ *mState };
        state.mFrame = frame;

        state.mOutput = graph.Create( FGTextureDescription{}
            .SetName( "DLSS_Output" )
            .SetWidth( frame.mOutputSize.x )
            .SetHeight( frame.mOutputSize.y )
            .SetFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess ) );

        state.mDenoiser = graph.Create( FGDenoiserDescription{}
            .SetName( "DLSS_ViewState" )
            .SetType( ImageDenoiserType::eDlssRayReconstruction )
            .SetPreset( mSettings.mDlssPreset )
            .SetInputSize( frame.mInputSize )
            .SetOutputSize( frame.mOutputSize ) );

        // Starting writes the network's weights, every evaluation its history: the graph orders them.
        graph.AddTask( FGTask::Compute( "DLSS_Initialize", kPassGroup )
            .Uses( FGPipelineStage::eCopy, state.mDenoiser, FGResourceAccess::eWrite )
            .Uses( FGPipelineStage::eComputeShader, state.mDenoiser, FGResourceAccess::eWrite )
            .RunsOnce()
            .Executes( [this]( ComputeContext &context ) {
                mState->mIsInitialized = context.InitializeDenoiser( mState->mDenoiser );
                mState->mIsHistoryValid = false;
                mState->mError = context.GetDenoiserError( mState->mDenoiser );
            } ) );

        auto task{ FGTask::Compute( "DLSS_Reconstruct", kPassGroup ) };
        task.Uses( FGPipelineStage::eComputeShader, state.mDenoiser, FGResourceAccess::eWrite )
            .ReadsStorage( frame.mSignals.mColor )
            .Writes( state.mOutput );

        for ( const auto guide: frame.mGuides.GetTextures() ) {
            task.ReadsStorage( guide );
        }

        graph.AddTask( task.Executes( [this]( ComputeContext &context, Blackboard &blackboard ) {
            auto &state{ *mState };
            state.mHasOutput = false;

            if ( !state.mIsInitialized || !state.mIsReady || !blackboard.Get<RayTracingInfo>().mTraceOutputsReady ) {
                state.mIsHistoryValid = false;
                return;
            }

            const auto &jitter{ state.mRays->GetDenoiserRayData().mJitter };
            state.mEvaluation.mJitter = { jitter.x, jitter.y };
            state.mEvaluation.mReset = !state.mIsHistoryValid || jitter.z == 0.0f;

            const auto &guides{ state.mFrame.mGuides };
            const FGDenoiserDispatch dispatch{
                .mColor = state.mFrame.mSignals.mColor,
                .mDiffuseAlbedo = guides.mDiffuseAlbedo,
                .mSpecularAlbedo = guides.mSpecularAlbedo,
                .mNormalRoughness = guides.mNormalRoughness,
                .mDepth = guides.mDepth,
                .mMotion = guides.mMotion,
                .mSpecularHitDistance = guides.mSpecularHitDistance,
                .mOutput = state.mOutput,
                .mFrame = state.mEvaluation,
            };

            const auto result{ context.DispatchDenoiser( state.mDenoiser, dispatch ) };
            state.mHasOutput = result == DenoiserResult::eSuccess;
            state.mIsHistoryValid = state.mHasOutput;

            if ( result == DenoiserResult::eFailed ) {
                state.mError = context.GetDenoiserError( state.mDenoiser );
                state.mIsReady = false;
            }
        } ) );
    }

    // =================================================
    // NRD
    // =================================================

#if MIKOTO_ENABLE_NRD
    static constexpr u32 kNrdGroupSide{ 8 };
    static constexpr u32 kSamplerCount{ 2 };
    static constexpr u32 kMinConstantBuffers{ 128 };
    static constexpr u32 kConstantAlignment{ 256 };

    // Past this a camera has jumped rather than moved.
    static constexpr f32 kCutDistance{ 10.0f };
    static constexpr f32 kCutViewCosine{ 0.5f };
    static constexpr f32 kCutProjectionChange{ 0.1f };

    // Meters; what lies farther is not filtered. Unfiltered pixels are packed behind it.
    static constexpr f32 kDenoisingRange{ 500000.0f };
    static constexpr u32 kHistoryFixFrames{ 3 };

    static constexpr nrd::Identifier kDenoiserId{ 0 };

    static auto GetNrdFormat( const nrd::Format format ) -> Format {
        switch ( format ) {
            case nrd::Format::R8_UNORM:
                return Format::eR8_UNORM;
            case nrd::Format::R8_SNORM:
                return Format::eR8_SNORM;
            case nrd::Format::R8_UINT:
                return Format::eR8_UINT;
            case nrd::Format::RG8_UNORM:
                return Format::eRG8_UNORM;
            case nrd::Format::RGBA8_UNORM:
                return Format::eRGBA8_UNORM;
            case nrd::Format::R16_SFLOAT:
                return Format::eR16_FLOAT;
            case nrd::Format::R16_UNORM:
                return Format::eR16_UNORM;
            case nrd::Format::R16_UINT:
                return Format::eR16_UINT;
            case nrd::Format::RG16_SFLOAT:
                return Format::eRG16_FLOAT;
            case nrd::Format::RG16_SNORM:
                return Format::eRG16_SNORM;
            case nrd::Format::RG16_UNORM:
                return Format::eRG16_UNORM;
            case nrd::Format::RGBA16_SFLOAT:
                return Format::eRGBA16_FLOAT;
            case nrd::Format::RGBA16_SNORM:
                return Format::eRGBA16_SNORM;
            case nrd::Format::R32_SFLOAT:
                return Format::eR32_FLOAT;
            case nrd::Format::R32_UINT:
                return Format::eR32_UINT;
            case nrd::Format::RG32_SFLOAT:
                return Format::eRG32_FLOAT;
            case nrd::Format::RGBA32_SFLOAT:
                return Format::eRGBA32_FLOAT;
            case nrd::Format::R10_G10_B10_A2_UNORM:
                return Format::eR10G10B10A2_UNORM;
            case nrd::Format::R11_G11_B10_UFLOAT:
                return Format::eR11G11B10_FLOAT;
            default:
                MKT_THROW_RUNTIME_ERROR( "NRD requested an unsupported texture format." );
        }
    }

    static auto CheckNrd( const nrd::Result result ) -> void {
        if ( result != nrd::Result::SUCCESS ) {
            MKT_THROW_RUNTIME_ERROR( "NRD rejected its configuration or frame inputs." );
        }
    }
#endif

    struct NrdDenoiser::State final {
        eastl::string mError{};
        bool mIsReady{};
#if MIKOTO_ENABLE_NRD
        struct Pipeline {
            PipelineHandle mPipeline{};
            BindingLayoutHandle mResources{};
        };

        struct Dispatch {
            u32 mPipeline{};
            u32 mX{};
            u32 mY{};
            eastl::vector<ExternalComputeTexture> mTextures{};
            eastl::vector<ubyte> mConstants{};
        };

        DenoiserFrame mFrame{};

        // The library describes its dispatches; their resources are Mikoto's.
        nrd::Instance *mInstance{};
        IGpuDevice *mDevice{};
        eastl::vector<Pipeline> mPipelines{};
        eastl::vector<Dispatch> mDispatches{};
        eastl::vector<FGBufferHandle> mConstants{};
        BindingLayoutHandle mConstantLayout{};
        eastl::array<SamplerHandle, kSamplerCount> mSamplers{};
        u32 mConstantSlot{};
        u32 mSamplerSlot{};

        // The frame in NRD's packing. Its images are always half floats: a dark view's light is brought up to
        // where they have enough steps, and back down afterwards.
        f32 mLightScale{ 1.0f };
        FGTextureHandle mPackedDiffuse{};
        FGTextureHandle mPackedSpecular{};
        FGTextureHandle mPackedNormal{};
        FGTextureHandle mViewDepth{};
        FGTextureHandle mMotion{};
        FGTextureHandle mConfidence{};

        // Its own images.
        eastl::vector<FGTextureHandle> mPermanent{};
        eastl::vector<FGTextureHandle> mTransient{};
        FGTextureHandle mDiffuse{};
        FGTextureHandle mSpecular{};
        FGTextureHandle mValidation{};

        // Every frame looks through another point of the pixel; the resolve averages them. Raster draws
        // hybrid lighting's edges, so there the composite is the output.
        FGTextureHandle mComposited{};
        FGTextureHandle mResolveHistory{};
        FGTextureHandle mOutput{};

        // The last frame.
        float4x4 mPreviousView{ 1.0f };
        float4x4 mPreviousProjection{ 1.0f };
        float3 mPreviousPosition{};
        float2 mPreviousJitter{};
        u64 mTopologyRevision{};
        u32 mResetRevision{};
        const scene::World *mWorld{};
        bool mRestarts{ true };

        // For the resolve.
        float4x4 mReprojection{ 1.0f };
        float4 mDepthToClip{};     /**< the projection's terms that make clip z and w from view z */
        u64 mAccumulationRevision{};
        u32 mHistoryAge{};         /**< frames since the last cut */
        u32 mStillFrames{};        /**< frames since anything moved */

        ~State() {
            if ( mInstance ) {
                nrd::DestroyInstance( *mInstance );
            }
        }

        MKT_NODISCARD auto IsFrameReady( const Blackboard &blackboard ) const -> bool {
            return mIsReady && blackboard.Get<RayTracingInfo>().mTraceOutputsReady;
        }
#endif
    };

    NrdDenoiser::NrdDenoiser()
        : mState{ eastl::make_unique<State>() } {
    }

    NrdDenoiser::~NrdDenoiser() = default;

    auto NrdDenoiser::SetSettings( const DenoiserSettings &settings ) -> void {
        mSettings = settings;
    }

    auto NrdDenoiser::GetError() const -> const eastl::string & {
        return mState->mError;
    }

    auto NrdDenoiser::HasOutput() const -> bool {
        return mState->mIsReady;
    }

    auto NrdDenoiser::Shutdown() -> void {
        mState = eastl::make_unique<State>();
    }

#if MIKOTO_ENABLE_NRD
    auto NrdDenoiser::GetOutput() const -> FGTextureHandle {
        return mState->mOutput;
    }

    auto NrdDenoiser::Initialize( FrameGraph &graph, IGpuDevice &device, const DenoiserFrame &frame ) -> void {
        auto &state{ *mState };
        state.mFrame = frame;
        state.mDevice = MKT_ADDRESSOF( device );

        const nrd::DenoiserDesc denoiser{ kDenoiserId, mSettings.mType == DenoiserType::eReblur
            ? nrd::Denoiser::REBLUR_DIFFUSE_SPECULAR : nrd::Denoiser::RELAX_DIFFUSE_SPECULAR };
        const nrd::InstanceCreationDesc create{ {}, &denoiser, 1 };
        CheckNrd( nrd::CreateInstance( create, state.mInstance ) );

        CreateImages( graph, frame );
        CreatePipelines( graph, device );
        RegisterPack( graph );
        RegisterConfidence( graph );
        RegisterFilter( graph, device );
        RegisterComposite( graph );

        if ( frame.mIsPathTracing ) {
            RegisterResolve( graph );
        }
    }

    auto NrdDenoiser::CreateImages( FrameGraph &graph, const DenoiserFrame &frame ) -> void {
        auto &state{ *mState };
        const auto &instance{ *nrd::GetInstanceDesc( *state.mInstance ) };

        const auto create{ [&]( const eastl::string_view name, const Format format, const u32 downsample = 1 ) {
            return graph.Create( FGTextureDescription{}
                .SetName( name )
                .SetWidth( ( frame.mInputSize.x + downsample - 1 ) / downsample )
                .SetHeight( ( frame.mInputSize.y + downsample - 1 ) / downsample )
                .SetFormat( format )
                .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess |
                           TextureUsageFlagsBits::CopySource | TextureUsageFlagsBits::CopyDest ) );
        } };

        static constexpr f32 kDarkViewScale{ 1024.0f };
        state.mLightScale = graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat == Format::eRGBA32_FLOAT ? kDarkViewScale : 1.0f;

        state.mPackedDiffuse = create( "NRD_PackedDiffuse", Format::eRGBA16_FLOAT );
        state.mPackedSpecular = create( "NRD_PackedSpecular", Format::eRGBA16_FLOAT );
        state.mPackedNormal = create( "NRD_PackedNormal", Format::eRGBA16_FLOAT );
        state.mViewDepth = create( "NRD_ViewDepth", Format::eR32_FLOAT );
        state.mMotion = create( "NRD_Motion", Format::eRGBA16_FLOAT );
        state.mConfidence = create( "NRD_Confidence", Format::eR8_UNORM );

        state.mDiffuse = create( "NRD_Diffuse", Format::eRGBA16_FLOAT );
        state.mSpecular = create( "NRD_Specular", Format::eRGBA16_FLOAT );
        state.mValidation = create( "NRD_Validation", Format::eRGBA8_UNORM );
        graph.GetOrCreate<DenoiserModuleInfo>().mValidation = state.mValidation;

        state.mOutput = create( "NRD_Output", Format::eRGBA16_FLOAT );
        state.mComposited = state.mOutput;

        if ( frame.mIsPathTracing ) {
            state.mComposited = create( "NRD_Composited", Format::eRGBA16_FLOAT );
            // A mean of 64 frames moves in steps too small for half floats.
            state.mResolveHistory = create( "NRD_ResolveHistory", Format::eRGBA32_FLOAT );
            state.mOutput = create( "NRD_Resolved", Format::eRGBA32_FLOAT );
        }

        for ( u32 index{}; index < instance.permanentPoolSize; ++index ) {
            const auto &texture{ instance.permanentPool[index] };
            state.mPermanent.push_back( create( string::Format( "NRD_History_{}", index ), GetNrdFormat( texture.format ), texture.downsampleFactor ) );
        }

        for ( u32 index{}; index < instance.transientPoolSize; ++index ) {
            const auto &texture{ instance.transientPool[index] };
            state.mTransient.push_back( create( string::Format( "NRD_Scratch_{}", index ), GetNrdFormat( texture.format ), texture.downsampleFactor ) );
        }

        // Every dispatch has its own constants, so none overwrites what the GPU still reads.
        const auto count{ glm::max( kMinConstantBuffers, instance.descriptorPoolDesc.setsMaxNum ) };
        const auto bytes{ ( instance.constantBufferMaxDataSize + kConstantAlignment - 1 ) & ~( kConstantAlignment - 1 ) };

        for ( u32 index{}; index < count; ++index ) {
            state.mConstants.push_back( graph.Create( FGBufferDescription{}
                .SetName( string::Format( "NRD_Constants_{}", index ) )
                .SetSizeBytes( bytes )
                .SetHeapType( HeapType::eDeviceLocal )
                .SetUsage( BufferUsageFlagsBits::Constant | BufferUsageFlagsBits::CopyDest ) ) );
        }
    }

    auto NrdDenoiser::CreatePipelines( FrameGraph &, IGpuDevice &device ) -> void {
        auto &state{ *mState };
        const auto &instance{ *nrd::GetInstanceDesc( *state.mInstance ) };
        const auto &offsets{ nrd::GetLibraryDesc()->spirvBindingOffsets };
        const bool isVulkan{ device.GetGraphicsApi() == GraphicsAPI::eVulkan };
        state.mConstantSlot = isVulkan ? offsets.constantBufferOffset : 0;
        state.mSamplerSlot = isVulkan ? offsets.samplerOffset : 0;

        // Constants and samplers live in another descriptor space than the images.
        BindingLayoutDescription constants{};
        constants.SetRegisterSpace( instance.constantBufferAndSamplersSpaceIndex )
            .SetShaderVisibility( ShaderFlagsBits::Compute );
        constants.AddItem( BindingLayoutItem::ConstantBuffer( state.mConstantSlot ) );

        for ( u32 index{}; index < kSamplerCount; ++index ) {
            constants.AddItem( BindingLayoutItem::Sampler( state.mSamplerSlot + index ) );
        }

        state.mConstantLayout = device.CreateBindingLayout( constants );

        for ( u32 index{}; index < kSamplerCount; ++index ) {
            state.mSamplers[index] = device.CreateSampler( SamplerCreateDescription{}
                .SetFilter( index == 0 ? SamplerFilter::eNearest : SamplerFilter::eLinear )
                .SetWrap( SamplerWrapMode::eClampToEdge ) );
        }

        // The library's own shaders, bound where they expect their resources.
        for ( u32 index{}; index < instance.pipelinesNum; ++index ) {
            const auto &source{ instance.pipelines[index] };
            BindingLayoutDescription bindings{};
            bindings.SetRegisterSpace( instance.resourcesSpaceIndex )
                .SetShaderVisibility( ShaderFlagsBits::Compute );

            for ( u32 range{}; range < source.resourceRangesNum; ++range ) {
                const auto &resources{ source.resourceRanges[range] };
                const bool isTexture{ resources.descriptorType == nrd::DescriptorType::TEXTURE };

                for ( u32 slot{}; slot < resources.descriptorsNum; ++slot ) {
                    BindingLayoutItem item{};
                    item.mSlot = slot + ( isTexture ? offsets.textureOffset : offsets.storageTextureAndBufferOffset );
                    item.mType = isTexture ? ResourceType::eTexture_SRV : ResourceType::eTexture_UAV;
                    bindings.AddItem( item );
                }
            }

            const auto &binary{ isVulkan ? source.computeShaderSPIRV : source.computeShaderDXIL };

            if ( !binary.bytecode || !binary.size ) {
                MKT_THROW_RUNTIME_ERROR( "NRD shader binaries are missing for the active graphics API." );
            }

            State::Pipeline pipeline{};
            pipeline.mResources = device.CreateBindingLayout( bindings );
            const auto layout{ device.CreatePipelineLayout( PipelineLayoutCreateDescription{}
                .SetPushConstantSize( 0 )
                .AddBindingLayout( pipeline.mResources )
                .AddBindingLayout( state.mConstantLayout ) ) };
            const auto shader{ device.CreateShader( ShaderModuleCreateDescription{}
                .SetStage( ShaderType::eCompute )
                .SetLanguage( isVulkan ? ShaderLanguage::eSPIRV : ShaderLanguage::eDXIL )
                .SetEntryPoint( instance.shaderEntryPoint )
                .SetContents( const_cast<void *>( binary.bytecode ), binary.size ) ) };
            pipeline.mPipeline = device.CreatePipeline( ComputePipelineDescription{}
                .SetPipelineLayout( layout )
                .SetComputeStage( shader ) );
            state.mPipelines.push_back( eastl::move( pipeline ) );
        }
    }

    auto NrdDenoiser::RegisterPack( FrameGraph &graph ) -> void {
        const auto &state{ *mState };
        const auto pipeline{ graph.CreateCompute( "NRD_PackPipeline", "Nrd_Pack_Comp.slang" ) };

        auto task{ FGTask::Compute( "NRD_Pack", kPassGroup ) };

        for ( const auto texture: { state.mFrame.mSignals.mDiffuse, state.mFrame.mSignals.mSpecular, state.mFrame.mSignals.mBase,
                  state.mFrame.mGuides.mNormalRoughness, state.mFrame.mGuides.mDiffuseAlbedo, state.mFrame.mGuides.mSpecularAlbedo,
                  state.mFrame.mGuides.mDepth, state.mFrame.mGuides.mMotion } ) {
            task.Reads( texture );
        }

        for ( const auto texture: { state.mPackedDiffuse, state.mPackedSpecular, state.mPackedNormal, state.mViewDepth, state.mMotion } ) {
            task.Writes( texture );
        }

        graph.AddTask( task.Executes( [this, pipeline]( ComputeContext &context, Blackboard &blackboard ) {
            const auto &state{ *mState };

            if ( !state.IsFrameReady( blackboard ) ) {
                return;
            }

            struct Parameters {
                uint4 mSignals{};
                uint4 mGuides{};
                uint4 mOutputs{};
                u32 mOutputMotion{};
                u32 mMethod{};
                u32 mWidth{};
                u32 mHeight{};
                f32 mLightScale{};
            };

            const auto &signals{ state.mFrame.mSignals };
            const auto &guides{ state.mFrame.mGuides };
            context.Bind( pipeline );
            context.SetParameters( Parameters{
                .mSignals = { context.GetSRV( signals.mDiffuse ), context.GetSRV( signals.mSpecular ), context.GetSRV( signals.mBase ),
                    context.GetSRV( guides.mNormalRoughness ) },
                .mGuides = { context.GetSRV( guides.mDiffuseAlbedo ), context.GetSRV( guides.mSpecularAlbedo ), context.GetSRV( guides.mDepth ),
                    context.GetSRV( guides.mMotion ) },
                .mOutputs = { context.GetUAV( state.mPackedDiffuse ), context.GetUAV( state.mPackedSpecular ), context.GetUAV( state.mPackedNormal ),
                    context.GetUAV( state.mViewDepth ) },
                .mOutputMotion = context.GetUAV( state.mMotion ),
                .mMethod = as<u32>( mSettings.mType ),
                .mWidth = state.mFrame.mInputSize.x,
                .mHeight = state.mFrame.mInputSize.y,
                .mLightScale = state.mLightScale,
            } );
            context.DispatchThreads( state.mFrame.mInputSize, kNrdGroupSide );
        } ) );
    }

    auto NrdDenoiser::RegisterConfidence( FrameGraph &graph ) -> void {
        const auto &state{ *mState };
        const auto pipeline{ graph.CreateCompute( "NRD_ConfidencePipeline", "Nrd_Confidence_Comp.slang" ) };

        auto task{ FGTask::Compute( "NRD_Confidence", kPassGroup ) };
        task.Writes( state.mConfidence );

        if ( state.mFrame.mLightChange.mHandle ) {
            task.Reads( state.mFrame.mLightChange );
        }

        graph.AddTask( task.Executes( [this, pipeline]( ComputeContext &context, Blackboard &blackboard ) {
            const auto &state{ *mState };

            if ( !state.IsFrameReady( blackboard ) ) {
                return;
            }

            struct Parameters {
                u32 mLightChange{};
                u32 mOutput{};
                u32 mWidth{};
                u32 mHeight{};
                u32 mBlockSize{};
            };

            const bool isMeasured{ state.mFrame.mLightChange.mHandle && mSettings.mResponsiveHistory };
            context.Bind( pipeline );
            context.SetParameters( Parameters{
                .mLightChange = isMeasured ? context.GetSRV( state.mFrame.mLightChange ) : 0,
                .mOutput = context.GetUAV( state.mConfidence ),
                .mWidth = state.mFrame.mInputSize.x,
                .mHeight = state.mFrame.mInputSize.y,
                .mBlockSize = isMeasured ? kLightProbeBlock : 0,
            } );
            context.DispatchThreads( state.mFrame.mInputSize, kNrdGroupSide );
        } ) );
    }

    auto NrdDenoiser::RegisterFilter( FrameGraph &graph, IGpuDevice & ) -> void {
        const auto &state{ *mState };
        auto upload{ FGTask::Transfer( "NRD_Upload", kPassGroup ) };

        for ( const auto constants: state.mConstants ) {
            upload.CopyDestination( constants );
        }

        graph.AddTask( upload.Executes( [this]( TransferContext &context ) {
            const auto &state{ *mState };

            for ( usize index{}; index < state.mDispatches.size(); ++index ) {
                if ( const auto &bytes{ state.mDispatches[index].mConstants }; !bytes.empty() ) {
                    context.Upload( state.mConstants[index], 0, bytes.data(), bytes.size() );
                }
            }
        } ) );

        // The library's dispatches read and write its images in turn: this pass moves them between the
        // two states itself. REBLUR patches the motion in place, so that image is written too.
        auto filter{ FGTask::Compute( "NRD_Filter", kPassGroup ) };

        for ( const auto constants: state.mConstants ) {
            filter.Reads( FGPipelineStage::eConstantBuffer, constants );
        }

        for ( const auto texture: { state.mPackedDiffuse, state.mPackedSpecular, state.mPackedNormal, state.mViewDepth, state.mConfidence } ) {
            filter.Reads( texture );
        }

        for ( const auto texture: { state.mMotion, state.mDiffuse, state.mSpecular, state.mValidation } ) {
            filter.Writes( texture );
        }

        for ( const auto texture: state.mPermanent ) {
            filter.Writes( texture );
        }

        for ( const auto texture: state.mTransient ) {
            filter.Writes( texture );
        }

        graph.AddTask( filter.Executes( [this]( ComputeContext &context, Blackboard &blackboard ) {
            auto &state{ *mState };
            auto &info{ blackboard.Get<DenoiserModuleInfo>() };
            info.mValidationReady = false;

            if ( !state.IsFrameReady( blackboard ) ) {
                state.mRestarts = true;
                state.mIsReady = false;
                return;
            }

            for ( usize index{}; index < state.mDispatches.size(); ++index ) {
                const auto &dispatch{ state.mDispatches[index] };
                const auto &pipeline{ state.mPipelines[dispatch.mPipeline] };
                context.DispatchExternalCompute( { state.mDevice, pipeline.mPipeline, pipeline.mResources, state.mConstantLayout,
                    state.mConstants[index], state.mConstantSlot, dispatch.mTextures, state.mSamplers, state.mSamplerSlot,
                    { dispatch.mX, dispatch.mY, 1 } } );
            }

            info.mValidationReady = mSettings.mValidation;
        } ) );
    }

    auto NrdDenoiser::RegisterComposite( FrameGraph &graph ) -> void {
        const auto &state{ *mState };
        const auto pipeline{ graph.CreateCompute( "NRD_CompositePipeline", "Nrd_Composite_Comp.slang" ) };

        graph.AddTask( FGTask::Compute( "NRD_Composite", kPassGroup )
            .Reads( state.mDiffuse )
            .Reads( state.mSpecular )
            .Reads( state.mFrame.mGuides.mDiffuseAlbedo )
            .Reads( state.mFrame.mGuides.mSpecularAlbedo )
            .Reads( state.mFrame.mSignals.mBase )
            .Writes( state.mComposited )
            .Executes( [this, pipeline]( ComputeContext &context ) {
                const auto &state{ *mState };

                if ( !state.mIsReady ) {
                    return;
                }

                struct Parameters {
                    uint4 mInputs{};
                    u32 mBase{};
                    u32 mOutput{};
                    u32 mWidth{};
                    u32 mHeight{};
                    u32 mMethod{};
                    f32 mLightScale{};
                    uint2 mPadding{};
                };

                const auto &guides{ state.mFrame.mGuides };
                context.Bind( pipeline );
                context.SetParameters( Parameters{
                    .mInputs = { context.GetSRV( state.mDiffuse ), context.GetSRV( state.mSpecular ), context.GetSRV( guides.mDiffuseAlbedo ),
                        context.GetSRV( guides.mSpecularAlbedo ) },
                    .mBase = context.GetSRV( state.mFrame.mSignals.mBase ),
                    .mOutput = context.GetUAV( state.mComposited ),
                    .mWidth = state.mFrame.mInputSize.x,
                    .mHeight = state.mFrame.mInputSize.y,
                    .mMethod = as<u32>( mSettings.mType ),
                    .mLightScale = state.mLightScale,
                } );
                context.DispatchThreads( state.mFrame.mInputSize, kNrdGroupSide );
            } ) );
    }

    auto NrdDenoiser::RegisterResolve( FrameGraph &graph ) -> void {
        const auto &state{ *mState };
        const auto sampler{ graph.Create( FGSamplerDescription{}
            .SetName( "NRD_ResolveSampler" )
            .SetFilter( SamplerFilter::eLinear )
            .SetWrap( SamplerWrapMode::eClampToEdge ) ) };
        const auto pipeline{ graph.CreateCompute( "NRD_ResolvePipeline", "Nrd_Resolve_Comp.slang" ) };

        graph.AddTask( FGTask::Compute( "NRD_Resolve", kPassGroup )
            .Reads( state.mComposited )
            .Reads( state.mResolveHistory )
            .Reads( state.mViewDepth )
            .Writes( state.mOutput )
            .Executes( [this, sampler, pipeline]( ComputeContext &context ) {
                const auto &state{ *mState };

                if ( !state.mIsReady ) {
                    return;
                }

                // A moving view follows its history with a steady share of the new frame; a still one
                // settles into the mean of all its frames.
                constexpr f32 kMovingWeight{ 0.1f };
                constexpr f32 kSettledWeight{ 1.0f / 64.0f };
                const auto stillWeight{ glm::clamp( 1.0f / as<f32>( state.mStillFrames + 1 ), kSettledWeight, kMovingWeight ) };
                const auto weight{ state.mStillFrames != 0 ? stillWeight : kMovingWeight };

                struct Parameters {
                    float4x4 mReprojection{};
                    float4 mDepthToClip{};
                    u32 mColor{};
                    u32 mHistory{};
                    u32 mViewDepth{};
                    u32 mOutput{};
                    u32 mSampler{};
                    u32 mSize{}; // width | height << 16
                    f32 mWeight{};
                    u32 mIsStill{};
                };

                context.Bind( pipeline );
                context.SetParameters( Parameters{
                    .mReprojection = state.mReprojection,
                    .mDepthToClip = state.mDepthToClip,
                    .mColor = context.GetSRV( state.mComposited ),
                    .mHistory = context.GetSRV( state.mResolveHistory ),
                    .mViewDepth = context.GetSRV( state.mViewDepth ),
                    .mOutput = context.GetUAV( state.mOutput ),
                    .mSampler = context.GetSampler( sampler ),
                    .mSize = state.mFrame.mInputSize.x | state.mFrame.mInputSize.y << 16,
                    .mWeight = glm::max( weight, 1.0f / as<f32>( state.mHistoryAge + 1 ) ),
                    .mIsStill = state.mStillFrames != 0 ? 1u : 0u,
                } );
                context.DispatchThreads( state.mFrame.mInputSize, kNrdGroupSide );
            } ) );

        graph.AddTask( FGTask::Transfer( "NRD_KeepResolved", kPassGroup )
            .CopySource( state.mOutput )
            .CopyDestination( state.mResolveHistory )
            .Executes( [this]( TransferContext &context ) {
                const auto &state{ *mState };

                if ( !state.mIsReady ) {
                    return;
                }

                const TextureSlice slice{
                    .mWidth = state.mFrame.mInputSize.x,
                    .mHeight = state.mFrame.mInputSize.y,
                    .mDepth = 1,
                };
                context.CopyTexture( state.mOutput, slice, state.mResolveHistory, slice );
            } ) );
    }

    auto NrdDenoiser::Prepare( const DenoiserView &view ) -> void {
        auto &state{ *mState };
        const auto &rays{ *view.mRays };
        state.mIsReady = false;
        state.mDispatches.clear();

        if ( !state.mInstance || !view.mCamera || !rays.IsReady() ) {
            state.mRestarts = true;
            return;
        }

        const auto &camera{ *view.mCamera };
        const auto worldToView{ camera.GetViewMatrix() };
        const auto projection{ camera.GetProjection() };
        const bool isCut{ state.mRestarts || state.mWorld != view.mWorld || state.mTopologyRevision != rays.GetTopologyRevision() ||
                          state.mResetRevision != mSettings.mResetRevision || glm::distance( state.mPreviousPosition, camera.GetPosition() ) > kCutDistance ||
                          glm::length( float4{ projection[0] - state.mPreviousProjection[0] } ) > kCutProjectionChange ||
                          glm::dot( float3{ glm::inverse( worldToView )[2] }, float3{ glm::inverse( state.mPreviousView )[2] } ) < kCutViewCosine };
        const auto previousView{ isCut ? worldToView : state.mPreviousView };
        const auto previousProjection{ isCut ? projection : state.mPreviousProjection };

        nrd::CommonSettings common{};
        std::memcpy( common.worldToViewMatrix, &worldToView, sizeof( worldToView ) );
        std::memcpy( common.viewToClipMatrix, &projection, sizeof( projection ) );
        std::memcpy( common.worldToViewMatrixPrev, &previousView, sizeof( previousView ) );
        std::memcpy( common.viewToClipMatrixPrev, &previousProjection, sizeof( previousProjection ) );

        const auto size{ state.mFrame.mInputSize };
        common.resourceSize[0] = common.resourceSizePrev[0] = common.rectSize[0] = common.rectSizePrev[0] = static_cast<uint16_t>( size.x );
        common.resourceSize[1] = common.resourceSizePrev[1] = common.rectSize[1] = common.rectSizePrev[1] = static_cast<uint16_t>( size.y );

        // The guides' motion: pixels, and the change of view z.
        common.isMotionVectorInWorldSpace = false;
        common.motionVectorScale[0] = 1.0f / as<f32>( size.x );
        common.motionVectorScale[1] = 1.0f / as<f32>( size.y );
        common.motionVectorScale[2] = 1.0f;
        common.frameIndex = rays.GetTraceFrameIndex();

        // Full paths move through the pixel; raster moves the picture instead.
        const auto jitter{ state.mFrame.mIsPathTracing ? rays.GetFilmJitter() : -view.mFilmShift };
        common.cameraJitter[0] = jitter.x;
        common.cameraJitter[1] = jitter.y;
        common.cameraJitterPrev[0] = isCut ? jitter.x : state.mPreviousJitter.x;
        common.cameraJitterPrev[1] = isCut ? jitter.y : state.mPreviousJitter.y;

        common.denoisingRange = kDenoisingRange;
        common.accumulationMode = isCut ? nrd::AccumulationMode::CLEAR_AND_RESTART : nrd::AccumulationMode::CONTINUE;
        common.disocclusionThreshold = mSettings.mDisocclusionThreshold;
        common.enableValidation = mSettings.mValidation;
        common.isHistoryConfidenceAvailable = true;
        CheckNrd( nrd::SetCommonSettings( *state.mInstance, common ) );

        // The two methods name the same controls differently. Every sample is diffuse or specular, so the
        // hit distance a pixel lacks comes from its neighbors.
        const auto historyFrames{ mSettings.mHistoryFrames };
        const auto fastHistoryFrames{ glm::min( mSettings.mFastHistoryFrames, historyFrames ) };
        const auto hitDistances{ state.mFrame.mIsPathTracing ? nrd::HitDistanceReconstructionMode::AREA_5X5 : nrd::HitDistanceReconstructionMode::AREA_3X3 };

        if ( mSettings.mType == DenoiserType::eReblur ) {
            nrd::ReblurSettings settings{};
            settings.diffusePrepassBlurRadius = 12.0f;
            settings.specularPrepassBlurRadius = 16.0f;
            settings.maxBlurRadius = 16.0f;
            settings.convergenceSettings.b = 0.2f;
            settings.maxAccumulatedFrameNum = historyFrames;
            settings.maxFastAccumulatedFrameNum = fastHistoryFrames;
            settings.historyFixFrameNum = glm::min( kHistoryFixFrames, fastHistoryFrames - 1 );
            settings.hitDistanceReconstructionMode = hitDistances;
            settings.enableAntiFirefly = mSettings.mAntiFirefly;
            CheckNrd( nrd::SetDenoiserSettings( *state.mInstance, kDenoiserId, &settings ) );
        }
        else {
            nrd::RelaxSettings settings{};
            settings.diffuseMaxAccumulatedFrameNum = historyFrames;
            settings.specularMaxAccumulatedFrameNum = historyFrames;
            settings.diffuseMaxFastAccumulatedFrameNum = fastHistoryFrames;
            settings.specularMaxFastAccumulatedFrameNum = fastHistoryFrames;
            settings.historyFixFrameNum = glm::min( kHistoryFixFrames, fastHistoryFrames - 1 );
            settings.atrousIterationNum = mSettings.mAtrousIterations;
            settings.hitDistanceReconstructionMode = hitDistances;
            settings.enableAntiFirefly = mSettings.mAntiFirefly;
            CheckNrd( nrd::SetDenoiserSettings( *state.mInstance, kDenoiserId, &settings ) );
        }

        CollectDispatches();

        // What the resolve needs.
        const auto revision{ rays.GetSampleProgress().mRevision };
        const auto viewProjection{ projection * worldToView };
        state.mStillFrames = !isCut && revision == state.mAccumulationRevision ? state.mStillFrames + 1 : 0;
        state.mHistoryAge = isCut ? 0 : state.mHistoryAge + 1;
        state.mAccumulationRevision = revision;
        state.mReprojection = previousProjection * previousView * glm::inverse( viewProjection );
        state.mDepthToClip = { projection[2][2], projection[3][2], projection[2][3], projection[3][3] };

        // Only a frame whose dispatches are complete becomes the last one.
        state.mPreviousView = worldToView;
        state.mPreviousProjection = projection;
        state.mPreviousPosition = camera.GetPosition();
        state.mPreviousJitter = jitter;
        state.mWorld = view.mWorld;
        state.mTopologyRevision = rays.GetTopologyRevision();
        state.mResetRevision = mSettings.mResetRevision;
        state.mRestarts = false;
        state.mIsReady = true;
    }

    auto NrdDenoiser::CollectDispatches() -> void {
        auto &state{ *mState };
        const nrd::DispatchDesc *dispatches{};
        uint32_t count{};
        CheckNrd( nrd::GetComputeDispatches( *state.mInstance, &kDenoiserId, 1, dispatches, count ) );

        if ( count > state.mConstants.size() ) {
            MKT_THROW_RUNTIME_ERROR( "NRD exceeded its advertised dispatch budget." );
        }

        // An image and whether the filter pass moves it between states itself.
        const auto resolve{ [&state]( const nrd::ResourceDesc &resource ) -> eastl::pair<FGTextureHandle, bool> {
            switch ( resource.type ) {
                case nrd::ResourceType::IN_DIFF_CONFIDENCE:
                case nrd::ResourceType::IN_SPEC_CONFIDENCE:
                    return { state.mConfidence, false };
                case nrd::ResourceType::IN_MV:
                    return { state.mMotion, true };
                case nrd::ResourceType::IN_NORMAL_ROUGHNESS:
                    return { state.mPackedNormal, false };
                case nrd::ResourceType::IN_VIEWZ:
                    return { state.mViewDepth, false };
                case nrd::ResourceType::IN_DIFF_RADIANCE_HITDIST:
                    return { state.mPackedDiffuse, false };
                case nrd::ResourceType::IN_SPEC_RADIANCE_HITDIST:
                    return { state.mPackedSpecular, false };
                case nrd::ResourceType::OUT_DIFF_RADIANCE_HITDIST:
                    return { state.mDiffuse, true };
                case nrd::ResourceType::OUT_SPEC_RADIANCE_HITDIST:
                    return { state.mSpecular, true };
                case nrd::ResourceType::OUT_VALIDATION:
                    return { state.mValidation, true };
                case nrd::ResourceType::PERMANENT_POOL:
                    return { state.mPermanent.at( resource.indexInPool ), true };
                case nrd::ResourceType::TRANSIENT_POOL:
                    return { state.mTransient.at( resource.indexInPool ), true };
                default:
                    MKT_THROW_RUNTIME_ERROR( "NRD requested an unbound input signal." );
            }
        } };

        const auto &offsets{ nrd::GetLibraryDesc()->spirvBindingOffsets };

        for ( u32 index{}; index < count; ++index ) {
            const auto &source{ dispatches[index] };
            State::Dispatch dispatch{
                .mPipeline = source.pipelineIndex,
                .mX = source.gridWidth,
                .mY = source.gridHeight,
            };

            if ( source.constantBufferDataSize ) {
                dispatch.mConstants.assign( source.constantBufferData, source.constantBufferData + source.constantBufferDataSize );
            }

            u32 textures{};
            u32 storages{};

            for ( u32 slot{}; slot < source.resourcesNum; ++slot ) {
                const auto &resource{ source.resources[slot] };
                const auto [texture, isInternal]{ resolve( resource ) };
                const bool isStorage{ resource.descriptorType == nrd::DescriptorType::STORAGE_TEXTURE };
                const auto binding{ isStorage ? offsets.storageTextureAndBufferOffset + storages++ : offsets.textureOffset + textures++ };
                dispatch.mTextures.push_back( { texture, binding, isStorage, isInternal } );
            }

            state.mDispatches.push_back( eastl::move( dispatch ) );
        }
    }
#else
    auto NrdDenoiser::GetOutput() const -> FGTextureHandle {
        return {};
    }

    auto NrdDenoiser::Initialize( FrameGraph &, IGpuDevice &, const DenoiserFrame & ) -> void {
        mState->mError = "NRD is disabled in this build.";
    }

    auto NrdDenoiser::Prepare( const DenoiserView & ) -> void {
    }

    auto NrdDenoiser::CreateImages( FrameGraph &, const DenoiserFrame & ) -> void {
    }

    auto NrdDenoiser::CreatePipelines( FrameGraph &, IGpuDevice & ) -> void {
    }

    auto NrdDenoiser::RegisterPack( FrameGraph & ) -> void {
    }

    auto NrdDenoiser::RegisterConfidence( FrameGraph & ) -> void {
    }

    auto NrdDenoiser::RegisterFilter( FrameGraph &, IGpuDevice & ) -> void {
    }

    auto NrdDenoiser::RegisterComposite( FrameGraph & ) -> void {
    }

    auto NrdDenoiser::RegisterResolve( FrameGraph & ) -> void {
    }

    auto NrdDenoiser::CollectDispatches() -> void {
    }
#endif

    // =================================================
    // Open Image Denoise
    // =================================================

    static constexpr u32 kGroupSide{ 8 };

    struct OidnDenoiser::State final {
        DenoiserFrame mFrame{};
        DenoiserView mView{};

        FGDenoiserHandle mDenoiser{};
        FGTextureHandle mAlbedo{};
        FGTextureHandle mNormal{};
        FGTextureHandle mOutput{};

        // This frame's picture, and the one the result was filtered from.
        SampleProgress mProgress{};
        SampleProgress mFiltered{};

        eastl::string mError{};
        bool mIsInitialized{};
        bool mIsReady{};
        bool mHasOutput{};
    };

    // Filtering a picture that is still building up is only worth it when it has clearly less noise:
    // every doubling of its samples, and once when it is finished.
    static auto IsFilterDue( const SampleProgress &now, const SampleProgress &filtered ) -> bool {
        const bool isBuildingUp{ now.mSamples != 0 && now.mRevision == filtered.mRevision };
        const bool isFinished{ now.mSamples == now.mLimit && filtered.mSamples != now.mLimit };
        return !isBuildingUp || isFinished || now.mSamples >= filtered.mSamples * 2;
    }

    OidnDenoiser::OidnDenoiser()
        : mState{ eastl::make_unique<State>() } {
    }

    OidnDenoiser::~OidnDenoiser() = default;

    auto OidnDenoiser::SetSettings( const DenoiserSettings &settings ) -> void {
        mSettings = settings;
    }

    auto OidnDenoiser::GetOutput() const -> FGTextureHandle {
        return mState->mOutput;
    }

    auto OidnDenoiser::HasOutput() const -> bool {
        return mState->mHasOutput;
    }

    auto OidnDenoiser::GetError() const -> const eastl::string & {
        return mState->mError;
    }

    auto OidnDenoiser::Shutdown() -> void {
        mState = eastl::make_unique<State>();
    }

    auto OidnDenoiser::Prepare( const DenoiserView &view ) -> void {
        auto &state{ *mState };
        state.mView = view;
        state.mIsReady = state.mError.empty() && view.mRays->IsReady();
        state.mProgress = view.mRays->GetSampleProgress();
    }

    auto OidnDenoiser::Initialize( FrameGraph &graph, IGpuDevice &, const DenoiserFrame &frame ) -> void {
        auto &state{ *mState };
        state.mFrame = frame;

        const auto createImage{ [&]( cstr name ) {
            return graph.Create( FGTextureDescription{}
                .SetName( name )
                .SetWidth( frame.mInputSize.x )
                .SetHeight( frame.mInputSize.y )
                .SetFormat( Format::eRGBA16_FLOAT )
                .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess ) );
        } };

        state.mOutput = createImage( "OIDN_Output" );
        state.mAlbedo = createImage( "OIDN_Albedo" );
        state.mNormal = createImage( "OIDN_Normal" );

        state.mDenoiser = graph.Create( FGDenoiserDescription{}
            .SetName( "OIDN_ViewState" )
            .SetType( ImageDenoiserType::eOidn )
            .SetQuality( static_cast<ImageDenoiserQuality>( mSettings.mOidnQuality ) )
            .SetInputSize( frame.mInputSize )
            .SetOutputSize( frame.mInputSize )
            .SetGuides( true ) );

        graph.AddTask( FGTask::Compute( "OIDN_Initialize", kPassGroup )
            .Uses( FGPipelineStage::eCopy, state.mDenoiser, FGResourceAccess::eWrite )
            .Uses( FGPipelineStage::eComputeShader, state.mDenoiser, FGResourceAccess::eWrite )
            .RunsOnce()
            .Executes( [this]( ComputeContext &context ) {
                mState->mIsInitialized = context.InitializeDenoiser( mState->mDenoiser );
                mState->mHasOutput = false;
                mState->mError = context.GetDenoiserError( mState->mDenoiser );
            } ) );

        const auto pipeline{ graph.CreateCompute( "OIDN_GuidesPipeline", "Oidn_Guides.slang" ) };

        // The guides converge like the picture: averaged, they are worth many times the samples.
        graph.AddTask( FGTask::Compute( "OIDN_Guides", kPassGroup )
            .Reads( frame.mGuides.mDiffuseAlbedo )
            .Reads( frame.mGuides.mSpecularAlbedo )
            .Reads( frame.mGuides.mNormalRoughness )
            .Writes( state.mAlbedo )
            .Writes( state.mNormal )
            .Executes( [this, pipeline]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &state{ *mState };
                const auto &guides{ state.mFrame.mGuides };
                const auto size{ state.mFrame.mInputSize };

                if ( !state.mIsReady || state.mView.mAccumulationWeight <= 0.0f || !blackboard.Get<RayTracingInfo>().mTraceOutputsReady ) {
                    return;
                }

                struct Parameters {
                    u32 mDiffuse{};
                    u32 mSpecular{};
                    u32 mNormal{};
                    u32 mOutputAlbedo{};
                    u32 mOutputNormal{};
                    u32 mWidth{};
                    u32 mHeight{};
                    f32 mWeight{};
                };

                context.Bind( pipeline );
                context.SetParameters( Parameters{
                    .mDiffuse = context.GetSRV( guides.mDiffuseAlbedo ),
                    .mSpecular = context.GetSRV( guides.mSpecularAlbedo ),
                    .mNormal = context.GetSRV( guides.mNormalRoughness ),
                    .mOutputAlbedo = context.GetUAV( state.mAlbedo ),
                    .mOutputNormal = context.GetUAV( state.mNormal ),
                    .mWidth = size.x,
                    .mHeight = size.y,
                    .mWeight = state.mView.mAccumulationWeight,
                } );
                context.DispatchThreads( size, kGroupSide );
            } ) );

        // Storage reads give the library the general layout without making it a writer of its inputs.
        graph.AddTask( FGTask::Compute( "OIDN_Filter", kPassGroup )
            .Uses( FGPipelineStage::eComputeShader, state.mDenoiser, FGResourceAccess::eWrite )
            .ReadsStorage( frame.mAccumulated )
            .ReadsStorage( state.mAlbedo )
            .ReadsStorage( state.mNormal )
            .Writes( state.mOutput )
            .Executes( [this]( ComputeContext &context, Blackboard &blackboard ) {
                auto &state{ *mState };

                if ( !state.mIsInitialized || !state.mIsReady || !state.mView.mFiltersStillPicture ||
                     !blackboard.Get<RayTracingInfo>().mTraceOutputsReady ) {
                    state.mHasOutput = false;
                    return;
                }

                if ( state.mHasOutput && !IsFilterDue( state.mProgress, state.mFiltered ) ) {
                    return;
                }

                const FGDenoiserDispatch dispatch{
                    .mColor = state.mFrame.mAccumulated,
                    .mDiffuseAlbedo = state.mAlbedo,
                    .mNormalRoughness = state.mNormal,
                    .mOutput = state.mOutput,
                };

                const auto result{ context.DispatchDenoiser( state.mDenoiser, dispatch ) };
                state.mHasOutput = result == DenoiserResult::eSuccess;
                state.mFiltered = state.mProgress;

                if ( !state.mHasOutput ) {
                    state.mError = context.GetDenoiserError( state.mDenoiser );
                    state.mIsReady = false;
                }
            } ) );
    }

}// namespace mikoto::graphics
