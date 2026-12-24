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
#include <EASTL/numeric_limits.h>
#include <EASTL/string_view.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Platform/Window.hh>

#include <Renderer/Core/RenderContext.hh>
#include <Renderer/Rhi/Descriptor.hh>
#include <Renderer/Rhi/Pipeline.hh>
#include <Renderer/Rhi/Shader.hh>
#include <Renderer/Rhi/Utility.hh>

namespace mikoto::renderer {

    using namespace mikoto::renderer::rhi;

    static constexpr core::u64 kForever{ ( eastl::numeric_limits<core::u64>::max )() };

    // The quad's texture and sampler. HLSL and OpenGL number each kind on its own, Vulkan does not.
    static constexpr core::u32 kQuadSet{ 0 };
    static constexpr core::u32 kTextureSlot{ 0 };
    static constexpr core::u32 kSamplerSlot{ 0 };
    static constexpr core::u32 kSamplerSlotVulkan{ 1 };

    // One triangle that covers the window, in the language each API compiles by itself: presentation
    // must not depend on the engine's shader files or its compiler.
    static constexpr core::u32 kTriangleVertexCount{ 3 };

    static constexpr eastl::string_view kQuadVertexVulkan{ R"(#version 460
layout( location = 0 ) out vec2 uv;

void main() {
    uv = vec2( ( gl_VertexIndex << 1 ) & 2, gl_VertexIndex & 2 );
    gl_Position = vec4( uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0 );
}
)" };

    static constexpr eastl::string_view kQuadPixelVulkan{ R"(#version 460
layout( set = 0, binding = 0 ) uniform texture2D picture;
layout( set = 0, binding = 1 ) uniform sampler pictureSampler;

layout( location = 0 ) in vec2 uv;
layout( location = 0 ) out vec4 color;

void main() {
    color = texture( sampler2D( picture, pictureSampler ), uv );
}
)" };

    // Row zero of an OpenGL image is the first one in memory, at the bottom of clip space.
    static constexpr eastl::string_view kQuadVertexOpenGL{ R"(#version 460 core
out gl_PerVertex { vec4 gl_Position; };
layout( location = 0 ) out vec2 uv;

void main() {
    uv = vec2( ( gl_VertexID << 1 ) & 2, gl_VertexID & 2 );
    gl_Position = vec4( uv * 2.0 - 1.0, 0.0, 1.0 );
}
)" };

    static constexpr eastl::string_view kQuadPixelOpenGL{ R"(#version 460 core
layout( binding = 0 ) uniform sampler2D picture;

layout( location = 0 ) in vec2 uv;
layout( location = 0 ) out vec4 color;

void main() {
    color = texture( picture, uv );
}
)" };

    static constexpr eastl::string_view kQuadVertexHlsl{ R"(
struct Output {
    float2 mUv : TEXCOORD0;
    float4 mPosition : SV_Position;
};

Output main( uint vertex : SV_VertexID ) {
    Output output;
    output.mUv = float2( ( vertex << 1 ) & 2, vertex & 2 );
    output.mPosition = float4( output.mUv.x * 2.0f - 1.0f, 1.0f - output.mUv.y * 2.0f, 0.0f, 1.0f );
    return output;
}
)" };

    static constexpr eastl::string_view kQuadPixelHlsl{ R"(
Texture2D picture : register( t0 );
SamplerState pictureSampler : register( s0 );

float4 main( float2 uv : TEXCOORD0 ) : SV_Target0 {
    return picture.Sample( pictureSampler, uv );
}
)" };

    // The layouts an image goes through while it is put in the window.
    static constexpr ResourceUsage kSampled{
        .mStages = PipelineStageFlagsBits::AllCommands,
        .mAccess = BarrierAccessFlagsBits::ShaderSampledRead,
        .mLayout = TextureLayoutBits::ShaderResource,
    };

    // The image was only acquired: what is in it does not matter.
    static constexpr ResourceUsage kAcquired{
        .mStages = PipelineStageFlagsBits::AllCommands,
        .mAccess = BarrierAccessFlagsBits::None,
        .mLayout = TextureLayoutBits::Unknown,
    };

    static constexpr ResourceUsage kDrawnTo{
        .mStages = PipelineStageFlagsBits::RenderTarget,
        .mAccess = BarrierAccessFlagsBits::ColorAttachmentWrite,
        .mLayout = TextureLayoutBits::RenderTarget,
    };

    static constexpr ResourceUsage kCopiedFrom{
        .mStages = PipelineStageFlagsBits::Copy,
        .mAccess = BarrierAccessFlagsBits::TransferRead,
        .mLayout = TextureLayoutBits::CopySource,
    };

    static constexpr ResourceUsage kCopiedTo{
        .mStages = PipelineStageFlagsBits::Copy,
        .mAccess = BarrierAccessFlagsBits::TransferWrite,
        .mLayout = TextureLayoutBits::CopyDest,
    };

    static constexpr ResourceUsage kPresented{
        .mStages = PipelineStageFlagsBits::None,
        .mAccess = BarrierAccessFlagsBits::None,
        .mLayout = TextureLayoutBits::Present,
    };

    static auto Transition( ICommandList& commands, TextureHandle texture, const ResourceUsage& before, const ResourceUsage& after ) -> void {
        commands.SetBarrier( BarrierDescription{}.AddTexture( GetTextureBarrier( texture.GetPtr(), before, after ) ) );
    }

    RenderContext::RenderContext( const RenderContextCreateInfo& createInfo )
        : mCreateInfo{ createInfo },
          mPresentMethod{ createInfo.mPresentMethod } {
    }

    auto RenderContext::Initialize() -> void {
        MKT_BEGIN_PROFILER();

        mDevice = IGpuDevice::Create( {
            .mApi = mCreateInfo.mApi,
            .mDeviceType = mCreateInfo.mDeviceType,
            .mFeatureSupportFlags = mCreateInfo.mFeatures,
            .mValidation = mCreateInfo.mValidation,
            .mCrashDiagnostics = mCreateInfo.mCrashDiagnostics,
            .mGeneralTextureLayout = mCreateInfo.mGeneralTextureLayout,
            .mFramesInFlight = kFramesInFlight,
            .mWindow = mCreateInfo.mWindow
        } );

        if ( !mDevice ) {
            MKT_THROW_RUNTIME_ERROR( "This platform does not support the requested graphics API." );
        }

        mDevice->Initialize();
        CreateFrameResources();

        if ( mCreateInfo.mWindow ) {
            OpenWindow( mMainWindow, *mCreateInfo.mWindow, mCreateInfo.mPresentMode );
            CreateRenderResources();
        }

        mIsInitialized = true;
    }

    auto RenderContext::Shutdown() -> void {
        MKT_BEGIN_PROFILER();

        if ( !mIsInitialized ) {
            return;
        }

        mDevice->WaitIdle();

        // Everything the device made goes before the device.
        mSubmissions.clear();
        mFrames = {};
        mWindows.clear();
        mMainWindow = {};

        mPipeline.Reset();
        mVertexShader.Reset();
        mPixelShader.Reset();
        mPipelineLayout.Reset();
        mBindingLayout.Reset();
        mSampler.Reset();

        mFrameFence.Reset();

        mDevice->Shutdown();
        mDevice.reset();

        mIsInitialized = false;
    }

    auto RenderContext::CreateFrameResources() -> void {
        MKT_BEGIN_PROFILER();

        mFrameFence = mDevice->CreateFence( mSubmitted );
        const bool timed{ mDevice->GetQueryCapabilities( QueryType::eTimestamp, QueueType::eGraphics ).mSupported };

        if ( !timed ) {
            return;
        }

        for ( auto& frame: mFrames ) {
            frame.mTimestamps = mDevice->CreateQueryPool( { .mType = QueryType::eTimestamp, .mCount = kTimestampCount } );
        }
    }

    auto RenderContext::OpenWindow( WindowTarget& target, platform::IWindowSurface& window, PresentMode mode ) -> void {
        MKT_BEGIN_PROFILER();

        target.mWindow = &window;
        target.mSwapChain = mDevice->CreateSwapChain( {
            .mWindow = &window,
            .mPresentMode = mode,
            .mBackBufferCount = kFramesInFlight,
            .mFormat = Format::eBGRA8_UNORM,
            .mName = "Window"
        } );

        for ( auto& recording: target.mRecordings ) {
            recording.mCommands = mDevice->CreateCommandList( QueueType::eGraphics );
            recording.mCommands->SetDebugName( "Present" );
        }
    }

    auto RenderContext::AddWindow( platform::IWindowSurface& window ) -> void {
        auto target{ eastl::make_unique<WindowTarget>() };

        // Waiting for the display once a window would slow the frame down with every one.
        OpenWindow( *target, window, PresentMode::eLowLatency );
        mWindows.push_back( eastl::move( target ) );
    }

    auto RenderContext::RemoveWindow( const platform::IWindowSurface& window ) -> void {
        mDevice->WaitIdle();
        eastl::erase_if( mWindows, [&window]( const auto& target ) {
            return target->mWindow == &window;
        } );
    }

    auto RenderContext::CreateShader( ShaderType stage ) -> ShaderModuleHandle {
        MKT_BEGIN_PROFILER();
        const bool vertex{ stage == ShaderType::eVertex };
        auto source{ vertex ? kQuadVertexHlsl : kQuadPixelHlsl };
        auto language{ ShaderLanguage::eHLSL };

        if ( mDevice->IsGraphicsApi( GraphicsAPI::eVulkan ) ) {
            source = vertex ? kQuadVertexVulkan : kQuadPixelVulkan;
            language = ShaderLanguage::eGLSL;
        }
        else if ( mDevice->IsGraphicsApi( GraphicsAPI::eOpenGL ) ) {
            source = vertex ? kQuadVertexOpenGL : kQuadPixelOpenGL;
            language = ShaderLanguage::eGLSL;
        }

        return mDevice->CreateShader( ShaderModuleCreateDescription{}
            .SetContents( source.data(), source.size() )
            .SetLanguage( language )
            .SetStage( stage )
            .SetSourceName( vertex ? "PresentQuadVertex" : "PresentQuadPixel" ) );
    }

    auto RenderContext::CreateRenderResources() -> void {
        MKT_BEGIN_PROFILER();

        mVertexShader = CreateShader( ShaderType::eVertex );
        mPixelShader = CreateShader( ShaderType::ePixel );

        mSampler = mDevice->CreateSampler( SamplerCreateDescription{}
            .SetFilter( SamplerFilter::eLinear )
            .SetWrap( SamplerWrapMode::eClampToEdge ) );

        const auto samplerSlot{ mDevice->IsGraphicsApi( GraphicsAPI::eVulkan ) ? kSamplerSlotVulkan : kSamplerSlot };
        mBindingLayout = mDevice->CreateBindingLayout( BindingLayoutDescription{}
            .SetRegisterSpace( kQuadSet )
            .SetShaderVisibility( ShaderFlagsBits::All )
            .AddItem( BindingLayoutItem::TextureSRV( kTextureSlot ) )
            .AddItem( BindingLayoutItem::Sampler( samplerSlot ) ) );

        mPipelineLayout = mDevice->CreatePipelineLayout( PipelineLayoutCreateDescription{}
            .AddBindingLayout( mBindingLayout ) );

        mPipeline = mDevice->CreatePipeline( GraphicsPipelineDescription{}
            .AddShader( mVertexShader )
            .AddShader( mPixelShader )
            .AddColorFormat( mMainWindow.mSwapChain->GetImageFormat() )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetPolygonMode( PolygonMode::eFill )
            .SetCullMode( CullMode::eNone )
            .SetTopology( PrimitiveTopology::eTriangleList )
            .SetPipelineLayout( mPipelineLayout ) );
        mPipeline->SetDebugName( "Present, full quad" );
    }
    
    auto RenderContext::GetFrame() -> Frame& {
        return mFrames[mSubmitted % kFramesInFlight];
    }

    auto RenderContext::PrepareFrame() -> void {
        MKT_BEGIN_PROFILER();
        auto& frame{ GetFrame() };

        // The CPU side: this slot's last frame has to be done before it is recorded again.
        if ( !mFrameFence->Wait( frame.mFenceValue, kForever ) ) {
            MKT_THROW_RUNTIME_ERROR( "Waiting for a finished frame failed." );
        }

        ReadPresentTime( frame );
        mDevice->RunGarbageCollection();
        mMainWindow.mImageReady = AcquireImage( mMainWindow );
    }

    auto RenderContext::AcquireImage( WindowTarget& target ) -> bool {
        MKT_BEGIN_PROFILER();

        if ( !target.mSwapChain ) {
            return false;
        }

        for ( core::u32 attempt{}; attempt < kAcquireAttempts; ++attempt ) {
            switch ( target.mSwapChain->AcquireNextImage() ) {
                case SwapChainStatus::eReady:
                    return true;
                case SwapChainStatus::eUnavailable:
                    return false;
                case SwapChainStatus::eOutOfDate:
                    mDevice->WaitIdle();
                    target.mSwapChain->OnResize( {
                        .mWidth = core::as<core::u32>( target.mWindow->GetWidth() ),
                        .mHeight = core::as<core::u32>( target.mWindow->GetHeight() )
                    } );
                    break;
            }
        }

        return false;
    }

    auto RenderContext::BatchSubmission( SubmitInfo&& submitInfo, QueueType queue ) -> void {
        MKT_BEGIN_PROFILER();
        std::scoped_lock lock{ mSubmissionsMutex };

        // Each batch stays on its own: a merged one could wait for a signal that comes later in the
        // same submission, which never arrives.
        // https://docs.vulkan.org/spec/latest/chapters/synchronization.html#synchronization-semaphores
        mSubmissions.emplace_back( queue, eastl::move( submitInfo ) );
    }

    auto RenderContext::TakeSubmissions() -> eastl::vector<eastl::pair<QueueType, SubmitInfo>> {
        std::scoped_lock lock{ mSubmissionsMutex };
        return eastl::exchange( mSubmissions, {} );
    }

    auto RenderContext::SubmitFrame() -> void {
        MKT_BEGIN_PROFILER();
        auto* graphics{ mDevice->GetQueue( QueueType::eGraphics ) };

        for ( const auto& [type, submitInfo]: TakeSubmissions() ) {
            auto* queue{ mDevice->GetQueue( type ) };

            if ( !queue && type != QueueType::eCompute && type != QueueType::eTransfer ) {
                MKT_THROW_RUNTIME_ERROR( "Work was submitted to a queue this device does not have." );
            }

            // The graphics queue takes the work of a missing compute or transfer queue.
            ( queue ? queue : graphics )->ExecuteCommandLists( submitInfo );
        }

        // The engine keeps working while minimized, so the frame is signaled with or without an image.
        auto& frame{ GetFrame() };
        frame.mFenceValue = mSubmitted + 1;

        SubmitInfo last{};
        last.AddSignal( mFrameFence, frame.mFenceValue );

        if ( mMainWindow.mImageReady ) {
            SubmitWindow( mMainWindow, last, &frame );
        }

        // The other windows don't pace the frame, so their images are asked for only now.
        for ( auto& window: mWindows ) {
            window->mImageReady = window->mPicture && AcquireImage( *window );

            if ( window->mImageReady ) {
                SubmitWindow( *window, last, nullptr );
            }
        }

        graphics->ExecuteCommandLists( last );
    }

    auto RenderContext::SubmitWindow( WindowTarget& target, SubmitInfo& submission, Frame* timed ) -> void {
        auto& recording{ target.mRecordings[mSubmitted % kFramesInFlight] };
        RecordPresent( target, recording, timed );
        submission.AddCommandList( recording.mCommands )
            .AddAcquireWait( target.mSwapChain )
            .AddPresentSignal( target.mSwapChain );
    }

    auto RenderContext::Present() -> void {
        MKT_BEGIN_PROFILER();

        // An outdated swap chain says so again when its next image is acquired, which resizes it.
        const auto present{ []( WindowTarget& target ) {
            if ( target.mImageReady ) {
                ( void )target.mSwapChain->Present();
                target.mImageReady = false;
            }
        } };

        for ( auto& window: mWindows ) {
            present( *window );
        }

        // Last: OpenGL draws the next frame with the context of the window presented last.
        present( mMainWindow );
        ++mSubmitted;
    }

    auto RenderContext::RecordPresent( WindowTarget& target, Recording& recording, Frame* timed ) -> void {
        MKT_BEGIN_PROFILER();
        auto& commands{ *recording.mCommands };
        auto image{ target.mSwapChain->GetCurrentBackBuffer() };
        const bool copies{ mPresentMethod == PresentMethod::eCopy && target.mPicture && CanCopy( *target.mPicture, *image ) };
        auto* timestamps{ timed ? timed->mTimestamps.GetPtr() : nullptr };

        commands.Open( { .mScopeName = copies ? "Present, copy" : "Present, full quad" } );

        if ( timestamps ) {
            commands.Reset( timestamps );
            commands.WriteTimestamp( timestamps, kTimestampBegin );
        }

        if ( !target.mPicture ) {
            // Nothing drawn yet: an acquired image still has to be presented.
            Transition( commands, image, kAcquired, kDrawnTo );
            commands.SetClearColor( image.GetPtr(), kColorBlack );
            Transition( commands, image, kDrawnTo, kPresented );
        }
        else if ( copies ) {
            RecordCopy( commands, target.mPicture, image );
        }
        else {
            RecordQuad( target, recording, image );
        }

        if ( timestamps ) {
            commands.WriteTimestamp( timestamps, kTimestampEnd );
            commands.Resolve( timestamps, kTimestampBegin, kTimestampCount );
            timed->mIsTimed = true;
        }

        commands.Close();
    }

    auto RenderContext::RecordQuad( const WindowTarget& target, Recording& recording, TextureHandle image ) -> void {
        MKT_BEGIN_PROFILER();
        auto& commands{ *recording.mCommands };
        auto picture{ target.mPicture };

        // PrepareFrame waited for this frame, so nothing reads its old bindings anymore.
        if ( recording.mBoundTarget != picture ) {
            const auto samplerSlot{ mDevice->IsGraphicsApi( GraphicsAPI::eVulkan ) ? kSamplerSlotVulkan : kSamplerSlot };
            recording.mBindings = mDevice->CreateBindingTable( BindingTableDescription{}
                .AddItem( BindingTableItem::TextureSRV( kTextureSlot, picture.GetPtr() ) )
                .AddItem( BindingTableItem::Sampler( samplerSlot, mSampler.GetPtr() ) ), mBindingLayout );
            recording.mBoundTarget = picture;
        }

        Transition( commands, picture, kSampled, kSampled );
        Transition( commands, image, kAcquired, kDrawnTo );

        auto pass{ RenderPassDescription{}
            .SetScopeName( "Present, full quad" )
            .SetRenderArea( Rect{ core::as<core::i32>( image->GetWidth() ), core::as<core::i32>( image->GetHeight() ) } )
            .AddRenderTarget( image, kColorBlack ) };
        commands.BeginRenderPass( pass );

        commands.BindPipeline( mPipeline.GetPtr() );
        commands.BindPipelineResources( BindResourcesDescription{}
            .SetPipelineLayout( mPipelineLayout.GetPtr() )
            .SetBindPoint( PipelineType::eGraphics )
            .AddResourceSet( kQuadSet, recording.mBindings.GetPtr() ) );
        commands.SetViewportState( ViewportState{}
            .AddViewportAndScissorRect( Viewport{ core::as<core::f32>( image->GetWidth() ), core::as<core::f32>( image->GetHeight() ) } ) );
        commands.Draw( DrawArguments{}
            .SetVertexCount( kTriangleVertexCount )
            .SetInstanceCount( 1 ) );

        commands.EndRenderPass();
        Transition( commands, image, kDrawnTo, kPresented );
    }

    auto RenderContext::RecordCopy( ICommandList& commands, TextureHandle picture, TextureHandle image ) -> void {
        MKT_BEGIN_PROFILER();

        // The picture can still have last frame's size during a resize, and a copy never scales:
        // it takes what fits both, and the rest is cleared.
        const TextureSlice region{
            .mWidth = eastl::min( picture->GetWidth(), image->GetWidth() ),
            .mHeight = eastl::min( picture->GetHeight(), image->GetHeight() ),
            .mDepth = 1
        };
        auto usage{ kAcquired };

        if ( region.mWidth != image->GetWidth() || region.mHeight != image->GetHeight() ) {
            Transition( commands, image, usage, kDrawnTo );
            commands.SetClearColor( image.GetPtr(), kColorBlack );
            usage = kDrawnTo;
        }

        Transition( commands, picture, kSampled, kCopiedFrom );
        Transition( commands, image, usage, kCopiedTo );
        commands.Copy( picture.GetPtr(), region, image.GetPtr(), region );
        Transition( commands, image, kCopiedTo, kPresented );
        Transition( commands, picture, kCopiedFrom, kSampled );
    }

    auto RenderContext::CanCopy( const ITexture& picture, const ITexture& image ) -> bool {
        return picture.GetFormat() == image.GetFormat() && picture.GetSampleCount() == image.GetSampleCount();
    }

    auto RenderContext::ReadPresentTime( Frame& frame ) -> void {
        if ( !frame.mIsTimed ) {
            return;
        }

        QueryResult begin{};
        QueryResult end{};
        frame.mIsTimed = false;

        if ( frame.mTimestamps->TryGetResult( kTimestampBegin, *mFrameFence, frame.mFenceValue, begin ) &&
             frame.mTimestamps->TryGetResult( kTimestampEnd, *mFrameFence, frame.mFenceValue, end ) &&
             end.mValues[0] >= begin.mValues[0] ) {
            mPresentMilliseconds = frame.mTimestamps->GetElapsedMilliseconds( begin.mValues[0], end.mValues[0] );
        }
    }

    auto RenderContext::SetPresentTarget( TextureHandle texture ) -> void {
        mMainWindow.mPicture = eastl::move( texture );
    }

    auto RenderContext::SetPresentTarget( const platform::IWindowSurface& window, TextureHandle texture ) -> void {
        for ( auto& target: mWindows ) {
            if ( target->mWindow == &window ) {
                target->mPicture = eastl::move( texture );
                return;
            }
        }
    }

    auto RenderContext::SetPresentMode( PresentMode mode ) -> void {
        if ( mMainWindow.mSwapChain ) {
            mMainWindow.mSwapChain->SetPresentMode( mode );
        }
    }

    auto RenderContext::SetPresentMethod( PresentMethod method ) -> void {
        mPresentMethod = method;
    }

    auto RenderContext::GetPresentMode() const -> PresentMode {
        return mMainWindow.mSwapChain ? mMainWindow.mSwapChain->GetPresentMode() : PresentMode::eVSync;
    }

    auto RenderContext::GetPresentMethod() const -> PresentMethod {
        return mPresentMethod;
    }

    auto RenderContext::GetPresentMilliseconds() const -> core::f64 {
        return mPresentMilliseconds;
    }

    auto RenderContext::GetGpuDevice() -> IGpuDevice* {
        return mDevice.get();
    }

    auto RenderContext::GetGpuDevice() const -> const IGpuDevice* {
        return mDevice.get();
    }

    auto RenderContext::GetSwapChain() const -> const ISwapChain* {
        return mMainWindow.mSwapChain.GetPtr();
    }
}// namespace mikoto::renderer
