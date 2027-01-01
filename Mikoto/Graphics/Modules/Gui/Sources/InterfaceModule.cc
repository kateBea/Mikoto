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

#include <glm/glm.hpp>

#include <EASTL/algorithm.h>

#include <Core/Profiler.hh>

#include <FrameGraph/CommandContext.hh>

#include <Graphics/Core/RenderSystem.hh>
#include <Graphics/Forward/ViewFrame.hh>
#include <Graphics/Modules/Atmosphere/AirModule.hh>
#include <Graphics/Modules/Geometry/PrepassModule.hh>
#include <Graphics/Modules/Gui/InterfaceModule.hh>
#include <Graphics/Modules/Landscape/WaterSimulationModule.hh>
#include <Graphics/Modules/PostProcessing/CameraModule.hh>
#include <Graphics/Modules/PostProcessing/PresentationModule.hh>
#include <Graphics/Modules/PostProcessing/TemporalModule.hh>
#include <Graphics/Modules/Surfaces/GeometryShadingModule.hh>

#include <Logging/Logger.hh>

#include <Rhi/Utility.hh>

#include <Scene/Camera.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Text/Utility.hh>

#include <Ui/RmlUiService.hh>
#include <Ui/UiPanels.hh>

namespace mikoto::graphics {

    using namespace mikoto::core;
    using namespace core;
    using namespace rhi;
    using namespace scene;

    // =================================================
    // Text in the scene
    // =================================================

    static constexpr const char *kGraphMacro{ "MKT_CANVAS_MATERIAL_GRAPH" };
    static constexpr const char *kInSceneMacro{ "MKT_CANVAS_IN_SCENE" };

    TextRenderModule::TextRenderModule( rhi::RenderResolution resolution )
        : mResolution{ resolution } {
    }

    auto TextRenderModule::Prepare( const ViewFrame &frame, const TemporalModule &temporal ) -> void {
        mScene = frame.mWorld;
        mCamera = frame.mCamera;
        mFilmShift = temporal.GetFilmShiftMatrix();
    }

    auto TextRenderModule::RegisterUpload( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        mStream.CreateBuffers( graph, "Text" );
        mRecordBuffer = graph.Create( FGBufferDescription{}
            .SetName( "Text_Records" )
            .SetElementsSize( kMaxGraphTexts, sizeof( CanvasTextRecord ) )
            .SetHeapType( rhi::HeapType::eDeviceLocal )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest ) );

        mWorldPipeline = graph.Create( CanvasStream::DescribePipeline( "Text_World", graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .AddMacro( kGraphMacro )
            .AddMacro( kInSceneMacro )
            .SetDepthTest( true )
            .SetDepthFormat( rhi::Format::eD32 ) );

        auto upload{ FGTask::Transfer( "Text_Upload", kPassGroup ) };
        mStream.DeclareUpload( upload );
        graph.AddTask( upload
            .CopyDestination( mRecordBuffer )
            .Executes( [this]( TransferContext &context ) {
                Upload( context );
            } ) );
    }

    // How many quads it makes, and where, is only known once it is laid out ( Upload ).
    auto TextRenderModule::HasText() const -> bool {
        return mScene && mScene->HasAny<scene::TextComponent>();
    }

    auto TextRenderModule::RegisterWorldText( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        const auto color{ graph.GetData<GeomShadingModuleInfo>().mColorImage };
        const auto depth{ graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget };

        auto render{ FGTask::Raster( "Text_World", kPassGroup ) };
        mStream.DeclareReads( render );
        ReadAirLight( render, graph ).Reads( graph.GetData<CameraModuleInfo>().mCameraData );
        graph.AddTask( render
            .Reads( FGPipelineStage::eVertexShader, mRecordBuffer )
            .Reads( FGPipelineStage::ePixelShader, mRecordBuffer )
            .ColorAttachment( color )
            .DepthAttachment( depth, FGResourceAccess::eRead )
            .RunsWhen( [this] { return HasText(); } )
            .Executes( [this, color, depth]( RasterContext &context, Blackboard &blackboard ) {
                DrawWorldText( context, blackboard, color, depth );
            } ) );
    }

    auto TextRenderModule::RegisterTextBehindWater( FrameGraph &graph, const WaterSimulationModule &water ) -> void {
        MKT_BEGIN_PROFILER();

        const auto color{ graph.GetData<WaterSimulationModuleInfo>().mSceneColor };
        const auto depth{ graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget };

        auto render{ FGTask::Raster( "Text_BehindWater", kPassGroup ) };
        mStream.DeclareReads( render );
        ReadAirLight( render, graph ).Reads( graph.GetData<CameraModuleInfo>().mCameraData );
        graph.AddTask( render
            .Reads( FGPipelineStage::eVertexShader, mRecordBuffer )
            .Reads( FGPipelineStage::ePixelShader, mRecordBuffer )
            .ColorAttachment( color )
            .DepthAttachment( depth, FGResourceAccess::eRead )
            .RunsWhen( [this, &water] { return HasText() && water.HasWater(); } )
            .Executes( [this, &water, color, depth]( RasterContext &context, Blackboard &blackboard ) {
                // From above, reflections would take the text for a part of what is behind it, since it has no depth.
                if ( !water.GetPlanes().empty() && water.IsCameraUnderwater() ) {
                    DrawWorldText( context, blackboard, color, depth );
                }
            } ) );
    }

    auto TextRenderModule::DrawWorldText( RasterContext &context, Blackboard &blackboard, FGTextureHandle color, FGTextureHandle depth ) const -> void {
        if ( mWorldQuads == 0 ) {
            return;
        }

        const auto [width, height]{ InferDimensions( mResolution ) };

        context.BeginRender( RenderBeginDescription{}
            .SetRenderArea( rhi::Rect{ static_cast<i32>( width ), static_cast<i32>( height ) } )
            .AddRenderTarget( color, rhi::kColorBlack, rhi::LoadOp::eLoad )
            .AddDepthTarget( depth, rhi::LoadOp::eLoad ) );
        Draw( context, mWorldPipeline, blackboard.Get<GeomShadingModuleInfo>().mDefaultSampler, 0, mWorldQuads, false,
            context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ) );
        context.EndRender();
    }

    auto TextRenderModule::RegisterScreenText( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        const auto pipeline{ graph.Create( CanvasStream::DescribePipeline( "Text_Screen", rhi::Format::eBGRA8_UNORM ).AddMacro( kGraphMacro ) ) };
        const auto color{ graph.GetData<PresentationPassData>().mColorImage };

        auto render{ FGTask::Raster( "Text_Screen", kPassGroup ) };
        mStream.DeclareReads( render );
        graph.AddTask( render
            .Reads( FGPipelineStage::eVertexShader, mRecordBuffer )
            .Reads( FGPipelineStage::ePixelShader, mRecordBuffer )
            .ColorAttachment( color )
            .RunsWhen( [this] { return HasText(); } )
            .Executes( [this, pipeline, color]( RasterContext &context, Blackboard &blackboard ) {
                const auto count{ mStream.GetCount() - mWorldQuads };

                if ( count == 0 ) {
                    return;
                }

                const auto [width, height]{ InferDimensions( mResolution ) };

                context.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ static_cast<i32>( width ), static_cast<i32>( height ) } )
                    .AddRenderTarget( color, rhi::kColorBlack, rhi::LoadOp::eLoad ) );
                Draw( context, pipeline, blackboard.Get<GeomShadingModuleInfo>().mDefaultSampler, mWorldQuads, count, true );
                context.EndRender();
            } ) );
    }

    auto TextRenderModule::Draw( RasterContext &context, FGPipelineHandle pipeline, FGSamplerHandle sampler, u32 first, u32 count, bool isEncoded, u64 camera ) const -> void {
        const auto [width, height]{ InferDimensions( mResolution ) };

        context.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport( static_cast<f32>( width ), static_cast<f32>( height ) ) ) );
        mStream.Draw( context, CanvasDraw{
            .mPipeline = pipeline,
            .mSampler = sampler,
            .mFirst = first,
            .mCount = count,
            .mTargetSize = { width, height },
            .mIsEncoded = isEncoded,
            .mTexts = context.GetAddress( mRecordBuffer ),
            .mCamera = camera,
        } );
    }

    auto TextRenderModule::Upload( TransferContext &context ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        mStream.Begin();
        mGraphPayload.Begin();
        mRecords.clear();
        mTexts.Gather( mScene );

        for ( const auto &item: mTexts.GetTexts() ) {
            if ( item.mText->IsWorldText() ) {
                AddWorldText( context, item );
            }
        }

        mWorldQuads = mStream.GetCount();
        const auto [width, height]{ InferDimensions( mResolution ) };
        const auto projection{ SceneTexts::GetScreenProjection( mCamera, { width, height } ) };

        // Cards first, so one never covers another text.
        for ( const bool isCard: { true, false } ) {
            for ( const auto &item: mTexts.GetTexts() ) {
                if ( !item.mText->IsWorldText() ) {
                    AddScreenText( context, item, projection, isCard );
                }
            }
        }

        // The graphs' programs follow the records in one buffer; their address is known only once it has its size.
        const auto recordBytes{ mRecords.size() * sizeof( CanvasTextRecord ) };
        const auto programs{ mGraphPayload.Prepare( context, mRecordBuffer, recordBytes ) };

        for ( auto &record: mRecords ) {
            if ( record.mGraph.mProgram != 0 ) {
                record.mGraph.mProgram += programs - 1;
            }
        }

        mGraphPayload.Upload( context, mRecordBuffer, recordBytes );

        if ( !mRecords.empty() ) {
            context.UploadArray( mRecordBuffer, 0, mRecords );
        }

        mStream.Upload( context );

        if ( mStream.IsTruncated() && !mHasReportedCapacity ) {
            MKT_CORE_LOGGER_WARN( "The scene's text needs more than {} quads; the rest is left out.", kMaxQuads );
        }

        mHasReportedCapacity = mStream.IsTruncated();
    }

    auto TextRenderModule::AddRecord( TransferContext &context, const scene::TextComponent &text, const float4x4 &clipToWorld ) -> u32 {
        const auto material{ text.GetMaterial() };

        if ( !material || mRecords.size() >= kMaxGraphTexts ) {
            return 0;
        }

        const auto graph{ mGraphPayload.Append( context, material->GetGraph()->GetProgram() ) };

        // Without a program every output is a constant, which GetRenderColor has already.
        if ( graph.mProgram == 0 && graph.mConstantMask == 0 && graph.mConnectedMask == 0 ) {
            return 0;
        }

        mRecords.push_back( { .mClipToWorld = clipToWorld, .mGraph = graph } );
        return static_cast<u32>( mRecords.size() );
    }

    auto TextRenderModule::AddWorldText( TransferContext &context, const SceneText &item ) -> void {
        const auto steady{ SceneTexts::GetViewProjection( item, mCamera ) };

        if ( !steady ) {
            return;
        }

        const auto viewProjection{ mFilmShift * *steady };
        auto text{ mTexts.PlaceInWorld( item, viewProjection, mStream.GetFreeCount() ) };
        text.mRecord = AddRecord( context, *item.mText, glm::inverse( viewProjection ) );
        mStream.AddText( context, text );
    }

    auto TextRenderModule::AddScreenText( TransferContext &context, const SceneText &item, const float4x4 &projection, bool isCard ) -> void {
        if ( isCard && !SceneTexts::HasCard( item ) ) {
            return;
        }

        auto text{ mTexts.PlaceOnScreen( item, projection, mStream.GetFreeCount() ) };

        if ( text.mLayout->mGlyphs.empty() ) {
            return;
        }

        if ( isCard ) {
            ( void )mStream.Add( SceneTexts::MakeCard( item, text ) );
            return;
        }

        text.mRecord = AddRecord( context, *item.mText, glm::inverse( projection ) );
        mStream.AddText( context, text );
    }

    // =================================================
    // Interfaces as they were drawn
    // =================================================

    // A blur wider than this runs on an image halved until it isn't, and its result is scaled back up.
    static constexpr f32 kMaxBlurSigma{ 3.0f };
    static constexpr f32 kMinBlurSigma{ 0.1f };
    static constexpr u32 kMaxBlurHalvings{ 6 };

    // The clip mask's eight bits, as kGameUiClipSteps in base/GameUi_Clip.slang.
    static constexpr f32 kClipSteps{ 255.0f };

    GameUiReplay::GameUiReplay( RasterContext &context, GameUiBinder &binder, const GameUiTargets &targets, const uint2 size )
        : mContext{ context }, mBinder{ binder }, mTargets{ targets }, mSize{ size } {
    }

    auto GameUiReplay::Run( const GameUiSource &source ) -> void {
        MKT_BEGIN_PROFILER();

        const bool layered{ mTargets.mHasLayers && !source.mPanel && source.mList->GetLayerCount() <= kGameUiLayers };

        // A texture can only be filled through a layer; it stays pending otherwise.
        if ( source.mSavedLayer && !layered ) {
            return;
        }

        auto draw{ source.mFirstDraw };
        bool insideMask{};// Without layers, what would only make a mask image must not show.
        mLayer = 0;

        for ( const auto &command: source.mList->mCommands ) {
            switch ( command.mKind ) {
                case ui::UiCommandKind::eDraw: {
                    if ( !insideMask ) {
                        Draw( source, draw );
                    }

                    ++draw;
                    break;
                }
                case ui::UiCommandKind::eClipMask: {
                    DrawClipShape( command, draw );
                    ++draw;
                    break;
                }
                case ui::UiCommandKind::ePushLayer: {
                    if ( layered ) {
                        ++mLayer;
                        OpenTarget( GetLayer( mLayer ), false, rhi::LoadOp::eClear );
                    }
                    else {
                        insideMask |= command.mMaskLayer;
                    }

                    break;
                }
                case ui::UiCommandKind::ePopLayer: {
                    if ( layered ) {
                        --mLayer;
                    }

                    break;
                }
                case ui::UiCommandKind::eComposite: {
                    if ( layered ) {
                        Composite( source, command );
                    }

                    break;
                }
                case ui::UiCommandKind::eSaveMask: {
                    insideMask = false;

                    if ( layered ) {
                        const auto rectangle{ GetRectangle( source, command ) };
                        ApplyFilter( { .mSource = GetLayer( mLayer ), .mTarget = mTargets.mMaskImage, .mRectangle = rectangle, .mBounds = rectangle } );
                    }

                    break;
                }
                case ui::UiCommandKind::eSaveTexture: {
                    SaveTexture( source, command );
                    break;
                }
            }
        }
    }

    auto GameUiReplay::Finish() -> void {
        CloseTarget();
    }

    auto GameUiReplay::Draw( const GameUiSource &source, const u32 draw ) -> void {
        OpenTarget( GetLayer( mLayer ), source.mPanel, rhi::LoadOp::eLoad );
        mBinder.DrawTriangles( mContext, source.mPanel ? GameUiPipeline::ePanels : GameUiPipeline::eLayers, draw, mClipMask );
    }

    // A set shape starts the mask over: empty, then one where it covers. An inverse one starts it
    // full and erases what it covers. An intersecting one adds to what is there.
    auto GameUiReplay::DrawClipShape( const ui::UiDrawCommand &command, const u32 draw ) -> void {
        const bool inverse{ command.mClipOperation == ui::UiClipOperation::eSetInverse };
        const auto load{ command.mClipOperation == ui::UiClipOperation::eIntersect ? rhi::LoadOp::eLoad : rhi::LoadOp::eClear };
        const auto start{ inverse ? 1.0f / kClipSteps : 0.0f };

        OpenTarget( mTargets.mClipMask, false, load, rhi::Color{ start, 0.0f, 0.0f, 0.0f } );
        mBinder.DrawTriangles( mContext, inverse ? GameUiPipeline::eClipErase : GameUiPipeline::eClipAdd, draw, {} );
        CloseTarget();

        mContext.MakeTargetReadable( mTargets.mClipMask );
        mClipMask = mTargets.mClipMask;
    }

    // The source layer through its filters, one scratch image to the next, then onto the
    // destination. A colour filter at the end needs no image of its own: the last step applies it.
    auto GameUiReplay::Composite( const GameUiSource &source, const ui::UiDrawCommand &command ) -> void {
        const auto &list{ *source.mList };
        const auto &composite{ list.mComposites[command.mComposite] };
        const auto rectangle{ GetRectangle( source, command ) };

        if ( rectangle.z <= rectangle.x || rectangle.w <= rectangle.y ) {
            return;
        }

        auto image{ GetLayer( composite.mSource ) };
        auto lastFilter{ ui::kUiInvalidIndex };

        for ( u32 index{}; index < composite.mFilterCount; ++index ) {
            const auto &filter{ list.mFilters[composite.mFirstFilter + index] };
            const auto filterIndex{ source.mFirstFilter + composite.mFirstFilter + index };

            switch ( filter.mKind ) {
                case ui::UiFilterKind::eColor: {
                    if ( index + 1 == composite.mFilterCount ) {
                        lastFilter = filterIndex;
                        break;
                    }

                    const auto target{ GetScratch( image ) };
                    ApplyFilter( { .mSource = image, .mTarget = target, .mRectangle = rectangle, .mBounds = rectangle, .mFilter = filterIndex } );
                    image = target;
                    break;
                }
                case ui::UiFilterKind::eBlur: {
                    image = Blur( image, {}, rectangle, filter.mSigma * source.mPixelScale.y );
                    break;
                }
                case ui::UiFilterKind::eDropShadow: {
                    image = ApplyShadow( image, rectangle, filter, filterIndex, source.mPixelScale );
                    break;
                }
                case ui::UiFilterKind::eMaskImage: {
                    const auto target{ GetScratch( image ) };
                    ApplyFilter( { .mSource = image, .mTarget = target, .mRectangle = rectangle, .mBounds = rectangle, .mMode = FilterMode::eMask } );
                    image = target;
                    break;
                }
            }
        }

        const auto destination{ GetLayer( composite.mDestination ) };

        // A layer onto itself: it can't be read and drawn at once.
        if ( image.mHandle == destination.mHandle ) {
            const auto copy{ GetScratch( image ) };
            ApplyFilter( { .mSource = image, .mTarget = copy, .mRectangle = rectangle, .mBounds = rectangle } );
            image = copy;
        }

        ApplyFilter( {
            .mSource = image,
            .mTarget = destination,
            .mRectangle = rectangle,
            .mBounds = rectangle,
            .mFilter = lastFilter,
            .mClipLevel = command.mClipLevel,
            .mBlend = !composite.mReplace,
        } );
    }

    // The shadow is the image's shape in one colour, moved and blurred, with the image over it.
    auto GameUiReplay::ApplyShadow( const FGTextureHandle source, const float4 &rectangle, const ui::UiFilter &filter, const u32 filterIndex,
        const float2 &pixelScale ) -> FGTextureHandle {
        const auto shape{ GetScratch( source ) };
        ApplyFilter( {
            .mSource = source,
            .mTarget = shape,
            .mRectangle = rectangle,
            .mBounds = rectangle,
            .mOffset = -filter.mOffset * pixelScale,
            .mMode = FilterMode::eShadow,
            .mFilter = filterIndex,
        } );

        const auto shadow{ Blur( shape, source, rectangle, filter.mSigma * pixelScale.y ) };
        ApplyFilter( { .mSource = source, .mTarget = shadow, .mRectangle = rectangle, .mBounds = rectangle, .mBlend = true } );

        return shadow;
    }

    // A Gaussian in two passes, one per axis. A wide one runs on a smaller image: halving it n
    // times divides sigma by 2^n and the pixels by 4^n, and a bilinear read brings it back up.
    auto GameUiReplay::Blur( FGTextureHandle source, const FGTextureHandle keep, const float4 &rectangle, f32 sigma ) -> FGTextureHandle {
        if ( sigma < kMinBlurSigma ) {
            return source;
        }

        auto area{ rectangle };
        f32 scale{ 1.0f };

        for ( u32 halving{}; halving < kMaxBlurHalvings && sigma > kMaxBlurSigma; ++halving ) {
            const float4 half{ glm::floor( float2{ area } * 0.5f ), glm::ceil( float2{ area.z, area.w } * 0.5f ) };
            const auto target{ GetScratch( source, keep ) };

            // The centre of a half-size pixel falls between four pixels, so one bilinear read averages them.
            ApplyFilter( { .mSource = source, .mTarget = target, .mRectangle = half, .mBounds = area, .mScale = float2{ 2.0f } } );
            source = target;
            area = half;
            scale *= 0.5f;
            sigma *= 0.5f;
        }

        for ( const auto &direction: { float2{ 0.0f, 1.0f }, float2{ 1.0f, 0.0f } } ) {
            const auto target{ GetScratch( source, keep ) };
            ApplyFilter( {
                .mSource = source,
                .mTarget = target,
                .mRectangle = area,
                .mBounds = area,
                .mDirection = direction,
                .mSigma = sigma,
                .mMode = FilterMode::eBlur,
            } );
            source = target;
        }

        if ( scale < 1.0f ) {
            const auto target{ GetScratch( source, keep ) };
            ApplyFilter( { .mSource = source, .mTarget = target, .mRectangle = rectangle, .mBounds = area, .mScale = float2{ scale } } );
            source = target;
        }

        return source;
    }

    auto GameUiReplay::SaveTexture( const GameUiSource &source, const ui::UiDrawCommand &command ) -> void {
        CloseTarget();

        // A texture larger than the view keeps what fits.
        const auto end{ glm::min( uint2{ command.mScissor.z, command.mScissor.w }, mSize ) };
        const uint2 start{ command.mScissor };

        if ( end.x > start.x && end.y > start.y ) {
            mContext.CopyTarget( GetLayer( mLayer ), rhi::TextureSlice{
                .x = start.x,
                .y = start.y,
                .mWidth = end.x - start.x,
                .mHeight = end.y - start.y,
            }, source.mSavedLayer->mTexture );
        }

        source.mSavedLayer->mDrawn = true;
    }

    auto GameUiReplay::ApplyFilter( const FilterStep &step ) -> void {
        CloseTarget();

        const bool isMasked{ step.mMode == FilterMode::eMask };
        mContext.MakeTargetReadable( step.mSource );

        if ( isMasked ) {
            mContext.MakeTargetReadable( mTargets.mMaskImage );
        }

        const GameUiFilterParameters parameters{
            .mRectangle = step.mRectangle,
            .mBounds = step.mBounds,
            .mScale = step.mScale,
            .mOffset = step.mOffset,
            .mTargetSize = float2{ mSize },
            .mDirection = step.mDirection,
            .mFilter = step.mFilter,
            .mMode = static_cast<u32>( step.mMode ),
            .mClipLevel = step.mClipLevel,
            .mSigma = step.mSigma,
        };

        OpenTarget( step.mTarget, false, rhi::LoadOp::eLoad );
        mBinder.DrawFilter( mContext, step.mBlend ? GameUiPipeline::eComposite : GameUiPipeline::eFilter, parameters, step.mSource,
            isMasked ? mTargets.mMaskImage : mClipMask );
    }

    auto GameUiReplay::OpenTarget( const FGTextureHandle target, const bool depth, const rhi::LoadOp load, const rhi::Color &clear ) -> void {
        // Consecutive draws share a scope; panels' scopes have the scene's depth.
        if ( mOpen && mTarget.mHandle == target.mHandle && mOpenDepth == depth && load == rhi::LoadOp::eLoad ) {
            return;
        }

        CloseTarget();

        auto description{ RenderBeginDescription{}
            .SetRenderArea( rhi::Rect{ as<i32>( mSize.x ), as<i32>( mSize.y ) } )
            .AddRenderTarget( target, clear, load ) };

        if ( depth ) {
            description.AddDepthTarget( mTargets.mDepth, rhi::LoadOp::eLoad );
        }

        mContext.BeginRender( description );
        mContext.SetViewport( rhi::ViewportState{}
            .AddViewportAndScissorRect( rhi::Viewport( as<f32>( mSize.x ), as<f32>( mSize.y ) ) ) );

        mTarget = target;
        mOpenDepth = depth;
        mOpen = true;
    }

    auto GameUiReplay::CloseTarget() -> void {
        if ( mOpen ) {
            mContext.EndRender();
            mOpen = false;
        }
    }

    auto GameUiReplay::GetLayer( const u32 layer ) const -> FGTextureHandle {
        return layer == 0 ? mTargets.mImage : mTargets.mLayers[layer - 1];
    }

    auto GameUiReplay::GetScratch( const FGTextureHandle first, const FGTextureHandle second ) const -> FGTextureHandle {
        for ( const auto image: mTargets.mScratch ) {
            if ( image.mHandle != first.mHandle && image.mHandle != second.mHandle ) {
                return image;
            }
        }

        return mTargets.mScratch[0];
    }

    // The scissor in the image's pixels, whole ones.
    auto GameUiReplay::GetRectangle( const GameUiSource &source, const ui::UiDrawCommand &command ) const -> float4 {
        const auto start{ glm::floor( float2{ command.mScissor.x, command.mScissor.y } * source.mPixelScale ) };
        const auto end{ glm::ceil( float2{ command.mScissor.z, command.mScissor.w } * source.mPixelScale ) };

        return float4{ glm::min( start, float2{ mSize } ), glm::min( end, float2{ mSize } ) };
    }

    // =================================================
    // Interfaces of the game
    // =================================================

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

    auto GameUiModule::Prepare( const ui::UiTargetId target, const scene::World *world, const scene::Camera *camera ) -> void {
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
        graph.AddTask( task.Executes( [this]( TransferContext &ctx ) {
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
            .Executes( [this]( RasterContext &ctx ) {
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

    // =================================================
    // Interfaces of the project
    // =================================================

    GuiModule::GuiModule( rhi::RenderResolution resolution )
        : mResolution{ resolution } {
    }

    auto GuiModule::Prepare( const ViewFrame &frame ) -> void {
        mScene = frame.mWorld;
        mCamera = frame.mCamera;
        mShowsOverlays = frame.mInputs.mShowsOverlays;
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
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eClampToEdge ) );

        RegisterWorldPass( graph );
        RegisterPixelArtPasses( graph );
        RegisterOverlayPass( graph );
    }

    auto GuiModule::RegisterWorldPass( FrameGraph& graph ) -> void {
        const auto pipeline{ graph.Create( CanvasStream::DescribePipeline( "Canvas_World", rhi::Format::eBGRA8_UNORM )
            .SetDepthTest( true )
            .SetDepthFormat( rhi::Format::eD32 ) ) };

        auto render{ FGTask::Raster( "Canvas_Render", kPassGroup ) };
        mStream.DeclareReads( render );
        graph.AddTask( render
            .ColorAttachment( graph.GetData<PresentationPassData>().mColorImage )
            .DepthAttachment( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget, FGResourceAccess::eRead )
            .RunsWhen( [this] { return mScene && WorldPainter::HasWorldQuads( *mScene ); } )
            .Executes( [this, pipeline]( RasterContext& ctx, core::Blackboard& b ) {
                DrawQuads( ctx, b, pipeline, 0, mWorldQuads );
            } ) );
    }

    auto GuiModule::RegisterOverlayPass( FrameGraph& graph ) -> void {
        const auto pipeline{ graph.Create( CanvasStream::DescribePipeline( "Canvas_Overlay", rhi::Format::eBGRA8_UNORM )
            .SetDepthFormat( rhi::Format::eD32 ) ) };

        auto render{ FGTask::Raster( "Canvas_RenderOverlay", kPassGroup ) };
        mStream.DeclareReads( render );
        graph.AddTask( render
            .ColorAttachment( graph.GetData<PresentationPassData>().mColorImage )
            .DepthAttachment( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget, FGResourceAccess::eRead )
            .RunsWhen( [this] { return mScene && mScene->HasAny<scene::CanvasComponent>(); } )
            .Executes( [this, pipeline]( RasterContext& ctx, core::Blackboard& b ) {
                DrawQuads( ctx, b, pipeline, mWorldQuads, mStream.GetCount() - mWorldQuads );
            } ) );
    }

    auto GuiModule::DrawQuads( RasterContext& ctx, core::Blackboard& blackboard, const FGPipelineHandle pipeline, const core::u32 first, const core::u32 count ) -> void {
        if ( count == 0 ) {
            return;
        }

        const auto [width, height]{ InferDimensions( mResolution ) };

        ctx.BeginRender( RenderBeginDescription{}
            .SetRenderArea( rhi::Rect{ core::as<core::i32>( width ), core::as<core::i32>( height ) } )
            .AddRenderTarget( blackboard.Get<PresentationPassData>().mColorImage, rhi::Color{}, rhi::LoadOp::eLoad )
            .AddDepthTarget( blackboard.Get<PrepassModuleInfo>().mPrepassDepthTarget, rhi::LoadOp::eLoad ) );

        ctx.SetViewport( rhi::ViewportState{}
            .AddViewportAndScissorRect( rhi::Viewport( core::as<float>( width ), core::as<float>( height ) ) ) );

        mStream.Draw( ctx, CanvasDraw{
            .mPipeline = pipeline,
            .mSampler = mSampler,
            .mFirst = first,
            .mCount = count,
            .mTargetSize = { width, height },
        } );

        ctx.EndRender();
    }

    // Every block of the screen's pixels takes the color in its middle, from a copy of the image. Sprites already stand on
    // the blocks ( Camera::SnapToPixels ), so each of their pixels fills one.
    auto GuiModule::RegisterPixelArtPasses( FrameGraph& graph ) -> void {
        const auto dimensions{ rhi::GetRenderDimensions( mResolution ) };
        const auto image{ graph.GetData<PresentationPassData>().mColorImage };
        const auto isPixelArt{ [this] { return mCamera && mCamera->GetPixelSize() > 1; } };

        const auto copy{ graph.CreateTransient( FGTextureDescription{}
            .SetName( "PixelArt_Copy" )
            .SetWidth( dimensions.x )
            .SetHeight( dimensions.y )
            .SetFormat( rhi::Format::eBGRA8_UNORM )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::CopyDest ) ) };

        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "PixelArt_Blocks" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .AddColorFormat( rhi::Format::eBGRA8_UNORM )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "PixelArt_Frag.slang", FGStageType::ePixel ) ) };

        graph.AddTask( FGTask::Transfer( "PixelArt_Copy", kPassGroup )
            .CopySource( image )
            .CopyDestination( copy )
            .RunsWhen( isPixelArt )
            .Executes( [image, copy, dimensions]( TransferContext& ctx, core::Blackboard& ) {
                const rhi::TextureSlice slice{ .mWidth = dimensions.x, .mHeight = dimensions.y, .mDepth = 1 };
                ctx.CopyTexture( image, slice, copy, slice );
            } ) );

        graph.AddTask( FGTask::Raster( "PixelArt_Blocks", kPassGroup )
            .Reads( copy )
            .ColorAttachment( image )
            .RunsWhen( isPixelArt )
            .Executes( [this, pipeline, image, copy, dimensions]( RasterContext& ctx, core::Blackboard& ) {
                // Matches PixelArt_Frag DrawParams.
                struct Parameters {
                    core::float2 mSize{};
                    core::f32 mBlock{};
                    core::u32 mImage{};
                };

                const core::float2 size{ dimensions };
                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ core::as<core::i32>( dimensions.x ), core::as<core::i32>( dimensions.y ) } )
                    .AddRenderTarget( image, rhi::Color{}, rhi::LoadOp::eLoad ) );
                ctx.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport( size.x, size.y ) ) );
                ctx.Bind( pipeline );
                ctx.SetParameters( Parameters{
                    .mSize = size,

                    // The image can have another size than the view it is shown in.
                    .mBlock = core::as<core::f32>( mCamera->GetPixelSize() ) * size.y / mCamera->GetViewPort().second,
                    .mImage = ctx.GetSRV( copy ),
                } );
                ctx.Draw( 3 );
                ctx.EndRender();
            } ) );
    }

    auto GuiModule::Upload( TransferContext& ctx ) -> void {
        mStream.Begin();
        mWorldQuads = 0;

        if ( !mScene ) {
            return;
        }

        // Render targets can have a fixed resolution and be displayed in a
        // differently shaped viewport. Use the displayed camera dimensions
        // so the final image keeps the same UI scale on both axes.
        const auto [targetWidth, targetHeight]{ InferDimensions( mResolution ) };
        core::float2 viewportSize{ targetWidth, targetHeight };
        CanvasStreamSink sink{ ctx, mStream };

        if ( mCamera ) {
            const auto [width, height]{ mCamera->GetViewPort() };
            viewportSize = { width, height };
            mPainter.PaintWorld( sink, *mScene, *mCamera );
        }

        mWorldQuads = mStream.GetCount();

        if ( mShowsOverlays ) {
            mPainter.PaintScreen( sink, *mScene, viewportSize );
        }

        if ( mStream.IsTruncated() && !mReportedCapacity ) {
            MKT_CORE_LOGGER_WARN( "Canvas exceeded {} quads; excess elements were skipped.", kMaxQuads );
        }

        mReportedCapacity = mStream.IsTruncated();

        mStream.Upload( ctx );
    }

}// namespace mikoto::graphics
