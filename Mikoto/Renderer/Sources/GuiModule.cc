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
        mBuffer = graph.Create( FGBufferDescription{}
            .SetName( "Canvas_Quads" )
            .SetSizeBytes( kMaxQuads * sizeof( Quad ) )
            .SetHeapType( renderer::rhi::HeapType::eDeviceLocal )
            .SetUsage( renderer::rhi::BufferUsageFlagsBits::Structured | renderer::rhi::BufferUsageFlagsBits::CopyDest ) );

        // Build one ordered stream before drawing; the frame graph orders its
        // transfer write before either canvas pipeline reads the buffer.
        graph.AddTask( FGTask::Transfer( "Canvas_Upload" )
            .CopyDestination( mBuffer )
            .Executes( [this]( TransferContext& ctx, core::Blackboard& ) {
                Upload( ctx );
            } ) );
    }

    auto GuiModule::RegisterRenderPass( FrameGraph& graph ) -> void {
        mSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Canvas_Sampler" )
            .SetFilter( renderer::rhi::SamplerFilter::eLinear )
            .SetWrap( renderer::rhi::SamplerWrapMode::eClampToEdge ) );

        auto pipeline = FGPipelineDescription{}
            .SetName( "Canvas_World" )
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetCullMode( renderer::rhi::CullMode::eNone )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
            .SetBlendEnable( true )
            .SetDepthTest( true )
            .SetDepthWrite( false )
            .SetDepthFormat( renderer::rhi::Format::eD32 )
            .AddColorFormat( renderer::rhi::Format::eBGRA8_UNORM )
            .PushShader( "Canvas_Vert.slang", FGStageType::eVertex )
            .PushShader( "Canvas_Frag.slang", FGStageType::ePixel );

        const auto worldPipeline = graph.Create( pipeline );
        const auto overlayPipeline = graph.Create( pipeline
            .SetName( "Canvas_Overlay" )
            .SetDepthTest( false ) );

        graph.AddTask( FGTask::Raster( "Canvas_Render" )
            .Reads( FGPipelineStage::eVertexShader, mBuffer )
            .Reads( mBuffer )
            .ColorAttachment( graph.GetData<PresentationPassData>().mColorImage )
            .DepthAttachment( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget, FGResourceAccess::eRead )
            .Executes( [this, worldPipeline, overlayPipeline]( RasterContext& ctx, core::Blackboard& b ) {
                if ( mQuads.empty() ) {
                    return;
                }

                const auto [width, height]{ InferDimensions( mResolution ) };

                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( renderer::rhi::Rect{ core::as<core::i32>( width ), core::as<core::i32>( height ) } )
                    .AddRenderTarget( b.Get<PresentationPassData>().mColorImage, renderer::rhi::Color{}, renderer::rhi::LoadOp::eLoad )
                    .AddDepthTarget( b.Get<PrepassModuleInfo>().mPrepassDepthTarget, renderer::rhi::LoadOp::eLoad ) );

                ctx.SetViewport( renderer::rhi::ViewportState{}
                    .AddViewportAndScissorRect( renderer::rhi::Viewport( core::as<float>( width ), core::as<float>( height ) ) ) );

                struct Parameters {
                    SPointer mQuads;
                    core::u32 mSampler;
                    core::u32 mOffset;
                } params{
                    .mQuads = ctx.GetAddress( mBuffer ),
                    .mSampler = ctx.GetSampler( mSampler ),
                    .mOffset = 0,
                };

                if ( mWorldQuads ) {
                    ctx.Bind( worldPipeline );
                    ctx.SetParameters( params );
                    ctx.Draw( 6, mWorldQuads );
                }

                if ( mQuads.size() > mWorldQuads ) {
                    params.mOffset = mWorldQuads;

                    ctx.Bind( overlayPipeline );
                    ctx.SetParameters( params );
                    ctx.Draw( 6, core::as<core::u32>( mQuads.size() ) - mWorldQuads );
                }

                ctx.EndRender();
            } ) );
    }

    // Sprites and tile maps: textured quads on their actors' XY planes, drawn before
    // the world canvases with the same pipeline ( depth tested against the scene, no depth
    // writes ), by sorting order, then far to near.
    template<typename TextureID>
    auto GuiModule::EmitSprites( TextureID &&textureID, bool &truncated ) -> void {
        if ( !mCamera ) {
            return;
        }

        struct SpriteQuad {
            core::i32 mOrder{};
            core::f32 mDistance{};
            core::float4x4 mWorld{ 1.0f };
            core::float4 mRect{};// left, bottom, right, top in the actor's space
            core::float4 mUv{};
            core::float4 mColor{ 1.0f };
            rhi::TextureHandle mTexture{};
        };

        const auto viewProjection{ mCamera->GetViewProjection() };
        eastl::vector<SpriteQuad> sprites{};

        const auto distanceOf = [&]( const core::float4x4 &world, core::float2 point ) {
            const auto clip{ viewProjection * world * core::float4{ point, 0.0f, 1.0f } };
            return clip.w;
        };

        const auto textureOf = [&]( const scene::SpriteSheet &sheet ) -> rhi::TextureHandle {
            const auto &handle{ sheet.GetTexture() };

            if ( !handle ) {
                return {};
            }

            const auto resource{ handle.GetIfReady() };
            return resource ? resource->GetResource() : rhi::TextureHandle{};
        };

        auto &registry{ mScene->GetRegistry() };

        for ( const auto [entity, sprite, transform, tag]: registry.view<scene::SpriteRendererComponent, scene::TransformComponent, scene::TagComponent>().each() ) {
            const auto *frame{ tag.IsActive() ? sprite.GetCurrentFrame() : nullptr };
            const auto sheet{ frame ? sprite.GetSheet() : nullptr };
            const auto texture{ sheet ? textureOf( *sheet ) : rhi::TextureHandle{} };

            if ( !texture ) {
                continue;
            }

            // PixelsPerUnit pixels to a metre, around the pivot; flips swap the texture's edges.
            const auto size{ frame->mPixels / eastl::max( sprite.mPixelsPerUnit, 0.001f ) };
            const core::float2 lowerLeft{ -sprite.mPivot * size };
            auto uv{ frame->mUv };

            if ( sprite.mFlipX ) {
                eastl::swap( uv.x, uv.z );
            }

            if ( sprite.mFlipY ) {
                eastl::swap( uv.y, uv.w );
            }

            const auto &world{ transform.GetWorldTransform() };
            sprites.push_back( { .mOrder = sprite.mSortingOrder, .mDistance = distanceOf( world, lowerLeft + size * 0.5f ), .mWorld = world,
                .mRect = { lowerLeft.x, lowerLeft.y, lowerLeft.x + size.x, lowerLeft.y + size.y }, .mUv = uv, .mColor = sprite.mColor, .mTexture = texture } );
        }

        for ( const auto [entity, tilemap, transform, tag]: registry.view<scene::TilemapComponent, scene::TransformComponent, scene::TagComponent>().each() ) {
            const auto sheet{ tag.IsActive() ? tilemap.GetSheet() : nullptr };
            const auto texture{ sheet ? textureOf( *sheet ) : rhi::TextureHandle{} };

            if ( !texture ) {
                continue;
            }

            const auto &world{ transform.GetWorldTransform() };
            const auto cell{ tilemap.mCellSize };

            for ( core::i32 y{}; y < tilemap.GetHeight(); ++y ) {
                for ( core::i32 x{}; x < tilemap.GetWidth(); ++x ) {
                    const auto symbol{ tilemap.GetTile( x, y ) };
                    const auto *legend{ symbol == ' ' ? nullptr : tilemap.FindLegend( symbol ) };
                    const auto *frame{ legend ? sheet->Find( legend->mFrame ) : nullptr };

                    if ( frame == nullptr ) {
                        continue;
                    }

                    const core::float2 lowerLeft{ static_cast<core::f32>( x ) * cell, static_cast<core::f32>( y ) * cell };
                    sprites.push_back( { .mOrder = tilemap.mSortingOrder, .mDistance = distanceOf( world, lowerLeft + cell * 0.5f ), .mWorld = world,
                        .mRect = { lowerLeft.x, lowerLeft.y, lowerLeft.x + cell, lowerLeft.y + cell }, .mUv = frame->mUv, .mColor = tilemap.mColor, .mTexture = texture } );
                }
            }
        }

        eastl::sort( sprites.begin(), sprites.end(), []( const SpriteQuad &a, const SpriteQuad &b ) {
            return a.mOrder != b.mOrder ? a.mOrder < b.mOrder : a.mDistance > b.mDistance;
        } );

        for ( const auto &sprite: sprites ) {
            if ( mQuads.size() >= kMaxQuads ) {
                truncated = true;
                return;
            }

            const auto transform{ viewProjection * sprite.mWorld };

            // The canvas's corner order: top left, top right, bottom right, bottom left.
            const core::float2 corners[4]{ { sprite.mRect.x, sprite.mRect.w }, { sprite.mRect.z, sprite.mRect.w }, { sprite.mRect.z, sprite.mRect.y }, { sprite.mRect.x, sprite.mRect.y } };
            Quad quad{};

            for ( i32 index{}; index < 4; ++index ) {
                quad.mPositions[index] = transform * core::float4{ corners[index], 0.0f, 1.0f };
            }

            quad.mColor = sprite.mColor;
            quad.mUV = sprite.mUv;
            quad.mSize = { sprite.mRect.z - sprite.mRect.x, sprite.mRect.w - sprite.mRect.y };
            quad.mKind = kSpriteQuadKind;
            quad.mTexture = textureID( sprite.mTexture );
            mQuads.push_back( quad );
        }
    }

    auto GuiModule::Upload( TransferContext& ctx ) -> void {
        mQuads.clear();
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

        bool truncated{};
        ankerl::unordered_dense::map<const renderer::rhi::ITexture*, core::u32> textures{};

        const auto textureID = [&]( renderer::rhi::TextureHandle texture ) {
            const auto [entry, inserted] = textures.try_emplace( texture.GetPtr(), 0 );

            if ( inserted ) {
                entry->second = ctx.GetExternalSRV( texture );
            }

            return entry->second;
        };

        // Render targets can have a fixed resolution and be displayed in a
        // differently shaped viewport. Use the displayed camera dimensions
        // so the final image keeps the same UI scale on both axes.
        const auto [targetWidth, targetHeight]{ InferDimensions( mResolution ) };
        core::float2 viewportSize{ targetWidth, targetHeight };

        if ( mCamera ) {
            const auto [width, height]{ mCamera->GetViewPort() };
            viewportSize = { width, height };
        }

        EmitSprites( textureID, truncated );
        mWorldQuads = core::as<core::u32>( mQuads.size() );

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

                const auto emit = [&]( CanvasRect r, core::float4 color, core::u32 kind,
                                      renderer::rhi::TextureHandle texture = {}, core::float4 uv = { 0, 0, 1, 1 },
                                      float range = 0, float rounding = 0, float stroke = 0 ) {
                    if ( mQuads.size() >= kMaxQuads ) {
                        truncated = true;
                        return;
                    }

                    if ( r.mSize.x <= 0 || r.mSize.y <= 0 ) {
                        return;
                    }

                    Quad q{};

                    const core::float2 points[4]{
                        r.mPosition,
                        r.mPosition + core::float2{ r.mSize.x, 0 },
                        r.mPosition + r.mSize,
                        r.mPosition + core::float2{ 0, r.mSize.y }
                    };

                    for ( i32 i{}; i < 4; ++i ) {
                        q.mPositions[i] = transform * core::float4{ points[i], 0, 1 };
                    }

                    q.mColor = color;

                    if ( !element.mEnabled ) {
                        q.mColor.a *= 0.45f;
                    }

                    q.mUV = uv;
                    q.mSize = r.mSize;
                    q.mKind = kind;
                    q.mTexture = texture.IsEmpty() ? 0 : textureID( texture );
                    q.mDistanceRange = range;
                    q.mRounding = rounding;
                    q.mStroke = stroke;

                    mQuads.push_back( q );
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

                    // Reserve an underlay and fill together so capacity cannot
                    // leave the final outlined glyph as a dark silhouette only.
                    const core::usize quadsPerGlyph{ command.mOutlineWidth > 0.0f ? 2u : 1u };
                    const auto layout = text::LayoutText(
                        *font, codepoints,
                        { command.mFontSize, 0, 1, text::Alignment::eLeft, true },
                        ( kMaxQuads - mQuads.size() ) / quadsPerGlyph );
                    truncated |= layout.mTruncated;

                    const auto extent{ layout.mMaximum - layout.mMinimum };
                    const auto origin = placement == TextPlacement::eTopLeft ? box.mPosition
                                      : placement == TextPlacement::eCentred
                                          ? box.mPosition + ( box.mSize - extent ) * 0.5f - layout.mMinimum
                                          : core::float2{ box.mPosition.x + kControlPadding - layout.mMinimum.x,
                                                          box.mPosition.y + ( box.mSize.y - extent.y ) * 0.5f - layout.mMinimum.y };

                    for ( const auto& glyphQuad: layout.mGlyphs ) {
                        const auto& glyph = font->GetGlyph( glyphQuad.mCodepoint );
                        const auto atlas = font->GetAtlas( glyph.mAtlasPage );

                        if ( atlas.IsEmpty() ) {
                            continue;
                        }

                        const auto bounds = glyph.mAtlasBounds;
                        const core::float4 uv{
                            bounds.x / atlas->GetWidth(), bounds.w / atlas->GetHeight(),
                            bounds.z / atlas->GetWidth(), bounds.y / atlas->GetHeight()
                        };

                        if ( glyph.mImageType == GlyphImageType::eOutline && command.mOutlineWidth > 0.0f ) {
                            // The existing MSDF shader expands coverage in screen pixels.
                            // Draw the dark silhouette first, then the unchanged fill;
                            // color emoji keep their intrinsic bitmap coverage.
                            auto outlineColor{ command.mOutlineColor };
                            outlineColor.a *= textColor.a;
                            emit( { origin + glyphQuad.mPosition, glyphQuad.mSize }, outlineColor,
                                2, atlas, uv, font->GetDistanceRange(), 0, command.mOutlineWidth );
                        }

                        emit( { origin + glyphQuad.mPosition, glyphQuad.mSize },
                            textColor,
                            glyph.mImageType == GlyphImageType::eColor ? 3 : 2, atlas, uv, font->GetDistanceRange() );
                    }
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
                    emit( list, core::float4{ kWellColor, 1 }, 0, {}, { 0, 0, 1, 1 }, 0, command.mRounding );

                    for ( core::i32 option{}; option < options; ++option ) {
                        const CanvasRect line{ { list.mPosition.x, list.mPosition.y + option * rowHeight }, { list.mSize.x, rowHeight } };

                        if ( option == command.mHighlighted ) {
                            emit( line, command.mColor.mA > 0 ? core::float4{ command.mColor.mR, command.mColor.mG, command.mColor.mB, 1 } : core::float4{ 1 }, 0 );
                        }

                        emitText( command.GetOption( option ), line, TextPlacement::eLeft,
                            option == command.mSelected ? kChosenColor : kLabelColor );
                    }

                    return;
                }

                switch ( command.mType ) {
                    case CanvasCommandType::eQuad:
                        emit( rect, color, 0, {}, { 0, 0, 1, 1 }, 0, command.mRounding );
                        break;

                    case CanvasCommandType::eRect:
                        emit( rect, color, 0, {}, { 0, 0, 1, 1 }, 0, command.mRounding, command.mThickness );
                        break;

                    case CanvasCommandType::eSprite:
                        if ( const auto texture{ command.GetTexture() } ) {
                            emit( rect, color, 1, texture, { 0, 0, 1, 1 }, 0, command.mRounding );
                        }

                        break;

                    case CanvasCommandType::eLine: {
                        const auto delta = command.mEnd - command.mStart;
                        const float length = glm::length( delta );

                        if ( mQuads.size() >= kMaxQuads ) {
                            truncated = true;
                            break;
                        }

                        if ( length <= 0 || command.mThickness <= 0 ) {
                            break;
                        }

                        const auto normal = core::float2{ -delta.y, delta.x } / length * command.mThickness * 0.5f;
                        Quad q{};

                        const core::float2 points[]{
                            command.mStart - normal,
                            command.mEnd - normal,
                            command.mEnd + normal,
                            command.mStart + normal
                        };

                        for ( int i = 0; i < 4; ++i ) {
                            q.mPositions[i] = transform * core::float4{ points[i], 0, 1 };
                        }

                        q.mColor = color;

                        if ( !element.mEnabled ) {
                            q.mColor.a *= 0.45f;
                        }

                        q.mSize = { length, command.mThickness };

                        mQuads.push_back( q );
                        break;
                    }

                    case CanvasCommandType::eButton:
                        emit( rect, color, 0, {}, { 0, 0, 1, 1 }, 0, command.mRounding );
                        break;

                    case CanvasCommandType::eToggle:
                        emit( rect,
                            command.mValue > 0.5f ? color : core::float4{ 0.18f, 0.18f, 0.18f, color.a },
                            0, {}, { 0, 0, 1, 1 }, 0, command.mRounding );
                        break;

                    case CanvasCommandType::eSlider: {
                        emit( rect, core::float4{ 0.18f, 0.18f, 0.18f, color.a }, 0 );
                        emit( { rect.mPosition, { rect.mSize.x * glm::clamp( command.mValue, 0.0f, 1.0f ), rect.mSize.y } }, color, 0 );
                        const core::f32 knobWidth{ glm::min( 8.0f, rect.mSize.x ) };
                        const core::f32 knobPosition{ glm::clamp( command.mValue, 0.0f, 1.0f ) * glm::max( 0.0f, rect.mSize.x - knobWidth ) };

                        // Soften the handle corners while keeping the existing drag area and travel.
                        const core::f32 knobRounding{ glm::min( 3.0f, glm::min( knobWidth, rect.mSize.y ) * 0.5f ) };
                        emit( { { knobPosition, 0 }, { knobWidth, rect.mSize.y } },
                            core::float4{ 1, 1, 1, color.a }, 0, {}, { 0, 0, 1, 1 }, 0, knobRounding );
                        break;
                    }

                    case CanvasCommandType::eDropdown: {
                        // The box, the chosen option, and a darker square with an arrow at the right.
                        const core::f32 arrowWidth{ glm::min( rect.mSize.y, rect.mSize.x * 0.5f ) };
                        emit( rect, color, 0, {}, { 0, 0, 1, 1 }, 0, command.mRounding );
                        emit( { { rect.mPosition.x + rect.mSize.x - arrowWidth, rect.mPosition.y }, { arrowWidth, rect.mSize.y } },
                            core::float4{ core::float3{ color } * kShadeScale, color.a }, 0, {}, { 0, 0, 1, 1 }, 0, command.mRounding );
                        emitText( command.GetOption( command.mSelected ), { rect.mPosition, { rect.mSize.x - arrowWidth, rect.mSize.y } },
                            TextPlacement::eLeft, kLabelColor * core::float4{ 1, 1, 1, color.a } );
                        emitText( command.mExpanded ? kArrowUp : kArrowDown, { { rect.mPosition.x + rect.mSize.x - arrowWidth, rect.mPosition.y }, { arrowWidth, rect.mSize.y } },
                            TextPlacement::eCentred, kLabelColor * core::float4{ 1, 1, 1, color.a } );
                        break;
                    }

                    case CanvasCommandType::eList: {
                        // A dark well with one row per visible option; the chosen one is filled.
                        emit( rect, core::float4{ kWellColor, color.a }, 0, {}, { 0, 0, 1, 1 }, 0, command.mRounding );
                        const auto rowHeight{ command.GetRowHeight() };
                        const auto rows{ glm::min( command.GetVisibleRows( rect.mSize.y ), command.GetOptionCount() - command.mScroll ) };

                        for ( core::i32 row{}; row < rows; ++row ) {
                            const auto option{ command.mScroll + row };
                            const CanvasRect line{ { rect.mPosition.x, rect.mPosition.y + row * rowHeight }, { rect.mSize.x, rowHeight } };

                            if ( option == command.mSelected ) {
                                emit( line, color, 0, {}, { 0, 0, 1, 1 }, 0, command.mRounding );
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
                    emit( rect, core::float4{ 1, 0.8f, 0.25f, 1 }, 0, {}, { 0, 0, 1, 1 }, 0, command.mRounding, 2 );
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
                mWorldQuads = core::as<core::u32>( mQuads.size() );
            }
        }

        if ( truncated && !mReportedCapacity ) {
            MKT_CORE_LOGGER_WARN( "Canvas exceeded {} quads; excess elements were skipped.", kMaxQuads );
        }

        mReportedCapacity = truncated;

        if ( !mQuads.empty() ) {
            ctx.Upload( mBuffer, 0, mQuads.data(), mQuads.size() * sizeof( Quad ) );
        }
    }
}// namespace mikoto::renderer
