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

#ifndef MIKOTO_RENDERER_RHI_AFTERMATH_TRACKER_HH
#define MIKOTO_RENDERER_RHI_AFTERMATH_TRACKER_HH

#include <filesystem>

#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/Types.hh>

struct ID3D12Device;
struct ID3D12GraphicsCommandList;

namespace mikoto::renderer::rhi {
    class CrashLog;

    /**
     * NVIDIA's Nsight Aftermath: a crash dump with the faulting shader and its line.
     *
     * The SDK is optional. Without it ( MIKOTO_AFTERMATH is 0 ) Start returns false and every
     * other method does nothing.
     */
    class AftermathTracker final {
    public:
        /** What Aftermath left behind after a crash. */
        struct Dump {
            std::filesystem::path mFile{};

            /** "Name.slang:47", or the shader's name when the dump maps to no line; empty when unknown. */
            eastl::string mShader{};
        };

    public:
        explicit AftermathTracker( CrashLog& log );

        DISABLE_COPY_AND_MOVE_FOR( AftermathTracker );

        /** Before the device is created. False when the SDK or an NVIDIA driver is missing. */
        MKT_NODISCARD auto Start( GraphicsAPI api ) -> bool;

        /** D3D12 only: after the device is created. */
        auto AttachDevice( ID3D12Device* device ) -> void;

        /** D3D12 only: a marker on the command list. Vulkan uses its checkpoints. */
        auto SetMarker( ID3D12GraphicsCommandList* commands, core::u64 marker ) -> void;

        auto RegisterShader( eastl::span<const core::ubyte> binary, eastl::string_view name ) -> void;

        /** After the device was lost: waits, for a few seconds at most, until the dump is written. */
        MKT_NODISCARD auto WaitForDump() -> eastl::optional<Dump>;

        MKT_NODISCARD auto IsActive() const -> bool;

        ~AftermathTracker();

    private:
        // [Internal types]
        struct State;

    private:
        eastl::unique_ptr<State> mState;
    };
}// namespace mikoto::renderer::rhi

#endif// MIKOTO_RENDERER_RHI_AFTERMATH_TRACKER_HH
