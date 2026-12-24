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

#include <EASTL/vector.h>

#include <Core/Platform.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Filesystem/CacheDirectories.hh>
#include <Filesystem/FileService.hh>
#include <Filesystem/FileSystem.hh>

#include <Logging/Logger.hh>

#include <Renderer/Rhi/D3D12/D3D12PipelineLibrary.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )

namespace mikoto::renderer::d3d12 {

    using namespace mikoto::core;

    using Microsoft::WRL::ComPtr;

    // Pipelines can't be taken out of a library, so one full of old shaders starts over.
    static constexpr usize kMaxFileBytes{ 256 * 1024 * 1024 };

    PipelineLibrary::PipelineLibrary( ID3D12Device2& device, const eastl::string_view card )
        : mDevice{ device } {
        MKT_BEGIN_PROFILER();

        if ( filesystem::FileService::HasInstance() ) {
            mPath = filesystem::CacheDirectories::GetPipelinesFile( "D3D12", card );
            Open();
        }
    }

    auto PipelineLibrary::Open() -> void {
        mFile = filesystem::FileService::Get()->LoadFile( mPath );

        if ( !mFile.IsEmpty() && mFile->HasContents() && mFile->GetSize() <= kMaxFileBytes &&
             SUCCEEDED( mDevice.CreatePipelineLibrary( mFile->GetContentsBytes(), mFile->GetSize(), IID_PPV_ARGS( &mLibrary ) ) ) ) {
            return;
        }

        // None yet, or of another driver.
        mFile = filesystem::FileHandle::CreateEmpty();

        if ( FAILED( mDevice.CreatePipelineLibrary( nullptr, 0, IID_PPV_ARGS( &mLibrary ) ) ) ) {
            MKT_CORE_LOGGER_INFO( "D3D12 keeps no pipelines between starts on this system." );
        }
    }

    auto PipelineLibrary::Save() -> void {
        MKT_BEGIN_PROFILER();
        const std::scoped_lock lock{ mMutex };

        if ( !mLibrary || !mHasNew ) {
            return;
        }

        eastl::vector<u8> data( mLibrary->GetSerializedSize() );

        if ( FAILED( mLibrary->Serialize( data.data(), data.size() ) ) || !filesystem::ReplaceFileContents( mPath, data.data(), data.size() ) ) {
            MKT_CORE_LOGGER_WARN( "Cannot store the D3D12 pipelines '{}'.", mPath.GetC_Str() );
        }

        mHasNew = false;
    }

    template<typename Load, typename Create>
    auto PipelineLibrary::LoadOrCreate( const u64 key, const Load load, const Create create, ComPtr<ID3D12PipelineState>& pipeline ) -> HRESULT {
        MKT_BEGIN_PROFILER();
        const auto name{ string::ToWide( string::Format( "{:016x}", key ) ) };

        if ( mLibrary ) {
            const std::scoped_lock lock{ mMutex };

            if ( SUCCEEDED( load( name.c_str() ) ) ) {
                return S_OK;
            }
        }

        // The slow part, outside the lock.
        const auto result{ create() };

        if ( SUCCEEDED( result ) && mLibrary ) {
            const std::scoped_lock lock{ mMutex };
            mHasNew |= SUCCEEDED( mLibrary->StorePipeline( name.c_str(), pipeline.Get() ) );
        }

        return result;
    }

    auto PipelineLibrary::CreatePipeline( const u64 key, const D3D12_GRAPHICS_PIPELINE_STATE_DESC& description, ComPtr<ID3D12PipelineState>& pipeline ) -> HRESULT {
        return LoadOrCreate(
            key, [&]( const LPCWSTR name ) {
                return mLibrary->LoadGraphicsPipeline( name, &description, IID_PPV_ARGS( &pipeline ) );
            },
            [&] {
                return mDevice.CreateGraphicsPipelineState( &description, IID_PPV_ARGS( &pipeline ) );
            },
            pipeline );
    }

    auto PipelineLibrary::CreatePipeline( const u64 key, const D3D12_COMPUTE_PIPELINE_STATE_DESC& description, ComPtr<ID3D12PipelineState>& pipeline ) -> HRESULT {
        return LoadOrCreate(
            key, [&]( const LPCWSTR name ) {
                return mLibrary->LoadComputePipeline( name, &description, IID_PPV_ARGS( &pipeline ) );
            },
            [&] {
                return mDevice.CreateComputePipelineState( &description, IID_PPV_ARGS( &pipeline ) );
            },
            pipeline );
    }

    auto PipelineLibrary::CreatePipeline( const u64 key, const D3D12_PIPELINE_STATE_STREAM_DESC& description, ComPtr<ID3D12PipelineState>& pipeline ) -> HRESULT {
        return LoadOrCreate(
            key, [&]( const LPCWSTR name ) {
                return mLibrary->LoadPipeline( name, &description, IID_PPV_ARGS( &pipeline ) );
            },
            [&] {
                return mDevice.CreatePipelineState( &description, IID_PPV_ARGS( &pipeline ) );
            },
            pipeline );
    }
}// namespace mikoto::renderer::d3d12

#endif
