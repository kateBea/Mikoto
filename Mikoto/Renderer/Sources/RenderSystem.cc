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

#include <chrono>
#include <filesystem>
#include <fstream>

#include <algorithm>
#include <array>
#include <exception>
#include <thread>
#include <utility>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <ImGui/ImGuiService.hh>

#include <Logging/Logger.hh>

#include <Material/Graph/MaterialCodegen.hh>

#include <Renderer/Core/PhysicsDebugRenderer.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/ShaderLibrary.hh>
#include <Ui/RmlUiService.hh>


#include <Shaders/ShaderCompiler.hh>

#include <Threading/TaskService.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;

    RenderSystem::RenderSystem( const RenderSystemCreateInfo &options )
        : mWindow{ options.mWindow }, mApi{ options.mApi }, mRefreshRate{ options.mRefreshRate }, mEnableImGui{ options.mEnableImGui } {
    }

    RenderSystem::~RenderSystem() = default;

    auto RenderSystem::Initialize() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        MKT_CORE_LOGGER_INFO( "Initializing RenderSystem..." );

        // Shaders compile through the application's compiler when it runs; without
        // one, only modules in the disk cache load.
        mShaderLibrary = eastl::make_unique<ShaderLibrary>( ShaderLibraryDescription{
            .mApi = mApi,
            .mCompiler = shaders::ShaderCompiler::GetPtr(),
        } );

        InitContext();
        mShaderLibrary->SetDevice( GetGpuDevice() );

        // Physics draws its debug view through this ( physics::IPhysicsDebugRenderer ); the
        // renderer owns the GPU side.
        mPhysicsDebugRenderer = PhysicsDebugRendererSimple::Create( PhysicsDebugRendererSimpleCreateInfo{}
                .SetName( "renderer::PhysicsDebugRendererSimple" )
                .SetShaderBasePath( "Resources/Shaders/slang" )
                .SetDevice( GetGpuDevice() ) );

        if ( mPhysicsDebugRenderer ) {
            mPhysicsDebugRenderer->Initialize();
        }

        mUiService = eastl::make_unique<ui::RmlUiService>( GetGpuDevice() );
        mUiService->Initialize();

        mIsInitialized = true;
    }

    auto RenderSystem::Shutdown() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        if ( !mIsInitialized ) {
            return;
        }

        // The Log comes after so we know the service was
        // initialized before attempting to shut it down
        MKT_CORE_LOGGER_INFO( "Shutting down RenderService..." );

        GetGpuDevice()->WaitIdle();
        mVideoBitstreams.clear();

        if ( mPhysicsDebugRenderer ) {
            mPhysicsDebugRenderer->Shutdown();
            mPhysicsDebugRenderer.reset();
        }

        if ( mUiService ) {
            mUiService->Shutdown();
            mUiService.reset();
        }

        // Modules release their device objects before the context destroys the device.
        mShaderLibrary.reset();

        if ( mImguiService && mEnableImGui ) {
            mImguiService->Shutdown();
            mImguiService.reset();
        }

        mContext->Shutdown();
        mContext = nullptr;

        mIsInitialized = false;
    }

    auto RenderSystem::Update( float ts ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        mContext->Update();
        UpdateCompiledMaterials();
    }

    // Writes base/CompiledMaterials.slang once compiled material shapes stop changing, then
    // drops the library's modules: shaders including the file recompile, the rest reload from
    // the disk cache. Renderers rebuild on the new shader revision.
    auto RenderSystem::UpdateCompiledMaterials() -> void {
        constexpr std::chrono::seconds kSettleTime{ 2 };
        const auto revision{ material::graph::GetCompiledShapesRevision() };
        const auto now{ std::chrono::steady_clock::now() };

        if ( revision != mCompiledShapesSeen ) {
            mCompiledShapesSeen = revision;
            mCompiledShapesChanged = now;
        }

        if ( revision == mCompiledShapesWritten || now - mCompiledShapesChanged < kSettleTime || !mShaderLibrary ) {
            return;
        }

        mCompiledShapesWritten = revision;
        const auto path{ mShaderLibrary->GetRootPath().GetPathTyped<std::filesystem::path>() / "base" / "CompiledMaterials.slang" };
        const auto module{ material::graph::GenerateCompiledMaterialsModule() };
        std::ofstream file{ path, std::ios::binary | std::ios::trunc };
        file.write( module.data(), static_cast<std::streamsize>( module.size() ) );

        if ( !file ) {
            MKT_CORE_LOGGER_ERROR( "Cannot write compiled materials to '{}'; they keep running on the interpreter.", path.string() );
            return;
        }

        file.close();
        mShaderLibrary->Clear();
        ++mShaderRevision;
    }

    auto RenderSystem::BatchSubmission( rhi::SubmitInfo &&submitInfo, rhi::QueueType queue ) -> void {
        MKT_BEGIN_PROFILER();
        mContext->BatchSubmission( eastl::move( submitInfo ), queue );
    }

    auto RenderSystem::AcquireVideoBitstream( const Ref<asset::VideoClip> &clip, rhi::IVideoDecoder *decoder ) -> Ref<VideoBitstream> {
        const auto found{ mVideoBitstreams.find( clip.GetPtr() ) };

        if ( found != mVideoBitstreams.end() ) {
            return found->second;
        }

        auto stream{ VideoBitstream::Create( clip, decoder ) };
        mVideoBitstreams.emplace( clip.GetPtr(), stream );
        return stream;
    }

    auto RenderSystem::PrepareFrame() -> void {
        MKT_BEGIN_PROFILER();

        const auto prepareStart{ std::chrono::steady_clock::now() };
        // Compiler contexts hold whole Slang sessions; drop the idle ones between frames.
        if ( shaders::ShaderCompiler::HasInstance() ) {
            shaders::ShaderCompiler::Get().ReleaseIdleContexts();
        }

        // Submitted command lists retain the underlying buffer until their GPU work completes.
        for ( auto entry{ mVideoBitstreams.begin() }; entry != mVideoBitstreams.end(); ) {
            if ( entry->second->GetRefCount() == 1 ) {
                entry = mVideoBitstreams.erase( entry );
            }
            else {
                ++entry;
            }
        }

        const auto beforeAcquire{ std::chrono::steady_clock::now() };
        mCpuPrepareMilliseconds = std::chrono::duration<core::f64, std::milli>( beforeAcquire - prepareStart ).count();
        mCpuFrameActive = false;

        // Waiting for a reusable GPU slot/swapchain image is backpressure, not
        // CPU rendering work. Keep it out of the CPU-vs-GPU comparison.
        mContext->PrepareFrame();
        ++mFrameIndex;


        mCpuFrameStart = std::chrono::steady_clock::now();
        mCpuFrameActive = true;

        // Using the GUI library is optional, we
        // need to check for availability
        if ( mEnableImGui && mImguiService ) {
            mImguiService->PrepareFrame();
        }
    }

    auto RenderSystem::SubmitFrame() -> void {
        MKT_BEGIN_PROFILER();

        if ( mEnableImGui && mImguiService ) {
            mImguiService->EndFrame();
        }

        mContext->SubmitFrame();
    }

    auto RenderSystem::PresentFrame() -> void {
        MKT_BEGIN_PROFILER();
        if ( mCpuFrameActive ) {
            mCpuFrameMilliseconds = mCpuPrepareMilliseconds + std::chrono::duration<core::f64, std::milli>( std::chrono::steady_clock::now() - mCpuFrameStart ).count();
            mCpuFrameActive = false;
        }

        mContext->Present();
    }


    auto RenderSystem::GetCpuFrameMilliseconds() const -> core::f64 {
        return mCpuFrameMilliseconds;
    }

    auto RenderSystem::UpdateInterfaces() -> void {
        MKT_BEGIN_PROFILER();

        if ( mUiService ) {
            mUiService->UpdateInterfaces( mFrameIndex );
        }
    }

    auto RenderSystem::GetUiService() -> ui::RmlUiService * {
        return mUiService.get();
    }

    auto RenderSystem::SetPresentTarget( renderer::rhi::TextureHandle texture ) -> void {
        MKT_BEGIN_PROFILER();
        return mContext->SetPresentTarget( texture );
    }

    auto RenderSystem::GetShaderLibrary() -> ShaderLibrary * {
        return mShaderLibrary.get();
    }

    auto RenderSystem::GetPhysicsDebugRenderer() -> PhysicsDebugRendererSimple * {
        return mPhysicsDebugRenderer.get();
    }


    auto RenderSystem::GetContext() -> RenderContext * {
        MKT_BEGIN_PROFILER();
        return mContext.get();
    }

    auto RenderSystem::GetContext() const -> const RenderContext * {
        MKT_BEGIN_PROFILER();
        return mContext.get();
    }

    auto RenderSystem::GetGpuDevice() -> renderer::rhi::IGpuDevice * {
        MKT_BEGIN_PROFILER();
        return mContext->GetGpuDevice();
    }

    auto RenderSystem::GetGpuDevice() const -> const renderer::rhi::IGpuDevice * {
        MKT_BEGIN_PROFILER();
        return mContext->GetGpuDevice();
    }

    auto RenderSystem::GetActiveGraphicsApi() const -> renderer::rhi::GraphicsAPI {
        MKT_BEGIN_PROFILER();
        return mApi;
    }

    auto RenderSystem::IsApiActive( const renderer::rhi::GraphicsAPI api ) const -> bool {
        MKT_BEGIN_PROFILER();
        return mApi == api;
    }

    auto RenderSystem::InitContext() -> void {
        MKT_BEGIN_PROFILER();

        const RenderContextCreateInfo createInfo{
            .mWindow = mWindow,
            .mRefreshRate = mRefreshRate,
            .mApi = mApi
        };

        mContext = RenderContext::Create( createInfo );

        if ( !mContext ) {
            MKT_THROW_RUNTIME_ERROR( "No valid context could be selected" );
        }

        if ( !mContext->Init() ) {
            MKT_CORE_LOGGER_CRITICAL( "RenderSystem::Init - Could not initialize Render context." );
        }
        else {
            // If we managed to create a valid API
            // context we can initialize the GUI library
            if ( mEnableImGui && mWindow ) {
                InitGuiService();
            }
        }
    }

    auto RenderSystem::InitGuiService() -> void {
        MKT_BEGIN_PROFILER();

        // Imgui service
        imgui::ImGuiServiceDescription imguiServiceCreateInfo{
            .mWindow = mWindow,
            .mDevice = GetGpuDevice(),
            .mApi = mApi
        };

        mImguiService = eastl::make_unique<imgui::ImGuiService>( imguiServiceCreateInfo );
        mImguiService->Initialize();
    }

}// namespace mikoto::renderer