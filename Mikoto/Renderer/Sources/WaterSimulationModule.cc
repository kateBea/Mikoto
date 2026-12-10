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

#include <bit>
#include <cmath>

#include <EASTL/algorithm.h>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Logging/Logger.hh>

#include <Material/SkyboxMaterial.hh>

#include <Memory/Allocator.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/ForwardRenderer/Passes/AtmosphereModule.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/CloudsModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/PresentationModule.hh>
#include <Renderer/ForwardRenderer/Passes/ShadowMappingModule.hh>
#include <Renderer/ForwardRenderer/Passes/TerrainGenerationModule.hh>
#include <Renderer/ForwardRenderer/Passes/WaterSimulationModule.hh>
#include <Renderer/ForwardRenderer/WaterSpectrum.hh>
#include <Renderer/Rhi/Types.hh>

#include <Scene/Camera.hh>
#include <Scene/Component.hh>

namespace mikoto::renderer {
    // https://www.bealto.com/gpu-fft.html
    // https://arm-software.github.io/opengl-es-sdk-for-android/ocean_f_f_t.html
    // https://3dmodelizm.ru/ext/graphics.ucsd.edu/courses/rendering/2005/jdewall/tessendorf.pdf
    // https://developer.nvidia.com/gpugems/gpugems2/part-ii-shading-lighting-and-shadows/chapter-18-using-vertex-texture-displacement

    using namespace mikoto::core;

    static constexpr u32 kFftResolution{ kWaterSpectrumResolution };// Keep in sync with WaterFFT_Helpers.slang.
    static constexpr u32 kFftTileSize{ 8 };
    static constexpr u32 kFftSampleCount{ kFftResolution * kFftResolution };
    static constexpr u32 kFftGradientComponents{ 3 };
    static constexpr u32 kFftGradientMipCount{ std::bit_width( kFftResolution ) };
    static constexpr u32 kFftGradientSampleCount{ ( kFftSampleCount * 4 - 1 ) / 3 };
    static constexpr f32 kWaterGravity{ 9.81f };
    // Keep the appearance flags in sync with WaterScreenSpace_Helpers.slang.
    static constexpr u32 kWaterScreenReflections{ 128u };
    static constexpr u32 kWaterScreenRefraction{ 256u };
    static constexpr u32 kWaterAdaptiveGeometry{ 512u };
    static constexpr u32 kWaterCoastSide{ 512 };
    static constexpr u32 kWaterCoastMaximumSteps{ 7 };
    static constexpr f32 kWaterCoastMaximumStep{ .04f };
    static constexpr u32 kWaterMaximumInteractors{ 32 };
    static constexpr u32 kWaterDistantReflectionFilter{ 1024u };
    static constexpr f64 kFftLoopSeconds{ 600.0 };// Frequencies are snapped to this period.

    // Keep these records in sync with base/Water_Helpers.slang. Using float4
    // groups avoids float3 array-stride differences between shader backends.
    struct WaterWaveGPU {
        core::float4 mDirectionAmplitudeFrequency{};
        core::float4 mPhaseHorizontal{};
    };
    struct WaterSurfaceGPU {
        core::float4x4 mWorld{};
        core::float4 mColorRoughness{};
        core::float4 mAttenuation{};// absorption color, attenuation distance
        core::float4 mOptics{};     // IOR, transmission, thickness, foam amount
        core::uint4 mGeometry{};    // first vertex, first index, columns, overlay flags
        core::uint4 mSimulation{};  // first wave, count, simulation type, FFT sample offset
        core::float4 mDebugPreviewColor{};
        core::float4 mFft{};// Reciprocal cascade lengths XYZ, active cascade count W.
        core::float4 mGeometryLod{};// Local camera XZ and focus radii XZ.
        core::float4x4 mWorldToLocal{};
        core::float4 mBounds{};
        core::float4 mScattering{};
        core::float4 mCoast{};
        core::float4 mCaustics{};
        SPointer mTerrainVertices{};
        SPointer mTerrainRecords{};
        SPointer mCoastField{};
        SPointer mCoastHistory{};
        core::float4 mCoastPatch{};
        core::float4 mCoastPrevious{};
        core::float4 mCoastSettings{};
        core::uint4 mCoastRange{};
        core::uint4 mAirResources{ 0xffffffffu };
        core::float2 mScreenSpace{};
        core::uint2 mRefractionTextures{ 0xffffffffu };
        SPointer mInteractors{};
        core::uint2 mInteractorRange{};
        core::float4 mDynamics{};// Wave speed, velocity damping, foam diffusion, orbital drift.
        core::uint4 mArtTextures{ 0xffffffffu };
        core::float4 mArtSettings{};// Foam tiling/contrast, detail-normal tiling/strength.
        core::float4 mArtScroll{};// Scroll XY, foam-mask strength, reserved.
    };

    static_assert( sizeof( WaterSurfaceGPU ) == 528 );

    struct WaterInteractorGPU {
        core::float4 mPositionRadius{};// Water-local XYZ, world-space sphere radius.
        core::float4 mVelocityStrength{};// Water-axis velocity in m/s, acceleration scale.
        core::float4 mPreviousFoam{};// Swept centre XZ, contact foam rate, reserved.
    };

    struct WaterFftSpectrumParameters {
        core::u64 mInitialSpectrum{};
        core::u64 mOutput{};
        core::u32 mInitialOffset{};
        core::u32 mOutputOffset{};
        core::f32 mPatchLength{};
        core::f32 mTime{};
        core::f32 mChoppiness{};
        core::f32 mDepth{};
    };

    struct WaterFftTransformParameters {
        core::u64 mInput{};
        core::u64 mOutput{};
        core::u32 mSampleOffset{};
        core::u32 mColumns{};
    };

    struct WaterFftGradientParameters {
        core::u64 mDisplacement{};
        core::u64 mGradients{};
        core::u64 mPrevious{};
        core::u32 mSampleOffset{};
        core::f32 mInverseDoubleSpacing{};
        core::f32 mInverseDelta{};
    };

    static auto CreateWaterFftBuffer( FrameGraph &graph, cstr name ) -> FGBufferHandle {
        return graph.Create( FGBufferDescription{}
            .SetName( name )
            .SetSizeBytes( sizeof( core::float4 ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured |
                           rhi::BufferUsageFlagsBits::CopyDest | rhi::BufferUsageFlagsBits::CopySource )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );
    }

    static auto CreateSharedWaterBuffer( core::cstr name ) -> eastl::shared_ptr<FGSharedBufferStorage> {
        auto storage{ eastl::make_shared<FGSharedBufferStorage>() };
        storage->mDescription = rhi::BufferCreateDescription{}
            .SetName( name )
            .SetByteSize( sizeof( core::float4 ) )
            .SetBufferUsage( rhi::BufferUsageFlagsBits::Structured |
                rhi::BufferUsageFlagsBits::CopySource | rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal );
        return storage;
    }

    WorldWaterData::WorldWaterData()
        : mInitial{ CreateSharedWaterBuffer( "World_WaterInitialSpectrum" ) },
          mSpectrum{ CreateSharedWaterBuffer( "World_WaterSpectrum" ) },
          mRows{ CreateSharedWaterBuffer( "World_WaterFftRows" ) },
          mDisplacement{ CreateSharedWaterBuffer( "World_WaterDisplacement" ) },
          mPrevious{ CreateSharedWaterBuffer( "World_WaterPreviousDisplacement" ) },
          mGradients{ CreateSharedWaterBuffer( "World_WaterGradients" ) } {
    }

    auto WorldWaterData::IsFftUpdateRequired( const eastl::vector<WaterFftPatch> &patches ) const -> bool {
        return !patches.empty() && ( !mHasCompletedFft || mCompletedPatches != patches );
    }

    WaterSimulationModule::~WaterSimulationModule() = default;

    WaterSimulationModule::WaterSimulationModule( rhi::RenderResolution resolution )
        : mRefraction{ resolution },
          mResolution{ resolution } {
        SetScene( nullptr );
    }

    auto WaterSimulationModule::SetCamera( const scene::Camera *camera ) -> void {
        mCamera = camera;
        mRefraction.SetCamera( camera );
    }

    auto WaterSimulationModule::SetScene( const scene::World *scene ) -> void {
        auto state{ scene ? scene->GetRenderState() :
            !mScene && mWorldState ? mWorldState : core::Ref<WorldRenderState>::New() };
        if ( mScene != scene || mWorldState != state ) {
            mPlanes.clear();
            mInteractorHistory.clear();
            mFftRecorded = false;
            mFftPatches.clear();
        }
        mWorldState = eastl::move( state );
        mShared = &mWorldState->GetWater();
        // Old command lists retain the outgoing allocations while the new backend
        // receives fresh imports. No native device handles escape the RHI.
        if ( mShared->mInitial->mBuffer &&
            mShared->mInitial->mBuffer->GetOwningDevice() != RenderSystem::Get()->GetGpuDevice() ) {
            *mShared = WorldWaterData{};
            mPlanes.clear();
        }
        mScene = scene;
        mRefraction.SetWorld( scene );
    }

    auto WaterSimulationModule::GetRefraction() -> WaterRefractionModule & {
        return mRefraction;
    }

    auto WaterSimulationModule::PrepareWorld( FGResourcePreparationContext &context, core::Blackboard &blackboard ) -> void {
        mFftPatches.clear();
        if ( !mScene ) {
            return;
        }
        // The key consists of actual water membership, authored spectrum and simulation
        // time, never a renderer frame index. Paused/extra views reuse completed work.
        for ( const auto [entity, water, tag, transform]: mScene->GetRegistry()
            .view<scene::WaterRenderComponent, scene::TagComponent, scene::TransformComponent>().each() ) {
            const auto *simulation{ mScene->GetRegistry().try_get<scene::WaterSimulationComponent>( entity ) };
            if ( !tag.IsActive() || water.GetShape() != scene::WaterShape::ePlane || !simulation ||
                simulation->GetType() != scene::WaterSimulationType::eFastFourierTransform ) {
                continue;
            }
            const auto &settings{ simulation->GetFftSettings() };
            for ( core::u32 cascade{}; cascade < settings.mCascadeCount; ++cascade ) {
                auto bandSettings{ settings };
                bandSettings.mSeed += cascade * 0x9e3779b9u;
                mFftPatches.push_back( WaterFftPatch{
                    .mEntity = entity,
                    .mSettings = bandSettings,
                    .mBand = GetWaterSpectrumBand( settings, cascade ),
                    .mTime = simulation->GetTime(),
                } );
            }
        }
        if ( mFftPatches.empty() ) {
            return;
        }
        const auto &info{ blackboard.Get<WaterSimulationModuleInfo>() };
        const auto samples{ mFftPatches.size() * kFftSampleCount };
        bool replaced{ context.EnsureBufferCapacity( info.mFftInitialSpectrum, samples * sizeof( core::float2 ) ) };
        replaced |= context.EnsureBufferCapacity( info.mFftSpectrum, samples * sizeof( core::float4 ) );
        replaced |= context.EnsureBufferCapacity( info.mFftRows, samples * sizeof( core::float4 ) );
        const auto filtered{ mFftPatches.size() * kFftGradientSampleCount * sizeof( core::float4 ) };
        replaced |= context.EnsureBufferCapacity( info.mFftDisplacement, filtered );
        replaced |= context.EnsureBufferCapacity( info.mFftPrevious, filtered );
        replaced |= context.EnsureBufferCapacity( info.mFftGradients, filtered * kFftGradientComponents );
        if ( replaced ) {
            mShared->mHasCompletedFft = false;
            mShared->mUploadedSpectra.clear();
        }
    }

    auto WaterSimulationModule::CommitSimulation() -> void {
        for ( auto &plane: mPlanes ) {
            plane.mCoastOrigin = plane.mPendingCoastOrigin;
            plane.mCoastWorld = plane.mPendingCoastWorld;
            plane.mCoastTime = plane.mPendingCoastTime;
            plane.mOceanTime = plane.mPendingOceanTime;
            plane.mCoastInitialized = true;
        }
        if ( mFftRecorded ) {
            mShared->mCompletedPatches = mFftPatches;
            mShared->mHasCompletedFft = true;
            mFftRecorded = false;
        }
    }

    auto WaterSimulationModule::RegisterWaterSimulation( FrameGraph &graph, bool hdr ) -> void {
        MKT_BEGIN_PROFILER();

        mPlanes.clear();
        mFftPatches.clear();

        auto &info{ graph.GetOrCreate<WaterSimulationModuleInfo>() };
        info.mVertices = graph.Create( FGBufferDescription{}
            .SetName( "Water_Vertices" )
            .SetSizeBytes( MKT_SIZEOF( core::float3 ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured |
                           rhi::BufferUsageFlagsBits::CopySource |
                           rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );

        info.mIndices = graph.Create( FGBufferDescription{}
            .SetName( "Water_Indices" )
            .SetSizeBytes( MKT_SIZEOF( core::u32 ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured |
                           rhi::BufferUsageFlagsBits::CopySource |
                           rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );

        info.mWaves = graph.Create( FGBufferDescription{}
            .SetName( "Water_Waves" )
            .SetSizeBytes( sizeof( WaterWaveGPU ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured |
                           rhi::BufferUsageFlagsBits::CopySource |
                           rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );

        info.mSurfaces = graph.Create( FGBufferDescription{}
            .SetName( "Water_Surfaces" )
            .SetSizeBytes( sizeof( WaterSurfaceGPU ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured |
                           rhi::BufferUsageFlagsBits::CopySource |
                           rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );

        info.mCoast = CreateWaterFftBuffer( graph, "Water_Coast" );
        info.mCoastHistory = CreateWaterFftBuffer( graph, "Water_CoastHistory" );
        info.mCoastScratch = CreateWaterFftBuffer( graph, "Water_CoastScratch" );
        info.mInteractors = CreateWaterFftBuffer( graph, "Water_Interactors" );

        info.mFftRows = graph.ImportBuffer( "Water_FftRows", [this] {
            return mShared->mRows;
        } );
        info.mFftSpectrum = graph.ImportBuffer( "Water_FftSpectrum", [this] {
            return mShared->mSpectrum;
        } );
        info.mFftGradients = graph.ImportBuffer( "Water_FftGradients", [this] {
            return mShared->mGradients;
        } );
        info.mFftDisplacement = graph.ImportBuffer( "Water_FftDisplacement", [this] {
            return mShared->mDisplacement;
        } );
        info.mFftInitialSpectrum = graph.ImportBuffer( "Water_FftInitialSpectrum", [this] {
            return mShared->mInitial;
        } );

        info.mFftPrevious = graph.ImportBuffer( "Water_FftPrevious", [this] {
            return mShared->mPrevious;
        } );

        info.mArtSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Water_ArtTextureSampler" )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eRepeat ) );

        const auto colorTarget{ hdr ? graph.GetData<GeomShadingModuleInfo>().mColorImage : graph.GetData<PresentationPassData>().mColorImage };

        // Immutable pre-water HDR/depth snapshots serve both screen-space reflection
        // and refraction. Declare the copy and shader reads through the graph below;
        // sampling the live attachments would let water reflect/refract itself.
        // https://alextardif.com/Water.html
        if ( hdr ) {
            const auto [width, height]{ rhi::InferDimensions( mResolution ) };
            auto snapshot{ FGTextureDescription{}
                .SetWidth( width )
                .SetHeight( height )
                .SetDimensions( rhi::TextureDimension::eTexture2D )
                .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource |
                               rhi::TextureUsageFlagsBits::CopyDest ) };

            info.mSceneColor = graph.Create( snapshot
                    .SetName( "Water_SceneColor" )
                    .SetFormat( rhi::Format::eRGBA16_FLOAT ) );

            info.mSceneDepth = graph.Create( snapshot
                    .SetName( "Water_SceneDepth" )
                    .SetFormat( rhi::Format::eD32 ) );

            info.mSampler = graph.Create( FGSamplerDescription{}
                .SetName( "Water_Sampler" )
                .SetFilter( rhi::SamplerFilter::eLinear )
                .SetWrap( rhi::SamplerWrapMode::eClampToEdge ) );
        }

        info.mPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Water_Plane" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( true )
            .SetDepthFormat( rhi::Format::eD32 )
            .SetBlendEnable( false )
            .AddColorFormat( hdr ? rhi::Format::eRGBA16_FLOAT : rhi::Format::eBGRA8_UNORM )
            .PushShader( "WaterPlane_Vert.slang", FGStageType::eVertex )
            .PushShader( "WaterPlane_Frag.slang", FGStageType::ePixel ) );

        graph.RegisterPass(
            "WaterSimulation_Prepare",
            FGPassType::eTransfer,
            []( FGNodeBuilder &builder, core::Blackboard &b ) {
                const auto &info{ b.Get<WaterSimulationModuleInfo>() };
                const auto &terrain{ b.Get<TerrainGenerationInfo>() };
                // Preparation captures device addresses after terrain growth has
                // finished; the graph must order these CPU recording callbacks too.
                builder.UseResource( terrain.mVertices, FGPipelineStage::eCopy, FGResourceAccess::eRead );
                builder.UseResource( terrain.mSamplingRecords, FGPipelineStage::eCopy, FGResourceAccess::eRead );

                for ( const auto handle: { info.mVertices, info.mIndices, info.mWaves, info.mSurfaces, info.mCoast, info.mCoastHistory, info.mCoastScratch, info.mInteractors } ) {
                    builder.UseResource( handle, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
                }

            },
            [this]( CommandContext &ctx, core::Blackboard &b ) {
                mUploads.Clear();
                FilterWaterSimulators( ctx, b );
            } );

        graph.RegisterPass(
            "WaterSimulation_Filter",
            FGPassType::eTransfer,
            [hdr, colorTarget]( FGNodeBuilder &builder, core::Blackboard &b ) {
                const auto &waterData{ b.Get<WaterSimulationModuleInfo>() };

                builder.UseResource( waterData.mVertices, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
                builder.UseResource( waterData.mIndices, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
                builder.UseResource( waterData.mWaves, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
                builder.UseResource( waterData.mSurfaces, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
                builder.UseResource( waterData.mInteractors, FGPipelineStage::eCopy, FGResourceAccess::eWrite );

                if ( hdr ) {
                    builder.UseResource( colorTarget, FGPipelineStage::eCopy, FGResourceAccess::eRead );
                    builder.UseResource( b.Get<PrepassModuleInfo>().mPrepassDepthTarget, FGPipelineStage::eCopy, FGResourceAccess::eRead );
                    builder.UseResource( waterData.mSceneColor, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
                    builder.UseResource( waterData.mSceneDepth, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
                }
            },
            [this, hdr, colorTarget]( CommandContext &ctx, core::Blackboard &b ) {
                mUploads.Submit( ctx );

                if ( hdr && !mPlanes.empty() ) {
                    const auto &info{ b.Get<WaterSimulationModuleInfo>() };
                    const auto [width, height]{ rhi::InferDimensions( mResolution ) };
                    const rhi::TextureSlice slice{ .mWidth = static_cast<core::u32>( width ), .mHeight = static_cast<core::u32>( height ) };
                    ctx.Copy( colorTarget, slice, info.mSceneColor, slice );
                    ctx.Copy( b.Get<PrepassModuleInfo>().mPrepassDepthTarget, slice, info.mSceneDepth, slice );
                }
            } );

        graph.SetFrameResourceSetup( "WaterSimulation_Prepare",
            [this]( FGNodeBuilder &builder, core::Blackboard &b ) {
                mFftRecorded = false;
                mFftHistoryValid = mShared->mHasCompletedFft && mShared->mCompletedPatches.size() == mFftPatches.size();
                mSimulateFft = mShared->IsFftUpdateRequired( mFftPatches );
                builder.UseResource( b.Get<WaterSimulationModuleInfo>().mFftInitialSpectrum,
                    FGPipelineStage::eCopy, mSimulateFft ? FGResourceAccess::eWrite : FGResourceAccess::eRead );
            } );
        graph.SetFrameResourceSetup( "WaterSimulation_Filter",
            [this]( FGNodeBuilder &builder, core::Blackboard &b ) {
                builder.UseResource( b.Get<WaterSimulationModuleInfo>().mFftInitialSpectrum,
                    FGPipelineStage::eCopy, mSimulateFft ? FGResourceAccess::eWrite : FGResourceAccess::eRead );
            } );
        graph.RegisterPass( "WaterSimulation_FftHistory", FGPassType::eTransfer,
            []( FGNodeBuilder &, core::Blackboard & ) {},
            [this]( CommandContext &ctx, core::Blackboard &b ) {
                if ( mSimulateFft && mFftHistoryValid ) {
                    const auto &info{ b.Get<WaterSimulationModuleInfo>() };
                    ctx.Copy( info.mFftPrevious, info.mFftDisplacement );
                }
            } );
        graph.SetFrameResourceSetup( "WaterSimulation_FftHistory",
            [this]( FGNodeBuilder &builder, core::Blackboard &b ) {
                const auto &info{ b.Get<WaterSimulationModuleInfo>() };
                builder.UseResource( info.mFftDisplacement, FGPipelineStage::eCopy, FGResourceAccess::eRead );
                builder.UseResource( info.mFftPrevious, FGPipelineStage::eCopy,
                    mSimulateFft && mFftHistoryValid ? FGResourceAccess::eWrite : FGResourceAccess::eRead );
            } );

        // Wicked Engine separates spectrum evolution, inverse FFT, displacement and gradients.
        // https://github.com/turanszkij/WickedEngine/blob/master/WickedEngine/wiOcean.cpp
        RegisterFftSpectrumPass( graph );
        RegisterFftRowsPass( graph );
        RegisterFftColumnsPass( graph );
        RegisterFftGradientsPass( graph );
        RegisterFftMipPasses( graph );
        RegisterCoastPass( graph );

        graph.RegisterPass(
            "WaterSimulation_Render",
            FGPassType::eGraphics,
            [hdr, colorTarget]( FGNodeBuilder &builder, core::Blackboard &b ) {
                const auto &waterData{ b.Get<WaterSimulationModuleInfo>() };

                const auto &terrain{ b.Get<TerrainGenerationInfo>() };
                for ( const auto stage: { FGPipelineStage::eVertexShader, FGPipelineStage::ePixelShader } ) {
                    builder.UseResource( terrain.mVertices, stage, FGResourceAccess::eRead );
                    builder.UseResource( terrain.mSamplingRecords, stage, FGResourceAccess::eRead );
                    builder.UseResource( waterData.mCoast, stage, FGResourceAccess::eRead );
                }

                builder.UseResource( waterData.mVertices, FGPipelineStage::eVertexShader, FGResourceAccess::eRead );
                builder.UseResource( waterData.mIndices, FGPipelineStage::eVertexShader, FGResourceAccess::eRead );
                builder.UseResource( waterData.mWaves, FGPipelineStage::eVertexShader, FGResourceAccess::eRead );
                builder.UseResource( waterData.mWaves, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                builder.UseResource( waterData.mSurfaces, FGPipelineStage::eVertexShader, FGResourceAccess::eRead );
                builder.UseResource( waterData.mSurfaces, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                builder.UseResource( waterData.mFftDisplacement, FGPipelineStage::eVertexShader, FGResourceAccess::eRead );
                builder.UseResource( waterData.mFftDisplacement, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                builder.UseResource( waterData.mFftGradients, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );

                builder.UseResource( b.Get<CameraModuleInfo>().mCameraData, FGPipelineStage::eVertexShader, FGResourceAccess::eRead );
                builder.UseResource( b.Get<CameraModuleInfo>().mCameraData, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                builder.UseResource( b.Get<PrepassModuleInfo>().mPrepassDepthTarget, FGPipelineStage::eDepthTarget, FGResourceAccess::eWrite );
                builder.UseResource( colorTarget, FGPipelineStage::eRenderTarget, FGResourceAccess::eWrite );

                if ( const auto *refraction{ b.TryGet<WaterRefractionInfo>() } ) {
                    for ( const auto &layer: refraction->mLayers ) {
                        builder.UseResource( layer.mColor, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                        builder.UseResource( layer.mDepth, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                    }
                }

                if ( hdr ) {
                    builder.UseResource( waterData.mSceneColor, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                    builder.UseResource( waterData.mSceneDepth, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                    const auto &shadows{ b.Get<ShadowMapInfo>() };
                    builder.UseResource( shadows.mRecordsBuffer, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                    for ( const auto map: shadows.mMaps ) {
                        builder.UseResource( map, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                    }
                    if ( const auto *atmosphere{ b.TryGet<AtmosphereModuleInfo>() }; atmosphere && atmosphere->mAerialRadiance.mHandle != 0 ) {
                        builder.UseResource( atmosphere->mParameters, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                        builder.UseResource( atmosphere->mAerialRadiance, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                        builder.UseResource( atmosphere->mAerialTransmittance, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                    }
                    const auto &lighting{ b.Get<GeomShadingModuleInfo>() };
                    builder.UseResource( b.Get<PrepassModuleInfo>().mLightsBuffer, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                    if ( const auto *clouds{ b.TryGet<CloudsModuleInfo>() } ) {
                        builder.UseResource( clouds->mFrame, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                        builder.UseResource( clouds->mModels, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                        for ( const auto &volume: clouds->mVolumes ) {
                            builder.UseResource( volume.mLighting, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                        }
                    }

                    for ( const auto texture: { lighting.mPrefilterCubeRT, lighting.mAtmospherePrefilter, lighting.mIrradianceCubeRT, lighting.mBrdfColorTarget } ) {
                        builder.UseResource( texture, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                    }
                }
            },
            [this, hdr, colorTarget]( CommandContext &ctx, core::Blackboard &b ) {
                if ( !mScene || !mCamera || mPlanes.empty() ) {
                    return;
                }

                const auto &info{ b.Get<WaterSimulationModuleInfo>() };
                const auto [width, height]{ rhi::InferDimensions( mResolution ) };

                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ static_cast<core::i32>( width ), static_cast<core::i32>( height ) } )
                    .AddRenderTarget( colorTarget, rhi::Color{}, rhi::LoadOp::eLoad )
                    .AddDepthTarget( b.Get<PrepassModuleInfo>().mPrepassDepthTarget, rhi::LoadOp::eLoad ) );

                ctx.SetViewportState( rhi::ViewportState{}.AddViewportAndScissorRect(
                    rhi::Viewport( static_cast<float>( width ), static_cast<float>( height ) ) ) );

                ctx.BindPipeline( info.mPipeline );

                struct Parameters {
                    SPointer mVertices{};
                    SPointer mIndices{};
                    SPointer mCamera{};
                    SPointer mSurfaces{};
                    SPointer mWaves{};
                    SPointer mLights{};

                    core::u32 mSurface{};
                    core::u32 mLightCount{};

                    core::u32 mEnvironment{ 0xffffffffu };
                    core::u32 mIrradiance{ 0xffffffffu };
                    core::u32 mBrdf{ 0xffffffffu };
                    core::u32 mSampler{};

                    core::f32 mEnvironmentScale{ 1.0f };
                    core::i32 mToneMap{ -1 };

                    core::u32 mSceneColor{ 0xffffffffu };
                    core::u32 mSceneDepth{ 0xffffffffu };
                    core::u32 mScreenSampler{};

                    SPointer mFftDisplacement{};
                    SPointer mFftGradients{};
                    SPointer mShadows{};
                    core::u32 mShadowCount{};
                } params{};

                params.mVertices = ctx.GetDeviceBufferAddress( info.mVertices );
                params.mIndices = ctx.GetDeviceBufferAddress( info.mIndices );
                params.mCamera = ctx.GetDeviceBufferAddress( b.Get<CameraModuleInfo>().mCameraData );
                params.mSurfaces = ctx.GetDeviceBufferAddress( info.mSurfaces );
                params.mWaves = ctx.GetDeviceBufferAddress( info.mWaves );
                params.mFftDisplacement = ctx.GetDeviceBufferAddress( info.mFftDisplacement );
                params.mFftGradients = ctx.GetDeviceBufferAddress( info.mFftGradients );

                if ( hdr ) {
                    params.mSceneColor = ctx.PushSRV( info.mSceneColor );
                    params.mSceneDepth = ctx.PushSRV( info.mSceneDepth );
                    params.mScreenSampler = ctx.PushSampler( info.mSampler );
                    const auto &lighting{ b.Get<GeomShadingModuleInfo>() };
                    const auto &prepass{ b.Get<PrepassModuleInfo>() };
                    params.mLights = ctx.GetDeviceBufferAddress( prepass.mLightsBuffer );
                    params.mShadows = ctx.GetDeviceBufferAddress( b.Get<ShadowMapInfo>().mRecordsBuffer );
                    params.mShadowCount = b.Get<ShadowMapInfo>().mRecordCount;
                    params.mLightCount = prepass.mActiveLightCount;
                    const bool atmosphere{ mScene->GetEnvironmentLightingSource() == scene::EnvironmentLightingSource::eAtmosphere };
                    const auto environment{ mScene->GetEnvironmentMaterial() };

                    if ( atmosphere || ( mScene->GetEnvironmentLightingSource() == scene::EnvironmentLightingSource::eEnvironmentMap && environment ) ) {
                        params.mEnvironment = ctx.PushSRV( atmosphere ? lighting.mAtmospherePrefilter : lighting.mPrefilterCubeRT );
                        params.mIrradiance = ctx.PushSRV( lighting.mIrradianceCubeRT );
                        params.mBrdf = ctx.PushSRV( lighting.mBrdfColorTarget );
                        params.mSampler = ctx.PushSampler( lighting.mSkyboxCubeSampler );
                        params.mEnvironmentScale = mScene->GetEnvironmentIntensity();
                    }
                }
                else {
                    params.mToneMap = static_cast<core::i32>( mScene->GetToneMapping() );
                }

                for ( const auto &plane: mPlanes ) {
                    ctx.PushConstants( params );
                    ctx.Draw( plane.mIndexCount );
                    ++params.mSurface;
                }

                ctx.EndRender();
            } );

        graph.SetFrameResourceSetup( "WaterSimulation_Render",
            [this]( FGNodeBuilder &builder, core::Blackboard & ) {
                mArtBindings.clear();
                if ( !mScene ) {
                    return;
                }
                for ( const auto [entity, water, tag]: mScene->GetRegistry()
                    .view<scene::WaterRenderComponent, scene::TagComponent>().each() ) {
                    if ( !tag.IsActive() ) {
                        continue;
                    }
                    TextureBindings bindings{};
                    const auto import{ [&]( const asset::AssetHandle<asset::Texture> &handle ) -> FGTextureHandle {
                        if ( const auto image{ handle.GetIfReady() }; image && image->GetDimension() == rhi::TextureDimension::eTexture2D ) {
                            // Ready asset uploads establish a sampled layout. Seed that
                            // first import explicitly; subsequent history is graph-owned.
                            const auto texture{ builder.ImportTexture( image->GetResource(), rhi::ResourceUsage{
                                .mStages = rhi::PipelineStageFlagsBits::AllCommands,
                                .mAccess = rhi::BarrierAccessFlagsBits::ShaderSampledRead,
                                .mLayout = rhi::TextureLayoutBits::ShaderResource,
                            } ) };
                            builder.UseResource( texture, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                            return texture;
                        }
                        return {};
                    } };
                    bindings.mFoam = import( water.GetFoamTexture() );
                    bindings.mNormal = import( water.GetDetailNormalTexture() );
                    if ( bindings.mFoam.mHandle || bindings.mNormal.mHandle ) {
                        mArtBindings.emplace( entity, bindings );
                    }
                }
            } );

        if ( hdr ) {
            graph.RegisterPass(
                "Pass_WaterCoastHistory",
                FGPassType::eTransfer,
                []( FGNodeBuilder &builder, core::Blackboard &b ) {
                    const auto &info{ b.Get<WaterSimulationModuleInfo>() };
                    builder.UseResource( info.mCoast, FGPipelineStage::eCopy, FGResourceAccess::eRead );
                    builder.UseResource( info.mCoastHistory, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
                },
                [this]( CommandContext &ctx, core::Blackboard &b ) {
                    if ( mPlanes.empty() ) {
                        return;
                    }
                    const auto &info{ b.Get<WaterSimulationModuleInfo>() };
                    ctx.Copy( info.mCoastHistory, info.mCoast );
                } );

            RegisterUnderwaterPass( graph );
        }
    }

    auto WaterSimulationModule::IsCameraUnderwater() const -> bool {
        if ( !mScene || !mCamera ) {
            return false;
        }

        const auto position{ mCamera->GetPosition() };
        for ( const auto &plane: mPlanes ) {
            const auto &water{ mScene->GetRegistry().get<scene::WaterRenderComponent>( plane.mEntity ) };
            if ( !water.GetAppearance().mUnderwaterScatteringEnabled ) {
                continue;
            }

            const auto world{ mScene->GetRegistry().get<scene::TransformComponent>( plane.mEntity ).GetWorldTransform() };
            const auto local{ core::float3{ glm::inverse( world ) * core::float4{ position, 1.0f } } };
            const auto size{ water.GetPlaneDimensions() };
            const auto depth{ -local.y * glm::length( core::float3{ world[1] } ) };

            const bool inside{ water.GetAppearance().mInfiniteOcean ||
                ( local.x >= 0.0f && local.z >= 0.0f && local.x <= size.x && local.z <= size.y ) };
            if ( inside && depth > 0.0f && depth < water.GetAppearance().mMaximumDepth ) {
                return true;
            }
        }

        return false;
    }

    auto WaterSimulationModule::RegisterUnderwaterPass( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Water_UnderwaterPipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .AddColorFormat( rhi::Format::eRGBA16_FLOAT )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "WaterMedium_Frag.slang", FGStageType::ePixel ) ) };

        graph.RegisterPass(
            "Pass_WaterMediumSnapshot",
            FGPassType::eTransfer,
            []( FGNodeBuilder &builder, core::Blackboard &b ) {
                builder.UseResource( b.Get<GeomShadingModuleInfo>().mColorImage, FGPipelineStage::eCopy, FGResourceAccess::eRead );
                builder.UseResource( b.Get<WaterSimulationModuleInfo>().mSceneColor, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
            },
            [this]( CommandContext &ctx, core::Blackboard &b ) {
                if ( !IsCameraUnderwater() ) {
                    return;
                }

                const auto [width, height]{ rhi::InferDimensions( mResolution ) };
                const rhi::TextureSlice slice{ .mWidth = as<u32>( width ), .mHeight = as<u32>( height ) };
                ctx.Copy( b.Get<GeomShadingModuleInfo>().mColorImage, slice, b.Get<WaterSimulationModuleInfo>().mSceneColor, slice );
            } );

        graph.RegisterPass(
            "Pass_WaterMediumScattering",
            FGPassType::eGraphics,
            []( FGNodeBuilder &builder, core::Blackboard &b ) {
                const auto &info{ b.Get<WaterSimulationModuleInfo>() };
                const auto &shadows{ b.Get<ShadowMapInfo>() };
                builder.UseResource( info.mSurfaces, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                builder.UseResource( info.mSceneColor, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                builder.UseResource( info.mSceneDepth, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                builder.UseResource( b.Get<CameraModuleInfo>().mCameraData, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                builder.UseResource( b.Get<PrepassModuleInfo>().mPrepassDepthTarget, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                builder.UseResource( b.Get<PrepassModuleInfo>().mLightsBuffer, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                builder.UseResource( shadows.mRecordsBuffer, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                for ( const auto map: shadows.mMaps ) {
                    builder.UseResource( map, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                }
                if ( const auto *clouds{ b.TryGet<CloudsModuleInfo>() } ) {
                    builder.UseResource( clouds->mFrame, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                    builder.UseResource( clouds->mModels, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                    for ( const auto &volume: clouds->mVolumes ) {
                        builder.UseResource( volume.mLighting, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                    }
                }
                builder.UseResource( b.Get<GeomShadingModuleInfo>().mColorImage, FGPipelineStage::eRenderTarget, FGResourceAccess::eWrite );
            },
            [this, pipeline]( CommandContext &ctx, core::Blackboard &b ) {
                if ( !IsCameraUnderwater() ) {
                    return;
                }

                const auto &info{ b.Get<WaterSimulationModuleInfo>() };
                const auto &prepass{ b.Get<PrepassModuleInfo>() };
                const auto &shadows{ b.Get<ShadowMapInfo>() };
                struct Parameters {
                    SPointer mCamera{};
                    SPointer mSurfaces{};
                    SPointer mLights{};
                    SPointer mShadows{};
                    u32 mSource{};
                    u32 mDepth{};
                    u32 mOpaqueDepth{};
                    u32 mSampler{};
                    u32 mSurfaceCount{};
                    u32 mLightCount{};
                    u32 mShadowCount{};
                } parameters{};
                parameters.mCamera = ctx.GetDeviceBufferAddress( b.Get<CameraModuleInfo>().mCameraData );
                parameters.mSurfaces = ctx.GetDeviceBufferAddress( info.mSurfaces );
                parameters.mLights = ctx.GetDeviceBufferAddress( prepass.mLightsBuffer );
                parameters.mShadows = ctx.GetDeviceBufferAddress( shadows.mRecordsBuffer );
                parameters.mSource = ctx.PushSRV( info.mSceneColor );
                parameters.mDepth = ctx.PushSRV( prepass.mPrepassDepthTarget );
                parameters.mOpaqueDepth = ctx.PushSRV( info.mSceneDepth );
                parameters.mSampler = ctx.PushSampler( info.mSampler );
                parameters.mSurfaceCount = as<u32>( mPlanes.size() );
                parameters.mLightCount = prepass.mActiveLightCount;
                parameters.mShadowCount = shadows.mRecordCount;

                const auto [width, height]{ rhi::InferDimensions( mResolution ) };
                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ as<i32>( width ), as<i32>( height ) } )
                    .AddRenderTarget( b.Get<GeomShadingModuleInfo>().mColorImage, rhi::Color{}, rhi::LoadOp::eClear ) );
                ctx.SetViewportState( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport{ width, height } ) );
                ctx.BindPipeline( pipeline );
                ctx.PushConstants( parameters );
                ctx.Draw( 3 );
                ctx.EndRender();
            } );
    }

    auto WaterSimulationModule::RegisterFftSpectrumPass( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Water_FftSpectrumPipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "WaterFFT_Spectrum_Comp.slang", FGStageType::eCompute ) ) };

        graph.RegisterPass(
            "WaterSimulation_FftSpectrum",
            FGPassType::eCompute,
            []( FGNodeBuilder &, core::Blackboard & ) {},
            [this, pipeline]( CommandContext &ctx, core::Blackboard &blackboard ) {
                if ( !mSimulateFft ) {
                    return;
                }

                const auto &info{ blackboard.Get<WaterSimulationModuleInfo>() };
                mShared->mHasCompletedFft = false;
                const auto initialSpectrum{ ctx.GetDeviceBufferAddress( info.mFftInitialSpectrum ) };
                const auto output{ ctx.GetDeviceBufferAddress( info.mFftSpectrum ) };

                ctx.BindPipeline( pipeline );

                for ( u32 index{}; index < mFftPatches.size(); ++index ) {
                    const auto &patch{ mFftPatches[index] };
                    const auto offset{ index * kFftSampleCount };
                    const WaterFftSpectrumParameters params{
                        .mInitialSpectrum = initialSpectrum,
                        .mOutput = output,
                        .mInitialOffset = offset,
                        .mOutputOffset = offset,
                        .mPatchLength = patch.mBand.mPatchLength,
                        .mTime = as<f32>( std::fmod( patch.mTime, kFftLoopSeconds ) ),
                        .mChoppiness = patch.mSettings.mChoppiness,
                        .mDepth = patch.mSettings.mSpectrum == scene::WaterSpectrumType::eTma ? patch.mSettings.mWaterDepth : 0.0f
                    };

                    ctx.PushConstants( params );
                    ctx.Dispatch( kFftResolution / kFftTileSize, kFftResolution / kFftTileSize, 1 );
                }
            } );
        graph.SetFrameResourceSetup( "WaterSimulation_FftSpectrum",
            [this]( FGNodeBuilder &builder, core::Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<WaterSimulationModuleInfo>() };
                builder.UseResource( info.mFftInitialSpectrum, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                builder.UseResource( info.mFftSpectrum, FGPipelineStage::eComputeShader, mSimulateFft ? FGResourceAccess::eWrite : FGResourceAccess::eRead );
            } );
    }

    auto WaterSimulationModule::RegisterFftRowsPass( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<WaterSimulationModuleInfo>() };
        info.mFftTransformPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Water_FftTransformPipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "WaterFFT_Transform_Comp.slang", FGStageType::eCompute ) );

        RegisterFftTransformPass( graph, "WaterSimulation_FftRows", info.mFftTransformPipeline, info.mFftSpectrum, info.mFftRows, false );
    }

    auto WaterSimulationModule::RegisterFftColumnsPass( FrameGraph &graph ) -> void {
        const auto &info{ graph.GetData<WaterSimulationModuleInfo>() };
        RegisterFftTransformPass( graph, "WaterSimulation_FftColumns", info.mFftTransformPipeline, info.mFftRows, info.mFftDisplacement, true );
    }

    auto WaterSimulationModule::RegisterFftTransformPass( FrameGraph &graph, cstr name, FGPipelineHandle pipeline,
        FGBufferHandle input, FGBufferHandle output, bool columns ) -> void {
        graph.RegisterPass(
            name,
            FGPassType::eCompute,
            []( FGNodeBuilder &, core::Blackboard & ) {},
            [this, pipeline, input, output, columns]( CommandContext &ctx, core::Blackboard & ) {
                if ( !mSimulateFft ) {
                    return;
                }

                const auto source{ ctx.GetDeviceBufferAddress( input ) };
                const auto destination{ ctx.GetDeviceBufferAddress( output ) };
                ctx.BindPipeline( pipeline );

                // A group transforms a full row or column. Separate passes synchronize the two axes.
                for ( u32 index{}; index < mFftPatches.size(); ++index ) {
                    const WaterFftTransformParameters params{
                        .mInput = source,
                        .mOutput = destination,
                        .mSampleOffset = index * kFftSampleCount,
                        .mColumns = as<u32>( columns )
                    };

                    ctx.PushConstants( params );
                    ctx.Dispatch( kFftResolution, 1, 1 );
                }
            } );
        graph.SetFrameResourceSetup( name,
            [this, input, output]( FGNodeBuilder &builder, core::Blackboard & ) {
                builder.UseResource( input, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                builder.UseResource( output, FGPipelineStage::eComputeShader, mSimulateFft ? FGResourceAccess::eWrite : FGResourceAccess::eRead );
            } );
    }

    auto WaterSimulationModule::RegisterFftGradientsPass( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Water_FftGradientsPipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "WaterFFT_Gradients_Comp.slang", FGStageType::eCompute ) ) };

        graph.RegisterPass(
            "WaterSimulation_FftGradients",
            FGPassType::eCompute,
            []( FGNodeBuilder &, core::Blackboard & ) {},
            [this, pipeline]( CommandContext &ctx, core::Blackboard &blackboard ) {
                if ( !mSimulateFft ) {
                    return;
                }

                const auto &info{ blackboard.Get<WaterSimulationModuleInfo>() };
                const auto displacement{ ctx.GetDeviceBufferAddress( info.mFftDisplacement ) };
                const auto gradients{ ctx.GetDeviceBufferAddress( info.mFftGradients ) };
                ctx.BindPipeline( pipeline );

                for ( u32 index{}; index < mFftPatches.size(); ++index ) {
                    const WaterFftGradientParameters params{
                        .mDisplacement = displacement,
                        .mGradients = gradients,
                        .mPrevious = ctx.GetDeviceBufferAddress( info.mFftPrevious ),
                        .mSampleOffset = index * kFftSampleCount,
                        .mInverseDoubleSpacing = kFftResolution / ( 2.0f * mFftPatches[index].mBand.mPatchLength ),
                        .mInverseDelta = GetFftInverseDelta( index ),
                    };

                    ctx.PushConstants( params );
                    ctx.Dispatch( kFftResolution / kFftTileSize, kFftResolution / kFftTileSize, 1 );
                }
            } );
        graph.SetFrameResourceSetup( "WaterSimulation_FftGradients",
            [this]( FGNodeBuilder &builder, core::Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<WaterSimulationModuleInfo>() };
                builder.UseResource( info.mFftDisplacement, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                builder.UseResource( info.mFftPrevious, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                builder.UseResource( info.mFftGradients, FGPipelineStage::eComputeShader, mSimulateFft ? FGResourceAccess::eWrite : FGResourceAccess::eRead );
            } );
    }

    auto WaterSimulationModule::RegisterFftMipPasses( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Water_FftGradientMipPipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "WaterFFT_GradientMip_Comp.slang", FGStageType::eCompute ) ) };

        for ( u32 level{ 1 }; level < kFftGradientMipCount; ++level ) {
            const auto targetResolution{ kFftResolution >> level };
            const auto sourceResolution{ targetResolution * 2 };
            // Sum of all larger square levels. Offsets count tangent samples;
            // every sample consists of the X and Z float4 derivative records.
            const auto sourceOffset{ ( kFftSampleCount - sourceResolution * sourceResolution ) * 4 / 3 };
            const auto targetOffset{ ( kFftSampleCount - targetResolution * targetResolution ) * 4 / 3 };
            graph.RegisterPass(
                string::Format( "WaterSimulation_FftGradientMip_{}", level ),
                FGPassType::eCompute,
                []( FGNodeBuilder &, core::Blackboard & ) {},
                [this, pipeline, sourceResolution, targetResolution, sourceOffset, targetOffset]( CommandContext &ctx, core::Blackboard &blackboard ) {
                    if ( !mSimulateFft ) {
                        return;
                    }

                    const auto &info{ blackboard.Get<WaterSimulationModuleInfo>() };
                    ctx.BindPipeline( pipeline );

                    for ( u32 patch{}; patch < mFftPatches.size(); ++patch ) {
                        const auto patchOffset{ patch * kFftGradientSampleCount };
                        struct Parameters {
                            core::u64 mGradients{};
                            core::u64 mDisplacement{};
                            core::u32 mDisplacementSourceOffset{};
                            core::u32 mDisplacementTargetOffset{};
                            core::u32 mSourceOffset{};
                            core::u32 mTargetOffset{};
                            core::u32 mSourceResolution{};
                            core::u32 mTargetResolution{};
                        } parameters{
                            .mGradients = ctx.GetDeviceBufferAddress( info.mFftGradients ),
                            .mDisplacement = ctx.GetDeviceBufferAddress( info.mFftDisplacement ),
                            .mDisplacementSourceOffset = patchOffset + sourceOffset,
                            .mDisplacementTargetOffset = patchOffset + targetOffset,
                            .mSourceOffset = ( patchOffset + sourceOffset ) * kFftGradientComponents,
                            .mTargetOffset = ( patchOffset + targetOffset ) * kFftGradientComponents,
                            .mSourceResolution = sourceResolution,
                            .mTargetResolution = targetResolution,
                        };

                        ctx.PushConstants( parameters );
                        ctx.Dispatch( ( targetResolution + kFftTileSize - 1 ) / kFftTileSize,
                            ( targetResolution + kFftTileSize - 1 ) / kFftTileSize, 1 );
                    }
                    if ( targetResolution == 1 ) {
                        mFftRecorded = true;
                    }
                } );
            graph.SetFrameResourceSetup( string::Format( "WaterSimulation_FftGradientMip_{}", level ),
                [this]( FGNodeBuilder &builder, core::Blackboard &blackboard ) {
                    // A storage write includes read-modify-write access. Each
                    // dependent level is a separate graph pass, so graph barriers
                    // expose the previous level before this pass reads it.
                    const auto &info{ blackboard.Get<WaterSimulationModuleInfo>() };
                    builder.UseResource( info.mFftGradients, FGPipelineStage::eComputeShader, mSimulateFft ? FGResourceAccess::eWrite : FGResourceAccess::eRead );
                    builder.UseResource( info.mFftDisplacement, FGPipelineStage::eComputeShader, mSimulateFft ? FGResourceAccess::eWrite : FGResourceAccess::eRead );
                } );
        }
    }

    auto WaterSimulationModule::GetFftInverseDelta( core::usize index ) const -> core::f32 {
        if ( !mFftHistoryValid || index >= mShared->mCompletedPatches.size() ) {
            return 0.0f;
        }
        const auto &previous{ mShared->mCompletedPatches[index] };
        const auto &current{ mFftPatches[index] };
        const auto delta{ current.mTime - previous.mTime };
        if ( previous.mEntity != current.mEntity || previous.mSettings != current.mSettings ||
            previous.mBand != current.mBand || delta <= 0.0 || delta > .25 ) {
            return 0.0f;
        }
        return core::as<core::f32>( 1.0 / delta );
    }

    auto WaterSimulationModule::PrepareFftInputs( CommandContext &ctx, const WaterSimulationModuleInfo &info ) -> void {
        const auto samples{ mFftPatches.size() * kFftSampleCount };

        if ( samples == 0 ) {
            return;
        }

        if ( !mSimulateFft ) {
            return;
        }
        const auto cachedCount{ mShared->mHasCompletedFft ? mShared->mUploadedSpectra.size() : 0 };
        // CPU upload records may change before recording finishes. Failed uploads
        // must not publish that partially staged cache to the next view/retry.
        mShared->mHasCompletedFft = false;
        mShared->mUploadedSpectra.resize( mFftPatches.size() );

        eastl::vector<core::float2> spectrum{};

        for ( usize index{}; index < mFftPatches.size(); ++index ) {
            const auto &patch{ mFftPatches[index] };
            auto settings{ patch.mSettings };
            settings.mChoppiness = 0.0f;// Only evolution uses choppiness; h0 stays reusable.
            auto &uploaded{ mShared->mUploadedSpectra[index] };
            if ( index < cachedCount && settings == uploaded.mSettings && patch.mBand == uploaded.mBand ) {
                continue;
            }

            GenerateWaterSpectrum( settings, patch.mBand, spectrum );
            const auto bytes{ spectrum.size() * sizeof( core::float2 ) };
            mUploads.Copy( info.mFftInitialSpectrum, index * bytes, spectrum.data(), bytes );
            uploaded.mSettings = settings;
            uploaded.mBand = patch.mBand;
        }
    }

    auto WaterSimulationModule::RegisterCoastPass( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Water_CoastSimulation" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "WaterCoast_Comp.slang", FGStageType::eCompute ) ) };

        // Separate passes supply the UAV dependencies for explicit wave substeps.
        // Odd substep counts always finish in mCoast; scratch never becomes history.
        for ( core::u32 step{}; step < kWaterCoastMaximumSteps; ++step ) {
            const auto name{ string::Format( "WaterSimulation_Coast_{}", step ) };
            graph.RegisterPass( name, FGPassType::eCompute,
                []( FGNodeBuilder &, core::Blackboard & ) {},
                [this, pipeline, step]( CommandContext &ctx, core::Blackboard &b ) {
                    if ( mPlanes.empty() ) {
                        return;
                    }
                    const auto &info{ b.Get<WaterSimulationModuleInfo>() };
                    struct Parameters {
                        SPointer mSurfaces{};
                        SPointer mWaves{};
                        SPointer mDisplacement{};
                        SPointer mGradients{};
                        SPointer mInput{};
                        SPointer mOutput{};
                        core::u32 mSurface{};
                        core::u32 mStep{};
                        core::u32 mStepCount{};
                    } parameters{
                        .mSurfaces = ctx.GetDeviceBufferAddress( info.mSurfaces ),
                        .mWaves = ctx.GetDeviceBufferAddress( info.mWaves ),
                        .mDisplacement = ctx.GetDeviceBufferAddress( info.mFftDisplacement ),
                        .mGradients = ctx.GetDeviceBufferAddress( info.mFftGradients ),
                        .mInput = ctx.GetDeviceBufferAddress( step == 0 ? info.mCoastHistory :
                            step % 2 == 1 ? info.mCoast : info.mCoastScratch ),
                        .mOutput = ctx.GetDeviceBufferAddress( step % 2 == 0 ? info.mCoast : info.mCoastScratch ),
                        .mStep = step,
                    };
                    ctx.BindPipeline( pipeline );
                    for ( core::u32 index{}; index < mPlanes.size(); ++index ) {
                        if ( step >= mPlanes[index].mCoastSteps ) {
                            continue;
                        }
                        parameters.mSurface = index;
                        parameters.mStepCount = mPlanes[index].mCoastSteps;
                        ctx.PushConstants( parameters );
                        ctx.Dispatch( kWaterCoastSide / kFftTileSize, kWaterCoastSide / kFftTileSize, 1 );
                    }
                } );
            graph.SetFrameResourceSetup( name,
                [this, step]( FGNodeBuilder &builder, core::Blackboard &b ) {
                    const auto &water{ b.Get<WaterSimulationModuleInfo>() };
                    const auto &terrain{ b.Get<TerrainGenerationInfo>() };
                    for ( const auto buffer: { water.mSurfaces, water.mWaves, water.mFftDisplacement,
                        water.mFftGradients, water.mInteractors, terrain.mVertices, terrain.mSamplingRecords } ) {
                        builder.UseResource( buffer, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                    }
                    builder.UseResource( step == 0 ? water.mCoastHistory : step % 2 == 1 ? water.mCoast : water.mCoastScratch,
                        FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                    builder.UseResource( step % 2 == 0 ? water.mCoast : water.mCoastScratch,
                        FGPipelineStage::eComputeShader, FGResourceAccess::eWrite );
                } );
        }
    }

    auto WaterSimulationModule::FilterWaterSimulators( CommandContext &ctx, core::Blackboard &b ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mScene ) {
            mPlanes.clear();
            return;
        }

        bool dirty{};
        eastl::vector<Plane> planes{};

        for ( const auto [entity, water, tag, transform]:
            mScene->GetRegistry().view<scene::WaterRenderComponent, scene::TagComponent, scene::TransformComponent>().each() ) {
            if ( !tag.IsActive() || water.GetShape() != scene::WaterShape::ePlane ) {
                continue;
            }

            const auto index{ planes.size() };
            // Revisions also cover appearance edits. Rebuild the rest mesh only
            // when its dimensions/resolution change, independently per renderer.
            dirty |= index >= mPlanes.size() ||
                     ( mPlanes[index].mEntity != entity ) ||
                     ( !water.IsRevision( mPlanes[index].mRevision ) &&
                         ( mPlanes[index].mDimensions != water.GetPlaneDimensions() ||
                             ( mPlanes[index].mResolution != water.GetPlaneResolution() ) ) );

            planes.push_back( Plane{
                .mEntity = entity,
                .mRevision = water.GetRevision(),
                .mDimensions = water.GetPlaneDimensions(),
                .mResolution = water.GetPlaneResolution() } );
        }

        if ( dirty || planes.size() != mPlanes.size() ) {
            eastl::vector<core::u32> indices{};
            eastl::vector<core::float3> vertices{};

            for ( auto &plane: planes ) {
                const auto &water{ mScene->GetRegistry().get<scene::WaterRenderComponent>( plane.mEntity ) };

                const auto resolution{ water.GetPlaneResolution() };
                const auto dimensions{ water.GetPlaneDimensions() };

                const auto xCells{ static_cast<core::u32>( resolution.x ) };
                const auto zCells{ static_cast<core::u32>( resolution.y ) };

                const auto columns{ xCells + 1 };

                plane.mFirstVertex = static_cast<core::u32>( vertices.size() );
                plane.mFirstIndex = static_cast<core::u32>( indices.size() );
                plane.mIndexCount = xCells * zCells * 6;

                vertices.reserve( vertices.size() + columns * ( zCells + 1 ) );
                indices.reserve( indices.size() + plane.mIndexCount );

                for ( core::u32 row{}; row <= zCells; ++row ) {
                    for ( core::u32 col{}; col <= xCells; ++col ) {
                        vertices.emplace_back( col * dimensions.x / xCells, 0.f, row * dimensions.y / zCells );
                    }
                }

                for ( core::u32 row{}; row < zCells; ++row ) {
                    for ( core::u32 col{}; col < xCells; ++col ) {
                        const auto a{ row * columns + col };
                        const auto c{ a + columns };

                        for ( const auto index: { a, c, a + 1, a + 1, c, c + 1 } ) {
                            indices.push_back( index );
                        }
                    }
                }
            }

            if ( !planes.empty() ) {
                const auto &info{ b.Get<WaterSimulationModuleInfo>() };

                ctx.EnsureBufferCapacity( info.mVertices, vertices.size() * sizeof( core::float3 ) );
                ctx.EnsureBufferCapacity( info.mIndices, indices.size() * sizeof( core::u32 ) );

                mUploads.Copy( info.mVertices, 0, vertices.data(), vertices.size() * sizeof( core::float3 ) );
                mUploads.Copy( info.mIndices, 0, indices.data(), indices.size() * sizeof( core::u32 ) );
            }

            mPlanes = eastl::move( planes );
        }
        else {
            for ( core::usize index{}; index < mPlanes.size(); ++index ) {
                mPlanes[index].mRevision = planes[index].mRevision;
            }
        }

        // Only these small records change each frame. Rest vertices and indices
        // remain device-local until plane dimensions/resolution actually change.
        eastl::vector<WaterSurfaceGPU> surfaces{};
        eastl::vector<WaterWaveGPU> waves{};

        const auto &coastInfo{ b.Get<WaterSimulationModuleInfo>() };
        const auto &terrainInfo{ b.Get<TerrainGenerationInfo>() };
        const auto coastBytes{ mPlanes.size() * kWaterCoastSide * kWaterCoastSide * sizeof( core::float4 ) };
        const bool coastReplaced{ ctx.EnsureBufferCapacity( coastInfo.mCoast, coastBytes ) };
        const bool historyReplaced{ ctx.EnsureBufferCapacity( coastInfo.mCoastHistory, coastBytes ) };
        ctx.EnsureBufferCapacity( coastInfo.mCoastScratch, coastBytes );
        eastl::vector<WaterInteractorGPU> interactors{};
        eastl::unordered_map<entt::entity, InteractorHistory> currentInteractions{};
        const auto interactionTime{ mScene->GetWaterTime() };
        for ( const auto [entity, interaction, transform, tag]: mScene->GetRegistry()
            .view<scene::WaterInteractorComponent, scene::TransformComponent, scene::TagComponent>().each() ) {
            if ( !tag.IsActive() || !interaction.mEnabled ) {
                continue;
            }
            const core::float3 position{ transform.GetWorldTransform() * core::float4{ interaction.mOffset, 1.0f } };
            InteractorHistory sample{ .mPosition = position, .mTime = interactionTime };
            if ( const auto previous{ mInteractorHistory.find( entity ) }; previous != mInteractorHistory.end() ) {
                const auto delta{ interactionTime - previous->second.mTime };
                // First appearances, seeks, long gaps and teleports do not inject enormous impulses.
                if ( delta > 0.0 && delta <= .25 && glm::distance( position, previous->second.mPosition ) < 10.0f ) {
                    sample.mVelocity = ( position - previous->second.mPosition ) / core::as<float>( delta );
                }
                else if ( delta == 0.0 ) {
                    sample.mVelocity = previous->second.mVelocity;
                }
            }
            currentInteractions.emplace( entity, sample );
        }
        mInteractorHistory = eastl::move( currentInteractions );
        eastl::vector<entt::entity> interactorOrder{};
        interactorOrder.reserve( mInteractorHistory.size() );
        for ( const auto &[entity, history]: mInteractorHistory ) {
            interactorOrder.push_back( entity );
        }
        const auto focus{ mCamera ? mCamera->GetPosition() : core::float3{} };
        eastl::sort( interactorOrder.begin(), interactorOrder.end(), [&]( entt::entity left, entt::entity right ) {
            const auto leftDistance{ glm::distance( mInteractorHistory.at( left ).mPosition, focus ) };
            const auto rightDistance{ glm::distance( mInteractorHistory.at( right ).mPosition, focus ) };
            return leftDistance == rightDistance ? entt::to_integral( left ) < entt::to_integral( right ) : leftDistance < rightDistance;
        } );

        core::u32 firstFftPatch{};
        for ( auto &plane: mPlanes ) {
            const auto &water{ mScene->GetRegistry().get<scene::WaterRenderComponent>( plane.mEntity ) };
            const auto material{ water.GetMaterial() };
            const auto &dielectric{ material->GetDielectric() };
            WaterSurfaceGPU surface{};
            surface.mWorld = mScene->GetRegistry().get<scene::TransformComponent>( plane.mEntity ).GetWorldTransform();
            surface.mColorRoughness = { core::float3{ material->GetBaseColorFactor() }, glm::clamp( material->GetRoughnessFactor(), 0.04f, 1.0f ) };
            surface.mAttenuation = { dielectric.mAttenuationColor, dielectric.mAttenuationDistance };
            surface.mOptics = { dielectric.mIndexOfRefraction, dielectric.mTransmission, dielectric.mThickness, water.GetFoamAmount() };
            surface.mDebugPreviewColor = { water.GetDebugPreviewColor(), 1.0f };
            surface.mGeometry = { plane.mFirstVertex, plane.mFirstIndex, static_cast<core::u32>( water.GetPlaneResolution().x ) + 1,
                ( water.IsGridVisible() ? 1u : 0u ) | ( water.AreVerticesVisible() ? 2u : 0u ) };

            const auto &appearance{ water.GetAppearance() };
            surface.mArtSettings = { appearance.mFoamTextureTiling, appearance.mFoamTextureContrast,
                appearance.mDetailNormalTiling, appearance.mDetailNormalStrength };
            surface.mArtScroll = { appearance.mTextureScroll, appearance.mFoamTextureStrength, 0.0f };
            surface.mArtTextures.z = ctx.PushSampler( coastInfo.mArtSampler );
            if ( const auto binding{ mArtBindings.find( plane.mEntity ) }; binding != mArtBindings.end() ) {
                if ( binding->second.mFoam.mHandle ) {
                    surface.mArtTextures.x = ctx.PushSRV( binding->second.mFoam );
                }
                if ( binding->second.mNormal.mHandle ) {
                    surface.mArtTextures.y = ctx.PushSRV( binding->second.mNormal );
                }
            }
            surface.mScreenSpace = { glm::clamp( appearance.mScreenTraceDistance, 1.0f, 500.0f ),
                glm::clamp( appearance.mScreenTraceThickness, .01f, 2.0f ) };
            const auto layerIndex{ mRefraction.GetLayerIndex( surface.mWorld ) };
            if ( const auto *refraction{ b.TryGet<WaterRefractionInfo>() }; appearance.mScreenSpaceRefractionEnabled &&
                refraction && layerIndex < refraction->mLayers.size() ) {
                const auto &layer{ refraction->mLayers[layerIndex] };
                surface.mRefractionTextures = { ctx.PushSRV( layer.mColor ), ctx.PushSRV( layer.mDepth ) };
            }
            if ( const auto *atmosphere{ b.TryGet<AtmosphereModuleInfo>() }; atmosphere && atmosphere->mAerialRadiance.mHandle != 0 ) {
                surface.mAirResources = { ctx.PushSRV( atmosphere->mAerialRadiance ),
                    ctx.PushSRV( atmosphere->mAerialTransmittance ), ctx.PushSampler( atmosphere->mSampler ), 0 };
            }
            surface.mWorldToLocal = glm::inverse( surface.mWorld );
            surface.mBounds = { water.GetPlaneDimensions(), glm::clamp( appearance.mMaximumDepth, .1f, 1000.0f ), 0.0f };
            surface.mScattering = { appearance.mUnderwaterScatteringEnabled ? glm::clamp( appearance.mScattering, core::float3{}, core::float3{ 1.0f } ) : core::float3{},
                glm::clamp( appearance.mAnisotropy, -.95f, .95f ) };
            surface.mCoast = { glm::clamp( appearance.mShoreFoamDepth, .01f, 10.0f ),
                glm::clamp( appearance.mShoreFoamAmount, 0.0f, 1.0f ), glm::clamp( appearance.mShoreWaveSpeed, 0.0f, 5.0f ), water.GetPlaneResolution().y + 1.0f };
            surface.mCaustics = { glm::clamp( appearance.mCausticsStrength, 0.0f, 2.0f ),
                glm::clamp( appearance.mCausticsScale, .01f, 4.0f ), glm::clamp( appearance.mCausticsDepth, .1f, 100.0f ), 0.0f };
            surface.mGeometry.w |= ( appearance.mShoreFoamEnabled ? 4u : 0u ) |
                                   ( appearance.mUnderwaterScatteringEnabled ? 8u : 0u ) | ( appearance.mCausticsEnabled ? 16u : 0u ) |
                                   ( appearance.mDepthBasedRefractionEnabled ? 32u : 0u ) | ( appearance.mInfiniteOcean ? 64u : 0u ) |
                                   ( appearance.mScreenSpaceReflectionsEnabled ? kWaterScreenReflections : 0u ) |
                                   ( appearance.mScreenSpaceRefractionEnabled ? kWaterScreenRefraction : 0u ) |
                                   ( appearance.mAdaptiveGeometry ? kWaterAdaptiveGeometry : 0u ) |
                                   ( appearance.mDistantReflectionFiltering ? kWaterDistantReflectionFilter : 0u );
            surface.mDynamics = { appearance.mInteractionsEnabled ? glm::clamp( appearance.mRippleSpeed, .1f, 8.0f ) : 0.0f,
                glm::clamp( appearance.mRippleDamping, .05f, 8.0f ), glm::clamp( appearance.mFoamSpread, 0.0f, 2.0f ),
                glm::clamp( appearance.mFoamWaveAdvection, 0.0f, 2.0f ) };

            const auto *simulation{ mScene->GetRegistry().try_get<scene::WaterSimulationComponent>( plane.mEntity ) };
            // FFT differences are measured in ocean time. Convert orbital motion
            // to world seconds, including a zero flow when the ocean is paused.
            surface.mDynamics.w *= simulation ? simulation->GetTimeScale() : 0.0f;

            if ( simulation && simulation->GetType() == scene::WaterSimulationType::eFastFourierTransform ) {
                const auto &settings{ simulation->GetFftSettings() };
                surface.mSimulation.z = as<u32>( scene::WaterSimulationType::eFastFourierTransform );
                surface.mSimulation.w = firstFftPatch * kFftSampleCount;
                surface.mFft.w = as<f32>( settings.mCascadeCount );

                for ( u32 cascade{}; cascade < settings.mCascadeCount; ++cascade ) {
                    const auto band{ GetWaterSpectrumBand( settings, cascade ) };
                    surface.mFft[cascade] = 1.0f / band.mPatchLength;
                    ++firstFftPatch;
                }
            }
            else if ( simulation ) {
                const auto count{ static_cast<core::u32>( simulation->GetWaveCount() ) };
                surface.mSimulation = { static_cast<core::u32>( waves.size() ), count, static_cast<core::u32>( simulation->GetType() ), 0 };

                for ( const auto &wave: simulation->GetWaves() ) {
                    const float frequency{ glm::two_pi<float>() / wave.mWavelength };
                    // Q_i * k_i * A_i <= steepness / N, so the sum stays below
                    // one and Gerstner crests cannot fold over. Zero A stays flat.
                    const float horizontal{ glm::min( wave.mAmplitude, simulation->GetSteepness() / ( frequency * count ) ) };
                    const float phase{ static_cast<float>( std::remainder( wave.mPhaseOffset -
                                                                               static_cast<double>( frequency ) * wave.mSpeed * simulation->GetTime(),
                        glm::two_pi<double>() ) ) };
                    waves.push_back( { { wave.mDirection, wave.mAmplitude, frequency }, { phase, horizontal, 0.0f, 0.0f } } );
                }
            }

            surface.mBounds.w = static_cast<float>( glm::mod( mScene->GetWaterTime(), 3600.0 ) );
            // A metre-spaced patch follows the camera in whole cells. History is
            // reprojected in water coordinates so moving the view cannot drag foam.
            const core::float2 cell{ 1.0f / glm::length( core::float3{ surface.mWorld[0] } ),
                1.0f / glm::length( core::float3{ surface.mWorld[2] } ) };
            const auto localCamera{ surface.mWorldToLocal * core::float4{ mCamera ? mCamera->GetPosition() : core::float3{}, 1.0f } };
            // A monotone sinh distribution preserves finite edges and spends the
            // existing vertex budget near the camera without CPU mesh regeneration.
            const f32 focusRadius{ glm::clamp( appearance.mGeometryFocusRadius, 1.0f, 200.0f ) };
            surface.mGeometryLod = { localCamera.x, localCamera.z, cell * focusRadius };
            const core::float2 origin{ glm::floor( core::float2{ localCamera.x, localCamera.z } / cell ) * cell - cell * ( .5f * kWaterCoastSide ) };
            const auto time{ mScene->GetWaterTime() };
            const auto delta{ time - plane.mCoastTime };
            const auto oceanTime{ simulation ? simulation->GetTime() : time };
            const auto oceanDelta{ oceanTime - plane.mOceanTime };
            const bool reset{ !plane.mCoastInitialized || coastReplaced || historyReplaced ||
                              plane.mCoastWorld != surface.mWorld || delta < 0.0 || delta > .25 || oceanDelta < 0.0 ||
                              oceanDelta > .25 * glm::max( 1.0f, simulation ? simulation->GetTimeScale() : 1.0f ) };
            surface.mTerrainVertices = ctx.GetDeviceBufferAddress( terrainInfo.mVertices );
            surface.mTerrainRecords = ctx.GetDeviceBufferAddress( terrainInfo.mSamplingRecords );
            surface.mCoastField = ctx.GetDeviceBufferAddress( coastInfo.mCoast );
            surface.mCoastHistory = ctx.GetDeviceBufferAddress( coastInfo.mCoastHistory );
            surface.mCoastPatch = { origin, cell };
            surface.mCoastPrevious = { plane.mCoastOrigin, static_cast<core::f32>( glm::clamp( delta, 0.0, .25 ) ), reset ? 1.0f : 0.0f };
            core::float2 drift{};
            if ( simulation && simulation->GetType() == scene::WaterSimulationType::eFastFourierTransform ) {
                const auto angle{ glm::radians( simulation->GetFftSettings().mWindDirection ) };
                drift = { glm::cos( angle ), glm::sin( angle ) };
            }
            else if ( simulation && !simulation->GetWaves().empty() ) {
                drift = simulation->GetWaves().front().mDirection;
            }
            surface.mCoastSettings = { glm::clamp( appearance.mFoamLifetime, .1f, 30.0f ),
                glm::clamp( appearance.mWaveDepth, .1f, 100.0f ), drift };
            surface.mCoastRange = { core::as<core::u32>( surfaces.size() ) * kWaterCoastSide * kWaterCoastSide, kWaterCoastSide, 0, 0 };
            plane.mCoastSteps = glm::min( kWaterCoastMaximumSteps,
                glm::max( 1u, core::as<core::u32>( glm::ceil( surface.mCoastPrevious.z / kWaterCoastMaximumStep ) ) ) | 1u );
            surface.mInteractorRange.x = core::as<core::u32>( interactors.size() );
            if ( appearance.mInteractionsEnabled ) {
                // Keep the nearest contacts under the bounded GPU budget, with a
                // stable ID tie-break rather than unordered-map iteration order.
                for ( const auto entity: interactorOrder ) {
                    const auto &history{ mInteractorHistory.at( entity ) };
                    const auto &interaction{ mScene->GetRegistry().get<scene::WaterInteractorComponent>( entity ) };
                    const core::float3 centre{ surface.mWorldToLocal * core::float4{ history.mPosition, 1.0f } };
                    const float radius{ glm::clamp( interaction.mRadius, .1f, 8.0f ) };
                    const core::float2 localRadius{ radius * cell };
                    if ( centre.x < origin.x - localRadius.x || centre.z < origin.y - localRadius.y ||
                        centre.x > origin.x + cell.x * kWaterCoastSide + localRadius.x ||
                        centre.z > origin.y + cell.y * kWaterCoastSide + localRadius.y ||
                        glm::abs( centre.y * glm::length( core::float3{ surface.mWorld[1] } ) ) > radius + 8.0f ) {
                        continue;
                    }
                    const core::float3 velocity{ glm::dot( history.mVelocity, glm::normalize( core::float3{ surface.mWorld[0] } ) ),
                        glm::dot( history.mVelocity, glm::normalize( core::float3{ surface.mWorld[1] } ) ),
                        glm::dot( history.mVelocity, glm::normalize( core::float3{ surface.mWorld[2] } ) ) };
                    interactors.push_back( WaterInteractorGPU{
                        .mPositionRadius = { centre, radius },
                        .mVelocityStrength = { velocity, glm::clamp( interaction.mStrength, 0.0f, 10.0f ) },
                        .mPreviousFoam = { core::float2{ centre.x, centre.z } - core::float2{ velocity.x, velocity.z } * cell * surface.mCoastPrevious.z,
                            glm::clamp( interaction.mFoamAmount, 0.0f, 1.0f ), 0.0f },
                    } );
                    if ( interactors.size() - surface.mInteractorRange.x == kWaterMaximumInteractors ) {
                        break;
                    }
                }
            }
            surface.mInteractorRange.y = core::as<core::u32>( interactors.size() ) - surface.mInteractorRange.x;
            // Only CommitSimulation advances history metadata after submission.
            plane.mPendingCoastOrigin = origin;
            plane.mPendingCoastWorld = surface.mWorld;
            plane.mPendingCoastTime = time;
            plane.mPendingOceanTime = oceanTime;
            surfaces.push_back( surface );
        }

        if ( !surfaces.empty() ) {
            const auto &info{ b.Get<WaterSimulationModuleInfo>() };
            PrepareFftInputs( ctx, info );

            ctx.EnsureBufferCapacity( info.mInteractors, interactors.size() * sizeof( WaterInteractorGPU ) );
            for ( auto &surface: surfaces ) {
                surface.mInteractors = ctx.GetDeviceBufferAddress( info.mInteractors );
            }
            if ( !interactors.empty() ) {
                mUploads.Copy( info.mInteractors, 0, interactors.data(), interactors.size() * sizeof( WaterInteractorGPU ) );
            }
            ctx.EnsureBufferCapacity( info.mSurfaces, surfaces.size() * sizeof( WaterSurfaceGPU ) );
            mUploads.Copy( info.mSurfaces, 0, surfaces.data(), surfaces.size() * sizeof( WaterSurfaceGPU ) );

            if ( !waves.empty() ) {
                ctx.EnsureBufferCapacity( info.mWaves, waves.size() * sizeof( WaterWaveGPU ) );
                mUploads.Copy( info.mWaves, 0, waves.data(), waves.size() * sizeof( WaterWaveGPU ) );
            }
        }
    }
}// namespace mikoto::renderer
