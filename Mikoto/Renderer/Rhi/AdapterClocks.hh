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


#ifndef MIKOTO_RENDERER_RHI_ADAPTER_CLOCKS_HH
#define MIKOTO_RENDERER_RHI_ADAPTER_CLOCKS_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::renderer::rhi {

    /** How fast a graphics card runs at the moment, in megahertz. Zero where nobody says. */
    struct GpuClocks {
        core::f32 mCore{};
        core::f32 mMemory{};
    };

    /**
     * Asks Windows for the clocks of a graphics card. It works for every vendor and every graphics API; on other
     * systems the clocks stay unknown.
     */
    class AdapterClocks final : public core::INonCopyable {
    public:
        AdapterClocks() = default;

        /** @param luid The adapter's number in Windows ( LUID ), as DXGI and Vulkan name it. */
        auto Open( core::u64 luid ) -> void;
        auto Close() -> void;

        MKT_NODISCARD auto Read() const -> GpuClocks;

        ~AdapterClocks();

    private:
        core::u32 mAdapter{};
    };
}// namespace mikoto::renderer::rhi

#endif// MIKOTO_RENDERER_RHI_ADAPTER_CLOCKS_HH
