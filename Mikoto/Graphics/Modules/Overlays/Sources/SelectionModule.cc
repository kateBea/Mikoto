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

#include <cmath>

#include <ankerl/unordered_dense.h>

#include <glm/glm.hpp>
#include <glm/gtx/compatibility.hpp>

#include <EASTL/algorithm.h>
#include <EASTL/optional.h>
#include <EASTL/sort.h>

#include <Assets/Utility.hh>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>
#include <Core/Types.hh>

#include <FrameGraph/CommandContext.hh>
#include <FrameGraph/FrameGraph.hh>

#include <Graphics/Core/WorldRenderState.hh>
#include <Graphics/Forward/ViewFrame.hh>
#include <Graphics/Modules/Geometry/GeometryModule.hh>
#include <Graphics/Modules/Geometry/PrepassModule.hh>
#include <Graphics/Modules/Overlays/SelectionModule.hh>
#include <Graphics/Modules/PostProcessing/CameraModule.hh>
#include <Graphics/Modules/PostProcessing/PresentationModule.hh>

#include <Memory/Allocator.hh>

#include <Rhi/Utility.hh>

#include <Scene/Camera.hh>
#include <Scene/Components/CoreComponents.hh>
#include <Scene/World.hh>

namespace mikoto::graphics {

    using namespace mikoto::core;
    using namespace mikoto::rhi;

    // =================================================
    // Masks of actors
    // =================================================

    static constexpr core::usize kInitialItems{ 16 };
    static constexpr core::u32 kQuadVertices{ 6 };

    // Without depth, clusters are drawn value by value, so that higher ones cover lower ones. More than these aren't
    // worth it: then all are drawn at once.
    static constexpr core::usize kMostClusterValues{ 16 };

    ActorMaskPass::ActorMaskPass( eastl::string_view name, rhi::RenderResolution resolution )
        : mName{ name }, mResolution{ resolution } {
    }

    auto ActorMaskPass::Prepare( const ViewFrame &frame ) -> void {
        mWorld = frame.mWorld;
        mCamera = frame.mCamera;
        mClusters.SetWorld( mWorld ? MKT_ADDRESSOF( mWorld->GetRenderState()->GetGeometry() ) : nullptr );
    }

    auto ActorMaskPass::SetClustersEnabled( const bool enabled ) -> void {
        mClustersEnabled = enabled;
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

    // =================================================
    // What is under the pointer
    // =================================================

    auto MousePickingModule::MapPickingPixel( const ReadPixelViewportInfo &viewport,
        core::u32 width, core::u32 height ) -> eastl::optional<PickingPixel> {
        MKT_BEGIN_PROFILER();

        const float x = viewport.mX - viewport.mViewportX;
        const float y = viewport.mY - viewport.mViewportY;

        if ( width == 0 || height == 0 ||
             viewport.mViewportWidth <= 0 || viewport.mViewportHeight <= 0 || x < 0 || y < 0 ||
             x >= viewport.mViewportWidth || y >= viewport.mViewportHeight ) {
            return eastl::nullopt;
        }

        // The displayed image uses top-left UV coordinates, matching the selection attachment.
        return PickingPixel{ glm::min( width - 1, core::as<core::u32>( x / viewport.mViewportWidth * width ) ),
            glm::min( height - 1, core::as<core::u32>( y / viewport.mViewportHeight * height ) ) };
    }

    MousePickingModule::MousePickingModule( rhi::RenderResolution resolution )
        : mResolution{ resolution }, mMaskPass{ "ObjectSelection_Actors", resolution } {
    }

    auto MousePickingModule::Prepare( const ViewFrame &frame ) -> void {
        if ( mWorld != frame.mWorld ) {
            Invalidate();
        }

        mWorld = frame.mWorld;
        mCamera = frame.mCamera;
        mDropHover = frame.mSettings.mView.mHoverHighlight;
        mMaskPass.Prepare( frame );
    }

    auto MousePickingModule::SetGeometryManager( GeometryModule &geometry ) -> void {
        mGeometry = &geometry;
        mMaskPass.SetGeometryManager( geometry );
    }

    auto MousePickingModule::GetMaskPass() -> ActorMaskPass & {
        return mMaskPass;
    }

    auto MousePickingModule::ReadPixel( core::u32 x, core::u32 y ) const -> core::u32 {
        MKT_BEGIN_PROFILER();

        if ( !mIsReadbackDone || mData.empty() ) {
            return 0;
        }

        // Assumes full width and height viewport
        // ReadPixel(x=2, y=1)
        // Array: [1 1 5 5 1 3 [3] 5 7 7 3 9]
        //                      ^
        // +----+----+----+----+
        // |  1 |  1 |  5 |  5 |
        // +----+----+----+----+
        // |  1 |  3 | [3]|  5 |
        // +----+----+----+----+
        // |  7 |  7 |  3 |  9 |
        // +----+----+----+----+
        auto dimensions{ InferDimensions( mResolution ) };

        if ( x >= dimensions.first || y >= dimensions.second ) {
            return 0;
        }

        core::u32 width{ core::as<core::u32>( dimensions.first ) };
        return mData[y * width + x];
    }

    auto MousePickingModule::ReadPixel( const ReadPixelViewportInfo &viewport ) const -> core::u32 {
        MKT_BEGIN_PROFILER();
        const auto dimensions{ InferDimensions( mResolution ) };
        const auto pixel{ MapPickingPixel( viewport, core::as<core::u32>( dimensions.first ), core::as<core::u32>( dimensions.second ) ) };

        return pixel ? ReadPixel( pixel->mX, pixel->mY ) : 0;
    }

    auto MousePickingModule::RequestPixel( const ReadPixelViewportInfo &viewport, eastl::span<const core::u64> behind ) -> bool {
        MKT_BEGIN_PROFILER();
        const auto dimensions{ InferDimensions( mResolution ) };
        const auto pixel{ MapPickingPixel( viewport, core::as<core::u32>( dimensions.first ), core::as<core::u32>( dimensions.second ) ) };

        if ( !pixel ) {
            return false;
        }

        BumpRevision();
        mQueuedPick = pixel;
        mBehind.clear();
        mBehind.insert( behind.begin(), behind.end() );
        mPickResult.reset();
        return true;
    }

    // The ID image is read by the readback, which copies it on the frame a pick is queued, and by
    // the drop hover. Redrawing the whole scene on every other frame cost as much as the main
    // depth prepass. The pick condition matches the readback's, so a copy never reads an image
    // that was not drawn this frame.
    auto MousePickingModule::IsDrawnThisFrame() const -> bool {
        return ( mQueuedPick && !mIsReadbackInFlight ) || mDropHover != 0;
    }

    // Everything but the meshes, which have their own draw. Looking behind actors is for one
    // pixel: the meshes that may cover it are drawn here instead, without those actors.
    auto MousePickingModule::GatherActors( ActorMask &mask ) -> void {
        mask.mGetValue = [this]( entt::entity entity ) -> core::u32 {
            const auto *tag{ mWorld->GetRegistry().try_get<scene::TagComponent>( entity ) };
            return tag && tag->IsPickable() && !mBehind.contains( tag->GetGuid() ) ? tag->GetGuid() : 0u;
        };

        if ( mBehind.empty() || !mQueuedPick || !mCamera || !mGeometry ) {
            return;
        }

        // The ray through the pixel's centre, from the near plane.
        const auto [width, height]{ InferDimensions( mResolution ) };
        const core::float2 uv{ ( core::float2{ mQueuedPick->mX, mQueuedPick->mY } + 0.5f ) / core::float2{ width, height } };
        const auto inverse{ glm::inverse( mCamera->GetViewProjection() ) };
        const auto unproject{ [&]( core::f32 depth ) {
            const auto point{ inverse * core::float4{ uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f, depth, 1.0f } };
            return core::float3{ point } / point.w;
        } };
        const auto origin{ unproject( 0.0f ) };
        mGeometry->FindInstancesOnRay( origin, unproject( 1.0f ) - origin, mask.mMeshes );
    }

    auto MousePickingModule::RegisterDropHover( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "DropHover_Pipeline" )
            .SetPipelineType( PipelineType::eGraphics )
            .SetTopology( PrimitiveTopology::eTriangleList )
            .SetCullMode( CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( true )
            .AddColorFormat( Format::eBGRA8_UNORM )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "DropHover_Frag.slang", FGStageType::ePixel ) ) };

        graph.AddTask( FGTask::Raster( "DropHover_Render", kPassGroup )
            .Reads( graph.GetData<MousePickingModuleInfo>().mColorImage )
            .ColorAttachment( graph.GetData<PresentationPassData>().mColorImage )
            .RunsWhen( [this] { return mDropHover != 0; } )
            .Executes( [this, pipeline]( RasterContext &ctx, core::Blackboard &b ) {
                // Matches DropHover_Frag DrawParams.
                struct DrawParams {
                    core::u32 mIDs{};
                    core::u32 mHover{};
                } params{
                    .mIDs = ctx.GetSRV( b.Get<MousePickingModuleInfo>().mColorImage ),
                    .mHover = mDropHover,
                };
                const auto [width, height]{ InferDimensions( mResolution ) };
                ctx.SetParameters( params );
                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( Rect{ core::as<core::i32>( width ), core::as<core::i32>( height ) } )
                    .AddRenderTarget( b.Get<PresentationPassData>().mColorImage, Color{}, LoadOp::eLoad ) );
                ctx.SetViewport( ViewportState{}.AddViewportAndScissorRect(
                    Viewport( core::as<core::f32>( width ), core::as<core::f32>( height ) ) ) );
                ctx.Bind( pipeline );
                ctx.Draw( 3 );
                ctx.EndRender();
            } ) );
    }

    auto MousePickingModule::GetPickResult() -> eastl::optional<core::u32> {
        MKT_BEGIN_PROFILER();

        auto result = mPickResult;
        mPickResult.reset();

        return result;
    }

    auto MousePickingModule::ReadRectangle( const ReadPixelViewportInfo &first, const ReadPixelViewportInfo &last ) const -> eastl::vector<u32> {
        MKT_BEGIN_PROFILER();

        const auto [width, height]{ InferDimensions( mResolution ) };
        const auto a{ MapPickingPixel( first, as<u32>( width ), as<u32>( height ) ) };
        const auto b{ MapPickingPixel( last, as<u32>( width ), as<u32>( height ) ) };
        eastl::vector<u32> ids{};

        if ( !a || !b || !mIsReadbackDone || mData.empty() ) {
            return ids;
        }

        // The ID attachment's depth test leaves only the nearest surface at each pixel.
        // https://webgl2fundamentals.org/webgl/lessons/webgl-picking.html
        const u32 stride{ as<u32>( width ) };
        const u32 left{ glm::min( a->mX, b->mX ) };
        const u32 right{ glm::max( a->mX, b->mX ) };
        const u32 top{ glm::min( a->mY, b->mY ) };
        const u32 bottom{ glm::max( a->mY, b->mY ) };
        ankerl::unordered_dense::set<u32> seen{};

        // Scan the completed snapshot directly instead of profiling a point query per pixel.
        for ( u32 y{ top }; y <= bottom; ++y ) {
            const auto *row{ mData.data() + static_cast<usize>( y ) * stride };

            for ( u32 x{ left }; x <= right; ++x ) {
                const auto id{ row[x] };

                if ( id && seen.insert( id ).second ) {
                    ids.push_back( id );
                }
            }
        }

        eastl::sort( ids.begin(), ids.end() );
        return ids;
    }

    auto MousePickingModule::Invalidate() -> void {
        MKT_BEGIN_PROFILER();
        CancelPendingPick();
        mIsReadbackDone = false;
    }

    auto MousePickingModule::CancelPendingPick() -> void {
        MKT_BEGIN_PROFILER();

        BumpRevision();
        mQueuedPick.reset();
        mPickResult.reset();

        // An outstanding GPU copy must finish before this staging buffer is reused.
    }

    auto MousePickingModule::RegisterSelectionBuffer( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        // A rebuilt graph owns a new staging buffer. Its requests must not wait
        // for a callback belonging to the graph that has just been retired.
        Invalidate();
        ++mReadbackGeneration;
        mIsReadbackInFlight = false;

        auto &info{ graph.GetOrCreate<MousePickingModuleInfo>() };
        auto dimensions{ InferDimensions( mResolution ) };

        rhi::Format format{ rhi::Format::eR32_UINT };
        auto imageDesc{ FGTextureDescription{}
            .SetName( "ObjectSelection_Color" )
            .SetWidth( core::as<core::i32>( dimensions.first ) )
            .SetHeight( core::as<core::i32>( dimensions.second ) )
            .SetDimensions( rhi::TextureDimension::eTexture2D )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget |
                           rhi::TextureUsageFlagsBits::ShaderResource |
                           rhi::TextureUsageFlagsBits::CopySource )
            .SetFormat( format ) };
        info.mColorImage = graph.Create( imageDesc );

        // Selection includes translucent surfaces, which do not all write the
        // scene prepass. Resolve their nearest visible layer independently.
        info.mDepthImage = graph.Create( FGTextureDescription{}
            .SetName( "ObjectSelection_Depth" )
            .SetWidth( core::as<core::i32>( dimensions.first ) )
            .SetHeight( core::as<core::i32>( dimensions.second ) )
            .SetFormat( rhi::Format::eD32 )
            .SetUsage( rhi::TextureUsageFlagsBits::DepthTarget ) );

        const auto &formatInfo{ rhi::GetFormatInfo( format ) };
        auto bufferDesc{ FGBufferDescription{}
            .SetName( "ObjectSelection_ReadbackBuffer" )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured |
                           rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( dimensions.first * dimensions.second * formatInfo.mBytesPerBlock )
            .SetHeapType( rhi::HeapType::eReadback ) };
        info.mReadBackBuffer = graph.Create( bufferDesc );

        core::usize totalBytes{ ( core::usize )( dimensions.first * dimensions.second * formatInfo.mBytesPerBlock ) };
        mData.resize( totalBytes / sizeof( core::u32 ) );

        auto pipelineBuilder{ FGPipelineDescription{}
            .SetName( "ObjectSelection_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetBlendEnable( false )
            .SetDepthWrite( true )
            .SetDepthTest( true )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthFormat( rhi::Format::eD32 )
            .AddColorFormat( rhi::Format::eR32_UINT )
            .PushShader( "MousePick_Vert.slang", FGStageType::eVertex )
            .PushShader( "MousePick_Frag.slang", FGStageType::ePixel ) };
        info.mPipeline = graph.Create( pipelineBuilder );

        const auto &cameraData{ graph.GetData<CameraModuleInfo>() };
        const auto &scene{ graph.GetData<GeometrySceneInfo>() };

        auto task{ FGTask::Raster( "ObjectSelection_Render", kPassGroup ) };

        task.Reads( FGPipelineStage::eVertexShader, cameraData.mCameraData )
            .Reads( scene.mMaterialBuffer );

        // Vertex path only: the final stream keeps vertex lists for every class.
        UseGeometryDraws( task, scene, graph.GetData<GeometryViewInfo>(), GeometryStream::eFinal );

        task.DepthAttachment( info.mDepthImage );

        task.ColorAttachment( info.mColorImage );

        graph.AddTask( task.RunsWhen( [this] { return IsDrawnThisFrame(); } )
            .Executes( [this]( RasterContext &ctx, core::Blackboard &b ) {
            const auto &mousePickingData{ b.Get<MousePickingModuleInfo>() };
            const auto &cameraPassData{ b.Get<CameraModuleInfo>() };
            const auto &scene{ b.Get<GeometrySceneInfo>() };
            const auto &view{ b.Get<GeometryViewInfo>() };

            // Matches MousePick_Vert DrawParams.
            struct DrawParams {
                SPointer mScene{};
                SPointer mInstances{};

                SPointer mCameraBuffer{};
                SPointer mMaterialsBuffer{};
                core::u32 mBasicSamplerID{};
            } params{
                .mCameraBuffer = ctx.GetAddress( cameraPassData.mCameraData ),
                .mMaterialsBuffer = ctx.GetAddress( scene.mMaterialBuffer ),
                .mBasicSamplerID = ctx.GetSampler( scene.mMaterialSampler )
            };

            const auto dimensions{ InferDimensions( mResolution ) };

            const auto graphicsState{ RenderBeginDescription{}
                .SetRenderArea( rhi::Rect{ core::as<core::i32>( dimensions.first ), core::as<core::i32>( dimensions.second ) } )
                .AddDepthTarget( mousePickingData.mDepthImage, rhi::LoadOp::eClear )
                .AddRenderTarget( mousePickingData.mColorImage, rhi::Color{ 0.f }, rhi::LoadOp::eClear ) };
            ctx.BeginRender( graphicsState );

            ctx.SetViewport( rhi::ViewportState{}
                    .AddViewportAndScissorRect( rhi::Viewport( core::as<core::f32>( dimensions.first ), core::as<core::f32>( dimensions.second ) ) ) );

            const auto addresses{ GetGeometryAddresses( ctx, scene, view, GeometryStream::eFinal ) };

            // Looking behind actors, GatherActors draws the meshes.
            for ( const auto geometryClass: { GeometryClass::eOpaque, GeometryClass::eMask, GeometryClass::eBlend } ) {
                if ( !mBehind.empty() ) {
                    break;
                }

                RecordGeometryClass( ctx, scene, view, addresses, GeometryStream::eFinal, geometryClass,
                    GeometryPipelines{ .mVertex = mousePickingData.mPipeline }, params );
            }

            ctx.EndRender();
        } ) );

        mMaskPass.Register( graph, [this] { return IsDrawnThisFrame() && mWorld; }, [this]( ActorMask &mask ) {
            GatherActors( mask );
        } );
        mMaskPass.RegisterDraw( graph, { .mTarget = info.mColorImage, .mDepth = info.mDepthImage, .mClearTarget = false, .mClearDepth = false } );

        graph.AddTask( FGTask::Transfer( "ObjectSelection_Readback", kPassGroup )
            .CopyDestination( info.mReadBackBuffer )
            .CopySource( info.mColorImage )
            .RunsWhen( [this] { return mQueuedPick && !mIsReadbackInFlight; } )
            .Executes( [this, &graph]( TransferContext &ctx, core::Blackboard &b ) {
                const auto pixel{ *mQueuedPick };
                const auto revision{ GetRevision() };
                const auto generation{ mReadbackGeneration };
                const auto &data{ b.Get<MousePickingModuleInfo>() };

                mQueuedPick.reset();
                mBehind.clear();
                mIsReadbackInFlight = true;

                ctx.CopyTextureToBuffer( data.mColorImage, data.mReadBackBuffer );

                // Register only after recording a copy. This is an asynchronous operation
                // we do not know when the above copy will be done for us to memcpy back.
                graph.RegisterReadback(
                    [this, pixel, revision, generation]( core::Blackboard &blackboard, const FGResources &manager ) {
                        // An old completion must never publish into, or release,
                        // a newer graph's selection buffer.
                        if ( generation != mReadbackGeneration ) {
                            return;
                        }

                        const auto &data{ blackboard.Get<MousePickingModuleInfo>() };

                        if ( const void *address{ manager.GetBufferMappedAddress( data.mReadBackBuffer ) } ) {
                            if ( IsRevision( revision ) ) {
                                std::memcpy( mData.data(), address, mData.size() * MKT_SIZEOF( core::u32 ) );

                                mIsReadbackDone = true;
                                mPickResult = ReadPixel( pixel.mX, pixel.mY );
                            }
                        }

                        mIsReadbackInFlight = false;
                    } );
            } ) );
    }

    // =================================================
    // Outlines
    // =================================================

    // Coverage, group, style and distance as floats, exact for every integer up to 2048.
    static constexpr rhi::Format kSilhouetteFormat{ rhi::Format::eRGBA16_FLOAT };
    static constexpr rhi::Format kSeedFormat{ rhi::Format::eRG16_SNORM };
    static constexpr core::usize kInitialStyles{ 16 };
    static constexpr core::u32 kGroupShift{ 16 };
    static constexpr core::cstr kFullscreenVertexShader{ "FullQuad_Vert.slang" };

    // The largest jump a width needs: only distances within the width and the one-pixel
    // antialiased fringe matter.
    static auto GetFirstJump( core::f32 width ) -> core::u32 {
        const auto extent{ core::as<core::u32>( std::ceil( width + 1.0f ) ) };
        core::u32 power{ 1 };

        while ( power < extent ) {
            power *= 2;
        }

        return eastl::max( 1u, power / 2 );
    }

    OutlineModule::OutlineModule( eastl::string_view name, rhi::RenderResolution resolution )
        : mName{ name }, mResolution{ resolution }, mMaskPass{ GetName( "Mask" ), resolution } {
    }

    auto OutlineModule::Prepare( const ViewFrame &frame ) -> void {
        mMaskPass.Prepare( frame );
    }

    auto OutlineModule::Configure( const RenderGraphKey &key ) -> void {
        mMaskPass.SetClustersEnabled( key.mMaskClusters );
    }

    auto OutlineModule::RegisterMasks( FrameGraph &graph, rhi::Multisampling samples ) -> void {
        MKT_BEGIN_PROFILER();
        RegisterStyles( graph );
        RegisterMask( graph, samples );
        RegisterVisibleActors( graph );
        RegisterResolve( graph, samples );
        RegisterSeeds( graph );
        RegisterJumpFlood( graph );
    }

    auto OutlineModule::RegisterOverlay( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();
        const auto pipeline{ CreatePipeline( graph, "OverlayPipeline", "OutlineOverlay_Frag.slang", rhi::Format::eBGRA8_UNORM, true ) };

        graph.AddTask( FGTask::Raster( GetName( "Overlay" ), kPassGroup )
            .Reads( mStyleBuffer )
            .Reads( mSilhouette )
            .Reads( mSeeds[0] )
            .Reads( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget )
            .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .ColorAttachment( graph.GetData<PresentationPassData>().mColorImage )
            .RunsWhen( [this] { return !mSet.IsEmpty(); } )
            .Executes( [this, pipeline]( RasterContext &context, core::Blackboard &blackboard ) {
                // Matches OutlineOverlay_Frag DrawParams.
                struct Parameters {
                    core::u64 mStyles{};
                    core::u64 mCamera{};
                    core::u32 mSeeds{};
                    core::u32 mSilhouette{};
                    core::u32 mSceneDepth{};
                    core::u32 mPadding{};
                } parameters{
                    .mStyles = context.GetAddress( mStyleBuffer ),
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mSeeds = context.GetSRV( mSeeds[0] ),
                    .mSilhouette = context.GetSRV( mSilhouette ),
                    .mSceneDepth = context.GetSRV( blackboard.Get<PrepassModuleInfo>().mPrepassDepthTarget ),
                };
                context.SetParameters( parameters );
                BeginRender( context, blackboard.Get<PresentationPassData>().mColorImage, pipeline, rhi::Color{}, rhi::LoadOp::eLoad );
                context.Draw( 3 );
                context.EndRender();
            } ) );
    }

    auto OutlineModule::GetSet() -> OutlineSet & {
        return mSet;
    }

    auto OutlineModule::GetMaskPass() -> ActorMaskPass & {
        return mMaskPass;
    }

    // Two passes: growing the buffer replaces it, so the copy is recorded after.
    auto OutlineModule::RegisterStyles( FrameGraph &graph ) -> void {
        mStyleBuffer = graph.Create( FGBufferDescription{}
            .SetName( GetName( "Styles" ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopySource | rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( kInitialStyles * sizeof( OutlineStyle ) ) );

        graph.AddTask( FGTask::Transfer( GetName( "PrepareStyles" ), kPassGroup )
            .CopyDestination( mStyleBuffer )
            .RunsWhen( [this] { return !mSet.IsEmpty(); } )
            .Executes( [this]( TransferContext &context ) {
                const auto &styles{ mSet.GetStyles() };
                mUploads.Clear();

                const auto bytes{ styles.size() * sizeof( OutlineStyle ) };
                context.EnsureBufferCapacity( mStyleBuffer, bytes );
                mUploads.Upload( mStyleBuffer, 0, styles.data(), bytes );
            } ) );
        graph.AddTask( FGTask::Transfer( GetName( "UploadStyles" ), kPassGroup )
            .CopyDestination( mStyleBuffer )
            .RunsWhen( [this] { return !mSet.IsEmpty(); } )
            .Executes( [this]( TransferContext &context ) {
                mUploads.Submit( context );
            } ) );
    }

    // Every outlined actor without depth, so outlines show through what stands in front. Its
    // number is its group and style; matches UnpackOutlineActor in base/Outline_Helpers.slang.
    auto OutlineModule::RegisterMask( FrameGraph &graph, rhi::Multisampling samples ) -> void {
        mMask = CreateTarget( graph, "Mask", kActorMaskFormat, samples );
        mMaskPass.Register( graph, [this] { return !mSet.IsEmpty(); }, [this]( ActorMask &mask ) {
            mask.mGetValue = [this]( entt::entity entity ) -> core::u32 {
                const auto *item{ mSet.Find( entity ) };
                return item ? item->mGroup << kGroupShift | item->mStyle : 0u;
            };

            for ( const auto &[entity, item]: mSet.GetItems() ) {
                mask.mMeshes.push_back( entity );
            }
        } );
        mMaskPass.RegisterDraw( graph, { .mTarget = mMask, .mSamples = samples } );
    }

    // The scene's depth, moved back a little so nothing hides itself and a sole sunk into the
    // floor still counts, then the outlined actors over it: what is left of them is visible, and
    // the depth where it is becomes their own. One sample a pixel, as the prepass has.
    auto OutlineModule::RegisterVisibleActors( FrameGraph &graph ) -> void {
        const auto [width, height]{ rhi::InferDimensions( mResolution ) };
        const auto sceneDepth{ graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget };
        const auto cameraData{ graph.GetData<CameraModuleInfo>().mCameraData };

        mVisibleActors = CreateTarget( graph, "VisibleActors", kActorMaskFormat );
        mVisibleDepth = graph.CreateTransient( FGTextureDescription{}
            .SetName( GetName( "VisibleDepth" ) )
            .SetWidth( core::as<core::u32>( width ) )
            .SetHeight( core::as<core::u32>( height ) )
            .SetFormat( rhi::Format::eD32 )
            .SetUsage( rhi::TextureUsageFlagsBits::DepthTarget | rhi::TextureUsageFlagsBits::ShaderResource ) );

        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( GetName( "OccludersPipeline" ) )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( true )
            .SetDepthFormat( rhi::Format::eD32 )
            .PushShader( kFullscreenVertexShader, FGStageType::eVertex )
            .PushShader( "OutlineOccluders_Frag.slang", FGStageType::ePixel ) ) };

        graph.AddTask( FGTask::Raster( GetName( "Occluders" ), kPassGroup )
            .Reads( sceneDepth )
            .Reads( cameraData )
            .DepthAttachment( mVisibleDepth )
            .RunsWhen( [this] { return NeedsVisibleActors(); } )
            .Executes( [this, pipeline, sceneDepth, cameraData]( RasterContext &context ) {
                // Matches OutlineOccluders_Frag DrawParams.
                struct Parameters {
                    core::u64 mCamera{};
                    core::u32 mSceneDepth{};
                    core::u32 mPadding{};
                } parameters{
                    .mCamera = context.GetAddress( cameraData ),
                    .mSceneDepth = context.GetSRV( sceneDepth ),
                };
                const auto [width, height]{ rhi::InferDimensions( mResolution ) };
                context.SetParameters( parameters );
                context.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ core::as<core::i32>( width ), core::as<core::i32>( height ) } )
                    .AddDepthTarget( mVisibleDepth ) );
                context.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect(
                    rhi::Viewport( core::as<core::f32>( width ), core::as<core::f32>( height ) ) ) );
                context.Bind( pipeline );
                context.Draw( 3 );
                context.EndRender();
            } ) );

        mMaskPass.RegisterDraw( graph, {
            .mName = "DrawVisible",
            .mTarget = mVisibleActors,
            .mDepth = mVisibleDepth,
            .mClearDepth = false,
            .mIsNeeded = [this] { return NeedsVisibleActors(); },
        } );
    }

    auto OutlineModule::RegisterResolve( FrameGraph &graph, rhi::Multisampling samples ) -> void {
        mSilhouette = CreateTarget( graph, "Silhouette", kSilhouetteFormat );
        const auto pipeline{ CreatePipeline( graph, "ResolvePipeline",
            samples == rhi::Multisampling::eMsaaX1 ? "OutlineResolve_Frag.slang" : "OutlineResolveMSAA_Frag.slang", kSilhouetteFormat ) };

        graph.AddTask( FGTask::Raster( GetName( "Resolve" ), kPassGroup )
            .Reads( mMask )
            .Reads( mVisibleActors )
            .Reads( mVisibleDepth )
            .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .ColorAttachment( mSilhouette )
            .RunsWhen( [this] { return !mSet.IsEmpty(); } )
            .Executes( [this, pipeline]( RasterContext &context, core::Blackboard &blackboard ) {
                // Matches base/OutlineResolve_Helpers.slang DrawParams.
                struct Parameters {
                    core::u64 mCamera{};
                    core::u32 mMask{};
                    core::u32 mVisibleActors{};
                    core::u32 mVisibleDepth{};
                    core::u32 mHasVisibleActors{};
                } parameters{
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mMask = context.GetSRV( mMask ),
                    .mVisibleActors = context.GetSRV( mVisibleActors ),
                    .mVisibleDepth = context.GetSRV( mVisibleDepth ),
                    .mHasVisibleActors = NeedsVisibleActors() ? 1u : 0u,
                };
                context.SetParameters( parameters );
                BeginRender( context, mSilhouette, pipeline, rhi::kColorTransparent );
                context.Draw( 3 );
                context.EndRender();
            } ) );
    }

    auto OutlineModule::RegisterSeeds( FrameGraph &graph ) -> void {
        mSeeds[0] = CreateTarget( graph, "Seeds0", kSeedFormat );
        const auto pipeline{ CreatePipeline( graph, "SeedPipeline", "OutlineSeed_Frag.slang", kSeedFormat ) };

        graph.AddTask( FGTask::Raster( GetName( "Seeds" ), kPassGroup )
            .Reads( mSilhouette )
            .ColorAttachment( mSeeds[0] )
            .RunsWhen( [this] { return !mSet.IsEmpty(); } )
            .Executes( [this, pipeline]( RasterContext &context ) {
                // Matches OutlineSeed_Frag DrawParams.
                struct Parameters {
                    core::u32 mSilhouette{};
                } parameters{
                    .mSilhouette = context.GetSRV( mSilhouette ),
                };
                context.SetParameters( parameters );
                BeginRender( context, mSeeds[0], pipeline, rhi::Color{ -1.0f } );
                context.Draw( 3 );
                context.EndRender();
            } ) );
    }

    // The passes of every width exist; those above the widest outline's first jump do not run.
    // Each step runs along X and then Y, so the result always ends in seed target 0.
    auto OutlineModule::RegisterJumpFlood( FrameGraph &graph ) -> void {
        mSeeds[1] = CreateTarget( graph, "Seeds1", kSeedFormat );
        const auto pipeline{ CreatePipeline( graph, "JumpPipeline", "OutlineJumpFlood_Frag.slang", kSeedFormat ) };

        for ( auto step{ GetFirstJump( kMaxOutlineWidth ) }; step > 0; step /= 2 ) {
            for ( core::u32 axis{}; axis < 2; ++axis ) {
                const auto input{ mSeeds[axis] };
                const auto output{ mSeeds[1 - axis] };

                graph.AddTask( FGTask::Raster( GetName( string::Format( "Jump{}{}", step, axis == 0 ? "X" : "Y" ) ), kPassGroup )
                    .Reads( input )
                    .ColorAttachment( output )
                    .RunsWhen( [this, step] { return !mSet.IsEmpty() && step <= GetFirstJump( mSet.GetMaxWidth() ); } )
                    .Executes( [this, pipeline, input, output, step, axis]( RasterContext &context ) {
                        // Matches OutlineJumpFlood_Frag DrawParams.
                        struct Parameters {
                            core::u32 mSeeds{};
                            core::u32 mStep{};
                            core::u32 mAxis{};
                            core::u32 mPadding{};
                        } parameters{
                            .mSeeds = context.GetSRV( input ),
                            .mStep = step,
                            .mAxis = axis,
                        };
                        context.SetParameters( parameters );
                        BeginRender( context, output, pipeline, rhi::Color{ -1.0f } );
                        context.Draw( 3 );
                        context.EndRender();
                    } ) );
            }
        }
    }

    auto OutlineModule::BeginRender( RasterContext &context, FGTextureHandle target, FGPipelineHandle pipeline,
        rhi::Color clear, rhi::LoadOp load ) const -> void {
        const auto [width, height]{ rhi::InferDimensions( mResolution ) };
        context.BeginRender( RenderBeginDescription{}
            .SetRenderArea( rhi::Rect{ core::as<core::i32>( width ), core::as<core::i32>( height ) } )
            .AddRenderTarget( target, clear, load ) );
        context.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect(
            rhi::Viewport( core::as<core::f32>( width ), core::as<core::f32>( height ) ) ) );
        context.Bind( pipeline );
    }

    auto OutlineModule::NeedsVisibleActors() const -> bool {
        return !mSet.IsEmpty() && mSet.DependsOnVisibility();
    }

    // Everything lives between the mask and the overlay, so single-sample targets share memory.
    auto OutlineModule::CreateTarget( FrameGraph &graph, eastl::string_view name, rhi::Format format, rhi::Multisampling samples ) const -> FGTextureHandle {
        const auto [width, height]{ rhi::InferDimensions( mResolution ) };
        const auto description{ FGTextureDescription{}
            .SetName( GetName( name ) )
            .SetWidth( core::as<core::u32>( width ) )
            .SetHeight( core::as<core::u32>( height ) )
            .SetFormat( format )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource )
            .SetMultisampling( samples ) };
        return graph.Create( description, samples != rhi::Multisampling::eMsaaX1 );
    }

    auto OutlineModule::CreatePipeline( FrameGraph &graph, eastl::string_view name, core::cstr fragment,
        rhi::Format format, bool blend ) const -> FGPipelineHandle {
        return graph.Create( FGPipelineDescription{}
            .SetName( GetName( name ) )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( blend )
            .AddColorFormat( format )
            .PushShader( kFullscreenVertexShader, FGStageType::eVertex )
            .PushShader( fragment, FGStageType::ePixel ) );
    }

    auto OutlineModule::GetName( eastl::string_view name ) const -> eastl::string {
        return string::Format( "{}_{}", mName, name );
    }

}// namespace mikoto::graphics
