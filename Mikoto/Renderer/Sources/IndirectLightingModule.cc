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

#include <algorithm>
#include <array>
#include <cmath>

#include <Core/Profiler.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/SurfaceModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/IndirectLightingModule.hh>

namespace mikoto::renderer {

    // Stachowiak / Uludag: normalized BRDF/PDF ray reuse and reflection-depth reprojection.
    // https://advances.realtimerendering.com/s2015/Stochastic%20Screen-Space%20Reflections.pptx
    // Useful open implementations of the traversal/reconstruction stages:
    // https://github.com/GPUOpen-Effects/FidelityFX-SSSR
    // https://github.com/turanszkij/WickedEngine/tree/master/WickedEngine/shaders

    namespace {

        constexpr core::u32 kMaxReflectionMips{ 16 };

        struct ReflectionFrameData {
            core::float4x4 mInverseView{ 1.0f };
            core::float4x4 mPreviousViewProjection{ 1.0f };
            core::float4x4 mPreviousView{ 1.0f };
            core::float4 mScreen{};
            core::float4 mTrace{};
            core::float4 mFilter{};
            glm::uvec4 mControl{};
        };

    }// namespace

    IndirectLightingModule::IndirectLightingModule( rhi::RenderResolution resolution )
        : mResolution{ resolution } {
    }

    auto IndirectLightingModule::SetSettings( const ScreenSpaceReflectionSettings& settings ) -> void {
        if ( settings != mSettings ) {
            ResetHistory();
            mSettings = settings;
        }
    }

    auto IndirectLightingModule::SetCamera( const scene::Camera* camera ) -> void {
        mCamera = camera;
    }

    auto IndirectLightingModule::SetFilmShift( const core::float4x4& shift ) -> void {
        mFilmShift = shift;
    }

    auto IndirectLightingModule::ResetHistory() -> void {
        mReflectionHistoryValid = false;
        mFrameIndex = 0;
    }

    auto IndirectLightingModule::Prepare( const scene::World* scene, const scene::Camera* camera,
        bool rayTracedReflections ) -> void {
        SetCamera( camera );
        mCanRenderReflections = scene && camera && mSettings.mEnabled && !rayTracedReflections;

        if ( !mCanRenderReflections ) {
            ResetHistory();
            return;
        }

        float projectionDifference{};
        const auto& projection{ camera->GetProjection() };
        for ( core::u32 column{}; column < 4; ++column ) {
            for ( core::u32 row{}; row < 4; ++row ) {
                projectionDifference = std::max( projectionDifference, std::abs( projection[column][row] - mPreviousProjection[column][row] ) );
            }
        }

        const auto inverseView{ glm::inverse( camera->GetViewMatrix() ) };
        const auto inversePreviousView{ glm::inverse( mPreviousView ) };
        const float facing{ glm::dot( core::float3{ inverseView[2] }, core::float3{ inversePreviousView[2] } ) };
        if ( scene != mHistoryScene || camera != mHistoryCamera || projectionDifference > 0.001f ||
             glm::length( camera->GetPosition() - mPreviousCameraPosition ) > 5.0f || facing < 0.5f ) {
            ResetHistory();
        }

        mHistoryScene = scene;
        mHistoryCamera = camera;
    }

    auto IndirectLightingModule::RegisterSurfaceTargets( FrameGraph& graph, rhi::Multisampling samples ) -> void {
        const auto [width, height]{ rhi::InferDimensions( mResolution ) };
        auto& info{ graph.GetOrCreate<IndirectLightingModuleInfo>() };
        // Deferred lighting writes these from a compute shader ( GeometryShadingModule::RegisterDeferredLighting ).
        const bool isDeferred{ IsDeferred( graph ) };
        const auto target{ [&]( core::cstr name, rhi::Format format, rhi::Multisampling count ) {
            rhi::TextureUsageFlags usage{ rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource |
                                          rhi::TextureUsageFlagsBits::CopySource | rhi::TextureUsageFlagsBits::CopyDest };

            if ( isDeferred && count == rhi::Multisampling::eMsaaX1 ) {
                usage = usage | rhi::TextureUsageFlagsBits::UnorderedAccess;
            }

            return graph.Create( FGTextureDescription{}
                .SetName( name ).SetWidth( width ).SetHeight( height )
                .SetFormat( format ).SetMultisampling( count )
                .SetUsage( usage ) );
        } };

        info.mSurfaceResponse = target( "SSR_SurfaceResponse", rhi::Format::eRGBA16_FLOAT, rhi::Multisampling::eMsaaX1 );
        info.mEnvironmentSpecular = target( "SSR_EnvironmentSpecular", graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat, rhi::Multisampling::eMsaaX1 );
        info.mRasterSurfaceResponse = info.mSurfaceResponse;
        info.mRasterEnvironmentSpecular = info.mEnvironmentSpecular;

        if ( samples != rhi::Multisampling::eMsaaX1 ) {
            info.mRasterSurfaceResponse = target( "SSR_SurfaceResponse_MSAA", rhi::Format::eRGBA16_FLOAT, samples );
            info.mRasterEnvironmentSpecular = target( "SSR_EnvironmentSpecular_MSAA", graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat, samples );
        }
    }

    auto IndirectLightingModule::RegisterPasses( FrameGraph& graph, rhi::Multisampling samples ) -> void {
        MKT_BEGIN_PROFILER();

        const auto [renderWidth, renderHeight]{ rhi::InferDimensions( mResolution ) };
        const core::u32 width{ core::as<core::u32>( renderWidth ) };
        const core::u32 height{ core::as<core::u32>( renderHeight ) };
        const core::u32 traceWidth{ mSettings.mHalfResolution ? ( width + 1 ) / 2 : width };
        const core::u32 traceHeight{ mSettings.mHalfResolution ? ( height + 1 ) / 2 : height };
        const auto surface{ graph.GetData<IndirectLightingModuleInfo>() };
        const auto distance{ graph.GetData<PrepassModuleInfo>().mGBufferDistanceTarget };
        const auto normal{ graph.GetData<PrepassModuleInfo>().mGBufferNormalTarget };
        const auto sceneColor{ graph.GetData<GeomShadingModuleInfo>().mColorImage };
        const auto camera{ graph.GetData<CameraModuleInfo>().mCameraData };

        const auto light{ graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat };
        const auto description{ []( core::cstr name, core::u32 x, core::u32 y, rhi::Format format ) {
            return FGTextureDescription{}
                .SetName( name )
                .SetWidth( x )
                .SetHeight( y )
                .SetFormat( format )
                .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess |
                           rhi::TextureUsageFlagsBits::CopySource | rhi::TextureUsageFlagsBits::CopyDest );
        } };

        // Pyramids, trace results and the composite are rebuilt every frame and
        // alias other per-frame memory; only the temporal pair persists.
        const auto texture{ [&]( core::cstr name, core::u32 x, core::u32 y, rhi::Format format ) {
            return graph.CreateTransient( description( name, x, y, format ) );
        } };
        const auto persistentTexture{ [&]( core::cstr name, core::u32 x, core::u32 y, rhi::Format format ) {
            return graph.Create( description( name, x, y, format ) );
        } };
        const auto pipeline{ [&]( core::cstr name, core::cstr shader ) {
            return graph.Create( FGPipelineDescription{}.SetName( name )
                .SetPipelineType( rhi::PipelineType::eCompute ).PushShader( shader, FGStageType::eCompute ) );
        } };
        const auto dispatch{ []( ComputeContext& ctx, FGPipelineHandle pipeline, const auto& parameters,
            core::u32 x, core::u32 y ) {
            ctx.Bind( pipeline );
            ctx.SetParameters( parameters );
            ctx.Dispatch( ( x + 7 ) / 8, ( y + 7 ) / 8, 1 );
        } };

        const auto frameBuffer{ graph.Create( FGBufferDescription{}
            .SetName( "SSR_FrameData" ).SetSizeBytes( MKT_SIZEOF( ReflectionFrameData ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) ) };
        const auto sampler{ graph.Create( FGSamplerDescription{}.SetName( "SSR_LinearClamp" )
            .SetFilter( rhi::SamplerFilter::eLinear ).SetWrap( rhi::SamplerWrapMode::eClampToEdge ) ) };

        graph.AddTask( FGTask::Transfer( "SSR_Upload", kPassGroup )
            .CopyDestination( frameBuffer )
            .RunsWhen( [this] { return mCanRenderReflections; } )
            .Executes( [=, this]( TransferContext& ctx, core::Blackboard& ) {
                const auto& projection{ mCamera->GetProjection() };
                const auto nearClip{ projection * core::float4{ 0, 0, -mCamera->GetNearPlane(), 1 } };
                const auto farClip{ projection * core::float4{ 0, 0, -mCamera->GetFarPlane(), 1 } };
                ReflectionFrameData frame{};
                frame.mInverseView = glm::inverse( mCamera->GetViewMatrix() );
                frame.mPreviousViewProjection = mPreviousViewProjection;
                frame.mPreviousView = mPreviousView;
                frame.mScreen = { core::as<core::f32>( width ), core::as<core::f32>( height ),
                    core::as<core::f32>( traceWidth ), core::as<core::f32>( traceHeight ) };
                frame.mTrace = { mSettings.mMaxDistance, mSettings.mThickness, mSettings.mMaxRoughness, mSettings.mSamplingBias };
                frame.mFilter = { mSettings.mHistoryWeight, core::as<core::f32>( mSettings.mSpatialSamples ), mSettings.mIntensity, 0 };
                frame.mControl = { mFrameIndex, mReflectionHistoryValid ? 1u : 0u,
                    nearClip.z / nearClip.w > farClip.z / farClip.w ? 1u : 0u, mSettings.mMaxSteps };
                ctx.UploadValue( frameBuffer, 0, frame );
            } ) );

        if ( samples != rhi::Multisampling::eMsaaX1 ) {
            {
                auto task{ FGTask::Transfer( "SSR_ResolveSurface", kPassGroup ) };

                for ( auto input: { surface.mRasterSurfaceResponse, surface.mRasterEnvironmentSpecular } ) {
                    task.Reads( FGPipelineStage::eResolve, input );
                }

                for ( auto output: { surface.mSurfaceResponse, surface.mEnvironmentSpecular } ) {
                    task.Writes( FGPipelineStage::eResolve, output );
                }

                graph.AddTask( task.Executes( [=]( TransferContext& ctx, core::Blackboard& ) {
                    ctx.Resolve( surface.mRasterSurfaceResponse, surface.mSurfaceResponse );
                    ctx.Resolve( surface.mRasterEnvironmentSpecular, surface.mEnvironmentSpecular );
                } ) );
            }
        }

        std::array<FGTextureHandle, kMaxReflectionMips> depths{};
        std::array<FGTextureHandle, kMaxReflectionMips> colors{};
        core::u32 mipCount{};
        core::u32 mipWidth{ width };
        core::u32 mipHeight{ height };
        const auto depthPipeline{ pipeline( "SSR_DepthHierarchy", "SSR_Depth_Comp.slang" ) };
        const auto colorPipeline{ pipeline( "SSR_ColorPyramid", "SSR_Color_Comp.slang" ) };
        const auto reduce{ [&, this]( core::cstr name, FGTextureHandle input, FGTextureHandle output,
            core::u32 x, core::u32 y, core::u32 mode, FGPipelineHandle shader ) {
            graph.AddTask( FGTask::Compute( name, kPassGroup )
                .Reads( input )
                .Writes( output )
                .Reads( frameBuffer )
                .Reads( camera )
                .RunsWhen( [this] { return mCanRenderReflections; } )
                .Executes( [=, this]( ComputeContext& ctx, core::Blackboard& ) {
                    struct Parameters {
                        SPointer mFrame;
                        SPointer mCamera;
                        core::u32 mInput;
                        core::u32 mOutput;
                        core::u32 mWidth;
                        core::u32 mHeight;
                        core::u32 mMode;
                    } parameters{
                        .mFrame = ctx.GetAddress( frameBuffer ),
                        .mCamera = ctx.GetAddress( camera ),
                        .mInput = ctx.GetSRV( input ),
                        .mOutput = ctx.GetUAV( output ),
                        .mWidth = x,
                        .mHeight = y,
                        .mMode = mode,
                    };
                    dispatch( ctx, shader, parameters, x, y );
                } ) );
        } };

        while ( mipCount < kMaxReflectionMips ) {
            const auto depthName{ string::Format( "SSR_Depth_{}", mipCount ) };
            depths[mipCount] = texture( depthName.c_str(), mipWidth, mipHeight, rhi::Format::eR32_FLOAT );
            reduce( depthName.c_str(), mipCount == 0 ? distance : depths[mipCount - 1],
                depths[mipCount], mipWidth, mipHeight, mipCount == 0 ? 0 : 1, depthPipeline );

            if ( mipCount == 0 ) {
                colors[0] = sceneColor;
            }
            else {
                const auto colorName{ string::Format( "SSR_Color_{}", mipCount ) };
                colors[mipCount] = texture( colorName.c_str(), mipWidth, mipHeight, light );
                reduce( colorName.c_str(), colors[mipCount - 1], colors[mipCount], mipWidth, mipHeight, 2, colorPipeline );
            }
            ++mipCount;
            if ( mipWidth == 1 && mipHeight == 1 ) {
                break;
            }
            mipWidth = std::max( 1u, ( mipWidth + 1 ) / 2 );
            mipHeight = std::max( 1u, ( mipHeight + 1 ) / 2 );
        }

        const auto hitPoints{ texture( "SSR_HitPoints", traceWidth, traceHeight, rhi::Format::eRGBA32_FLOAT ) };
        const auto directions{ texture( "SSR_DirectionPdf", traceWidth, traceHeight, rhi::Format::eRGBA32_FLOAT ) };
        const auto resolved{ texture( "SSR_SpatialResolve", width, height, light ) };
        const auto reflectionDistance{ texture( "SSR_ReflectionDistance", width, height, rhi::Format::eRGBA16_FLOAT ) };
        const auto filtered{ persistentTexture( "SSR_TemporalResolve", width, height, light ) };
        const auto metadata{ persistentTexture( "SSR_CurrentMetadata", width, height, rhi::Format::eRGBA32_FLOAT ) };
        const auto history{ persistentTexture( "SSR_ReflectionHistory", width, height, light ) };
        const auto historyMetadata{ persistentTexture( "SSR_MetadataHistory", width, height, rhi::Format::eRGBA32_FLOAT ) };
        const auto composite{ texture( "SSR_Composite", width, height, light ) };
        const auto tracePipeline{ pipeline( "SSR_Trace", "SSR_Trace_Comp.slang" ) };
        const auto resolvePipeline{ pipeline( "SSR_Resolve", "SSR_Resolve_Comp.slang" ) };
        const auto temporalPipeline{ pipeline( "SSR_Temporal", "SSR_Temporal_Comp.slang" ) };
        const auto compositePipeline{ pipeline( "SSR_Composite", "SSR_Composite_Comp.slang" ) };

        {
            auto task{ FGTask::Compute( "SSR_Trace", kPassGroup ) };

            task.Reads( frameBuffer )
                .Reads( camera );

            for ( auto input: { distance, normal, surface.mSurfaceResponse } ) {
                task.Reads( input );
            }

            for ( core::u32 mip{}; mip < mipCount; ++mip ) {
                task.Reads( depths[mip] );
            }

            for ( auto output: { hitPoints, directions } ) {
                task.Writes( output );
            }

            graph.AddTask( task.RunsWhen( [this] { return mCanRenderReflections; } )
                .Executes( [=, this]( ComputeContext& ctx, core::Blackboard& ) {
                struct Parameters {
                    SPointer mFrame;
                    SPointer mCamera;
                    std::array<core::u32, kMaxReflectionMips> mDepthMips;
                    core::u32 mMipCount;
                    core::u32 mDistance;
                    core::u32 mNormal;
                    core::u32 mSurface;
                    core::u32 mHits;
                    core::u32 mDirections;
                } parameters{
                    .mFrame = ctx.GetAddress( frameBuffer ),
                    .mCamera = ctx.GetAddress( camera ),
                    .mDepthMips = {},
                    .mMipCount = mipCount,
                    .mDistance = ctx.GetSRV( distance ),
                    .mNormal = ctx.GetSRV( normal ),
                    .mSurface = ctx.GetSRV( surface.mSurfaceResponse ),
                    .mHits = ctx.GetUAV( hitPoints ),
                    .mDirections = ctx.GetUAV( directions ),
                };
                for ( core::u32 mip{}; mip < mipCount; ++mip ) {
                    parameters.mDepthMips[mip] = ctx.GetSRV( depths[mip] );
                }
                dispatch( ctx, tracePipeline, parameters, traceWidth, traceHeight );
            } ) );
        }

        {
            auto task{ FGTask::Compute( "SSR_SpatialResolve", kPassGroup ) };

            task.Reads( frameBuffer )
                .Reads( camera );

            for ( auto input: { distance, normal, surface.mSurfaceResponse, hitPoints, directions } ) {
                task.Reads( input );
            }

            for ( core::u32 mip{}; mip < mipCount; ++mip ) {
                task.Reads( colors[mip] );
            }

            for ( auto output: { resolved, reflectionDistance } ) {
                task.Writes( output );
            }

            graph.AddTask( task.RunsWhen( [this] { return mCanRenderReflections; } )
                .Executes( [=, this]( ComputeContext& ctx, core::Blackboard& ) {
                struct Parameters {
                    SPointer mFrame;
                    SPointer mCamera;
                    std::array<core::u32, kMaxReflectionMips> mColorMips;
                    core::u32 mMipCount;
                    core::u32 mDistance;
                    core::u32 mNormal;
                    core::u32 mSurface;
                    core::u32 mHits;
                    core::u32 mDirections;
                    core::u32 mOutput;
                    core::u32 mReflectionDistance;
                    core::u32 mSampler;
                } parameters{
                    .mFrame = ctx.GetAddress( frameBuffer ),
                    .mCamera = ctx.GetAddress( camera ),
                    .mColorMips = {},
                    .mMipCount = mipCount,
                    .mDistance = ctx.GetSRV( distance ),
                    .mNormal = ctx.GetSRV( normal ),
                    .mSurface = ctx.GetSRV( surface.mSurfaceResponse ),
                    .mHits = ctx.GetSRV( hitPoints ),
                    .mDirections = ctx.GetSRV( directions ),
                    .mOutput = ctx.GetUAV( resolved ),
                    .mReflectionDistance = ctx.GetUAV( reflectionDistance ),
                    .mSampler = ctx.GetSampler( sampler ),
                };
                for ( core::u32 mip{}; mip < mipCount; ++mip ) {
                    parameters.mColorMips[mip] = ctx.GetSRV( colors[mip] );
                }
                dispatch( ctx, resolvePipeline, parameters, width, height );
            } ) );
        }

        {
            auto task{ FGTask::Compute( "SSR_Temporal", kPassGroup ) };

            task.Reads( frameBuffer )
                .Reads( camera );

            for ( auto input: { resolved, reflectionDistance, distance, normal, surface.mSurfaceResponse, history, historyMetadata } ) {
                task.Reads( input );
            }

            for ( auto output: { filtered, metadata } ) {
                task.Writes( output );
            }

            graph.AddTask( task.RunsWhen( [this] { return mCanRenderReflections; } )
                .Executes( [=, this]( ComputeContext& ctx, core::Blackboard& ) {
                struct Parameters {
                    SPointer mFrame;
                    SPointer mCamera;
                    core::u32 mCurrent;
                    core::u32 mReflectionDistance;
                    core::u32 mDistance;
                    core::u32 mNormal;
                    core::u32 mSurface;
                    core::u32 mHistory;
                    core::u32 mHistoryMetadata;
                    core::u32 mOutput;
                    core::u32 mMetadataOutput;
                    core::u32 mSampler;
                } parameters{
                    .mFrame = ctx.GetAddress( frameBuffer ),
                    .mCamera = ctx.GetAddress( camera ),
                    .mCurrent = ctx.GetSRV( resolved ),
                    .mReflectionDistance = ctx.GetSRV( reflectionDistance ),
                    .mDistance = ctx.GetSRV( distance ),
                    .mNormal = ctx.GetSRV( normal ),
                    .mSurface = ctx.GetSRV( surface.mSurfaceResponse ),
                    .mHistory = ctx.GetSRV( history ),
                    .mHistoryMetadata = ctx.GetSRV( historyMetadata ),
                    .mOutput = ctx.GetUAV( filtered ),
                    .mMetadataOutput = ctx.GetUAV( metadata ),
                    .mSampler = ctx.GetSampler( sampler ),
                };
                dispatch( ctx, temporalPipeline, parameters, width, height );
            } ) );
        }

        {
            auto task{ FGTask::Compute( "SSR_Composite", kPassGroup ) };

            task.Reads( frameBuffer );

            for ( auto input: { sceneColor, filtered, surface.mEnvironmentSpecular } ) {
                task.Reads( input );
            }

            task.Writes( composite );

            graph.AddTask( task.RunsWhen( [this] { return mCanRenderReflections; } )
                .Executes( [=, this]( ComputeContext& ctx, core::Blackboard& ) {
                struct Parameters {
                    SPointer mFrame;
                    core::u32 mScene;
                    core::u32 mReflection;
                    core::u32 mEnvironment;
                    core::u32 mOutput;
                } parameters{
                    .mFrame = ctx.GetAddress( frameBuffer ),
                    .mScene = ctx.GetSRV( sceneColor ),
                    .mReflection = ctx.GetSRV( filtered ),
                    .mEnvironment = ctx.GetSRV( surface.mEnvironmentSpecular ),
                    .mOutput = ctx.GetUAV( composite ),
                };
                dispatch( ctx, compositePipeline, parameters, width, height );
            } ) );
        }

        // Ping-pong: the temporal result becomes next frame's history by exchanging
        // storage after SSR_Temporal, instead of copying two full-resolution images.
        graph.SwapTexturesAfterPass( "SSR_Temporal", filtered, history );
        graph.SwapTexturesAfterPass( "SSR_Temporal", metadata, historyMetadata );

        graph.AddTask( FGTask::Transfer( "SSR_Store", kPassGroup )
            .CopySource( composite )
            .CopyDestination( sceneColor )
            .RunsWhen( [this] { return mCanRenderReflections; } )
            .Executes( [=, this]( TransferContext& ctx, core::Blackboard& ) {
                // Copy back to the existing HDR handle so later glass, water and
                // post-process passes keep their established render-target bindings.
                const rhi::TextureSlice slice{
                    .mWidth = width,
                    .mHeight = height,
                    .mDepth = 1,
                };

                ctx.CopyTexture( composite, slice, sceneColor, slice );

                mPreviousView = mCamera->GetViewMatrix();
                mPreviousProjection = mCamera->GetProjection();
                mPreviousCameraPosition = mCamera->GetPosition();
                mPreviousViewProjection = mFilmShift * mPreviousProjection * mPreviousView;

                mReflectionHistoryValid = true;
                ++mFrameIndex;
            } ) );
    }

}// namespace mikoto::renderer
