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

#include <SDL3/SDL.h>

#include <imgui_internal.h>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <glm/common.hpp>

#include <Core/Exception.hh>
#include <Core/Platform.hh>
#include <Core/Profiler.hh>

#include <ImGui/ImGuiRenderer.hh>

#include <Logging/Logger.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/RenderContext.hh>
#include <Renderer/Core/RenderSystem.hh>

namespace mikoto::imgui {

    using namespace mikoto::core;
    using namespace mikoto::renderer;

    static constexpr const char *kUploadPass{ "ImGui_Upload" };
    static constexpr const char *kDrawPass{ "ImGui_Draw" };
    static constexpr const char *kFinishPass{ "ImGui_Finish" };

    static constexpr rhi::Format kTargetFormat{ rhi::Format::eBGRA8_UNORM };

    static constexpr usize kInitialVertices{ 64 * 1024 };
    static constexpr usize kInitialIndices{ 128 * 1024 };
    static constexpr usize kInitialGlyphs{ 1024 };
    static constexpr usize kInitialPages{ 64 };
    static constexpr usize kTexturesPerPage{ 2 };

    // Frames a texture is kept after the last one that drew it: more than are ever in flight.
    static constexpr u64 kTextureLifetime{ 4 };

    // ImTextureIDs count the frame's images from one; ImGui takes zero for none.
    static constexpr ImTextureID kFirstImage{ 1 };

    // ImGui's own textures are found by their number instead, so theirs only has to be valid.
    static constexpr ImTextureID kAtlasImage{ ~ImTextureID{} };

    // CompatibilityImGui's slots.
    static constexpr u32 kConstantSlot{ 0 };
    static constexpr u32 kPictureSlot{ 1 };
    static constexpr u32 kSamplerSlot{ 2 };

    // Matches ImGuiParameters in ImGui_Helpers.slang.
    struct ImGuiParameters {
        u64 mVertices{};
        u64 mGlyphs{};
        u64 mPages{};
        float2 mScale{};
        float2 mTranslation{};
        u32 mTexture{};
        u32 mSampler{};
        u32 mChannels{};
        u32 mPadding{};
    };

    // Matches CompatibilityImGuiParameters.
    struct CompatibilityImGuiConstants {
        float2 mScale{};
        float2 mTranslation{};
        u32 mChannels{};
        u32 mPadding[3]{};
    };

    // Marks a command whose drawing is one of the frame's DrawTasks.
    static auto RunDrawTask( const ImDrawList *, const ImDrawCmd * ) -> void {
    }

    // =================================================
    // ViewportWindow
    // =================================================

    ViewportWindow::ViewportWindow( SDL_Window *window )
        : mWindow{ window }, mContext{ SDL_GL_GetCurrentContext() } {
        try {
            RenderSystem::Get()->GetContext()->AddWindow( *this );
            mIsRegistered = true;
        } catch ( const std::exception &error ) {
            // It stays blank; the panel can still be docked again.
            MKT_CORE_LOGGER_ERROR( "A window of the interface can't be drawn to: {}", error.what() );
        }
    }

    auto ViewportWindow::Close() -> void {
        if ( mIsRegistered ) {
            RenderSystem::Get()->GetContext()->RemoveWindow( *this );
            mIsRegistered = false;
        }

        mWindow = nullptr;
    }

    auto ViewportWindow::SetTarget( rhi::TextureHandle target ) -> void {
        mTarget = eastl::move( target );
    }

    auto ViewportWindow::GetTarget() const -> const rhi::TextureHandle & {
        return mTarget;
    }

    auto ViewportWindow::IsClosed() const -> bool {
        return mWindow == nullptr;
    }

    auto ViewportWindow::CanPresent() const -> bool {
        return mIsRegistered && !IsMinimized();
    }

    auto ViewportWindow::GetWidth() const -> i32 {
        return GetSize().x;
    }

    auto ViewportWindow::GetHeight() const -> i32 {
        return GetSize().y;
    }

    auto ViewportWindow::IsMinimized() const -> bool {
        return ( SDL_GetWindowFlags( mWindow ) & SDL_WINDOW_MINIMIZED ) != 0;
    }

    auto ViewportWindow::GetOpenGLContext() -> platform::IOpenGLWindowContext * {
        return mContext ? this : nullptr;
    }

    auto ViewportWindow::GetNativeWindow() const -> eastl::any {
        return mWindow;
    }

    auto ViewportWindow::GetSystemHandle() const -> void * {
#if defined( MIKOTO_PLATFORM_WINDOWS )
        return SDL_GetPointerProperty( SDL_GetWindowProperties( mWindow ), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr );
#else
        return nullptr;
#endif
    }

    auto ViewportWindow::MakeCurrent() -> bool {
        return SDL_GL_MakeCurrent( mWindow, mContext );
    }

    auto ViewportWindow::SwapBuffers() -> bool {
        return SDL_GL_SwapWindow( mWindow );
    }

    auto ViewportWindow::SetSwapInterval( i32 interval ) -> bool {
        return SDL_GL_SetSwapInterval( interval );
    }

    auto ViewportWindow::GetProcAddress( cstr name ) const -> Proc {
        return SDL_GL_GetProcAddress( name );
    }

    auto ViewportWindow::GetSize() const -> glm::ivec2 {
        glm::ivec2 size{};
        SDL_GetWindowSizeInPixels( mWindow, &size.x, &size.y );
        return size;
    }

    // =================================================
    // ImGuiRenderer
    // =================================================

    ImGuiRenderer::ImGuiRenderer( const ImGuiRendererCreateInfo &createInfo )
        : mWindow{ createInfo.mWindow }, mDevice{ createInfo.mDevice } {
        MKT_BEGIN_PROFILER();

        BuildGraph();

        if ( mGraph->IsBindless() ) {
            mFonts = eastl::make_unique<CurveFontLoader>( *mDevice );
            mFonts->Attach( *ImGui::GetIO().Fonts );
        }

        auto &io{ ImGui::GetIO() };
        io.BackendRendererName = "Mikoto";
        io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset | 
            ImGuiBackendFlags_RendererHasTextures | 
            ImGuiBackendFlags_RendererHasViewports;

        // Render opens the windows itself; they have to close before the backend destroys theirs.
        ImGui::GetPlatformIO().Renderer_DestroyWindow = []( ImGuiViewport *viewport ) {
            if ( auto *window{ static_cast<ViewportWindow *>( viewport->RendererUserData ) } ) {
                window->Close();
                viewport->RendererUserData = nullptr;
            }
        };
    }

    ImGuiRenderer::~ImGuiRenderer() {
        MKT_BEGIN_PROFILER();
        ImGui::DestroyPlatformWindows();
        mDevice->WaitIdle();

        for ( auto *texture: ImGui::GetPlatformIO().Textures ) {
            if ( texture->RefCount == 1 ) {
                texture->SetTexID( ImTextureID_Invalid );
                texture->SetStatus( ImTextureStatus_Destroyed );
            }
        }

        // Fonts are read by the loader, so they go before it does.
        auto &io{ ImGui::GetIO() };
        io.Fonts->ClearFonts();
        io.Fonts->SetFontLoader( ImFontAtlasGetFontLoaderForStbTruetype() );

        io.BackendRendererName = nullptr;
        io.BackendFlags &= ~( ImGuiBackendFlags_RendererHasVtxOffset | 
            ImGuiBackendFlags_RendererHasTextures | 
            ImGuiBackendFlags_RendererHasViewports );

        ImGui::GetPlatformIO().ClearRendererHandlers();
    }

    // =================================================
    // Graph
    // =================================================

    auto ImGuiRenderer::DescribePipeline() const -> FGPipelineDescription {
        auto description{ FGPipelineDescription{}
            .SetName( "ImGui" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetBlendEnable( true )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .AddColorFormat( kTargetFormat ) };

        if ( mGraph->IsBindless() ) {
            return description
                .PushShader( "ImGui_Vert.slang", FGStageType::eVertex )
                .PushShader( "ImGui_Frag.slang", FGStageType::ePixel );
        }

        struct Attribute {
            const char *mName{};
            rhi::Format mFormat{};
            usize mOffset{};
        };

        static constexpr eastl::array<Attribute, 3> kAttributes{ {
            { "POSITION", rhi::Format::eRG32_FLOAT, offsetof( ImDrawVert, pos ) },
            { "TEXCOORD", rhi::Format::eRG32_FLOAT, offsetof( ImDrawVert, uv ) },
            { "COLOR", rhi::Format::eRGBA8_UNORM, offsetof( ImDrawVert, col ) },
        } };

        description
            .PushShader( "../compatibility/slang/CompatibilityImGui_Vert.slang", FGStageType::eVertex )
            .PushShader( "../compatibility/slang/CompatibilityImGui_Frag.slang", FGStageType::ePixel )
            .SetBindingVisibility( rhi::ShaderFlagsBits::Vertex | rhi::ShaderFlagsBits::Pixel )
            .AddBinding( rhi::BindingLayoutItem::ConstantBuffer( kConstantSlot ) )
            .AddBinding( rhi::BindingLayoutItem::TextureSRV( kPictureSlot ) )
            .AddBinding( rhi::BindingLayoutItem::Sampler( kSamplerSlot ) )
            .AddVertexStream( rhi::VertexBindingDescription{}
                .SetBinding( 0 )
                .SetStride( sizeof( ImDrawVert ) )
                .SetInputRate( rhi::InputRate::ePerVertex ) );

        for ( u32 location{}; location < kAttributes.size(); ++location ) {
            description.AddVertexAttribute( rhi::VertexAttributeDescription{}
                .SetName( kAttributes[location].mName )
                .SetLocation( location )
                .SetBinding( 0 )
                .SetFormat( kAttributes[location].mFormat )
                .SetOffset( static_cast<u32>( kAttributes[location].mOffset ) ) );
        }

        return description;
    }

    auto ImGuiRenderer::BuildGraph() -> void {
        MKT_BEGIN_PROFILER();
        mGraph = FrameGraph::Create( mDevice, RenderSystem::Get()->GetShaderLibrary() );
        auto &graph{ *mGraph };
        const bool isBindless{ graph.IsBindless() };

        const auto describe{ []( const char *name, usize count, usize size, rhi::BufferUsageFlags usage ) {
            return FGBufferDescription{}
                .SetName( name )
                .SetElementsSize( static_cast<u32>( count ), size )
                .SetHeapType( rhi::HeapType::eDeviceLocal )
                .SetUsage( usage | rhi::BufferUsageFlagsBits::CopyDest );
        } };

        mVertexBuffer = graph.Create( describe( "ImGui_Vertices", kInitialVertices, sizeof( ImDrawVert ),
            isBindless ? rhi::BufferUsageFlagsBits::Structured : rhi::BufferUsageFlagsBits::Vertex ) );

        mIndexBuffer = graph.Create( describe( "ImGui_Indices", kInitialIndices, sizeof( u32 ), rhi::BufferUsageFlagsBits::Index )
            .SetFormat( rhi::Format::eR32_UINT ) );

        mLinearSampler = graph.Create( FGSamplerDescription{}
            .SetName( "ImGui_LinearSampler" )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eClampToEdge ) );

        mPointSampler = graph.Create( FGSamplerDescription{}
            .SetName( "ImGui_PointSampler" )
            .SetFilter( rhi::SamplerFilter::eNearest )
            .SetWrap( rhi::SamplerWrapMode::eClampToEdge ) );

        mPipeline = graph.Create( DescribePipeline() );

        auto upload{ FGTask::Transfer( kUploadPass ) };
        auto draw{ FGTask::Raster( kDrawPass ) };

        upload.CopyDestination( mVertexBuffer ).CopyDestination( mIndexBuffer );
        draw.IndexBuffer( mIndexBuffer );

        if ( isBindless ) {
            mGlyphBuffer = graph.Create( describe( "ImGui_Glyphs", kInitialGlyphs, MKT_SIZEOF( CurveGlyph ), rhi::BufferUsageFlagsBits::Structured ) );
            mPageBuffer = graph.Create( describe( "ImGui_GlyphPages", kInitialPages, kTexturesPerPage * MKT_SIZEOF( u32 ), rhi::BufferUsageFlagsBits::Structured ) );
            upload.CopyDestination( mGlyphBuffer ).CopyDestination( mPageBuffer );
            draw.Reads( FGPipelineStage::eVertexShader, mVertexBuffer )
                .Reads( FGPipelineStage::eVertexShader, mGlyphBuffer )
                .Reads( FGPipelineStage::ePixelShader, mGlyphBuffer )
                .Reads( FGPipelineStage::ePixelShader, mPageBuffer );
        }
        else {
            draw.VertexBuffer( mVertexBuffer );
        }

        graph.AddTask( upload.Executes( [this]( TransferContext &context ) {
            Upload( context );
        } ) );

        graph.AddTask( draw.KeepAlive().Executes( [this]( RasterContext &context ) {
            for ( const auto &view: mViews ) {
                DrawView( context, view );
            }
        } ) );

        // The windows' images are the frame's own: ImGui opens, closes and resizes them.
        graph.SetFrameResourceSetup( kDrawPass, [this]( FGNodeBuilder &builder, Blackboard & ) {
            for ( auto &view: mViews ) {
                view.mImport = builder.ImportTexture( view.mTarget );
                builder.UseResource( view.mImport, FGPipelineStage::eRenderTarget, FGResourceAccess::eWrite );
            }
        } );

        // Leaves them ready to be presented, or shown in a panel.
        graph.AddTask( FGTask::General( kFinishPass )
            .KeepAlive()
            .Executes( []( GeneralContext & ) {
            } ) );

        graph.SetFrameResourceSetup( kFinishPass, [this]( FGNodeBuilder &builder, Blackboard & ) {
            for ( const auto &view: mViews ) {
                builder.UseResource( view.mImport, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
            }
        } );

        graph.Compile();
        graph.GetGpuProfiler().SetFrameTimingEnabled( true );
    }

    // =================================================
    // Content
    // =================================================

    auto ImGuiRenderer::AddDrawTask( ImDrawList &list, DrawTask task ) -> void {
        mDrawTasks.push_back( eastl::move( task ) );
        list.AddCallback( &RunDrawTask, reinterpret_cast<void *>( mDrawTasks.size() - 1 ) );
    }

    auto ImGuiRenderer::GetTextureID( const rhi::TextureHandle &texture, const ImageOptions &options ) -> ImTextureID {
        if ( !texture ) {
            return ImTextureID_Invalid;
        }

        const auto found{ eastl::find_if( mImages.begin(), mImages.end(), [&]( const Image &image ) {
            return image.mTexture == texture && image.mOptions == options;
        } ) };
        const auto index{ static_cast<ImTextureID>( found - mImages.begin() ) };

        if ( found == mImages.end() ) {
            mImages.push_back( { .mTexture = texture, .mOptions = options } );
        }

        return index + kFirstImage;
    }

    auto ImGuiRenderer::GetImage() const -> rhi::TextureHandle {
        return mTarget;
    }

    auto ImGuiRenderer::GetGpuMilliseconds() const -> f64 {
        const auto &timing{ mGraph->GetGpuProfiler().GetSnapshot() };
        return timing.mHasTiming ? timing.mFrameMilliseconds : 0.0;
    }

    auto ImGuiRenderer::CreateTarget( u32 width, u32 height ) const -> rhi::TextureHandle {
        auto texture{ mDevice->CreateTexture( rhi::TextureCreateDescription{}
            .SetWidth( width )
            .SetHeight( height )
            .SetDimensions( rhi::TextureDimension::eTexture2D )
            .SetMultisampling( rhi::Multisampling::eMsaaX1 )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::CopySource | rhi::TextureUsageFlagsBits::ShaderResource )
            .SetFormat( kTargetFormat ) ) };
        texture->SetDebugName( "ImGui window" );
        return texture;
    }

    auto ImGuiRenderer::UpdateAtlas( const ImDrawData &data ) -> void {
        if ( !data.Textures ) {
            return;
        }

        for ( auto *texture: *data.Textures ) {
            switch ( texture->Status ) {
                case ImTextureStatus_WantCreate:
                case ImTextureStatus_WantUpdates:
                    // Whole each time: with letters drawn from curves it changes about once.
                    mAtlas[texture->UniqueID] = mDevice->CreateTexture( rhi::TextureCreateDescription{}
                        .SetWidth( texture->Width )
                        .SetHeight( texture->Height )
                        .SetDimensions( rhi::TextureDimension::eTexture2D )
                        .SetMultisampling( rhi::Multisampling::eMsaaX1 )
                        .SetFormat( rhi::Format::eRGBA8_UNORM )
                        .SetUsage( rhi::TextureUsageFlagsBits::CopyDest | rhi::TextureUsageFlagsBits::ShaderResource )
                        .SetBufferData( memory::BufferSpanHandle::New( static_cast<const ubyte *>( texture->GetPixels() ), static_cast<usize>( texture->GetSizeInBytes() ) ) ) );
                    texture->SetTexID( kAtlasImage );
                    texture->SetStatus( ImTextureStatus_OK );
                    break;

                case ImTextureStatus_WantDestroy:
                    mAtlas.erase( texture->UniqueID );
                    texture->SetTexID( ImTextureID_Invalid );
                    texture->SetStatus( ImTextureStatus_Destroyed );
                    break;

                default:
                    break;
            }
        }
    }

    auto ImGuiRenderer::AddView( const ImDrawData *data, rhi::TextureHandle target ) -> void {
        if ( data && target ) {
            Use( target );
            mViews.push_back( { .mData = data, .mTarget = eastl::move( target ) } );
        }
    }

    // Copies every window's geometry into one pair of buffers, with indices that count from the first vertex of all.
    auto ImGuiRenderer::CollectGeometry() -> void {
        MKT_BEGIN_PROFILER();
        mVertices.clear();
        mIndices.clear();

        for ( auto &view: mViews ) {
            view.mFirstIndex = static_cast<u32>( mIndices.size() );

            for ( const auto *list: view.mData->CmdLists ) {
                const auto firstVertex{ static_cast<u32>( mVertices.size() ) };
                const auto firstIndex{ mIndices.size() };
                mVertices.insert( mVertices.end(), list->VtxBuffer.begin(), list->VtxBuffer.end() );
                mIndices.resize( firstIndex + static_cast<usize>( list->IdxBuffer.Size ) );

                for ( const auto &command: list->CmdBuffer ) {
                    const auto offset{ firstVertex + command.VtxOffset };

                    for ( u32 index{ command.IdxOffset }; index < command.IdxOffset + command.ElemCount; ++index ) {
                        mIndices[firstIndex + index] = offset + list->IdxBuffer[static_cast<i32>( index )];
                    }
                }
            }
        }
    }

    auto ImGuiRenderer::Use( const rhi::TextureHandle &texture ) -> void {
        if ( texture ) {
            auto &use{ mTextureUses[texture.GetPtr()] };
            use.mTexture = texture;
            use.mLastFrame = mFrame;
        }
    }

    auto ImGuiRenderer::ReleaseUnusedTextures() -> void {
        for ( auto entry{ mTextureUses.begin() }; entry != mTextureUses.end(); ) {
            if ( entry->second.mLastFrame + kTextureLifetime > mFrame ) {
                ++entry;
                continue;
            }

            // Another texture may get the same address: its descriptor must not be this one's.
            if ( mGraph->IsBindless() ) {
                mGraph->GetDescriptorAllocator().ReleaseResource( entry->first );
            }

            entry = mTextureUses.erase( entry );
        }
    }

    // =================================================
    // Windows
    // =================================================

    auto ImGuiRenderer::UpdateWindows() -> void {
        eastl::erase_if( mWindows, []( const auto &window ) {
            return window->IsClosed();
        } );

        const auto *mainViewport{ ImGui::GetMainViewport() };

        for ( auto *viewport: ImGui::GetPlatformIO().Viewports ) {
            if ( viewport == mainViewport || viewport->RendererUserData || !viewport->PlatformHandle ) {
                continue;
            }

            // The SDL backend names its windows by number.
            if ( auto *native{ SDL_GetWindowFromID( static_cast<SDL_WindowID>( reinterpret_cast<uintptr_t>( viewport->PlatformHandle ) ) ) } ) {
                viewport->RendererUserData = mWindows.emplace_back( eastl::make_unique<ViewportWindow>( native ) ).get();
            }
        }
    }

    auto ImGuiRenderer::CollectWindows() -> void {
        for ( const auto *viewport: ImGui::GetPlatformIO().Viewports ) {
            auto *window{ static_cast<ViewportWindow *>( viewport->RendererUserData ) };

            if ( !window || ( viewport->Flags & ImGuiViewportFlags_IsMinimized ) != 0 || !window->CanPresent() ) {
                continue;
            }

            const auto width{ static_cast<u32>( eastl::max( window->GetWidth(), 0 ) ) };
            const auto height{ static_cast<u32>( eastl::max( window->GetHeight(), 0 ) ) };

            if ( width == 0 || height == 0 ) {
                continue;
            }

            if ( const auto &target{ window->GetTarget() }; !target || target->GetWidth() != width || target->GetHeight() != height ) {
                window->SetTarget( CreateTarget( width, height ) );
                RenderSystem::Get()->GetContext()->SetPresentTarget( *window, window->GetTarget() );
            }

            AddView( viewport->DrawData, window->GetTarget() );
        }
    }

    // =================================================
    // Drawing
    // =================================================

    auto ImGuiRenderer::Render() -> void {
        MKT_BEGIN_PROFILER_NAMED();
        ++mFrame;
        mViews.clear();

        const auto &data{ *ImGui::GetDrawData() };
        UpdateAtlas( data );

        if ( const auto extent{ RenderSystem::Get()->GetContext()->GetSwapChain()->GetExtent() }; extent.mWidth > 0 && extent.mHeight > 0 ) {
            if ( !mTarget || mTarget->GetWidth() != extent.mWidth || mTarget->GetHeight() != extent.mHeight ) {
                mTarget = CreateTarget( extent.mWidth, extent.mHeight );
            }

            AddView( &data, mTarget );
        }

        if ( ( ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable ) != 0 ) {
            ImGui::UpdatePlatformWindows();
            UpdateWindows();
            CollectWindows();

            // Opening a window leaves the OpenGL context on it.
            if ( auto *context{ mWindow->GetOpenGLContext() } ) {
                ( void )context->MakeCurrent();
            }
        }

        if ( mFonts ) {
            mFonts->MakeGlyphs();

            for ( const auto &page: mFonts->GetPages() ) {
                Use( page.mCurves );
                Use( page.mBands );
            }
        }

        for ( const auto &[number, texture]: mAtlas ) {
            Use( texture );
        }

        for ( const auto &image: mImages ) {
            Use( image.mTexture );
        }

        ReleaseUnusedTextures();
        CollectGeometry();

        if ( !mViews.empty() ) {
            mGraph->Execute();
        }

        mImages.clear();
        mDrawTasks.clear();
    }

    auto ImGuiRenderer::Upload( TransferContext &context ) -> void {
        const auto write{ [&context]( FGBufferHandle buffer, const auto &values ) {
            const auto bytes{ values.size() * sizeof( values[0] ) };

            if ( bytes == 0 ) {
                return false;
            }

            const bool isReplaced{ context.EnsureBufferCapacity( buffer, bytes ) };
            context.Upload( buffer, 0, values.data(), bytes );
            return isReplaced;
        } };

        write( mVertexBuffer, mVertices );
        write( mIndexBuffer, mIndices );

        if ( !mFonts ) {
            return;
        }

        if ( mUploadedFonts != mFonts->GetRevision() ) {
            write( mGlyphBuffer, mFonts->GetGlyphs() );
            mUploadedFonts = mFonts->GetRevision();
        }

        // Descriptors belong to the graph, and a page's place may have been given to another.
        mPageTextures.clear();

        for ( const auto &page: mFonts->GetPages() ) {
            mPageTextures.push_back( page.mCurves ? context.GetExternalSRV( page.mCurves ) : 0u );
            mPageTextures.push_back( page.mBands ? context.GetExternalSRV( page.mBands ) : 0u );
        }

        write( mPageBuffer, mPageTextures );
    }

    auto ImGuiRenderer::FindImage( const ImDrawCmd &command ) const -> Image {
        if ( const auto *data{ command.TexRef._TexData } ) {
            const auto found{ mAtlas.find( data->UniqueID ) };
            return found == mAtlas.end() ? Image{} : Image{ .mTexture = found->second };
        }

        const auto id{ command.TexRef._TexID };
        return id >= kFirstImage && id - kFirstImage < mImages.size() ? mImages[static_cast<usize>( id - kFirstImage )] : Image{};
    }

    auto ImGuiRenderer::GetPixelClip( const ImDrawData &data, const ImDrawCmd &command, const float2 &targetSize ) -> rhi::Rect {
        const float2 scale{ data.FramebufferScale.x, data.FramebufferScale.y };
        const float2 origin{ data.DisplayPos.x, data.DisplayPos.y };
        const auto minimum{ glm::clamp( ( float2{ command.ClipRect.x, command.ClipRect.y } - origin ) * scale, float2{ 0.0f }, targetSize ) };
        const auto maximum{ glm::clamp( ( float2{ command.ClipRect.z, command.ClipRect.w } - origin ) * scale, float2{ 0.0f }, targetSize ) };
        return rhi::Rect{ static_cast<i32>( minimum.x ), static_cast<i32>( maximum.x ), static_cast<i32>( minimum.y ), static_cast<i32>( maximum.y ) };
    }

    auto ImGuiRenderer::DrawView( RasterContext &context, const View &view ) -> void {
        const auto &data{ *view.mData };
        const float2 targetSize{ view.mTarget->GetWidth(), view.mTarget->GetHeight() };

        // What no panel covers looks like an empty one.
        const auto &background{ ImGui::GetStyleColorVec4( ImGuiCol_WindowBg ) };

        context.BeginRender( RenderBeginDescription{}
            .SetRenderArea( rhi::Rect{ static_cast<i32>( targetSize.x ), static_cast<i32>( targetSize.y ) } )
            .AddRenderTarget( view.mImport, rhi::Color{ float4{ background.x, background.y, background.z, 1.0f } } ) );

        const auto begin{ [&] {
            context.Bind( mPipeline );
            context.BindIndexBuffer( mIndexBuffer );

            if ( !mGraph->IsBindless() ) {
                context.BindVertexBuffer( mVertexBuffer, sizeof( ImDrawVert ) );
            }
        } };

        begin();
        auto firstIndex{ view.mFirstIndex };

        for ( const auto *list: data.CmdLists ) {
            for ( const auto &command: list->CmdBuffer ) {
                const auto clip{ GetPixelClip( data, command, targetSize ) };

                if ( clip.mMinX >= clip.mMaxX || clip.mMinY >= clip.mMaxY ) {
                    continue;
                }

                if ( command.UserCallback == &RunDrawTask ) {
                    const auto index{ reinterpret_cast<usize>( command.UserCallbackData ) };

                    if ( index < mDrawTasks.size() ) {
                        mDrawTasks[index]( context, { .mClip = clip, .mTargetSize = targetSize } );
                    }

                    begin();
                    continue;
                }

                if ( command.UserCallback ) {
                    // ImDrawCallback_ResetRenderState asks for the state back; other callbacks know no API to draw with.
                    begin();
                    continue;
                }

                if ( const auto image{ FindImage( command ) }; image.mTexture ) {
                    DrawCommand( context, view, image, clip, command.ElemCount, firstIndex + command.IdxOffset );
                }
            }

            firstIndex += static_cast<u32>( list->IdxBuffer.Size );
        }

        context.EndRender();
    }

    auto ImGuiRenderer::DrawCommand( RasterContext &context, const View &view, const Image &image, const rhi::Rect &clip, u32 count, u32 firstIndex ) -> void {
        const auto &data{ *view.mData };
        const float2 targetSize{ view.mTarget->GetWidth(), view.mTarget->GetHeight() };

        // Points to clip space, with y up as in every other pass.
        const float2 scale{ 2.0f / data.DisplaySize.x, -2.0f / data.DisplaySize.y };
        const float2 translation{ -1.0f - data.DisplayPos.x * scale.x, 1.0f - data.DisplayPos.y * scale.y };
        const auto sampler{ image.mOptions.mSampler == ImageSampler::ePoint ? mPointSampler : mLinearSampler };
        const auto channels{ static_cast<u32>( image.mOptions.mChannels ) };

        auto scissor{ clip };

        // OpenGL counts rows from the bottom.
        if ( mDevice->IsGraphicsApi( rhi::GraphicsAPI::eOpenGL ) ) {
            scissor.mMinY = static_cast<i32>( targetSize.y ) - clip.mMaxY;
            scissor.mMaxY = static_cast<i32>( targetSize.y ) - clip.mMinY;
        }

        context.SetViewport( rhi::ViewportState{}
            .AddViewport( rhi::Viewport{ targetSize.x, targetSize.y } )
            .AddScissorRect( scissor ) );

        if ( mGraph->IsBindless() ) {
            context.SetParameters( ImGuiParameters{
                .mVertices = context.GetAddress( mVertexBuffer ),
                .mGlyphs = context.GetAddress( mGlyphBuffer ),
                .mPages = context.GetAddress( mPageBuffer ),
                .mScale = scale,
                .mTranslation = translation,
                .mTexture = context.GetExternalSRV( image.mTexture ),
                .mSampler = context.GetSampler( sampler ),
                .mChannels = channels,
            } );
        }
        else {
            context.BindConstants( kConstantSlot, CompatibilityImGuiConstants{ .mScale = scale, .mTranslation = translation, .mChannels = channels } );
            context.BindExternalTexture( kPictureSlot, image.mTexture );
            context.BindSampler( kSamplerSlot, sampler );
        }

        context.DrawIndexed( count, 1, firstIndex );
    }
}// namespace mikoto::imgui
