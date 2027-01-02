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

#include <Core/CVar.hh>
#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Logging/Logger.hh>

#include <Material/Graph/MaterialCodegen.hh>

#include <FrameGraph/FrameGraph.hh>
#include <FrameGraph/ShaderLibrary.hh>

#include <Graphics/Core/FrameDebugger.hh>
#include <Graphics/Core/RenderSystem.hh>
#include <Graphics/Modules/Overlays/PhysicsDebugRenderer.hh>


#include <Shaders/ShaderCompiler.hh>

#include <Threading/TaskService.hh>

namespace mikoto::graphics {

    using namespace mikoto::core;

    RenderSystem::RenderSystem( const RenderSystemCreateInfo &options )
        : mWindow{ options.mWindow },
          mApi{ options.mApi },
          mPresentMode{ options.mPresentMode },
          mFrameGraphFlags{ options.mFrameGraphFlags } {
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
        UpdateMemoryShares();

        // From here on there is a device to shut down, also when a later step throws: the engine
        // calls Shutdown only on services that say they are initialized.
        mIsInitialized = true;

        mShaderLibrary->SetDevice( GetGpuDevice() );

        RegisterCrashTests();

        GetGpuDevice()->GetCrashDiagnostics().SetReportSection( "Engine", [this]( eastl::string &text ) {
            text += string::Format( "Frame: {}\nScene: {}\n", mFrameIndex, mReportedScene.empty() ? "(none)" : mReportedScene.c_str() );
        } );

        // Nobody looks at a dedicated server.
        if ( mApi == rhi::GraphicsAPI::eNull ) {
            return;
        }

        // Physics draws its debug view through this ( physics::IPhysicsDebugRenderer ); the
        // renderer owns the GPU side.
        mPhysicsDebugRenderer = PhysicsDebugRendererSimple::Create( PhysicsDebugRendererSimpleCreateInfo{}
                .SetName( "graphics::PhysicsDebugRendererSimple" )
                .SetShaderBasePath( "Resources/Shaders/slang" )
                .SetDevice( GetGpuDevice() ) );

        if ( mPhysicsDebugRenderer ) {
            mPhysicsDebugRenderer->Initialize();
        }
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
        mVideoBitstreams.Clear();

        if ( mPhysicsDebugRenderer ) {
            mPhysicsDebugRenderer->Shutdown();
            mPhysicsDebugRenderer.reset();
        }

        // Modules release their device objects before the context destroys the device.
        mUserShaders.Clear();
        mShaderLibrary.reset();

        mContext->Shutdown();
        mContext.reset();

        mIsInitialized = false;
    }

    auto RenderSystem::Update( float ts ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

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

        if ( mApi == rhi::GraphicsAPI::eNull || revision == mCompiledShapesWritten || now - mCompiledShapesChanged < kSettleTime || !mShaderLibrary ) {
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

    auto RenderSystem::GetVideoBitstreams() -> mediaplayer::VideoBitstreamCache & {
        return mVideoBitstreams;
    }

    auto RenderSystem::SetReportedScene( eastl::string_view name ) -> void {
        if ( mReportedScene != name ) {
            mReportedScene = name;
        }
    }

    auto RenderSystem::PrepareFrame() -> void {
        MKT_BEGIN_PROFILER();

        const auto prepareStart{ std::chrono::steady_clock::now() };
        // Compiler contexts hold whole Slang sessions; drop the idle ones between frames.
        if ( shaders::ShaderCompiler::HasInstance() ) {
            shaders::ShaderCompiler::Get().ReleaseIdleContexts();
        }

        mVideoBitstreams.Purge();
        mUserShaders.Update();

        const auto beforeAcquire{ std::chrono::steady_clock::now() };
        mCpuPrepareMilliseconds = std::chrono::duration<core::f64, std::milli>( beforeAcquire - prepareStart ).count();
        mCpuFrameActive = false;

        // Waiting for a reusable GPU slot/swapchain image is backpressure, not
        // CPU rendering work. Keep it out of the CPU-vs-GPU comparison.
        mContext->PrepareFrame();
        UpdateMemoryShares();
        ++mFrameIndex;

        mCpuFrameStart = std::chrono::steady_clock::now();
        mCpuFrameActive = true;
    }

    auto RenderSystem::SubmitFrame() -> void {
        MKT_BEGIN_PROFILER();

        mContext->SubmitFrame();
    }

    auto RenderSystem::PresentFrame() -> void {
        MKT_BEGIN_PROFILER();
        if ( mCpuFrameActive ) {
            mCpuFrameMilliseconds = mCpuPrepareMilliseconds + std::chrono::duration<core::f64, std::milli>( std::chrono::steady_clock::now() - mCpuFrameStart ).count();
            mCpuFrameActive = false;
        }

        mContext->Present();
        mFrameDebugger->Update();
    }

    auto RenderSystem::GetFrameGraphs() -> FrameGraphList& {
        return mFrameGraphs;
    }

    auto RenderSystem::CreateFrameGraph( const FrameGraphFlags flags ) -> eastl::unique_ptr<FrameGraph> {
        return eastl::make_unique<FrameGraph>( FrameGraphCreateInfo{
            .mDevice = GetGpuDevice(),
            .mShaderLibrary = GetShaderLibrary(),
            .mFlags = flags | mFrameGraphFlags,
            .mGraphs = MKT_ADDRESSOF( mFrameGraphs ),
            .mSubmit = [this]( rhi::SubmitInfo &&info, const rhi::QueueType queue ) {
                BatchSubmission( eastl::move( info ), queue );
            },
        } );
    }

    auto RenderSystem::GetFrameDebugger() -> FrameDebugger & {
        return *mFrameDebugger;
    }


    auto RenderSystem::GetCpuFrameMilliseconds() const -> core::f64 {
        return mCpuFrameMilliseconds;
    }

    auto RenderSystem::SetPresentTarget( rhi::TextureHandle texture ) -> void {
        MKT_BEGIN_PROFILER();
        return mContext->SetPresentTarget( texture );
    }

    auto RenderSystem::GetShaderLibrary() -> ShaderLibrary * {
        return mShaderLibrary.get();
    }

    auto RenderSystem::GetUserShaders() -> UserShaderLibrary * {
        return GetGpuDevice()->IsGraphicsApi( rhi::GraphicsAPI::eNull ) ? nullptr : &mUserShaders;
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

    auto RenderSystem::GetGpuDevice() -> rhi::IGpuDevice * {
        MKT_BEGIN_PROFILER();
        return mContext->GetGpuDevice();
    }

    auto RenderSystem::GetGpuDevice() const -> const rhi::IGpuDevice * {
        MKT_BEGIN_PROFILER();
        return mContext->GetGpuDevice();
    }

    auto RenderSystem::GetActiveGraphicsApi() const -> rhi::GraphicsAPI {
        MKT_BEGIN_PROFILER();
        return mApi;
    }

    auto RenderSystem::IsApiActive( const rhi::GraphicsAPI api ) const -> bool {
        MKT_BEGIN_PROFILER();
        return mApi == api;
    }

    auto RenderSystem::GetMemoryShares() -> MemoryShares& {
        return mMemoryShares;
    }

    auto RenderSystem::UpdateMemoryShares() -> void {
        const auto& device{ *GetGpuDevice() };
        mMemoryShares.Update( device.GetMemoryTotal(), device.GetMemoryAvailable() );
    }

    auto RenderSystem::InitContext() -> void {
        MKT_BEGIN_PROFILER();

        mFrameDebugger = eastl::make_unique<FrameDebugger>( GetRequestedFrameDebugger() );

        // The device's textures and the graph's barriers have to agree on it.
        const bool generalLayout{ mApi == rhi::GraphicsAPI::eVulkan && 
            core::CVarRegistry::Get()->GetValue<bool>( "renderer.general_layout", false ) };

        SetGeneralTextureLayout( generalLayout );
        
        const auto features{ ReadRequestedFeatures() };
        const auto validation{ ReadValidationLevel() };
        const auto crashDiagnostics{ ReadCrashDiagnostics() };

        // Crash reports tell from its label which pass didn't end, in games too.
        if ( crashDiagnostics != rhi::CrashDiagnosticsLevel::eOff || 
            validation != rhi::ValidationLevel::eOff || 
            mFrameDebugger->GetType() != FrameDebuggerType::eNone )
        {
            mFrameGraphFlags |= FrameGraphFlagsBits::EnableDebugNames;
        }

        auto context{ eastl::make_unique<RenderContext>( RenderContextCreateInfo{
            .mWindow = mWindow,
            .mApi = mApi,
            .mDeviceType = ReadDeviceType(),
            .mValidation = validation,
            .mCrashDiagnostics = crashDiagnostics,
            .mGeneralTextureLayout = generalLayout,
            .mFeatures = features.mFlags,
            .mOptionalFeatures = features.mOptional,
            .mPresentMode = mPresentMode,
            .mPresentMethod = ReadPresentMethod()
        } ) };

        // Kept only once it works: a context whose setup throws is gone at once.
        context->Initialize();
        mContext = eastl::move( context );
    }

    auto RenderSystem::ReadDeviceType() const -> rhi::GpuDeviceType {
        // Built games have no such setting: without one the device picks the best GPU there is.
        return rhi::InferGpuDeviceType( core::CVarRegistry::Get()->GetValue<eastl::string>( "device_type", eastl::string{} ) );
    }

    // An application may ask for "full"; without the setting, as in a built game, the report is small.
    auto RenderSystem::ReadCrashDiagnostics() const -> rhi::CrashDiagnosticsLevel {
        const auto setting{ core::CVarRegistry::Get()->GetValue<eastl::string>( "renderer.crash_diagnostics", eastl::string{ "basic" } ) };

        if ( setting == "off" ) {
            return rhi::CrashDiagnosticsLevel::eOff;
        }

        return setting == "full" ? rhi::CrashDiagnosticsLevel::eFull : rhi::CrashDiagnosticsLevel::eBasic;
    }

    // "renderer.vulkan_validation" and "renderer.d3d12_validation" are "off", "core" or "gpu".
    // Unset, and for the other APIs: core in Debug builds, off in the rest.
    auto RenderSystem::ReadValidationLevel() const -> rhi::ValidationLevel {
#if !defined( NDEBUG )
        constexpr auto kBuildDefault{ rhi::ValidationLevel::eCore };
#else
        constexpr auto kBuildDefault{ rhi::ValidationLevel::eOff };
#endif
        core::cstr name{};

        switch ( mApi ) {
            case rhi::GraphicsAPI::eVulkan:
                name = "renderer.vulkan_validation";
                break;
            case rhi::GraphicsAPI::eD3D12:
                name = "renderer.d3d12_validation";
                break;
            default:
                return kBuildDefault;
        }

        const auto setting{ core::CVarRegistry::Get()->GetValue<eastl::string>( name, eastl::string{} ) };

        if ( setting == "gpu" ) {
            return rhi::ValidationLevel::eGpuAssisted;
        }

        if ( setting == "core" ) {
            return rhi::ValidationLevel::eCore;
        }

        if ( setting == "off" ) {
            return rhi::ValidationLevel::eOff;
        }

        if ( !setting.empty() ) {
            MKT_CORE_LOGGER_WARN( "Unknown {} '{}'; expected off, core or gpu.", name, setting.c_str() );
        }

        return kBuildDefault;
    }

    auto RenderSystem::ReadRequestedFeatures() const -> RequestedFeatures {
        using Bits = rhi::GpuFeatureSupportFlagsBits;

        struct Feature {
            eastl::string_view mKey{};
            rhi::GpuFeatureSupportFlags mFlag{};
            bool mIsForGames{};
        };

        // The same keys for every API, so that changing it keeps the requests.
        constexpr Feature kFeatures[]{
            { "device_feature_raytracing_pipelines", Bits::RayTracingPipelines, true },
            { "device_feature_ray_queries", Bits::RayQueries, true },
            { "device_feature_shader_execution_reordering", Bits::ShaderExecutionReordering },
            { "device_feature_opacity_micromaps", Bits::OpacityMicromaps, true },
            { "device_feature_cluster_structures", Bits::ClusterStructures, true },
            { "device_feature_partitioned_top_levels", Bits::PartitionedTopLevels, true },
            { "device_feature_ray_tracing_tubes", Bits::RayTracingTubes, true },
            { "device_feature_mesh_shaders", Bits::MeshShaders, true },
            { "device_feature_task_shaders", Bits::TaskShaders, true },
            { "device_feature_mesh_shader_queries", Bits::MeshShaderQueries },
            { "device_feature_draw_indirect_count", Bits::DrawIndirectCount, true },
            { "device_feature_texture_compression", Bits::BCTextureCompression, true },
            { "device_feature_hardware_wireframe", Bits::HardwareWireframe },
            { "device_feature_presentation_support", Bits::WindowPresentation },
            { "device_feature_video_encoding", Bits::VideoEncoding, true },
            { "device_feature_video_decoding", Bits::VideoDecoding, true }
        };

        const auto &settings{ core::CVarRegistry::Get() };
        rhi::GpuFeatureSupportFlags requested{ Bits::None };
        rhi::GpuFeatureSupportFlags optional{ Bits::None };

        for ( const auto &[key, feature, isForGames]: kFeatures ) {
            // A game sets none of them: it takes what the player's GPU Device has.
            if ( !settings.Contains( key ) && isForGames ) {
                requested |= feature;
                optional |= feature;
            }
            else if ( settings.GetValue<bool>( key, false ) ) {
                requested |= feature;
            }
        }

        if ( requested.Has( Bits::TaskShaders ) && !optional.Has( Bits::TaskShaders ) ) {
            requested |= Bits::MeshShaders;
        }

        // A window always presents, whatever the setting says.
        if ( mWindow ) {
            requested |= Bits::WindowPresentation;
        }

        // RenderDoc hides video from Vulkan, and hands Direct3D 12's decoder textures that aren't the real ones.
        if ( mFrameDebugger->GetType() == FrameDebuggerType::eRenderDoc && ( requested.Has( Bits::VideoDecoding ) || requested.Has( Bits::VideoEncoding ) ) ) {
            requested &= ~( Bits::VideoDecoding | Bits::VideoEncoding );
            MKT_CORE_LOGGER_INFO( "Videos are off while RenderDoc is loaded." );
        }

        return { .mFlags = requested, .mOptional = optional };
    }

    // "renderer.present_method" is "quad" or "copy"; without it, the method each API has run with.
    auto RenderSystem::ReadPresentMethod() const -> PresentMethod {
        const auto setting{ core::CVarRegistry::Get()->GetValue<eastl::string>( "renderer.present_method", eastl::string{} ) };

        if ( setting == "quad" ) {
            return PresentMethod::eFullQuad;
        }

        if ( setting == "copy" ) {
            return PresentMethod::eCopy;
        }

        if ( !setting.empty() ) {
            MKT_CORE_LOGGER_WARN( "Unknown renderer.present_method '{}'; expected quad or copy.", setting.c_str() );
        }

        return mApi == rhi::GraphicsAPI::eVulkan ? PresentMethod::eFullQuad : PresentMethod::eCopy;
    }
}// namespace mikoto::graphics