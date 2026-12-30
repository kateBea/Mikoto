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
#include <Renderer/Rhi/Utility.hh>

#include <Ui/RmlUiService.hh>
#include <Ui/UiPanels.hh>

namespace mikoto::renderer {

    using namespace core;

    // The view's final image, and the layers composited onto it.
    static constexpr rhi::Format kImageFormat{ rhi::Format::eBGRA8_UNORM };

    static auto GetSize( const rhi::RenderResolution resolution ) -> uint2 {
        const auto [width, height]{ rhi::InferDimensions( resolution ) };
        return { as<u32>( width ), as<u32>( height ) };
    }

    GameUiModule::GameUiModule( const uint2 size )
        : mSize{ size } {
    }

    GameUiModule::GameUiModule( const rhi::RenderResolution resolution )
        : GameUiModule{ GetSize( resolution ) } {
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
            service->SetTargetSize( target, mSize );
            service->SetTargetWorld( target, world );
        }

        // Layers lay the UI out after their world update; a view nobody did that for still draws.
        service->UpdateInterfaces();
    }

    auto GameUiModule::SetTarget( const ui::UiTargetId target, const ui::UiDrawList *background ) -> void {
        mTarget = target;
        mBackground = background;
    }

    // Views without documents keep no layers; closing the last one doesn't take them away again,
    // which is the caller's to remember ( a change rebuilds the view's graph ).
    auto GameUiModule::RequiresLayers( const ui::UiTargetId target ) -> bool {
        const auto *service{ ui::RmlUiService::GetPtr() };
        return target != ui::kNoUiTarget && service && !service->GetDocuments().empty();
    }

    // A list, after those that fill textures it shows and nothing drew yet.
    auto GameUiModule::AddSource( GameUiSource source ) -> void {
        for ( const auto &texture: source.mList->mTextures ) {
            const auto &saved{ texture.mSavedLayer };

            const bool pending{ saved && !saved->mDrawn &&
                                eastl::none_of( mSources.begin(), mSources.end(), [&saved]( const auto &other ) { return other.mSavedLayer == saved; } ) };

            if ( pending ) {
                mSources.push_back( GameUiSource{
                    .mList = &saved->mList,
                    .mProjection = text::ScreenTextProjection( as<f32>( mSize.x ), as<f32>( mSize.y ) ),
                    .mSavedLayer = saved,
                } );
            }
        }

        if ( mResources.mHasLayers && !source.mPanel && !mReportedDepth && source.mList->GetLayerCount() > kGameUiLayers ) {
            MKT_CORE_LOGGER_WARN( "Game UI: a document nests more than {} filtered layers; it draws without filters.", kGameUiLayers );
            mReportedDepth = true;
        }

        mSources.push_back( eastl::move( source ) );
    }

    // A list over the whole image.
    auto GameUiModule::AddScreen( const ui::UiDrawList &list ) -> void {
        AddSource( GameUiSource{
            .mList = &list,
            .mProjection = text::ScreenTextProjection( as<f32>( list.mSize.x ), as<f32>( list.mSize.y ) ),
            .mPixelScale = float2{ mSize } / float2{ list.mSize },
        } );
    }

    // What is under everything, the world's visible panels, then the screen: the lists to draw and their projections.
    auto GameUiModule::GatherSources() -> void {
        mSources.clear();

        const auto *service{ ui::RmlUiService::GetPtr() };

        if ( !service ) {
            return;
        }

        if ( mBackground ) {
            AddScreen( *mBackground );
        }

        if ( mWorld && mCamera ) {
            const auto viewProjection{ mCamera->GetViewProjection() };

            for ( const auto [entity, component, transform, tag]:
                mWorld->GetRegistry().view<scene::UiDocumentComponent, scene::TransformComponent, scene::TagComponent>().each() ) {
                if ( component.mSpace != scene::UiDocumentSpace::eWorld || !component.mVisible || !tag.IsActive() ) {
                    continue;
                }

                if ( const auto *list{ service->GetDrawList( ui::GetPanelTarget( mWorld, tag.GetGuid() ) ) } ) {
                    AddSource( GameUiSource{
                        .mList = list,
                        .mProjection = viewProjection * ui::GetPanelModel( component, transform.GetWorldTransform() ),
                        .mPanel = true,
                    } );
                }
            }
        }

        if ( mTarget == ui::kNoUiTarget ) {
            return;
        }

        if ( const auto *list{ service->GetDrawList( mTarget ) } ) {
            AddScreen( *list );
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

        mResources.mVertices = buffer( "GameUi_Vertices", kMaxVertices * sizeof( ui::UiVertex ) );
        mResources.mIndices = buffer( "GameUi_Indices", kMaxIndices * sizeof( u32 ) );
        mResources.mDraws = buffer( "GameUi_Draws", kMaxDraws * sizeof( DrawRecord ) );
        mResources.mGradients = buffer( "GameUi_Gradients", kMaxGradients * sizeof( ui::UiGradient ) );
        mResources.mFilters = buffer( "GameUi_Filters", kMaxFilters * sizeof( ui::UiFilter ) );

        graph.AddTask( FGTask::Transfer( "GameUi_Upload", kPassGroup )
            .CopyDestination( mResources.mVertices )
            .CopyDestination( mResources.mIndices )
            .CopyDestination( mResources.mDraws )
            .CopyDestination( mResources.mGradients )
            .CopyDestination( mResources.mFilters )
            .Executes( [this]( TransferContext &ctx, core::Blackboard & ) {
                Upload( ctx );
            } ) );
    }

    // Copies this frame's lists into the buffers one after another; past their size the later
    // draws are left out.
    auto GameUiModule::Upload( TransferContext &ctx ) -> void {
        MKT_BEGIN_PROFILER();

        mRecords.clear();
        GatherSources();

        ankerl::unordered_dense::map<const rhi::ITexture *, u32> textures{};
        usize vertexBase{};
        usize indexBase{};
        usize gradientBase{};
        usize filterBase{};
        bool truncated{};

        for ( usize index{}; index < mSources.size(); ++index ) {
            auto &source{ mSources[index] };
            const auto *list{ source.mList };

            const auto fits{ vertexBase + list->mVertices.size() <= kMaxVertices &&
                             indexBase + list->mIndices.size() <= kMaxIndices &&
                             gradientBase + list->mGradients.size() <= kMaxGradients &&
                             filterBase + list->mFilters.size() <= kMaxFilters &&
                             mRecords.size() + list->mCommands.size() <= kMaxDraws };

            if ( !fits ) {
                mSources.resize( index );
                truncated = true;
                break;
            }

            source.mFirstDraw = as<u32>( mRecords.size() );
            source.mFirstFilter = as<u32>( filterBase );

            for ( const auto &command: list->mCommands ) {
                const bool clipShape{ command.mKind == ui::UiCommandKind::eClipMask };

                if ( command.mKind != ui::UiCommandKind::eDraw && !clipShape ) {
                    continue;
                }

                DrawRecord record{
                    .mProjection = source.mProjection,
                    .mTransform = command.mTransform,
                    .mTranslation = { command.mTranslation, 0.0f, 0.0f },
                    .mClip = float4{ command.mScissor },
                    .mFirstIndex = as<u32>( indexBase ) + command.mFirstIndex,
                    .mFirstVertex = as<u32>( vertexBase ) + command.mFirstVertex,
                    .mTexture = kNoTexture,
                    .mGradient = command.mGradient == ui::kUiInvalidIndex ? kNoGradient : as<u32>( gradientBase ) + command.mGradient,
                    .mIndexCount = command.mIndexCount,
                    .mClipLevel = command.mClipLevel,
                };

                if ( clipShape ) {
                    record.mClipLevel = command.mClipOperation == ui::UiClipOperation::eSetInverse ? 0 : 1;
                }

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

            ctx.Upload( mResources.mVertices, vertexBase * sizeof( ui::UiVertex ), list->mVertices.data(), list->mVertices.size() * sizeof( ui::UiVertex ) );
            ctx.Upload( mResources.mIndices, indexBase * sizeof( u32 ), list->mIndices.data(), list->mIndices.size() * sizeof( u32 ) );

            if ( !list->mGradients.empty() ) {
                ctx.Upload( mResources.mGradients, gradientBase * sizeof( ui::UiGradient ), list->mGradients.data(), list->mGradients.size() * sizeof( ui::UiGradient ) );
            }

            if ( !list->mFilters.empty() ) {
                ctx.Upload( mResources.mFilters, filterBase * sizeof( ui::UiFilter ), list->mFilters.data(), list->mFilters.size() * sizeof( ui::UiFilter ) );
            }

            vertexBase += list->mVertices.size();
            indexBase += list->mIndices.size();
            gradientBase += list->mGradients.size();
            filterBase += list->mFilters.size();
        }

        if ( truncated && !mReportedCapacity ) {
            MKT_CORE_LOGGER_WARN( "Game UI: a frame drew past the UI buffers; some documents are not shown." );
            mReportedCapacity = true;
        }

        if ( !mRecords.empty() ) {
            ctx.Upload( mResources.mDraws, 0, mRecords.data(), mRecords.size() * sizeof( DrawRecord ) );
        }
    }

    auto GameUiModule::CreateTargets( FrameGraph &graph, const bool layers ) -> void {
        // The task's declarations add the usages ( FGTask::SwitchableTarget ).
        const auto target{ [this, &graph]( const eastl::string_view name, const rhi::Format format ) {
            return graph.CreateTransient( FGTextureDescription{}
                .SetName( name )
                .SetWidth( mSize.x )
                .SetHeight( mSize.y )
                .SetFormat( format )
                .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource ) );
        } };

        mResources.mClipMask = target( "GameUi_ClipMask", rhi::Format::eR8_UNORM );
        mResources.mHasLayers = layers;

        if ( !layers ) {
            return;
        }

        mResources.mMaskImage = target( "GameUi_MaskImage", kImageFormat );

        for ( usize index{}; index < mResources.mLayers.size(); ++index ) {
            mResources.mLayers[index] = target( string::Format( "GameUi_Layer{}", index + 1 ), kImageFormat );
        }

        for ( usize index{}; index < mResources.mScratch.size(); ++index ) {
            mResources.mScratch[index] = target( string::Format( "GameUi_Scratch{}", index ), kImageFormat );
        }
    }

    auto GameUiModule::CreatePipelines( FrameGraph &graph ) -> void {
        // Colours arrive premultiplied: the source adds as it is, covering by its alpha.
        const rhi::BlendState over{
            .mSrcColorFactor = rhi::BlendFactor::eOne,
            .mDstColorFactor = rhi::BlendFactor::eOneMinusSrcAlpha,
            .mSrcAlphaFactor = rhi::BlendFactor::eOne,
            .mDstAlphaFactor = rhi::BlendFactor::eOneMinusSrcAlpha,
        };

        // Clip shapes count up.
        const rhi::BlendState add{
            .mSrcColorFactor = rhi::BlendFactor::eOne,
            .mDstColorFactor = rhi::BlendFactor::eOne,
            .mSrcAlphaFactor = rhi::BlendFactor::eOne,
            .mDstAlphaFactor = rhi::BlendFactor::eOne,
        };

        const auto pipeline{ []( const eastl::string_view name, const cstr vertex, const cstr pixel, const rhi::Format format ) {
            return FGPipelineDescription{}
                .SetName( name )
                .SetPipelineType( rhi::PipelineType::eGraphics )
                .SetCullMode( rhi::CullMode::eNone )
                .SetTopology( rhi::PrimitiveTopology::eTriangleList )
                .SetDepthTest( false )
                .SetDepthWrite( false )
                .AddColorFormat( format )
                .PushShader( vertex, FGStageType::eVertex )
                .PushShader( pixel, FGStageType::ePixel );
        } };

        constexpr cstr kDraw{ "GameUi_Vert.slang" };
        constexpr cstr kFilter{ "GameUiFilter_Vert.slang" };

        // Panels sit in the scene, behind what is in front of them; screen documents cover everything.
        mResources.mPanelPipeline = graph.Create( pipeline( "GameUi_Panels", kDraw, "GameUi_Frag.slang", kImageFormat )
            .SetBlendEnable( true )
            .SetAlphaBlendState( over )
            .SetDepthTest( true )
            .SetDepthFormat( rhi::Format::eD32 ) );
        mResources.mLayerPipeline = graph.Create( pipeline( "GameUi_Layers", kDraw, "GameUi_Frag.slang", kImageFormat )
            .SetBlendEnable( true )
            .SetAlphaBlendState( over ) );

        mResources.mClipAddPipeline = graph.Create( pipeline( "GameUi_ClipAdd", kDraw, "GameUi_ClipMask_Frag.slang", rhi::Format::eR8_UNORM )
            .SetBlendEnable( true )
            .SetAlphaBlendState( add ) );
        mResources.mClipErasePipeline = graph.Create( pipeline( "GameUi_ClipErase", kDraw, "GameUi_ClipMask_Frag.slang", rhi::Format::eR8_UNORM ) );

        mResources.mFilterPipeline = graph.Create( pipeline( "GameUi_Filter", kFilter, "GameUiFilter_Frag.slang", kImageFormat ) );
        mResources.mCompositePipeline = graph.Create( pipeline( "GameUi_Composite", kFilter, "GameUiFilter_Frag.slang", kImageFormat )
            .SetBlendEnable( true )
            .SetAlphaBlendState( over ) );

        mResources.mSampler = graph.Create( FGSamplerDescription{}
            .SetName( "GameUi_Sampler" )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eClampToEdge ) );
    }

    auto GameUiModule::RegisterRenderPass( FrameGraph &graph, const FGTextureHandle image, const FGTextureHandle depth, const bool layers ) -> void {
        mResources.mImage = image;
        mResources.mDepth = depth;
        CreateTargets( graph, layers );
        CreatePipelines( graph );

        auto task{ FGTask::Raster( "GameUi_Render", kPassGroup ) };
        task.Reads( FGPipelineStage::eVertexShader, mResources.mVertices )
            .Reads( FGPipelineStage::eVertexShader, mResources.mIndices )
            .Reads( mResources.mDraws )
            .Reads( mResources.mGradients )
            .Reads( mResources.mFilters )
            .SwitchableTarget( mResources.mImage )
            .SwitchableTarget( mResources.mClipMask )
            .DepthAttachment( mResources.mDepth, FGResourceAccess::eRead );

        if ( layers ) {
            task.SwitchableTarget( mResources.mMaskImage );

            for ( const auto layer: mResources.mLayers ) {
                task.SwitchableTarget( layer );
            }

            for ( const auto image: mResources.mScratch ) {
                task.SwitchableTarget( image );
            }
        }

        graph.AddTask( task.RunsWhen( [this] { return mTarget != ui::kNoUiTarget || mBackground || ( mWorld && mWorld->HasAny<scene::UiDocumentComponent>() ); } )
            .Executes( [this]( RasterContext &ctx, core::Blackboard & ) {
            if ( mRecords.empty() ) {
                return;
            }

            GameUiReplay replay{ ctx, mResources, mSize };

            for ( const auto &source: mSources ) {
                replay.Run( source );
            }

            replay.Finish();
        } ) );
    }

}// namespace mikoto::renderer
