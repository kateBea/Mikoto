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


#include <EASTL/algorithm.h>

#include <Core/Profiler.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/Light.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/GrassModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/RayTracingModule.hh>
#include <Renderer/ForwardRenderer/Passes/SunShadowModule.hh>
#include <Renderer/ForwardRenderer/Passes/TemporalModule.hh>

#include <Scene/Components/EnvironmentComponents.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    using namespace core;

    // Matches kImageGroupWidth and kImageGroupHeight in base/ShaderConstants.slang.
    static constexpr u32 kGroupSide{ 8 };

    // As in SunShadowFinish_Comp.slang.
    static constexpr u32 kNoGrass{ ~u32{} };
    static constexpr u32 kSmoothBit{ 1u << 0 };

    static auto CreateImage( FrameGraph &graph, const eastl::string &name, const rhi::Format format ) -> FGTextureHandle {
        // A texel until a sun needs it ( PrepareImages ).
        return graph.Create( FGTextureDescription{}
            .SetName( name )
            .SetWidth( 1 )
            .SetHeight( 1 )
            .SetFormat( format )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess |
                rhi::TextureUsageFlagsBits::CopySource | rhi::TextureUsageFlagsBits::CopyDest ) );
    }

    static auto CreateComputePipeline( FrameGraph &graph, const char *name, const char *shader ) -> FGPipelineHandle {
        return graph.Create( FGPipelineDescription{}
            .SetName( name )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( shader, FGStageType::eCompute ) );
    }

    SunShadowModule::SunShadowModule( const uint2 size )
        : mSize{ size } {
    }

    auto SunShadowModule::SetScene( const scene::World *scene ) -> void {
        if ( scene != mScene ) {
            ResetHistory();
        }

        mScene = scene;
    }

    auto SunShadowModule::SetSoftShadows( const bool enabled ) -> void {
        mIsSoft = enabled;
    }

    auto SunShadowModule::SetAveraged( const bool enabled ) -> void {
        mIsAveraged = enabled;
    }

    auto SunShadowModule::SetContactLength( const f32 meters ) -> void {
        mContactLength = glm::clamp( meters, 0.0f, kMaximumContactShadow );
    }

    auto SunShadowModule::ResetHistory() -> void {
        mHasHistory.fill( false );
    }

    auto SunShadowModule::HasSun( const u32 sun ) const -> bool {
        return HasShadowLight( mScene, LightType::eDirectional, sun );
    }

    auto SunShadowModule::HasGround() const -> bool {
        return mScene && mScene->HasAny<scene::LandscapeComponent>();
    }

    auto SunShadowModule::CreateLayers( FrameGraph &graph, const bool usesRays ) -> void {
        auto &info{ graph.GetOrCreate<SunShadowInfo>() };
        auto &shadows{ graph.GetOrCreate<ShadowMapInfo>() };
        const auto *grass{ graph.TryGetData<GrassModuleInfo>() };

        for ( u32 sun{}; sun < kSunLayers; ++sun ) {
            auto &images{ info.mSuns[sun] };
            images.mVisibility = CreateImage( graph, string::Format( "SunShadow_Visibility_{}", sun ), rhi::Format::eRG16_FLOAT );
            shadows.mSunLayers[sun] = CreateImage( graph, string::Format( "SunShadow_Layer_{}", sun ), rhi::Format::eRG32_FLOAT );

            if ( grass && grass->mGrassContactDepth.mHandle ) {
                shadows.mGrassLayers[sun] = CreateImage( graph, string::Format( "SunShadow_GrassLayer_{}", sun ), rhi::Format::eRG32_FLOAT );
            }

            if ( usesRays ) {
                images.mAccumulated = CreateImage( graph, string::Format( "SunShadow_Accumulated_{}", sun ), rhi::Format::eRGBA16_FLOAT );
                images.mHistory = CreateImage( graph, string::Format( "SunShadow_History_{}", sun ), rhi::Format::eRGBA16_FLOAT );
            }
        }
    }

    auto SunShadowModule::PrepareImages( FGResourcePreparationContext &context, const Blackboard &blackboard ) const -> void {
        const auto *info{ blackboard.TryGet<SunShadowInfo>() };

        if ( !info ) {
            return;
        }

        const auto &shadows{ blackboard.Get<ShadowMapInfo>() };

        for ( u32 sun{}; sun < kSunLayers; ++sun ) {
            if ( !HasSun( sun ) ) {
                continue;
            }

            const auto &images{ info->mSuns[sun] };

            const auto grass{ HasGround() ? shadows.mGrassLayers[sun] : FGTextureHandle{} };

            for ( const auto image: { images.mVisibility, images.mAccumulated, images.mHistory, shadows.mSunLayers[sun], grass } ) {
                if ( image.mHandle ) {
                    context.ResizeTexture( image, mSize.x, mSize.y );
                }
            }
        }
    }

    auto SunShadowModule::RegisterPasses( FrameGraph &graph, RayTracingModule *rays ) -> void {
        MKT_BEGIN_PROFILER();

        mRays = rays;
        mEvaluatePipeline = CreateComputePipeline( graph, "SunShadow_EvaluatePipeline", "SunShadowEvaluate_Comp.slang" );
        mFinishPipeline = CreateComputePipeline( graph, "SunShadow_FinishPipeline", "SunShadowFinish_Comp.slang" );

        if ( rays ) {
            mAccumulatePipeline = CreateComputePipeline( graph, "SunShadow_AccumulatePipeline", "SunShadowAccumulate_Comp.slang" );
            RegisterRays( graph, *rays );
        }

        for ( u32 sun{}; sun < kSunLayers; ++sun ) {
            RegisterEvaluation( graph, sun );

            if ( rays ) {
                RegisterAccumulation( graph, sun );
            }

            RegisterFinish( graph, sun );
        }
    }

    auto SunShadowModule::RegisterRays( FrameGraph &graph, RayTracingModule &rays ) -> void {
        // Matches SunShadowRayFrame in base/SunShadowRays.slang.
        struct alignas( 16 ) Sun {
            float3 mToLight{};
            f32 mTangent{};
            u32 mOutput{};
            eastl::array<u32, 3> mPadding{};
        };
        struct alignas( 16 ) Frame {
            u64 mCamera{};
            u32 mDepth{};
            u32 mCount{};
            u32 mSamples{};
            u32 mFrame{};
            uint2 mSize{};
            u32 mMeshDistance{};
            eastl::array<u32, 3> mPadding{};
            eastl::array<Sun, kSunLayers> mSuns{};
        };

        auto &info{ graph.GetOrCreate<SunShadowInfo>() };
        info.mRayFrame = graph.Create( FGBufferDescription{}
            .SetName( "SunShadow_RayFrame" )
            .SetSizeBytes( sizeof( Frame ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );

        graph.AddTask( FGTask::Transfer( "SunShadow_Upload", kPassGroup )
            // Orders it after the suns are known.
            .CopySource( graph.GetData<ShadowMapInfo>().mRecordsBuffer )
            .CopyDestination( info.mRayFrame )
            .RunsWhen( [this] { return HasSun( 0 ); } )
            .Executes( [this]( TransferContext &context, Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<SunShadowInfo>() };
                const auto &shadows{ blackboard.Get<ShadowMapInfo>() };

                Frame frame{
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mDepth = context.GetSRV( blackboard.Get<PrepassModuleInfo>().mPrepassDepthTarget ),
                    .mSamples = mRays->GetShadowSamples(),
                    .mFrame = mFrame,
                    .mSize = mSize,
                    .mMeshDistance = context.GetSRV( blackboard.Get<PrepassModuleInfo>().mGBufferDistanceTarget ),
                };

                for ( u32 sun{}; sun < kSunLayers && HasSun( sun ); ++sun ) {
                    frame.mSuns[frame.mCount++] = Sun{
                        .mToLight = shadows.mDirectionalToLight[sun],
                        .mTangent = shadows.mDirectionalTangents[sun],
                        .mOutput = context.GetUAV( info.mSuns[sun].mVisibility ),
                    };
                }

                context.UploadValue( info.mRayFrame, 0, frame );
            } ) );

        rays.RegisterSunShadowPass( graph, info, mSize, [this] { return HasSun( 0 ); } );
    }

    // From the maps. With rays only while there is nothing to trace yet.
    auto SunShadowModule::RegisterEvaluation( FrameGraph &graph, const u32 sun ) -> void {
        const auto &images{ graph.GetData<SunShadowInfo>().mSuns[sun] };
        auto task{ FGTask::Compute( string::Format( "SunShadow_Evaluate_{}", sun ), kPassGroup ) };
        task.Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .Reads( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget )
            .Reads( graph.GetData<PrepassModuleInfo>().mGBufferDistanceTarget )
            .ReadsWrites( images.mVisibility );
        ReadShadowMaps( task, graph.GetData<ShadowMapInfo>() );

        graph.AddTask( task.RunsWhen( [this, sun] { return HasSun( sun ); } )
            .Executes( [this, sun]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &shadows{ blackboard.Get<ShadowMapInfo>() };

                if ( shadows.mDirectionalRecords[sun] >= shadows.mRecordCount || ( mRays && mRays->IsTracing() ) ) {
                    return;
                }

                // Matches Parameters in SunShadowEvaluate_Comp.slang.
                struct Parameters {
                    u64 mCamera{};
                    u64 mRecords{};
                    u32 mRecord{};
                    u32 mDepth{};
                    u32 mOutput{};
                    u32 mMeshDistance{};
                    float3 mToLight{};
                };

                context.Bind( mEvaluatePipeline );
                context.SetParameters( Parameters{
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mRecords = context.GetAddress( shadows.mRecordsBuffer ),
                    .mRecord = shadows.mDirectionalRecords[sun],
                    .mDepth = context.GetSRV( blackboard.Get<PrepassModuleInfo>().mPrepassDepthTarget ),
                    .mOutput = context.GetUAV( blackboard.Get<SunShadowInfo>().mSuns[sun].mVisibility ),
                    .mMeshDistance = context.GetSRV( blackboard.Get<PrepassModuleInfo>().mGBufferDistanceTarget ),
                    .mToLight = shadows.mDirectionalToLight[sun],
                } );
                context.Dispatch( ( mSize.x + kGroupSide - 1 ) / kGroupSide, ( mSize.y + kGroupSide - 1 ) / kGroupSide, 1 );
            } ) );
    }

    auto SunShadowModule::RegisterAccumulation( FrameGraph &graph, const u32 sun ) -> void {
        const auto &images{ graph.GetData<SunShadowInfo>().mSuns[sun] };
        const auto &prepass{ graph.GetData<PrepassModuleInfo>() };
        const auto &scene{ graph.GetData<GeometrySceneInfo>() };
        const auto frame{ graph.GetData<TemporalModuleInfo>().mFrame };

        auto task{ FGTask::Compute( string::Format( "SunShadow_Accumulate_{}", sun ), kPassGroup ) };
        task.Reads( frame )
            .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .Reads( prepass.mPrepassDepthTarget )
            .Reads( prepass.mGBufferDistanceTarget )
            .Reads( scene.mIndexBuffer )
            .Reads( scene.mPreviousTransformBuffer )
            .Reads( images.mVisibility )
            .Reads( images.mHistory )
            .Writes( images.mAccumulated );

        if ( prepass.mVisibilityBufferEnabled ) {
            task.Reads( prepass.mVisibilityTarget );
        }

        UseGeometryScene( task, scene, FGPipelineStage::eComputeShader );

        graph.AddTask( task.RunsWhen( [this, sun] { return HasSun( sun ); } )
            .Executes( [this, sun, frame]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &images{ blackboard.Get<SunShadowInfo>().mSuns[sun] };
                const auto &prepass{ blackboard.Get<PrepassModuleInfo>() };

                // Matches Parameters in SunShadowAccumulate_Comp.slang.
                struct Parameters {
                    u64 mFrame{};
                    u64 mCamera{};
                    u32 mTraced{};
                    u32 mHistory{};
                    u32 mDepth{};
                    u32 mMeshDistance{};
                    u32 mVisibility{};
                    u32 mHasVisibility{};
                    u32 mOutput{};
                    u32 mHasHistory{};
                };

                context.Bind( mAccumulatePipeline );
                context.SetParameters( Parameters{
                    .mFrame = context.GetAddress( frame ),
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mTraced = context.GetSRV( images.mVisibility ),
                    .mHistory = context.GetSRV( images.mHistory ),
                    .mDepth = context.GetSRV( prepass.mPrepassDepthTarget ),
                    .mMeshDistance = context.GetSRV( prepass.mGBufferDistanceTarget ),
                    .mVisibility = prepass.mVisibilityBufferEnabled ? context.GetSRV( prepass.mVisibilityTarget ) : 0u,
                    .mHasVisibility = prepass.mVisibilityBufferEnabled ? 1u : 0u,
                    .mOutput = context.GetUAV( images.mAccumulated ),
                    .mHasHistory = mHasHistory[sun] ? 1u : 0u,
                } );
                context.Dispatch( ( mSize.x + kGroupSide - 1 ) / kGroupSide, ( mSize.y + kGroupSide - 1 ) / kGroupSide, 1 );
                mHasHistory[sun] = true;
            } ) );

        graph.AddTask( FGTask::Transfer( string::Format( "SunShadow_Keep_{}", sun ), kPassGroup )
            .CopySource( images.mAccumulated )
            .CopyDestination( images.mHistory )
            .KeepAlive()
            .RunsWhen( [this, sun] { return HasSun( sun ); } )
            .Executes( [this, sun]( TransferContext &context, Blackboard &blackboard ) {
                const auto &images{ blackboard.Get<SunShadowInfo>().mSuns[sun] };
                const rhi::TextureSlice slice{
                    .mWidth = mSize.x,
                    .mHeight = mSize.y,
                    .mDepth = 1,
                };
                context.CopyTexture( images.mAccumulated, slice, images.mHistory, slice );
            } ) );
    }

    auto SunShadowModule::RegisterFinish( FrameGraph &graph, const u32 sun ) -> void {
        const auto &images{ graph.GetData<SunShadowInfo>().mSuns[sun] };
        const auto &shadows{ graph.GetData<ShadowMapInfo>() };
        const auto source{ mRays ? images.mAccumulated : images.mVisibility };
        const bool hasGrass{ shadows.mGrassLayers[sun].mHandle != 0 };

        auto task{ FGTask::Compute( string::Format( "SunShadow_Finish_{}", sun ), kPassGroup ) };
        task.Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .Reads( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget )
            .Reads( source )
            .Writes( shadows.mSunLayers[sun] );

        if ( hasGrass ) {
            const auto &grass{ graph.GetData<GrassModuleInfo>() };
            task.Reads( grass.mGrassContactDepth )
                .Reads( grass.mGrassContactMask )
                .Writes( shadows.mGrassLayers[sun] );
        }

        graph.AddTask( task.RunsWhen( [this, sun] { return HasSun( sun ); } )
            .Executes( [this, sun, source, hasGrass]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &shadows{ blackboard.Get<ShadowMapInfo>() };

                const auto *grass{ hasGrass ? &blackboard.Get<GrassModuleInfo>() : nullptr };
                const bool hasBlades{ grass && grass->mModule->HasContactShadows() };

                // Matches Parameters in SunShadowFinish_Comp.slang.
                struct Parameters {
                    u64 mCamera{};
                    u32 mVisibility{};
                    u32 mDepth{};
                    u32 mOutput{};
                    u32 mGrassDepth{ kNoGrass };
                    u32 mGrassCoverage{};
                    u32 mGrassOutput{};
                    u32 mFlags{};
                    u32 mNoise{};
                    float3 mToLight{};
                    f32 mContactLength{};
                };

                context.Bind( mFinishPipeline );
                context.SetParameters( Parameters{
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mVisibility = context.GetSRV( source ),
                    .mDepth = context.GetSRV( blackboard.Get<PrepassModuleInfo>().mPrepassDepthTarget ),
                    .mOutput = context.GetUAV( shadows.mSunLayers[sun] ),
                    .mGrassDepth = hasBlades ? context.GetSRV( grass->mGrassContactDepth ) : kNoGrass,
                    .mGrassCoverage = hasBlades ? context.GetSRV( grass->mGrassContactMask ) : 0u,
                    .mGrassOutput = hasGrass && HasGround() ? context.GetUAV( shadows.mGrassLayers[sun] ) : kNoGrass,
                    .mFlags = mIsSoft || mRays ? kSmoothBit : 0u,
                    .mNoise = mIsAveraged ? mFrame : 0u,
                    .mToLight = shadows.mDirectionalToLight[sun],
                    .mContactLength = mContactLength,
                } );
                context.Dispatch( ( mSize.x + kGroupSide - 1 ) / kGroupSide, ( mSize.y + kGroupSide - 1 ) / kGroupSide, 1 );
                mFrame += sun == 0 ? 1u : 0u;
            } ) );
    }
}// namespace mikoto::renderer
