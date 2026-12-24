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

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Renderer/Rhi/AftermathTracker.hh>
#include <Renderer/Rhi/CrashLog.hh>

#if MIKOTO_AFTERMATH

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <mutex>
#include <thread>
#include <vector>

#include <ankerl/unordered_dense.h>
#include <nlohmann/json.hpp>

#include <volk.h>

#if defined( _WIN32 )
#include <Platform/Windows/Windows.hh>

#include <directx/d3d12.h>

#include <GFSDK_Aftermath.h>
#endif

#include <GFSDK_Aftermath_Defines.h>
#include <GFSDK_Aftermath_GpuCrashDump.h>
#include <GFSDK_Aftermath_GpuCrashDumpDecoding.h>

namespace mikoto::renderer::rhi {

    static constexpr auto kSuccess{ GFSDK_Aftermath_Result_Success };

    struct AftermathTracker::State {
        struct Shader {
            eastl::string mName{};
            std::vector<core::ubyte> mBinary{};
        };

        CrashLog* mLog{};
        GraphicsAPI mApi{ GraphicsAPI::eInvalid };
        std::atomic_bool mActive{};

        std::mutex mMutex{};
        ankerl::unordered_dense::map<core::u64, Shader> mShaders{};
        ankerl::unordered_dense::map<core::u64, std::vector<core::ubyte>> mSourceInfo{};
        eastl::optional<Dump> mDump{};

#if defined( _WIN32 )
        ankerl::unordered_dense::map<ID3D12GraphicsCommandList*, GFSDK_Aftermath_ContextHandle> mContexts{};
#endif

        auto WriteDump( const void* data, core::u32 size ) -> void;
        MKT_NODISCARD auto DescribeShader( GFSDK_Aftermath_GpuCrashDump_Decoder decoder ) -> eastl::string;

        static void GFSDK_AFTERMATH_CALL OnDump( const void* data, core::u32 size, void* user );
        static void GFSDK_AFTERMATH_CALL OnDebugInfo( const void* data, core::u32 size, void* user );
        static void GFSDK_AFTERMATH_CALL OnDescription( PFN_GFSDK_Aftermath_AddGpuCrashDumpDescription add, void* user );
        static void GFSDK_AFTERMATH_CALL OnResolveMarker( const void* marker, core::u32 size, void* user, PFN_GFSDK_Aftermath_ResolveMarker resolve );

        static void GFSDK_AFTERMATH_CALL FindDebugInfo( const GFSDK_Aftermath_ShaderDebugInfoIdentifier* identifier, PFN_GFSDK_Aftermath_SetData set, void* user );
        static void GFSDK_AFTERMATH_CALL FindShader( const GFSDK_Aftermath_ShaderBinaryHash* hash, PFN_GFSDK_Aftermath_SetData set, void* user );
        static void GFSDK_AFTERMATH_CALL FindShaderByName( const GFSDK_Aftermath_ShaderDebugName* name, PFN_GFSDK_Aftermath_SetData set, void* user );
    };

    // The dump as JSON nests its warps differently from one driver to the next, so this takes the
    // first object that names a source file and a line, wherever it is.
    static auto FindSourceLine( const nlohmann::json& node ) -> eastl::string {
        if ( node.is_object() ) {
            std::string file{};
            core::i64 line{ -1 };

            for ( const auto& [key, value]: node.items() ) {
                std::string lower{ key };
                std::transform( lower.begin(), lower.end(), lower.begin(), []( unsigned char c ) { return static_cast<char>( std::tolower( c ) ); } );

                if ( value.is_string() && lower.find( "file" ) != std::string::npos ) {
                    file = value.get<std::string>();
                }
                else if ( value.is_number_integer() && lower.find( "line" ) != std::string::npos ) {
                    line = value.get<core::i64>();
                }
            }

            if ( !file.empty() && line >= 0 ) {
                return string::Format( "{}:{}", std::filesystem::path{ file }.filename().string(), line );
            }
        }

        if ( node.is_structured() ) {
            for ( const auto& child: node ) {
                if ( auto found{ FindSourceLine( child ) }; !found.empty() ) {
                    return found;
                }
            }
        }

        return {};
    }

    auto AftermathTracker::State::DescribeShader( GFSDK_Aftermath_GpuCrashDump_Decoder decoder ) -> eastl::string {
        core::u32 size{};

        if ( GFSDK_Aftermath_GpuCrashDump_GenerateJSON( decoder, GFSDK_Aftermath_GpuCrashDumpDecoderFlags_ALL_INFO,
                 GFSDK_Aftermath_GpuCrashDumpFormatterFlags_NONE, &FindDebugInfo, &FindShader, &FindShaderByName, this, &size ) == kSuccess && size > 1 ) {
            std::vector<char> text( size );

            if ( GFSDK_Aftermath_GpuCrashDump_GetJSON( decoder, size, text.data() ) == kSuccess ) {
                const auto document{ nlohmann::json::parse( text.data(), text.data() + size - 1, nullptr, false ) };

                if ( !document.is_discarded() ) {
                    if ( auto line{ FindSourceLine( document ) }; !line.empty() ) {
                        return line;
                    }
                }
            }
        }

        // Without debug info the dump still names the shaders that were running.
        core::u32 count{};

        if ( GFSDK_Aftermath_GpuCrashDump_GetActiveShadersInfoCount( decoder, &count ) != kSuccess || count == 0 ) {
            return {};
        }

        std::vector<GFSDK_Aftermath_GpuCrashDump_ShaderInfo> shaders( count );

        if ( GFSDK_Aftermath_GpuCrashDump_GetActiveShadersInfo( decoder, count, shaders.data() ) != kSuccess ) {
            return {};
        }

        for ( const auto& shader: shaders ) {
            GFSDK_Aftermath_ShaderBinaryHash hash{};

            if ( GFSDK_Aftermath_GetShaderHashForShaderInfo( GFSDK_Aftermath_Version_API, &shader, &hash ) == kSuccess ) {
                if ( const auto found{ mShaders.find( hash.hash ) }; found != mShaders.end() ) {
                    return found->second.mName;
                }
            }
        }

        return {};
    }

    auto AftermathTracker::State::WriteDump( const void* data, core::u32 size ) -> void {
        std::scoped_lock lock{ mMutex };

        // The driver can report the same crash twice.
        if ( mDump ) {
            return;
        }

        const auto stem{ CrashLog::MakeStem() };
        const auto path{ CrashLog::GetDirectory() / ( std::string{ stem.c_str() } + ".nv-gpudmp" ) };
        std::ofstream file{ path, std::ios::out | std::ios::binary | std::ios::trunc };
        file.write( static_cast<const char*>( data ), size );
        file.close();

        Dump dump{ .mFile = path };
        GFSDK_Aftermath_GpuCrashDump_Decoder decoder{};

        if ( GFSDK_Aftermath_GpuCrashDump_CreateDecoder( GFSDK_Aftermath_Version_API, data, size, &decoder ) == kSuccess ) {
            dump.mShader = DescribeShader( decoder );
            ( void )GFSDK_Aftermath_GpuCrashDump_DestroyDecoder( decoder );
        }

        mDump = eastl::move( dump );
    }

    // The driver calls these from its own threads, and nothing may leave them by exception.
    void GFSDK_AFTERMATH_CALL AftermathTracker::State::OnDump( const void* data, core::u32 size, void* user ) {
        try {
            static_cast<State*>( user )->WriteDump( data, size );
        } catch ( const std::exception& exception ) {
            MKT_CORE_LOGGER_ERROR( "Cannot write the GPU crash dump: {}", exception.what() );
        }
    }

    void GFSDK_AFTERMATH_CALL AftermathTracker::State::OnDebugInfo( const void* data, core::u32 size, void* user ) {
        auto& state{ *static_cast<State*>( user ) };
        GFSDK_Aftermath_ShaderDebugInfoIdentifier identifier{};

        if ( GFSDK_Aftermath_GetShaderDebugInfoIdentifier( GFSDK_Aftermath_Version_API, data, size, &identifier ) != kSuccess ) {
            return;
        }

        const auto* bytes{ static_cast<const core::ubyte*>( data ) };
        std::scoped_lock lock{ state.mMutex };
        state.mSourceInfo[identifier.id[0]] = { bytes, bytes + size };

        // Drivers before R615 keep this out of the dump, and Nsight Graphics asks for the file.
        std::ofstream file{ CrashLog::GetDirectory() / fmt::format( "shader-{:016x}-{:016x}.nvdbg", identifier.id[0], identifier.id[1] ), std::ios::out | std::ios::binary };
        file.write( static_cast<const char*>( data ), size );
    }

    void GFSDK_AFTERMATH_CALL AftermathTracker::State::OnDescription( PFN_GFSDK_Aftermath_AddGpuCrashDumpDescription add, void* ) {
        add( GFSDK_Aftermath_GpuCrashDumpDescriptionKey_ApplicationName, "Mikoto" );
    }

    void GFSDK_AFTERMATH_CALL AftermathTracker::State::OnResolveMarker( const void* marker, core::u32, void* user, PFN_GFSDK_Aftermath_ResolveMarker resolve ) {
        const auto name{ static_cast<State*>( user )->mLog->GetMarkerName( reinterpret_cast<std::uintptr_t>( marker ) ) };
        resolve( name.data(), static_cast<core::u32>( name.size() ) );
    }

    // Called while WriteDump holds the mutex.
    void GFSDK_AFTERMATH_CALL AftermathTracker::State::FindDebugInfo( const GFSDK_Aftermath_ShaderDebugInfoIdentifier* identifier, PFN_GFSDK_Aftermath_SetData set, void* user ) {
        const auto& known{ static_cast<State*>( user )->mSourceInfo };

        if ( const auto found{ known.find( identifier->id[0] ) }; found != known.end() ) {
            set( found->second.data(), static_cast<core::u32>( found->second.size() ) );
        }
    }

    void GFSDK_AFTERMATH_CALL AftermathTracker::State::FindShader( const GFSDK_Aftermath_ShaderBinaryHash* hash, PFN_GFSDK_Aftermath_SetData set, void* user ) {
        const auto& known{ static_cast<State*>( user )->mShaders };

        if ( const auto found{ known.find( hash->hash ) }; found != known.end() ) {
            set( found->second.mBinary.data(), static_cast<core::u32>( found->second.mBinary.size() ) );
        }
    }

    // Shaders carry their debug info themselves; none has a separate file.
    void GFSDK_AFTERMATH_CALL AftermathTracker::State::FindShaderByName( const GFSDK_Aftermath_ShaderDebugName*, PFN_GFSDK_Aftermath_SetData, void* ) {
    }

    AftermathTracker::AftermathTracker( CrashLog& log )
        : mState{ eastl::make_unique<State>() } {
        mState->mLog = &log;
    }

    AftermathTracker::~AftermathTracker() {
        if ( !mState->mActive ) {
            return;
        }

#if defined( _WIN32 )
        for ( const auto& [commands, context]: mState->mContexts ) {
            ( void )GFSDK_Aftermath_ReleaseContextHandle( context );
        }
#endif
        ( void )GFSDK_Aftermath_DisableGpuCrashDumps();
    }

    auto AftermathTracker::Start( GraphicsAPI api ) -> bool {
        MKT_BEGIN_PROFILER();
        const auto watched{ api == GraphicsAPI::eVulkan ? GFSDK_Aftermath_GpuCrashDumpWatchedApiFlags_Vulkan : GFSDK_Aftermath_GpuCrashDumpWatchedApiFlags_DX };
        mState->mApi = api;

        // Deferred: the driver keeps the debug info and hands it over only after a crash.
        const auto result{ GFSDK_Aftermath_EnableGpuCrashDumps( GFSDK_Aftermath_Version_API, watched,
            GFSDK_Aftermath_GpuCrashDumpFeatureFlags_DeferDebugInfoCallbacks,
            &State::OnDump, &State::OnDebugInfo, &State::OnDescription, &State::OnResolveMarker, mState.get() ) };

        mState->mActive = result == kSuccess;

        if ( !mState->mActive ) {
            MKT_CORE_LOGGER_INFO( "Nsight Aftermath is unavailable (0x{:08X}); GPU crash reports have no dump.", static_cast<core::u32>( result ) );
        }

        return mState->mActive;
    }

    auto AftermathTracker::AttachDevice( ID3D12Device* device ) -> void {
#if defined( _WIN32 )
        if ( !mState->mActive ) {
            return;
        }

        constexpr core::u32 kFlags{ GFSDK_Aftermath_FeatureFlags_EnableMarkers | GFSDK_Aftermath_FeatureFlags_EnableResourceTracking |
                                    GFSDK_Aftermath_FeatureFlags_GenerateShaderDebugInfo | GFSDK_Aftermath_FeatureFlags_EnableShaderErrorReporting };

        if ( GFSDK_Aftermath_DX12_Initialize( GFSDK_Aftermath_Version_API, kFlags, device ) != kSuccess ) {
            MKT_CORE_LOGGER_INFO( "Nsight Aftermath does not support this D3D12 device." );
        }
#endif
    }

    auto AftermathTracker::SetMarker( ID3D12GraphicsCommandList* commands, core::u64 marker ) -> void {
#if defined( _WIN32 )
        if ( !mState->mActive || !commands ) {
            return;
        }

        std::scoped_lock lock{ mState->mMutex };
        auto [context, created]{ mState->mContexts.try_emplace( commands ) };

        if ( created && GFSDK_Aftermath_DX12_CreateContextHandle( commands, &context->second ) != kSuccess ) {
            mState->mContexts.erase( context );
            return;
        }

        // Zero bytes: the marker is ours to resolve, so nothing is copied.
        ( void )GFSDK_Aftermath_SetEventMarker( context->second, reinterpret_cast<const void*>( static_cast<std::uintptr_t>( marker ) ), 0 );
#endif
    }

    auto AftermathTracker::RegisterShader( eastl::span<const core::ubyte> binary, eastl::string_view name ) -> void {
        if ( !mState->mActive ) {
            return;
        }

        GFSDK_Aftermath_ShaderBinaryHash hash{};
        auto result{ GFSDK_Aftermath_Result_Fail };

        if ( mState->mApi == GraphicsAPI::eVulkan ) {
            const GFSDK_Aftermath_SpirvCode code{ .pData = binary.data(), .size = static_cast<core::u32>( binary.size() ) };
            result = GFSDK_Aftermath_GetShaderHashSpirv( GFSDK_Aftermath_Version_API, &code, &hash );
        }
#if defined( _WIN32 )
        else {
            const D3D12_SHADER_BYTECODE code{ binary.data(), binary.size() };
            result = GFSDK_Aftermath_GetShaderHash( GFSDK_Aftermath_Version_API, &code, &hash );
        }
#endif

        if ( result == kSuccess ) {
            std::scoped_lock lock{ mState->mMutex };
            mState->mShaders[hash.hash] = { .mName = eastl::string{ name }, .mBinary = { binary.begin(), binary.end() } };
        }
    }

    auto AftermathTracker::WaitForDump() -> eastl::optional<Dump> {
        MKT_BEGIN_PROFILER();
        constexpr std::chrono::seconds kTimeout{ 5 };
        constexpr std::chrono::milliseconds kInterval{ 50 };

        if ( !mState->mActive ) {
            return {};
        }

        const auto deadline{ std::chrono::steady_clock::now() + kTimeout };

        while ( std::chrono::steady_clock::now() < deadline ) {
            auto status{ GFSDK_Aftermath_CrashDump_Status_Unknown };

            if ( GFSDK_Aftermath_GetCrashDumpStatus( &status ) != kSuccess || status == GFSDK_Aftermath_CrashDump_Status_CollectingDataFailed ||
                 status == GFSDK_Aftermath_CrashDump_Status_Finished ) {
                break;
            }

            std::this_thread::sleep_for( kInterval );
        }

        std::scoped_lock lock{ mState->mMutex };
        return mState->mDump;
    }

    auto AftermathTracker::IsActive() const -> bool {
        return mState->mActive;
    }
}// namespace mikoto::renderer::rhi

#else

namespace mikoto::renderer::rhi {

    struct AftermathTracker::State {
    };

    AftermathTracker::AftermathTracker( CrashLog& ) {
    }

    AftermathTracker::~AftermathTracker() = default;

    auto AftermathTracker::Start( GraphicsAPI ) -> bool {
        return false;
    }

    auto AftermathTracker::AttachDevice( ID3D12Device* ) -> void {
    }

    auto AftermathTracker::SetMarker( ID3D12GraphicsCommandList*, core::u64 ) -> void {
    }

    auto AftermathTracker::RegisterShader( eastl::span<const core::ubyte>, eastl::string_view ) -> void {
    }

    auto AftermathTracker::WaitForDump() -> eastl::optional<Dump> {
        return {};
    }

    auto AftermathTracker::IsActive() const -> bool {
        return false;
    }
}// namespace mikoto::renderer::rhi

#endif
