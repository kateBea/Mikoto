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
#include <EASTL/algorithm.h>

#include <ankerl/unordered_dense.h>

#include <Logging/Logger.hh>

#include <Text/Utility.hh>
#include <Text/TextLayout.hh>

#include <Renderer/ForwardRenderer/Passes/GuiModule.hh>
#include <Renderer/Core/ActorQuads.hh>
#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/PresentationModule.hh>

#include <Scene/World.hh>
#include <Scene/Component.hh>
#include <Scene/Components/SpriteComponents.hh>

namespace mikoto::renderer {

    using namespace core;
    using namespace rhi;
    using namespace scene;

    GuiModule::GuiModule( renderer::rhi::RenderResolution resolution )
        : mResolution{ resolution } {
    }

    auto GuiModule::SetScene( const scene::World* scene ) -> void {
        mScene = scene;
    }

    auto GuiModule::SetCamera( const scene::Camera* camera ) -> void {
        mCamera = camera;
    }

    auto GuiModule::RegisterUploadPass( FrameGraph& graph ) -> void {
        mStream.CreateBuffers( graph, "Canvas" );

        // One ordered stream, built before either canvas pipeline draws from it.
        auto upload{ FGTask::Transfer( "Canvas_Upload", kPassGroup ) };
        mStream.DeclareUpload( upload );
        graph.AddTask( upload.Executes( [this]( TransferContext& ctx, core::Blackboard& ) {
            Upload( ctx );
        } ) );
    }

    auto GuiModule::RegisterRenderPass( FrameGraph& graph ) -> void {
        mSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Canvas_Sampler" )
            .SetFilter( renderer::rhi::SamplerFilter::eLinear )
            .SetWrap( renderer::rhi::SamplerWrapMode::eClampToEdge ) );

        const auto worldPipeline{ graph.Create( CanvasStream::DescribePipeline( "Canvas_World", renderer::rhi::Format::eBGRA8_UNORM )
            .SetDepthTest( true )
            .SetDepthFormat( renderer::rhi::Format::eD32 ) ) };
        const auto overlayPipeline{ graph.Create( CanvasStream::DescribePipeline( "Canvas_Overlay", renderer::rhi::Format::eBGRA8_UNORM )
            .SetDepthFormat( renderer::rhi::Format::eD32 ) ) };

        // Sprites and tile maps are drawn with the canvases ( EmitSprites ).
        const auto hasQuads{ [this] {
            return mScene && ( mScene->HasAny<scene::CanvasComponent>() || mScene->HasAny<scene::SpriteRendererComponent>() ||
                               mScene->HasAny<scene::TilemapComponent>() );
        } };

        auto render{ FGTask::Raster( "Canvas_Render", kPassGroup ) };
        mStream.DeclareReads( render );
        graph.AddTask( render
            .ColorAttachment( graph.GetData<PresentationPassData>().mColorImage )
            .DepthAttachment( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget, FGResourceAccess::eRead )
            .RunsWhen( hasQuads )
            .Executes( [this, worldPipeline, overlayPipeline]( RasterContext& ctx, core::Blackboard& b ) {
                if ( mStream.GetCount() == 0 ) {
                    return;
                }

                const auto [width, height]{ InferDimensions( mResolution ) };

                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( renderer::rhi::Rect{ core::as<core::i32>( width ), core::as<core::i32>( height ) } )
                    .AddRenderTarget( b.Get<PresentationPassData>().mColorImage, renderer::rhi::Color{}, renderer::rhi::LoadOp::eLoad )
                    .AddDepthTarget( b.Get<PrepassModuleInfo>().mPrepassDepthTarget, renderer::rhi::LoadOp::eLoad ) );

                ctx.SetViewport( renderer::rhi::ViewportState{}
                    .AddViewportAndScissorRect( renderer::rhi::Viewport( core::as<float>( width ), core::as<float>( height ) ) ) );

                CanvasDraw draw{
                    .mPipeline = worldPipeline,
                    .mSampler = mSampler,
                    .mCount = mWorldQuads,
                    .mTargetSize = { width, height },
                };
                mStream.Draw( ctx, draw );

                draw.mPipeline = overlayPipeline;
                draw.mFirst = mWorldQuads;
                draw.mCount = mStream.GetCount() - mWorldQuads;
                mStream.Draw( ctx, draw );

                ctx.EndRender();
            } ) );
    }

    // Sprites and tile maps: textured quads on their actors' XY planes, drawn before
    // the world canvases with the same pipeline ( depth tested against the scene, no depth
    // writes ), by sorting order, then far to near.
    auto GuiModule::EmitSprites( TransferContext& ctx ) -> void {
        if ( !mCamera ) {
            return;
        }

        const auto viewProjection{ mCamera->GetViewProjection() };
        eastl::vector<SpriteQuad> sprites{};
        GatherSpriteQuads( *mScene, viewProjection, sprites );

        for ( const auto &sprite: sprites ) {
            CanvasQuad quad{};
            GetSpriteCorners( sprite, viewProjection, quad.mPositions );
            quad.mColor = sprite.mColor;
            quad.mUV = sprite.mUv;
            quad.mSize = { sprite.mRect.z - sprite.mRect.x, sprite.mRect.w - sprite.mRect.y };
            quad.mKind = CanvasQuadKind::eSprite;
            quad.mTexture = mStream.ResolveTexture( ctx, sprite.mTexture );

            if ( !mStream.Add( quad ) ) {
                return;
            }
        }
    }

    auto GuiModule::Upload( TransferContext& ctx ) -> void {
        mStream.Begin();
        mWorldQuads = 0;

        if ( !mScene ) {
            return;
        }

        struct Item {
            const Canvas* mCanvas{};
            const scene::TransformComponent* mTransform{};
            core::u64 mId{};
        };

        eastl::vector<Item> items{};

        for ( const auto [entity, component, transform, tag]:
            mScene->GetRegistry().view<scene::CanvasComponent, scene::TransformComponent, scene::TagComponent>().each() ) {
            if ( tag.IsActive() ) {
                items.push_back( { &component.GetCanvas(), &transform, tag.GetGuid() } );
            }
        }

        eastl::sort( items.begin(), items.end(),
            []( const Item& a, const Item& b ) {
            if ( a.mCanvas->IsOverlay() != b.mCanvas->IsOverlay() ) {
                return !a.mCanvas->IsOverlay();
            }

            if ( a.mCanvas->GetSortOrder() != b.mCanvas->GetSortOrder() ) {
                return a.mCanvas->GetSortOrder() < b.mCanvas->GetSortOrder();
            }

            return a.mId < b.mId;
        } );

        // Render targets can have a fixed resolution and be displayed in a
        // differently shaped viewport. Use the displayed camera dimensions
        // so the final image keeps the same UI scale on both axes.
        const auto [targetWidth, targetHeight]{ InferDimensions( mResolution ) };
        core::float2 viewportSize{ targetWidth, targetHeight };

        if ( mCamera ) {
            const auto [width, height]{ mCamera->GetViewPort() };
            viewportSize = { width, height };
        }

        EmitSprites( ctx );
        mWorldQuads = mStream.GetCount();

        for ( const auto& item: items ) {
            const auto& canvas = *item.mCanvas;
            const auto rootSize{ canvas.GetLayoutSize( viewportSize ) };
            const auto* camera = canvas.GetCamera() ? canvas.GetCamera() : mCamera;

            if ( !canvas.IsOverlay() && !camera ) {
                continue;
            }

            const auto projection = canvas.IsOverlay()
                                        ? text::ScreenTextProjection( rootSize.x, rootSize.y )
                                        : camera->GetViewProjection() * item.mTransform->GetWorldTransform() *
                                              glm::scale( core::float4x4{ 1 }, core::float3{ canvas.GetWorldScale(), -canvas.GetWorldScale(), 1 } );

            mPainter.Paint( ctx, mStream, canvas, projection, rootSize );

            if ( !canvas.IsOverlay() ) {
                mWorldQuads = mStream.GetCount();
            }
        }

        if ( mStream.IsTruncated() && !mReportedCapacity ) {
            MKT_CORE_LOGGER_WARN( "Canvas exceeded {} quads; excess elements were skipped.", kMaxQuads );
        }

        mReportedCapacity = mStream.IsTruncated();

        mStream.Upload( ctx );
    }
}// namespace mikoto::renderer
