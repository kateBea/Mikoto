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

        if ( mTargets.mHasLayers && !source.mPanel && !mReportedDepth && source.mList->GetLayerCount() > kGameUiLayers ) {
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
        mBinder = GameUiBinder::Create( graph );
        mBinder->CreateBuffers( graph );

        auto task{ FGTask::Transfer( "GameUi_Upload", kPassGroup ) };
        mBinder->DeclareUpload( task );
        graph.AddTask( task.Executes( [this]( TransferContext &ctx, core::Blackboard & ) {
            MKT_BEGIN_PROFILER();
            GatherFrame();
            mBinder->Upload( ctx, mFrame );
        } ) );
    }

    // Puts this frame's lists one behind the other; past the buffers' size the later ones are left out.
    auto GameUiModule::GatherFrame() -> void {
        mFrame.Clear();
        GatherSources();

        ankerl::unordered_dense::map<const rhi::ITexture *, u32> textures{};
        usize vertexBase{};
        usize indexBase{};
        bool truncated{};

        for ( usize index{}; index < mSources.size(); ++index ) {
            auto &source{ mSources[index] };
            const auto *list{ source.mList };
            const auto gradientBase{ mFrame.mGradients.size() };
            const auto filterBase{ mFrame.mFilters.size() };

            const auto fits{ vertexBase + list->mVertices.size() <= GameUiBinder::kMaxVertices &&
                             indexBase + list->mIndices.size() <= GameUiBinder::kMaxIndices &&
                             gradientBase + list->mGradients.size() <= GameUiBinder::kMaxGradients &&
                             filterBase + list->mFilters.size() <= GameUiBinder::kMaxFilters &&
                             mFrame.mRecords.size() + list->mCommands.size() <= GameUiBinder::kMaxDraws };

            if ( !fits ) {
                mSources.resize( index );
                truncated = true;
                break;
            }

            source.mFirstDraw = as<u32>( mFrame.mRecords.size() );
            source.mFirstFilter = as<u32>( filterBase );

            for ( const auto &command: list->mCommands ) {
                const bool clipShape{ command.mKind == ui::UiCommandKind::eClipMask };

                if ( command.mKind != ui::UiCommandKind::eDraw && !clipShape ) {
                    continue;
                }

                GameUiDrawRecord record{
                    .mProjection = source.mProjection,
                    .mTransform = command.mTransform,
                    .mTranslation = { command.mTranslation, 0.0f, 0.0f },
                    .mClip = float4{ command.mScissor },
                    .mFirstIndex = as<u32>( indexBase ) + command.mFirstIndex,
                    .mFirstVertex = as<u32>( vertexBase ) + command.mFirstVertex,
                    .mIndexCount = command.mIndexCount,
                    .mClipLevel = command.mClipLevel,
                };

                if ( command.mGradient != ui::kUiInvalidIndex ) {
                    record.mGradient = as<u32>( gradientBase ) + command.mGradient;
                }

                if ( clipShape ) {
                    record.mClipLevel = command.mClipOperation == ui::UiClipOperation::eSetInverse ? 0 : 1;
                }

                if ( command.mTexture != ui::kUiInvalidIndex ) {
                    const auto &texture{ list->mTextures[command.mTexture] };
                    const auto [entry, isNew]{ textures.try_emplace( texture.mTexture.GetPtr(), as<u32>( mFrame.mTextures.size() ) ) };

                    if ( isNew ) {
                        mFrame.mTextures.push_back( texture.mTexture );
                    }

                    record.mTexture = entry->second;
                    record.mTextureFlags = texture.mFlags;
                }

                mFrame.mRecords.push_back( record );
            }

            mFrame.mLists.push_back( list );
            mFrame.mGradients.insert( mFrame.mGradients.end(), list->mGradients.begin(), list->mGradients.end() );
            mFrame.mFilters.insert( mFrame.mFilters.end(), list->mFilters.begin(), list->mFilters.end() );
            vertexBase += list->mVertices.size();
            indexBase += list->mIndices.size();
        }

        if ( truncated && !mReportedCapacity ) {
            MKT_CORE_LOGGER_WARN( "Game UI: a frame drew past the UI buffers; some documents are not shown." );
            mReportedCapacity = true;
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

        mTargets.mClipMask = target( "GameUi_ClipMask", rhi::Format::eR8_UNORM );
        mTargets.mHasLayers = layers;

        if ( !layers ) {
            return;
        }

        mTargets.mMaskImage = target( "GameUi_MaskImage", kGameUiImageFormat );

        for ( usize index{}; index < mTargets.mLayers.size(); ++index ) {
            mTargets.mLayers[index] = target( string::Format( "GameUi_Layer{}", index + 1 ), kGameUiImageFormat );
        }

        for ( usize index{}; index < mTargets.mScratch.size(); ++index ) {
            mTargets.mScratch[index] = target( string::Format( "GameUi_Scratch{}", index ), kGameUiImageFormat );
        }
    }

    auto GameUiModule::RegisterRenderPass( FrameGraph &graph, const FGTextureHandle image, const FGTextureHandle depth, const bool layers ) -> void {
        mTargets.mImage = image;
        mTargets.mDepth = depth;
        CreateTargets( graph, layers );
        mBinder->CreatePipelines( graph );

        auto task{ FGTask::Raster( "GameUi_Render", kPassGroup ) };
        mBinder->DeclareReads( task );
        task.SwitchableTarget( mTargets.mImage )
            .SwitchableTarget( mTargets.mClipMask )
            .DepthAttachment( mTargets.mDepth, FGResourceAccess::eRead );

        if ( layers ) {
            task.SwitchableTarget( mTargets.mMaskImage );

            for ( const auto layer: mTargets.mLayers ) {
                task.SwitchableTarget( layer );
            }

            for ( const auto image: mTargets.mScratch ) {
                task.SwitchableTarget( image );
            }
        }

        graph.AddTask( task.RunsWhen( [this] { return mTarget != ui::kNoUiTarget || mBackground || ( mWorld && mWorld->HasAny<scene::UiDocumentComponent>() ); } )
            .Executes( [this]( RasterContext &ctx, core::Blackboard & ) {
            if ( mFrame.mRecords.empty() ) {
                return;
            }

            GameUiReplay replay{ ctx, *mBinder, mTargets, mSize };

            for ( const auto &source: mSources ) {
                replay.Run( source );
            }

            replay.Finish();
        } ) );
    }

}// namespace mikoto::renderer
