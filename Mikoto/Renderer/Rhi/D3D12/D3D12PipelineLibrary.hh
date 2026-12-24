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

#ifndef MIKOTO_RENDERER_RHI_D3D12_D3D12_PIPELINE_LIBRARY_HH
#define MIKOTO_RENDERER_RHI_D3D12_D3D12_PIPELINE_LIBRARY_HH

#include <mutex>

#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Platform.hh>

#include <Filesystem/File.hh>
#include <Filesystem/Path.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )

#include <Platform/Windows/Windows.hh>

#include <directx/d3d12.h>
#include <wrl.h>

namespace mikoto::renderer::d3d12 {

    /**
     * Keeps compiled pipelines between starts, as Vulkan's pipeline cache does. The file is per graphics
     * card; D3D12 rejects it after a driver update, and then it starts empty. Without a file service, or
     * under a debugger that doesn't support libraries, every pipeline is simply compiled.
     *
     * Pipelines may be made on several threads at once.
     * https://learn.microsoft.com/en-us/windows/win32/api/d3d12/nn-d3d12-id3d12pipelinelibrary
     */
    class PipelineLibrary final : public core::INonCopyable {
    public:
        explicit PipelineLibrary( ID3D12Device2& device, eastl::string_view card );

        /** Writes the file if a pipeline was added. */
        auto Save() -> void;

        // The pipeline kept under the key, or a new one, which is then kept. The key names everything in
        // the description; D3D12 compares the rest.
        MKT_NODISCARD auto CreatePipeline( core::u64 key, const D3D12_GRAPHICS_PIPELINE_STATE_DESC& description, Microsoft::WRL::ComPtr<ID3D12PipelineState>& pipeline ) -> HRESULT;
        MKT_NODISCARD auto CreatePipeline( core::u64 key, const D3D12_COMPUTE_PIPELINE_STATE_DESC& description, Microsoft::WRL::ComPtr<ID3D12PipelineState>& pipeline ) -> HRESULT;
        MKT_NODISCARD auto CreatePipeline( core::u64 key, const D3D12_PIPELINE_STATE_STREAM_DESC& description, Microsoft::WRL::ComPtr<ID3D12PipelineState>& pipeline ) -> HRESULT;

    private:
        // [Internal usage]
        auto Open() -> void;

        template<typename Load, typename Create>
        MKT_NODISCARD auto LoadOrCreate( core::u64 key, Load load, Create create, Microsoft::WRL::ComPtr<ID3D12PipelineState>& pipeline ) -> HRESULT;

    private:
        ID3D12Device2& mDevice;
        filesystem::Path mPath{};

        // The library reads from the file's bytes for as long as it lives.
        filesystem::FileHandle mFile{};
        Microsoft::WRL::ComPtr<ID3D12PipelineLibrary1> mLibrary{};

        std::mutex mMutex{};
        bool mHasNew{ false };
    };
}// namespace mikoto::renderer::d3d12

#endif

#endif// MIKOTO_RENDERER_RHI_D3D12_D3D12_PIPELINE_LIBRARY_HH
