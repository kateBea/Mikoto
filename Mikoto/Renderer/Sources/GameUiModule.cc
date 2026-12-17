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

#include <ankerl/unordered_dense.h>

#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Scene/Camera.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Text/Utility.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/ForwardRenderer/Passes/GameUiModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/PresentationModule.hh>
#include <Renderer/Rhi/Utility.hh>

#include <Ui/RmlUiService.hh>
#include <Ui/UiPanels.hh>

namespace mikoto::renderer {

    using namespace core;

    GameUiModule::GameUiModule( const rhi::RenderResolution resolution )
        : mResolution{ resolution } {
    }

    auto GameUiModule::SetView( const ui::UiTargetId target, const scene::World *world, const scene::Camera *camera ) -> void {
        MKT_BEGIN_PROFILER();

        mTarget = target;
        mWorld = world;
        mCamera = camera;

        auto *service{ ui::RmlUiService::GetPtr() };

        if ( !service ) {
            return;
        }

        if ( target != ui::kNoUiTarget ) {
            const auto [width, height]{ rhi::InferDimensions( mResolution ) };
            service->SetTargetSize( target, uint2{ as<u32>( width ), as<u32>( height ) } );
            service->SetTargetWorld( target, world );
        }

        // Layers lay the UI out after their world update; a view nobody did that for still draws.
        RenderSystem::Get()->UpdateInterfaces();
    }

    // The world's visible panels, then the screen: the lists to draw and their projections.
    auto GameUiModule::GatherSources() -> void {
        mSources.clear();
        mPanelSources = 0;

        const auto *service{ ui::RmlUiService::GetPtr() };

        if ( !service ) {
            return;
        }

        if ( mWorld && mCamera ) {
            const auto viewProjection{ mCamera->GetViewProjection() };

            for ( const auto [entity, component, transform, tag]:
                mWorld->GetRegistry().view<scene::UiDocumentComponent, scene::TransformComponent, scene::TagComponent>().each() ) {
                if ( component.mSpace != scene::UiDocumentSpace::eWorld || !component.mVisible || !tag.IsActive() ) {
                    continue;
                }

                if ( const auto *list{ service->GetDrawList( ui::GetPanelTarget( mWorld, tag.GetGuid() ) ) } ) {
                    mSources.push_back( Source{
                        .mList = list,
                        .mProjection = viewProjection * ui::GetPanelModel( component, transform.GetWorldTransform() ),
                    } );
                }
            }
        }

        mPanelSources = mSources.size();

        if ( mTarget == ui::kNoUiTarget ) {
            return;
        }

        if ( const auto *list{ service->GetDrawList( mTarget ) } ) {
            mSources.push_back( Source{
                .mList = list,
                .mProjection = text::ScreenTextProjection( as<f32>( list->mSize.x ), as<f32>( list->mSize.y ) ),
            } );
        }
    }

    auto GameUiModule::RegisterUploadPass( FrameGraph &graph ) -> void {
        const auto buffer = [&graph]( const eastl::string_view name, const usize bytes ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetSizeBytes( bytes )
                .SetHeapType( rhi::HeapType::eDeviceLocal )
                .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest ) );
        };

        mVertices = buffer( "GameUi_Vertices", kMaxVertices * sizeof( ui::UiVertex ) );
        mIndices = buffer( "GameUi_Indices", kMaxIndices * sizeof( u32 ) );
        mDraws = buffer( "GameUi_Draws", kMaxDraws * sizeof( DrawRecord ) );
        mGradients = buffer( "GameUi_Gradients", kMaxGradients * sizeof( ui::UiGradient ) );

        graph.AddTask( FGTask::Transfer( "GameUi_Upload" )
            .CopyDestination( mVertices )
            .CopyDestination( mIndices )
            .CopyDestination( mDraws )
            .CopyDestination( mGradients )
            .Executes( [this]( TransferContext &ctx, core::Blackboard & ) {
                Upload( ctx );
            } ) );
    }

    // Copies this frame's lists into the buffers one after another; past their size the later
    // draws are left out.
    auto GameUiModule::Upload( TransferContext &ctx ) -> void {
        MKT_BEGIN_PROFILER();

        mRecords.clear();
        mPanelDraws = 0;
        GatherSources();

        ankerl::unordered_dense::map<const rhi::ITexture *, u32> textures{};
        usize vertexBase{};
        usize indexBase{};
        usize gradientBase{};
        bool truncated{};

        for ( usize source{}; source < mSources.size() && !truncated; ++source ) {
            const auto &[list, projection]{ mSources[source] };

            const auto fits{ vertexBase + list->mVertices.size() <= kMaxVertices &&
                             indexBase + list->mIndices.size() <= kMaxIndices &&
                             gradientBase + list->mGradients.size() <= kMaxGradients &&
                             mRecords.size() + list->mCommands.size() <= kMaxDraws };

            if ( !fits ) {
                truncated = true;
                break;
            }

            for ( const auto &command: list->mCommands ) {
                DrawRecord record{
                    .mProjection = projection,
                    .mTransform = command.mTransform,
                    .mTranslation = { command.mTranslation, 0.0f, 0.0f },
                    .mClip = float4{ command.mScissor },
                    .mFirstIndex = as<u32>( indexBase ) + command.mFirstIndex,
                    .mFirstVertex = as<u32>( vertexBase ) + command.mFirstVertex,
                    .mTexture = kNoTexture,
                    .mGradient = command.mGradient == ui::kUiInvalidIndex ? kNoGradient : as<u32>( gradientBase ) + command.mGradient,
                    .mIndexCount = command.mIndexCount,
                };

                if ( command.mTexture != ui::kUiInvalidIndex ) {
                    const auto &texture{ list->mTextures[command.mTexture] };
                    const auto [entry, inserted]{ textures.try_emplace( texture.mTexture.GetPtr(), 0u ) };

                    if ( inserted ) {
                        entry->second = ctx.GetExternalSRV( texture.mTexture );
                    }

                    record.mTexture = entry->second;
                    record.mTextureFlags = texture.mFlags;
                }

                mRecords.push_back( record );
            }

            ctx.Upload( mVertices, vertexBase * sizeof( ui::UiVertex ), list->mVertices.data(), list->mVertices.size() * sizeof( ui::UiVertex ) );
            ctx.Upload( mIndices, indexBase * sizeof( u32 ), list->mIndices.data(), list->mIndices.size() * sizeof( u32 ) );

            if ( !list->mGradients.empty() ) {
                ctx.Upload( mGradients, gradientBase * sizeof( ui::UiGradient ), list->mGradients.data(), list->mGradients.size() * sizeof( ui::UiGradient ) );
            }

            vertexBase += list->mVertices.size();
            indexBase += list->mIndices.size();
            gradientBase += list->mGradients.size();

            if ( source + 1 == mPanelSources ) {
                mPanelDraws = as<u32>( mRecords.size() );
            }
        }

        if ( truncated && !mReportedCapacity ) {
            MKT_CORE_LOGGER_WARN( "Game UI: a frame drew past the UI buffers; some documents are not shown." );
            mReportedCapacity = true;
        }

        if ( !mRecords.empty() ) {
            ctx.Upload( mDraws, 0, mRecords.data(), mRecords.size() * sizeof( DrawRecord ) );
        }
    }

    auto GameUiModule::RegisterRenderPass( FrameGraph &graph ) -> void {
        mSampler = graph.Create( FGSamplerDescription{}
            .SetName( "GameUi_Sampler" )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eClampToEdge ) );

        // Colours arrive premultiplied: the source adds as it is, covering by its alpha. Panels
        // sit in the scene, behind what is in front of them; screen documents cover everything.
        auto description = FGPipelineDescription{}
            .SetName( "GameUi_Panels" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetCullMode( rhi::CullMode::eNone )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetBlendEnable( true )
            .SetAlphaBlendState( rhi::BlendState{
                .mSrcColorFactor = rhi::BlendFactor::eOne,
                .mDstColorFactor = rhi::BlendFactor::eOneMinusSrcAlpha,
                .mSrcAlphaFactor = rhi::BlendFactor::eOne,
                .mDstAlphaFactor = rhi::BlendFactor::eOneMinusSrcAlpha,
            } )
            .SetDepthTest( true )
            .SetDepthWrite( false )
            .SetDepthFormat( rhi::Format::eD32 )
            .AddColorFormat( rhi::Format::eBGRA8_UNORM )
            .PushShader( "GameUi_Vert.slang", FGStageType::eVertex )
            .PushShader( "GameUi_Frag.slang", FGStageType::ePixel );

        const auto panelPipeline{ graph.Create( description ) };
        const auto screenPipeline{ graph.Create( description
            .SetName( "GameUi_Screen" )
            .SetDepthTest( false ) ) };

        graph.AddTask( FGTask::Raster( "GameUi_Render" )
            .Reads( FGPipelineStage::eVertexShader, mVertices )
            .Reads( FGPipelineStage::eVertexShader, mIndices )
            .Reads( mDraws )
            .Reads( mGradients )
            .ColorAttachment( graph.GetData<PresentationPassData>().mColorImage )
            .DepthAttachment( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget, FGResourceAccess::eRead )
            .Executes( [this, panelPipeline, screenPipeline]( RasterContext &ctx, core::Blackboard &b ) {
                if ( mRecords.empty() ) {
                    return;
                }

                const auto [width, height]{ rhi::InferDimensions( mResolution ) };

                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ as<i32>( width ), as<i32>( height ) } )
                    .AddRenderTarget( b.Get<PresentationPassData>().mColorImage, rhi::Color{}, rhi::LoadOp::eLoad )
                    .AddDepthTarget( b.Get<PrepassModuleInfo>().mPrepassDepthTarget, rhi::LoadOp::eLoad ) );

                ctx.SetViewport( rhi::ViewportState{}
                    .AddViewportAndScissorRect( rhi::Viewport( as<f32>( width ), as<f32>( height ) ) ) );

                // Mirrored by GameUiParameters in base/GameUi_Helpers.slang.
                struct Parameters {
                    SPointer mVertices;
                    SPointer mIndices;
                    SPointer mDraws;
                    SPointer mGradients;
                    u32 mDraw;
                    u32 mSampler;
                } parameters{
                    .mVertices = ctx.GetAddress( mVertices ),
                    .mIndices = ctx.GetAddress( mIndices ),
                    .mDraws = ctx.GetAddress( mDraws ),
                    .mGradients = ctx.GetAddress( mGradients ),
                    .mDraw = 0,
                    .mSampler = ctx.GetSampler( mSampler ),
                };

                const auto drawRange = [&]( const auto pipeline, const u32 first, const u32 last ) {
                    if ( first == last ) {
                        return;
                    }

                    ctx.Bind( pipeline );

                    for ( auto draw{ first }; draw < last; ++draw ) {
                        const auto &record{ mRecords[draw] };

                        // Nothing of it shows: its clip rectangle is empty.
                        if ( record.mClip.z <= record.mClip.x || record.mClip.w <= record.mClip.y ) {
                            continue;
                        }

                        parameters.mDraw = draw;
                        ctx.SetParameters( parameters );
                        ctx.Draw( record.mIndexCount );
                    }
                };

                drawRange( panelPipeline, 0, mPanelDraws );
                drawRange( screenPipeline, mPanelDraws, as<u32>( mRecords.size() ) );

                ctx.EndRender();
            } ) );
    }

}// namespace mikoto::renderer
