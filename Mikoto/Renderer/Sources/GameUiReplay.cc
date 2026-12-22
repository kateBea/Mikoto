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

#include <Renderer/ForwardRenderer/Passes/GameUiReplay.hh>

namespace mikoto::renderer {

    using namespace core;

    // A blur wider than this runs on an image halved until it isn't, and its result is scaled back up.
    static constexpr f32 kMaxBlurSigma{ 3.0f };
    static constexpr f32 kMinBlurSigma{ 0.1f };
    static constexpr u32 kMaxBlurHalvings{ 6 };

    static constexpr u32 kFilterVertices{ 6 };

    // The clip mask's eight bits, as kGameUiClipSteps in base/GameUi_Clip.slang.
    static constexpr f32 kClipSteps{ 255.0f };

    GameUiReplay::GameUiReplay( RasterContext &context, const GameUiResources &resources, const uint2 size )
        : mContext{ context }, mResources{ resources }, mSize{ size } {
    }

    auto GameUiReplay::Run( const GameUiSource &source ) -> void {
        MKT_BEGIN_PROFILER();

        const bool layered{ mResources.mHasLayers && !source.mPanel && source.mList->GetLayerCount() <= kGameUiLayers };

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
                        Draw( source, command, draw );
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
                        ApplyFilter( { .mSource = GetLayer( mLayer ), .mTarget = mResources.mMaskImage, .mRectangle = rectangle, .mBounds = rectangle } );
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

    // Mirrored by GameUiParameters in base/GameUi_Helpers.slang.
    struct DrawParameters {
        SPointer mVertices{};
        SPointer mIndices{};
        SPointer mDraws{};
        SPointer mGradients{};
        u32 mDraw{};
        u32 mSampler{};
        u32 mClipMask{};
        u32 mPadding{};
    };

    auto GameUiReplay::DrawTriangles( const u32 draw, const u32 indexCount ) -> void {
        mContext.SetParameters( DrawParameters{
            .mVertices = mContext.GetAddress( mResources.mVertices ),
            .mIndices = mContext.GetAddress( mResources.mIndices ),
            .mDraws = mContext.GetAddress( mResources.mDraws ),
            .mGradients = mContext.GetAddress( mResources.mGradients ),
            .mDraw = draw,
            .mSampler = mContext.GetSampler( mResources.mSampler ),
            .mClipMask = mClipMaskId,
        } );
        mContext.Draw( indexCount );
    }

    auto GameUiReplay::Draw( const GameUiSource &source, const ui::UiDrawCommand &command, const u32 draw ) -> void {
        OpenTarget( GetLayer( mLayer ), source.mPanel, rhi::LoadOp::eLoad );
        mContext.Bind( source.mPanel ? mResources.mPanelPipeline : mResources.mLayerPipeline );
        DrawTriangles( draw, command.mIndexCount );
    }

    // A set shape starts the mask over: empty, then one where it covers. An inverse one starts it
    // full and erases what it covers. An intersecting one adds to what is there.
    auto GameUiReplay::DrawClipShape( const ui::UiDrawCommand &command, const u32 draw ) -> void {
        const bool inverse{ command.mClipOperation == ui::UiClipOperation::eSetInverse };
        const auto load{ command.mClipOperation == ui::UiClipOperation::eIntersect ? rhi::LoadOp::eLoad : rhi::LoadOp::eClear };
        const auto start{ inverse ? 1.0f / kClipSteps : 0.0f };

        OpenTarget( mResources.mClipMask, false, load, rhi::Color{ start, 0.0f, 0.0f, 0.0f } );
        mContext.Bind( inverse ? mResources.mClipErasePipeline : mResources.mClipAddPipeline );
        DrawTriangles( draw, command.mIndexCount );
        CloseTarget();

        mClipMaskId = mContext.SampleTarget( mResources.mClipMask );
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
        // Mirrored by GameUiFilterParameters in base/GameUiFilter_Helpers.slang.
        struct Parameters {
            float4 mRectangle{};
            float4 mBounds{};
            float2 mScale{};
            float2 mOffset{};
            float2 mTargetSize{};
            float2 mDirection{};
            SPointer mFilters{};
            u32 mFilter{};
            u32 mMode{};
            u32 mSource{};
            u32 mSecond{};
            u32 mSampler{};
            u32 mClipLevel{};
            f32 mSigma{};
            u32 mPadding{};
        };

        CloseTarget();

        Parameters parameters{
            .mRectangle = step.mRectangle,
            .mBounds = step.mBounds,
            .mScale = step.mScale,
            .mOffset = step.mOffset,
            .mTargetSize = float2{ mSize },
            .mDirection = step.mDirection,
            .mFilters = mContext.GetAddress( mResources.mFilters ),
            .mFilter = step.mFilter,
            .mMode = static_cast<u32>( step.mMode ),
            .mSource = mContext.SampleTarget( step.mSource ),
            .mSecond = step.mMode == FilterMode::eMask ? mContext.SampleTarget( mResources.mMaskImage ) : mClipMaskId,
            .mSampler = mContext.GetSampler( mResources.mSampler ),
            .mClipLevel = step.mClipLevel,
            .mSigma = step.mSigma,
        };

        OpenTarget( step.mTarget, false, rhi::LoadOp::eLoad );
        mContext.Bind( step.mBlend ? mResources.mCompositePipeline : mResources.mFilterPipeline );
        mContext.SetParameters( parameters );
        mContext.Draw( kFilterVertices );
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
            description.AddDepthTarget( mResources.mDepth, rhi::LoadOp::eLoad );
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
        return layer == 0 ? mResources.mImage : mResources.mLayers[layer - 1];
    }

    auto GameUiReplay::GetScratch( const FGTextureHandle first, const FGTextureHandle second ) const -> FGTextureHandle {
        for ( const auto image: mResources.mScratch ) {
            if ( image.mHandle != first.mHandle && image.mHandle != second.mHandle ) {
                return image;
            }
        }

        return mResources.mScratch[0];
    }

    // The scissor in the image's pixels, whole ones.
    auto GameUiReplay::GetRectangle( const GameUiSource &source, const ui::UiDrawCommand &command ) const -> float4 {
        const auto start{ glm::floor( float2{ command.mScissor.x, command.mScissor.y } * source.mPixelScale ) };
        const auto end{ glm::ceil( float2{ command.mScissor.z, command.mScissor.w } * source.mPixelScale ) };

        return float4{ glm::min( start, float2{ mSize } ), glm::min( end, float2{ mSize } ) };
    }

}// namespace mikoto::renderer
