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

#include <EASTL/sort.h>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/ForwardRenderer/Passes/ActorMaskPass.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/Rhi/Utility.hh>

#include <Scene/Camera.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    static constexpr core::usize kInitialItems{ 16 };
    static constexpr core::u32 kQuadVertices{ 6 };

    // Without depth, clusters are drawn value by value, so that higher ones cover lower ones. More than these aren't
    // worth it: then all are drawn at once.
    static constexpr core::usize kMostClusterValues{ 16 };

    ActorMaskPass::ActorMaskPass( eastl::string_view name, rhi::RenderResolution resolution )
        : mName{ name }, mResolution{ resolution } {
    }

    auto ActorMaskPass::SetScene( const scene::World *world ) -> void {
        mWorld = world;
        mClusters.SetWorld( world ? &world->GetRenderState()->GetGeometry() : nullptr );
    }

    auto ActorMaskPass::SetClustersEnabled( const bool enabled ) -> void {
        mClustersEnabled = enabled;
    }

    auto ActorMaskPass::SetCamera( const scene::Camera *camera ) -> void {
        mCamera = camera;
    }

    auto ActorMaskPass::SetGeometryManager( GeometryModule &geometry ) -> void {
        mGeometry = &geometry;
    }

    auto ActorMaskPass::SetDrawers( eastl::vector<const IActorDrawer *> drawers ) -> void {
        mDrawers = eastl::move( drawers );
    }

    // World extraction, which fills the instance slots, ends before the graph executes.
    auto ActorMaskPass::Register( FrameGraph &graph, eastl::function<bool()> isNeeded, eastl::function<void( ActorMask & )> gather ) -> void {
        MKT_BEGIN_PROFILER();
        mIsNeeded = eastl::move( isNeeded );
        mGather = eastl::move( gather );

        const auto createBuffer{ [&]( eastl::string_view name, rhi::BufferUsageFlags usage, core::usize stride ) {
            return graph.Create( FGBufferDescription{}
                .SetName( GetName( name ) )
                .SetUsage( usage | rhi::BufferUsageFlagsBits::CopySource | rhi::BufferUsageFlagsBits::CopyDest )
                .SetSizeBytes( kInitialItems * stride ) );
        } };
        mDrawBuffer = createBuffer( "Draws", rhi::BufferUsageFlagsBits::IndirectDraw, sizeof( DrawIndexedIndirectCommand ) );
        mInstanceBuffer = createBuffer( "Instances", rhi::BufferUsageFlagsBits::Structured, sizeof( Instance ) );
        mQuadBuffer = createBuffer( "Quads", rhi::BufferUsageFlagsBits::Structured, sizeof( ActorQuad ) );
        mMarkBuffer = createBuffer( "Marks", rhi::BufferUsageFlagsBits::Structured, sizeof( core::u32 ) );
        mUploadedMarks.clear();

        // Two passes: growing a buffer replaces it, so the copies are recorded after.
        graph.AddTask( FGTask::Transfer( GetName( "Prepare" ), kPassGroup )
            .CopyDestination( mDrawBuffer )
            .CopyDestination( mInstanceBuffer )
            .CopyDestination( mQuadBuffer )
            .CopyDestination( mMarkBuffer )
            .RunsWhen( mIsNeeded )
            .Executes( [this]( TransferContext &context, core::Blackboard &blackboard ) {
                mUploads.Clear();
                mMask.Clear();
                mGather( mMask );
                GatherMeshes( blackboard.Get<GeometrySceneInfo>() );
                GatherQuads( context );

                const auto upload{ [&]( FGBufferHandle buffer, const auto &items ) {
                    if ( !items.empty() ) {
                        const auto bytes{ items.size() * sizeof( items[0] ) };
                        context.EnsureBufferCapacity( buffer, bytes );
                        mUploads.Upload( buffer, 0, items.data(), bytes );
                    }
                } };
                upload( mDrawBuffer, mDraws );
                upload( mInstanceBuffer, mInstances );
                upload( mQuadBuffer, mQuads );
                UploadMarks( context );
            } ) );
        graph.AddTask( FGTask::Transfer( GetName( "Upload" ), kPassGroup )
            .CopyDestination( mDrawBuffer )
            .CopyDestination( mInstanceBuffer )
            .CopyDestination( mQuadBuffer )
            .CopyDestination( mMarkBuffer )
            .RunsWhen( mIsNeeded )
            .Executes( [this]( TransferContext &context ) {
                mUploads.Submit( context );
            } ) );

        if ( mClustersEnabled ) {
            RegisterClusterCulling( graph );
        }
    }

    // The view culls these instances once more: here also those that something hides are drawn.
    auto ActorMaskPass::RegisterClusterCulling( FrameGraph &graph ) -> void {
        mClusters.SetCondition( mIsNeeded );
        mClusters.SetMarks( mMarkBuffer );
        mClusters.SetSkipsTurned( false );
        mClusters.SetViewSource( [this]( eastl::vector<GeometryCullView> &views ) {
            if ( !mClusterValues.empty() ) {
                views.push_back( mGeometry->GetCameraView() );
            }
        } );

        const auto name{ GetName( "Clusters" ) };
        mClusters.Register( graph, VirtualCullingDescription{ .mName = name, .mPassGroup = kPassGroup, .mAfter = mMarkBuffer } );
        mClusters.RegisterPhase( graph, VirtualPhase::eFirst );
        mClusters.RegisterReadback( graph );
    }

    auto ActorMaskPass::RegisterDraw( FrameGraph &graph, const Description &description ) -> void {
        MKT_BEGIN_PROFILER();

        const auto meshPipeline{ graph.Create( GetPipeline( "Meshes", description )
            .PushShader( "ActorMesh_Vert.slang", FGStageType::eVertex )
            .PushShader( "ActorMesh_Frag.slang", FGStageType::ePixel ) ) };
        const auto quadPipeline{ graph.Create( GetPipeline( "Quads", description )
            .PushShader( "ActorQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "ActorQuad_Frag.slang", FGStageType::ePixel ) ) };

        auto clusterPipeline{ FGPipelineHandle{} };

        if ( mClustersEnabled ) {
            clusterPipeline = graph.Create( GetPipeline( "Clusters", description )
                .PushShader( "ActorClusters_Mesh.slang", FGStageType::eMesh )
                .PushShader( "ActorMesh_Frag.slang", FGStageType::ePixel ) );
        }

        // Mesh and quad draws.
        const auto &scene{ graph.GetData<GeometrySceneInfo>() };
        auto task{ FGTask::Raster( GetName( description.mName ), kPassGroup ) };
        task.Reads( FGPipelineStage::eVertexShader, graph.GetData<CameraModuleInfo>().mCameraData );
        task.IndexBuffer( scene.mIndexBuffer );
        UseGeometryScene( task, scene, FGPipelineStage::eVertexShader );
        task.Reads( scene.mMaterialBuffer )
            .Reads( FGPipelineStage::eVertexShader, mInstanceBuffer )
            .Reads( FGPipelineStage::eVertexShader, mQuadBuffer )
            .Reads( mQuadBuffer )
            .IndirectArguments( mDrawBuffer );

        if ( mClustersEnabled ) {
            task.Reads( FGPipelineStage::eMeshShader, graph.GetData<CameraModuleInfo>().mCameraData )
                .Reads( FGPipelineStage::eMeshShader, mMarkBuffer );
            UseGeometryScene( task, scene, FGPipelineStage::eMeshShader );
            mClusters.Use( task, FGPipelineStage::eMeshShader );
        }

        // Terrain, water and hair, where this view has them.
        eastl::vector<DrawerPipeline> drawers{};

        for ( const auto *drawer: mDrawers ) {
            if ( !drawer->CanDrawActors( graph ) ) {
                continue;
            }

            auto pipeline{ GetPipeline( string::Format( "Drawer{}", drawers.size() ), description ) };
            drawer->SetActorShaders( pipeline );
            drawer->DeclareActorReads( graph, task );
            drawers.push_back( { .mDrawer = drawer, .mPipeline = graph.Create( pipeline ) } );
        }

        if ( description.mDepth.mHandle ) {
            task.DepthAttachment( description.mDepth );
        }

        graph.AddTask( task
            .ColorAttachment( description.mTarget )
            .RunsWhen( [this, isNeeded = description.mIsNeeded] { return mIsNeeded() && ( !isNeeded || isNeeded() ); } )
            .Executes( [this, description, meshPipeline, quadPipeline, clusterPipeline, drawers]( RasterContext &context, core::Blackboard &blackboard ) {
                const auto [width, height]{ rhi::InferDimensions( mResolution ) };
                const auto getLoad{ []( const bool clear ) { return clear ? rhi::LoadOp::eClear : rhi::LoadOp::eLoad; } };
                auto render{ RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ core::as<core::i32>( width ), core::as<core::i32>( height ) } )
                    .AddRenderTarget( description.mTarget, rhi::Color{ 0.0f }, getLoad( description.mClearTarget ) ) };

                if ( description.mDepth.mHandle ) {
                    render.AddDepthTarget( description.mDepth, getLoad( description.mClearDepth ) );
                }

                context.BeginRender( render );
                context.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect(
                    rhi::Viewport( core::as<core::f32>( width ), core::as<core::f32>( height ) ) ) );

                // Without depth the last draw wins: landscapes first, then what stands on them.
                for ( const auto &[drawer, pipeline]: drawers ) {
                    context.Bind( pipeline );
                    drawer->DrawActors( context, blackboard, mMask );
                }

                DrawQuads( context, blackboard, quadPipeline );
                DrawClusters( context, blackboard, clusterPipeline, description.mDepth.mHandle != 0 );
                DrawMeshes( context, blackboard, meshPipeline );
                context.EndRender();
            } ) );
    }

    auto ActorMaskPass::GatherMeshes( const GeometrySceneInfo &scene ) -> void {
        mInstances.clear();
        mDraws.clear();
        mMarks.assign( 1, 0u );
        mClusterValues.clear();

        if ( mMask.IsEmpty() || !mGeometry || !scene.mMeshesVisible ) {
            return;
        }

        for ( const auto entity: mMask.mMeshes ) {
            const auto slot{ mGeometry->FindInstanceSlot( entity ) };
            const auto value{ slot == kGeometryInvalidIndex ? 0u : mMask.mGetValue( entity ) };

            if ( value == 0 ) {
                continue;
            }

            if ( mClustersEnabled && mGeometry->HasMaskClusters( slot ) ) {
                mMarks.resize( eastl::max<core::usize>( mMarks.size(), slot + 2 ), 0u );
                mMarks[slot + 1] = value;
                mClusterValues.push_back( value );
            }
            else {
                mInstances.push_back( { .mSlot = slot, .mValue = value } );
            }
        }

        mMarks[0] = core::as<core::u32>( mMarks.size() - 1 );
        eastl::sort( mClusterValues.begin(), mClusterValues.end() );
        mClusterValues.erase( eastl::unique( mClusterValues.begin(), mClusterValues.end() ), mClusterValues.end() );

        // Without depth the last draw wins: higher numbers cover lower ones.
        eastl::sort( mInstances.begin(), mInstances.end(), []( const Instance &first, const Instance &second ) {
            return first.mValue == second.mValue ? first.mSlot < second.mSlot : first.mValue < second.mValue;
        } );

        for ( core::u32 index{}; index < mInstances.size(); ++index ) {
            mDraws.push_back( mGeometry->GetInstanceDraw( mInstances[index].mSlot, index ) );
        }
    }

    auto ActorMaskPass::GatherQuads( TransferContext &context ) -> void {
        mQuads.clear();

        if ( mMask.IsEmpty() || !mWorld || !mCamera ) {
            return;
        }

        GatherActorQuads( *mWorld, *mCamera, mMask.mGetValue, [&context]( const rhi::TextureHandle &texture ) {
            return context.GetExternalSRV( texture );
        }, mQuads );
    }

    // What is outlined rarely changes, but in a large world the list is long.
    auto ActorMaskPass::UploadMarks( TransferContext &context ) -> void {
        const auto bytes{ mMarks.size() * sizeof( core::u32 ) };

        if ( context.EnsureBufferCapacity( mMarkBuffer, bytes ) || mMarks != mUploadedMarks ) {
            mUploads.Upload( mMarkBuffer, 0, mMarks.data(), bytes );
            mUploadedMarks = mMarks;
        }
    }

    auto ActorMaskPass::DrawClusters( RasterContext &context, const core::Blackboard &blackboard, const FGPipelineHandle pipeline, const bool hasDepth ) const -> void {
        if ( mClusterValues.empty() || !mClusters.IsActive() ) {
            return;
        }

        const auto &scene{ blackboard.Get<GeometrySceneInfo>() };

        // Matches ActorClusterParameters ( ActorClusters_Mesh.slang ).
        struct Parameters {
            core::u64 mScene{};
            core::u64 mClusters{};
            core::u64 mCamera{};
            core::u64 mMaterials{};
            core::u32 mSampler{};
            core::u32 mCapacity{};
            core::u64 mHead{};
            core::u64 mMarks{};
            core::u32 mOnlyValue{};
            core::u32 mPadding{};
        } parameters{
            .mScene = context.GetAddress( scene.mSceneBuffer ),
            .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
            .mMaterials = context.GetAddress( scene.mMaterialBuffer ),
            .mSampler = context.GetSampler( scene.mMaterialSampler ),
            .mCapacity = mClusters.GetCapacity(),
            .mMarks = context.GetAddress( mMarkBuffer ),
        };
        context.Bind( pipeline );

        const bool isInOrder{ !hasDepth && mClusterValues.size() > 1 && mClusterValues.size() <= kMostClusterValues };

        for ( core::usize pass{}; pass < ( isInOrder ? mClusterValues.size() : 1 ); ++pass ) {
            parameters.mOnlyValue = isInOrder ? mClusterValues[pass] : 0u;

            for ( const auto list: { VirtualList::eOpaque, VirtualList::eMask } ) {
                parameters.mClusters = mClusters.GetClusters( context, VirtualPhase::eFirst, 0, list );
                parameters.mHead = mClusters.GetHead( context, VirtualPhase::eFirst, 0, list );
                context.SetParameters( parameters );
                mClusters.Draw( context, VirtualPhase::eFirst, 0, list );
            }
        }
    }

    auto ActorMaskPass::DrawMeshes( RasterContext &context, const core::Blackboard &blackboard, const FGPipelineHandle pipeline ) const -> void {
        if ( mDraws.empty() ) {
            return;
        }

        const auto &scene{ blackboard.Get<GeometrySceneInfo>() };

        // Matches ActorMesh_Vert DrawParams.
        struct Parameters {
            core::u64 mScene{};
            core::u64 mInstances{};
            core::u64 mCamera{};
            core::u64 mMaterials{};
            core::u32 mSampler{};
        } parameters{
            .mScene = context.GetAddress( scene.mSceneBuffer ),
            .mInstances = context.GetAddress( mInstanceBuffer ),
            .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
            .mMaterials = context.GetAddress( scene.mMaterialBuffer ),
            .mSampler = context.GetSampler( scene.mMaterialSampler ),
        };
        context.Bind( pipeline );
        context.SetParameters( parameters );
        context.DrawIndexedIndirect( DrawIndexedIndirectState{}
            .SetIndexBuffer( scene.mIndexBuffer )
            .SetBuffer( mDrawBuffer )
            .SetDrawCount( core::as<core::u32>( mDraws.size() ) ) );
    }

    auto ActorMaskPass::DrawQuads( RasterContext &context, const core::Blackboard &blackboard, const FGPipelineHandle pipeline ) const -> void {
        if ( mQuads.empty() ) {
            return;
        }

        // Matches ActorQuad_Vert DrawParams.
        struct Parameters {
            core::u64 mQuads{};
            core::u32 mSampler{};
        } parameters{
            .mQuads = context.GetAddress( mQuadBuffer ),
            .mSampler = context.GetSampler( blackboard.Get<GeometrySceneInfo>().mMaterialSampler ),
        };
        context.Bind( pipeline );
        context.SetParameters( parameters );
        context.Draw( kQuadVertices, core::as<core::u32>( mQuads.size() ) );
    }

    auto ActorMaskPass::GetName( eastl::string_view name ) const -> eastl::string {
        return string::Format( "{}_{}", mName, name );
    }

    auto ActorMaskPass::GetPipeline( eastl::string_view name, const Description &description ) const -> FGPipelineDescription {
        const bool depth{ description.mDepth.mHandle != 0 };
        auto pipeline{ FGPipelineDescription{}
            .SetName( GetName( string::Format( "{}_{}", description.mName, name ) ) )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetBlendEnable( false )
            .SetDepthTest( depth )
            .SetDepthWrite( depth )
            .SetMultisampling( description.mSamples )
            .AddColorFormat( kActorMaskFormat ) };

        if ( depth ) {
            pipeline.SetDepthFormat( rhi::Format::eD32 );
        }

        return pipeline;
    }
}// namespace mikoto::renderer
