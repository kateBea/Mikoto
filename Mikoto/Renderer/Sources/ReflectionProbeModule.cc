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
#include <numbers>

#include <EASTL/sort.h>

#include <glm/glm.hpp>

#include <Core/Profiler.hh>

#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryScene.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/PresentationModule.hh>
#include <Renderer/ForwardRenderer/Passes/ReflectionProbeModule.hh>
#include <Renderer/ReflectionProbes/ReflectionProbeWorld.hh>

#include <Scene/Components/CoreComponents.hh>
#include <Scene/Components/ReflectionProbeComponent.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    // A sphere's volume is 4/3 pi r^3; a box's is the product of its full extents.
    static constexpr core::f32 kSphereVolumeFactor{ 4.0f / 3.0f * std::numbers::pi_v<core::f32> };
    static constexpr core::f32 kBoxVolumeFactor{ 8.0f };

    // One bit per probe, and the culling's thread group ( ReflectionProbeCulling_Comp ).
    static constexpr core::usize kClusterMaskBytes{ kMaxReflectionProbes / 8 };
    static constexpr core::u32 kCullingGroupSize{ 64 };

    // The mirror ball at a selected probe's capture point, in metres.
    static constexpr core::f32 kMirrorBallRadius{ 0.25f };

    // A probe frame: the actor's rotation ( its scale removed ) and position. Rows map world to local.
    struct ProbeFrame {
        core::float4 mRows[3]{};
        core::float3 mScale{};
    };

    static auto MakeProbeFrame( const core::float4x4 &world ) -> ProbeFrame {
        ProbeFrame frame{};
        const core::float3 position{ world[3] };

        for ( core::u32 axis{}; axis < 3; ++axis ) {
            const core::float3 column{ world[axis] };
            frame.mScale[axis] = glm::length( column );

            const auto direction{ frame.mScale[axis] > 0.0f ? column / frame.mScale[axis] : core::float3{} };
            frame.mRows[axis] = core::float4{ direction, -glm::dot( direction, position ) };
        }

        return frame;
    }

    auto ReadReflectionProbes( FGTask &task, const FrameGraph &graph ) -> FGTask & {
        if ( const auto *probes{ graph.TryGetData<ReflectionProbeModuleInfo>() } ) {
            task.Reads( probes->mFrame ).Reads( probes->mRecords ).Reads( probes->mClusters );
        }

        return task;
    }

    ReflectionProbeModule::ReflectionProbeModule( rhi::RenderResolution resolution )
        : mResolution{ resolution } {}

    auto ReflectionProbeModule::SetScene( const scene::World *scene ) -> void {
        mScene = scene;
    }

    auto ReflectionProbeModule::SetDebug( ReflectionProbeDebugView view, eastl::span<const core::u64> selection ) -> void {
        mDebugView = view;
        mBallProbe = 0;

        for ( const auto id: selection ) {
            const auto *actor{ mScene ? mScene->FindByID( id ) : nullptr };

            if ( actor && actor->HasComponent<scene::ReflectionProbeComponent>() ) {
                mBallProbe = id;
                return;
            }
        }
    }

    auto ReflectionProbeModule::Gather( TransferContext &ctx ) -> void {
        MKT_BEGIN_PROFILER();

        mGathered.clear();
        mRecords.clear();
        mBall.reset();

        auto *cubes{ mScene ? mScene->GetRenderState()->FindReflectionProbes() : nullptr };

        if ( !cubes ) {
            return;
        }

        const auto &registry{ mScene->GetRegistry() };

        for ( auto [entity, probe, transform, tag]: registry.view<scene::ReflectionProbeComponent, scene::TransformComponent, scene::TagComponent>().each() ) {
            if ( !tag.IsActive() ) {
                continue;
            }

            const auto cube{ cubes->FindCube( static_cast<core::u64>( tag.GetGuid() ) ) };

            if ( !cube ) {
                continue;
            }

            const auto &world{ transform.GetWorldTransform() };
            const auto frame{ MakeProbeFrame( world ) };
            const auto largest{ std::max( frame.mScale.x, std::max( frame.mScale.y, frame.mScale.z ) ) };
            const bool sphere{ probe.mShape == scene::ReflectionProbeShape::eSphere };

            ReflectionProbeRecord record{
                .mInfluenceExtents = core::float4{ 0.5f * probe.mInfluenceSize * frame.mScale, probe.mInfluenceRadius * largest },
                .mProxyExtents = core::float4{ 0.5f * probe.mProxySize * frame.mScale, probe.mProxyRadius * largest },
                .mCapture = core::float4{ core::float3{ world * core::float4{ probe.mCaptureOffset, 1.0f } }, probe.mIntensity },
                .mCube = ctx.GetExternalSRV( cube ),
                .mMipCount = cube->GetMipLevelCount(),
                .mFlags = ( sphere ? kReflectionProbeSphereBit : 0u ) | ( probe.mBoxProjection ? kReflectionProbeBoxProjectionBit : 0u ),
                .mBlendDistance = probe.mBlendDistance,
            };

            // Proxy and influence share the actor's frame; only their sizes differ.
            for ( core::u32 row{}; row < 3; ++row ) {
                record.mInfluenceRows[row] = frame.mRows[row];
                record.mProxyRows[row] = frame.mRows[row];
            }

            if ( static_cast<core::u64>( tag.GetGuid() ) == mBallProbe ) {
                mBall = MirrorBall{ .mCenter = core::float3{ record.mCapture }, .mCube = record.mCube };
            }

            const auto extents{ core::float3{ record.mInfluenceExtents } };
            const auto radius{ record.mInfluenceExtents.w };

            mGathered.push_back( Gathered{
                .mRecord = record,
                .mPriority = probe.mPriority,
                .mVolume = sphere ? kSphereVolumeFactor * radius * radius * radius : kBoxVolumeFactor * extents.x * extents.y * extents.z,
            } );
        }

        // Higher priority first; among equals the smaller volume, the more local probe.
        eastl::sort( mGathered.begin(), mGathered.end(), []( const Gathered &left, const Gathered &right ) {
            return left.mPriority != right.mPriority ? left.mPriority > right.mPriority : left.mVolume < right.mVolume;
        } );

        const auto count{ std::min( static_cast<core::u32>( mGathered.size() ), kMaxReflectionProbes ) };
        mRecords.reserve( count );

        for ( core::u32 index{}; index < count; ++index ) {
            mRecords.push_back( mGathered[index].mRecord );
        }
    }

    auto ReflectionProbeModule::RegisterResources( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        auto &info{ graph.GetOrCreate<ReflectionProbeModuleInfo>() };
        const auto buffer = [&]( const char *name, core::usize bytes ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetSizeBytes( bytes )
                .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
                .SetHeapType( rhi::HeapType::eDeviceLocal ) );
        };

        info.mFrame = buffer( "ReflectionProbe_Frame", sizeof( ReflectionProbeFrame ) );
        info.mRecords = buffer( "ReflectionProbe_Records", sizeof( ReflectionProbeRecord ) );
        info.mClusters = buffer( "ReflectionProbe_Clusters", kClusterMaskBytes );

        graph.AddTask( FGTask::Transfer( "ReflectionProbe_Upload", kPassGroup )
            .CopyDestination( info.mFrame )
            .CopyDestination( info.mRecords )
            .CopyDestination( info.mClusters )
            .Executes( [this]( TransferContext &ctx, core::Blackboard &b ) -> void {
                const auto &data{ b.Get<ReflectionProbeModuleInfo>() };
                Gather( ctx );

                if ( !mRecords.empty() ) {
                    ( void )ctx.EnsureBufferCapacity( data.mRecords, mRecords.size() * sizeof( ReflectionProbeRecord ) );
                    ctx.UploadArray( data.mRecords, 0, mRecords );
                }

                const auto *prepass{ b.TryGet<PrepassModuleInfo>() };
                const auto grid{ prepass ? prepass->mClusterGrid : core::uint4{} };
                ( void )ctx.EnsureBufferCapacity( data.mClusters, std::max( grid.w, 1u ) * kClusterMaskBytes );

                ctx.UploadValue( data.mFrame, 0, ReflectionProbeFrame{
                    .mGrid = grid,
                    .mRecords = ctx.GetAddress( data.mRecords ),
                    .mClusters = ctx.GetAddress( data.mClusters ),
                    .mCount = static_cast<core::u32>( mRecords.size() ),
                } );
            } ) );
    }

    auto ReflectionProbeModule::RegisterCulling( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "ReflectionProbe_Culling" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "ReflectionProbeCulling_Comp.slang", FGStageType::eCompute ) ) };
        const auto &probes{ graph.GetData<ReflectionProbeModuleInfo>() };

        graph.AddTask( FGTask::Compute( "ReflectionProbe_Culling", kPassGroup )
            .Writes( probes.mClusters )
            .Reads( probes.mFrame )
            .Reads( probes.mRecords )
            .Reads( graph.GetData<PrepassModuleInfo>().mClusterBounds )
            .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .RunsWhen( [this] { return mScene && mScene->HasAny<scene::ReflectionProbeComponent>(); } )
            .Executes( [this, pipeline]( ComputeContext &ctx, core::Blackboard &b ) -> void {
                const auto &prepass{ b.Get<PrepassModuleInfo>() };

                if ( mRecords.empty() || prepass.mClusterGrid.w == 0 ) {
                    return;
                }

                // Matches CullingParams in ReflectionProbeCulling_Comp.slang.
                struct CullingParams {
                    core::u64 mBounds{};
                    core::u64 mCamera{};
                    core::u64 mFrame{};
                } params{
                    .mBounds = ctx.GetAddress( prepass.mClusterBounds ),
                    .mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData ),
                    .mFrame = ctx.GetAddress( b.Get<ReflectionProbeModuleInfo>().mFrame ),
                };
                ctx.SetParameters( params );
                ctx.Bind( pipeline );
                ctx.Dispatch( ( prepass.mClusterGrid.w + kCullingGroupSize - 1 ) / kCullingGroupSize, 1, 1 );
            } ) );
    }

    auto ReflectionProbeModule::RegisterDebugOverlay( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !graph.GetFlags().Has( FrameGraphFlagsBits::EnableDebugResources ) ) {
            return;
        }

        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "ReflectionProbe_Debug" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .AddColorFormat( rhi::Format::eBGRA8_UNORM )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "ReflectionProbeDebug_Frag.slang", FGStageType::ePixel ) ) };
        const auto &prepass{ graph.GetData<PrepassModuleInfo>() };

        auto task{ FGTask::Raster( "ReflectionProbe_Debug", kPassGroup )
            .Reads( prepass.mPrepassDepthTarget )
            .Reads( prepass.mGBufferNormalTarget )
            .Reads( graph.GetData<CameraModuleInfo>().mCameraData ) };
        ReadReflectionProbes( task, graph );

        graph.AddTask( task.ColorAttachment( graph.GetData<PresentationPassData>().mColorImage )
            .RunsWhen( [this] { return mDebugView != ReflectionProbeDebugView::eNone || mBallProbe != 0; } )
            .Executes( [this, pipeline]( RasterContext &ctx, core::Blackboard &b ) -> void {
                if ( mDebugView == ReflectionProbeDebugView::eNone && !mBall ) {
                    return;
                }

                // Matches DebugParams in ReflectionProbeDebug_Frag.slang.
                struct DebugParams {
                    core::float4 mBall{};
                    core::u64 mCamera{};
                    core::u32 mDepth{};
                    core::u32 mNormals{};
                    core::u32 mSampler{};
                    core::u32 mMode{};
                    core::u32 mBallCube{};
                } params{
                    .mBall = mBall ? core::float4{ mBall->mCenter, kMirrorBallRadius } : core::float4{},
                    .mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData ),
                    .mDepth = ctx.GetSRV( b.Get<PrepassModuleInfo>().mPrepassDepthTarget ),
                    .mNormals = ctx.GetSRV( b.Get<PrepassModuleInfo>().mGBufferNormalTarget ),
                    .mSampler = ctx.GetSampler( b.Get<GeometrySceneInfo>().mBasicSampler ),
                    .mMode = static_cast<core::u32>( mDebugView ),
                    .mBallCube = mBall ? mBall->mCube : 0u,
                };
                const auto [width, height]{ InferDimensions( mResolution ) };
                ctx.SetParameters( params );
                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ static_cast<core::i32>( width ), static_cast<core::i32>( height ) } )
                    .AddRenderTarget( b.Get<PresentationPassData>().mColorImage, rhi::Color{}, rhi::LoadOp::eLoad ) );
                ctx.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect(
                    rhi::Viewport( static_cast<core::f32>( width ), static_cast<core::f32>( height ) ) ) );
                ctx.Bind( pipeline );
                ctx.Draw( 3 );
                ctx.EndRender();
            } ) );
    }
}// namespace mikoto::renderer
