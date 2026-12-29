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

#include <Assets/FontFactory.hh>
#include <Assets/AssetRegistryService.hh>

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

    // Widgets with options: dropdowns and lists.
    enum class TextPlacement : core::u8 {
        eTopLeft,
        eCentred,
        eLeft
    };

    // Option text starts this many canvas pixels in from the left of its row.
    static constexpr core::f32 kControlPadding{ 12.0f };
    // The arrow square of a dropdown is its colour at this brightness.
    static constexpr core::f32 kShadeScale{ 0.7f };
    static constexpr core::float3 kWellColor{ 0.11f, 0.12f, 0.14f };
    // What sliders and switched-off toggles are filled with.
    static constexpr core::float3 kTrackColor{ 0.18f, 0.18f, 0.18f };
    static constexpr core::f32 kDisabledOpacity{ 0.45f };
    static constexpr core::float4 kLabelColor{ 1.0f, 1.0f, 1.0f, 1.0f };
    static constexpr core::float4 kChosenColor{ 1.0f, 0.82f, 0.45f, 1.0f };
    // Open Sans has no arrow glyphs; a caret and a v read as up and down at label sizes.
    static constexpr eastl::string_view kArrowDown{ "v" };
    static constexpr eastl::string_view kArrowUp{ "^" };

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

            const auto commands{ canvas.GetCommands() };
            // Drawing and input share the same hierarchy and transforms. Child
            // anchors are relative to their parent, not the full viewport.
            const auto drawElement = [&]( const CanvasResolvedElement& element, bool popup ) {
                const auto& command{ commands[element.mCommandIndex] };

                const auto rect{ element.mRect };
                const auto transform{ projection * element.mLocalToCanvas };

                const auto fade{ [&]( core::float4 color ) {
                    color.a *= element.mEnabled ? 1.0f : kDisabledOpacity;
                    return color;
                } };

                const auto emit = [&]( const CanvasRect& r, const core::float4& color, float rounding = 0.0f, float stroke = 0.0f ) -> CanvasQuad* {
                    if ( r.mSize.x <= 0.0f || r.mSize.y <= 0.0f ) {
                        return nullptr;
                    }

                    auto* quad{ mStream.AddRectangle( transform, r, fade( color ) ) };

                    if ( quad ) {
                        quad->mRounding = rounding;
                        quad->mStroke = stroke;
                    }

                    return quad;
                };

                // Text in a box: canvas text from its top left, control labels centred, options from
                // the left after the padding; both vertically centred.
                const auto emitText = [&]( eastl::string_view text, CanvasRect box, TextPlacement placement, core::float4 textColor ) {
                    if ( text.empty() ) {
                        return;
                    }

                    auto font = command.mFont;

                    if ( font.IsEmpty() ) {
                        if ( mDefaultFont.IsEmpty() ) {
                            mDefaultFont = asset::AssetRegistryService::Get()->LoadNow<asset::Font>( filesystem::Path{ "Resources/Fonts/Open_Sans/static/OpenSans-Regular.ttf" } ).GetResource();
                        }

                        font = mDefaultFont;
                    }

                    if ( font.IsEmpty() ) {
                        return;
                    }

                    eastl::vector<core::u32> points;
                    text::ForEachUtf8CodePoint( text, [&]( core::u32 point ) {
                        points.push_back( point );
                    } );

                    const std::span<const core::u32> codepoints{ points.data(), points.size() };
                    asset::FontFactory::Get()->EnsureGlyphs( *font, { codepoints.data(), codepoints.size() } );

                    const auto layout = text::LayoutText(
                        *font, codepoints,
                        { command.mFontSize, 0, 1, text::Alignment::eLeft, true },
                        mStream.GetFreeCount() );

                    const auto extent{ layout.mMaximum - layout.mMinimum };
                    const auto origin = placement == TextPlacement::eTopLeft ? box.mPosition
                                      : placement == TextPlacement::eCentred
                                          ? box.mPosition + ( box.mSize - extent ) * 0.5f - layout.mMinimum
                                          : core::float2{ box.mPosition.x + kControlPadding - layout.mMinimum.x,
                                                          box.mPosition.y + ( box.mSize.y - extent.y ) * 0.5f - layout.mMinimum.y };

                    // Canvases give the outline in pixels, as they do the font size.
                    mStream.AddText( ctx, CanvasText{
                        .mFont = font.GetPtr(),
                        .mLayout = &layout,
                        .mTransform = transform * glm::translate( core::float4x4{ 1.0f }, core::float3{ origin, 0.0f } ),
                        .mSize = command.mFontSize,
                        .mStyle = {
                            .mColor = fade( textColor ),
                            .mOutlineColor = command.mOutlineColor,
                            .mOutlineWidth = command.mFontSize > 0.0f ? command.mOutlineWidth / command.mFontSize : 0.0f,
                        },
                    } );
                };

                core::float4 color{ command.mColor.mR, command.mColor.mG, command.mColor.mB, command.mColor.mA };
                // Feedback changes RGB only: a translucent widget keeps its
                // authored coverage while responding to pointer interaction.
                if ( element.mEnabled && command.mInteractable ) {
                    if ( command.mPressed ) {
                        color = core::float4{ core::float3{ color } * 0.75f, color.a };
                    }
                    else if ( command.mHovered ) {
                        color = core::float4{ glm::mix( core::float3{ color }, core::float3{ 1 }, 0.18f ), color.a };
                    }
                }

                if ( popup ) {
                    // An open dropdown's options, in a list hanging below its box.
                    const auto rowHeight{ command.GetRowHeight() };
                    const auto options{ command.GetOptionCount() };
                    const CanvasRect list{ { rect.mPosition.x, rect.mPosition.y + rect.mSize.y }, { rect.mSize.x, rowHeight * options } };
                    emit( list, core::float4{ kWellColor, 1 }, command.mRounding );

                    for ( core::i32 option{}; option < options; ++option ) {
                        const CanvasRect line{ { list.mPosition.x, list.mPosition.y + option * rowHeight }, { list.mSize.x, rowHeight } };

                        if ( option == command.mHighlighted ) {
                            emit( line, command.mColor.mA > 0 ? core::float4{ command.mColor.mR, command.mColor.mG, command.mColor.mB, 1 } : core::float4{ 1 } );
                        }

                        emitText( command.GetOption( option ), line, TextPlacement::eLeft,
                            option == command.mSelected ? kChosenColor : kLabelColor );
                    }

                    return;
                }

                switch ( command.mType ) {
                    case CanvasCommandType::eQuad:
                        emit( rect, color, command.mRounding );
                        break;

                    case CanvasCommandType::eRect:
                        emit( rect, color, command.mRounding, command.mThickness );
                        break;

                    case CanvasCommandType::eSprite:
                        if ( const auto texture{ command.GetTexture() } ) {
                            if ( auto* quad{ emit( rect, color, command.mRounding ) } ) {
                                quad->mKind = CanvasQuadKind::eSprite;
                                quad->mTexture = mStream.ResolveTexture( ctx, texture );
                            }
                        }

                        break;

                    case CanvasCommandType::eLine: {
                        const auto delta = command.mEnd - command.mStart;
                        const float length = glm::length( delta );

                        if ( length <= 0 || command.mThickness <= 0 ) {
                            break;
                        }

                        const auto normal = core::float2{ -delta.y, delta.x } / length * command.mThickness * 0.5f;
                        CanvasQuad q{};

                        const core::float2 points[]{
                            command.mStart - normal,
                            command.mEnd - normal,
                            command.mEnd + normal,
                            command.mStart + normal
                        };

                        for ( int i = 0; i < 4; ++i ) {
                            q.mPositions[i] = transform * core::float4{ points[i], 0, 1 };
                        }

                        q.mColor = fade( color );
                        q.mSize = { length, command.mThickness };

                        mStream.Add( q );
                        break;
                    }

                    case CanvasCommandType::eButton:
                        emit( rect, color, command.mRounding );
                        break;

                    case CanvasCommandType::eToggle:
                        emit( rect,
                            command.mValue > 0.5f ? color : core::float4{ kTrackColor, color.a },
                            command.mRounding );
                        break;

                    case CanvasCommandType::eSlider: {
                        emit( rect, core::float4{ kTrackColor, color.a } );
                        emit( { rect.mPosition, { rect.mSize.x * glm::clamp( command.mValue, 0.0f, 1.0f ), rect.mSize.y } }, color );
                        const core::f32 knobWidth{ glm::min( 8.0f, rect.mSize.x ) };
                        const core::f32 knobPosition{ glm::clamp( command.mValue, 0.0f, 1.0f ) * glm::max( 0.0f, rect.mSize.x - knobWidth ) };

                        // Soften the handle corners while keeping the existing drag area and travel.
                        const core::f32 knobRounding{ glm::min( 3.0f, glm::min( knobWidth, rect.mSize.y ) * 0.5f ) };
                        emit( { { knobPosition, 0 }, { knobWidth, rect.mSize.y } },
                            core::float4{ 1, 1, 1, color.a }, knobRounding );
                        break;
                    }

                    case CanvasCommandType::eDropdown: {
                        // The box, the chosen option, and a darker square with an arrow at the right.
                        const core::f32 arrowWidth{ glm::min( rect.mSize.y, rect.mSize.x * 0.5f ) };
                        emit( rect, color, command.mRounding );
                        emit( { { rect.mPosition.x + rect.mSize.x - arrowWidth, rect.mPosition.y }, { arrowWidth, rect.mSize.y } },
                            core::float4{ core::float3{ color } * kShadeScale, color.a }, command.mRounding );
                        emitText( command.GetOption( command.mSelected ), { rect.mPosition, { rect.mSize.x - arrowWidth, rect.mSize.y } },
                            TextPlacement::eLeft, kLabelColor * core::float4{ 1, 1, 1, color.a } );
                        emitText( command.mExpanded ? kArrowUp : kArrowDown, { { rect.mPosition.x + rect.mSize.x - arrowWidth, rect.mPosition.y }, { arrowWidth, rect.mSize.y } },
                            TextPlacement::eCentred, kLabelColor * core::float4{ 1, 1, 1, color.a } );
                        break;
                    }

                    case CanvasCommandType::eList: {
                        // A dark well with one row per visible option; the chosen one is filled.
                        emit( rect, core::float4{ kWellColor, color.a }, command.mRounding );
                        const auto rowHeight{ command.GetRowHeight() };
                        const auto rows{ glm::min( command.GetVisibleRows( rect.mSize.y ), command.GetOptionCount() - command.mScroll ) };

                        for ( core::i32 row{}; row < rows; ++row ) {
                            const auto option{ command.mScroll + row };
                            const CanvasRect line{ { rect.mPosition.x, rect.mPosition.y + row * rowHeight }, { rect.mSize.x, rowHeight } };

                            if ( option == command.mSelected ) {
                                emit( line, color, command.mRounding );
                            }

                            emitText( command.GetOption( option ), line, TextPlacement::eLeft, kLabelColor * core::float4{ 1, 1, 1, color.a } );
                        }

                        break;
                    }

                    default:
                        break;
                }

                // Mouse press/hover feedback does not need a persistent focus ring.
                if ( canvas.HasNavigationFocus() && command.mFocused && element.mEnabled && command.mInteractable ) {
                    emit( rect, core::float4{ 1, 0.8f, 0.25f, 1 }, command.mRounding, 2 );
                }

                if ( command.mType == CanvasCommandType::eText ) {
                    emitText( command.mText, rect, TextPlacement::eTopLeft, color );
                }
                else if ( command.mType >= CanvasCommandType::eButton && command.mType <= CanvasCommandType::eSlider ) {
                    emitText( command.mText, rect, TextPlacement::eCentred, core::float4{ 1, 1, 1, color.a } );
                }
            };

            const CanvasResolvedElement* open{};

            for ( const auto& element: canvas.GetResolvedElements( rootSize ) ) {
                if ( !element.mVisible ) {
                    continue;
                }

                drawElement( element, false );

                if ( commands[element.mCommandIndex].mExpanded ) {
                    open = &element;
                }
            }

            // An open dropdown's list draws last, over the canvas's other widgets.
            if ( open ) {
                drawElement( *open, true );
            }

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
