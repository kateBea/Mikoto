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

#include <ankerl/unordered_dense.h>

#include <EASTL/algorithm.h>
#include <EASTL/optional.h>

#include <glm/glm.hpp>
#include <glm/gtx/compatibility.hpp>

#include <Assets/Utility.hh>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Memory/Allocator.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/ForwardRenderer/Passes/MousePickingModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/PresentationModule.hh>

#include <Scene/Camera.hh>
#include <Scene/Components/CoreComponents.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;
    using namespace mikoto::renderer::rhi;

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

    auto MousePickingModule::SetScene( const scene::World *world ) -> void {
        mWorld = world;
        mMaskPass.SetScene( world );
    }

    auto MousePickingModule::SetCamera( const scene::Camera *camera ) -> void {
        mCamera = camera;
        mMaskPass.SetCamera( camera );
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
        if ( !IsDrawnThisFrame() || !mWorld ) {
            return;
        }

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

        graph.AddTask( FGTask::Raster( "DropHover_Render" )
            .Reads( graph.GetData<MousePickingModuleInfo>().mColorImage )
            .ColorAttachment( graph.GetData<PresentationPassData>().mColorImage )
            .Executes( [this, pipeline]( RasterContext &ctx, core::Blackboard &b ) {
                if ( mDropHover == 0 ) {
                    return;
                }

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

    auto MousePickingModule::SetDropHover( core::u32 id ) -> void {
        mDropHover = id;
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

        renderer::rhi::Format format{ renderer::rhi::Format::eR32_UINT };
        auto imageDesc{ FGTextureDescription{}
            .SetName( "ObjectSelection_Color" )
            .SetWidth( core::as<core::i32>( dimensions.first ) )
            .SetHeight( core::as<core::i32>( dimensions.second ) )
            .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
            .SetUsage( renderer::rhi::TextureUsageFlagsBits::RenderTarget |
                           renderer::rhi::TextureUsageFlagsBits::ShaderResource |
                           renderer::rhi::TextureUsageFlagsBits::CopySource )
            .SetFormat( format ) };
        info.mColorImage = graph.Create( imageDesc );

        // Selection includes translucent surfaces, which do not all write the
        // scene prepass. Resolve their nearest visible layer independently.
        info.mDepthImage = graph.Create( FGTextureDescription{}
            .SetName( "ObjectSelection_Depth" )
            .SetWidth( core::as<core::i32>( dimensions.first ) )
            .SetHeight( core::as<core::i32>( dimensions.second ) )
            .SetFormat( renderer::rhi::Format::eD32 )
            .SetUsage( renderer::rhi::TextureUsageFlagsBits::DepthTarget ) );

        const auto &formatInfo{ rhi::GetFormatInfo( format ) };
        auto bufferDesc{ FGBufferDescription{}
            .SetName( "ObjectSelection_ReadbackBuffer" )
            .SetUsage( renderer::rhi::BufferUsageFlagsBits::Structured |
                           renderer::rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( dimensions.first * dimensions.second * formatInfo.mBytesPerBlock )
            .SetHeapType( renderer::rhi::HeapType::eReadback ) };
        info.mReadBackBuffer = graph.Create( bufferDesc );

        core::usize totalBytes{ ( core::usize )( dimensions.first * dimensions.second * formatInfo.mBytesPerBlock ) };
        mData.resize( totalBytes / sizeof( core::u32 ) );

        auto pipelineBuilder{ FGPipelineDescription{}
            .SetName( "ObjectSelection_Pipeline" )
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
            .SetBlendEnable( false )
            .SetDepthWrite( true )
            .SetDepthTest( true )
            .SetCullMode( renderer::rhi::CullMode::eNone )
            .SetDepthFormat( renderer::rhi::Format::eD32 )
            .AddColorFormat( renderer::rhi::Format::eR32_UINT )
            .PushShader( "MousePick_Vert.slang", FGStageType::eVertex )
            .PushShader( "MousePick_Frag.slang", FGStageType::ePixel ) };
        info.mPipeline = graph.Create( pipelineBuilder );

        {
            const auto &cameraData{ graph.GetData<CameraModuleInfo>() };
            const auto &mousePickingData{ graph.GetData<MousePickingModuleInfo>() };
            const auto &scene{ graph.GetData<GeometrySceneInfo>() };

            auto task{ FGTask::Raster( "ObjectSelection_Render" ) };

            task.Reads( FGPipelineStage::eVertexShader, cameraData.mCameraData )
                .Reads( scene.mMaterialBuffer );

            // Vertex path only: the final stream keeps vertex lists for every class.
            UseGeometryDraws( task, scene, graph.GetData<GeometryViewInfo>(), GeometryStream::eFinal );

            task.DepthAttachment( mousePickingData.mDepthImage );

            task.ColorAttachment( mousePickingData.mColorImage );

            graph.AddTask( task.Executes( [this]( RasterContext &ctx, core::Blackboard &b ) {
                if ( !IsDrawnThisFrame() ) {
                    return;
                }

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
                    .SetRenderArea( renderer::rhi::Rect{ core::as<core::i32>( dimensions.first ), core::as<core::i32>( dimensions.second ) } )
                    .AddDepthTarget( mousePickingData.mDepthImage, renderer::rhi::LoadOp::eClear )
                    .AddRenderTarget( mousePickingData.mColorImage, renderer::rhi::Color{ 0.f }, renderer::rhi::LoadOp::eClear ) };
                ctx.BeginRender( graphicsState );

                ctx.SetViewport( renderer::rhi::ViewportState{}
                        .AddViewportAndScissorRect( renderer::rhi::Viewport( core::as<core::f32>( dimensions.first ), core::as<core::f32>( dimensions.second ) ) ) );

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
        }

        mMaskPass.Register( graph, [this]( ActorMask &mask ) {
            GatherActors( mask );
        } );
        mMaskPass.RegisterDraw( graph, { .mTarget = info.mColorImage, .mDepth = info.mDepthImage, .mClearTarget = false, .mClearDepth = false } );

        {
            const auto &mousePicking{ graph.GetData<MousePickingModuleInfo>() };

            graph.AddTask( FGTask::Transfer( "ObjectSelection_Readback" )
                .CopyDestination( mousePicking.mReadBackBuffer )
                .CopySource( mousePicking.mColorImage )
                .Executes( [this, &graph]( TransferContext &ctx, core::Blackboard &b ) {
                    if ( !mQueuedPick || mIsReadbackInFlight ) {
                        return;
                    }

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
                        [this, pixel, revision, generation]( core::Blackboard &blackboard, const FGResourceManager &manager ) {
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
    }
}// namespace mikoto::renderer
