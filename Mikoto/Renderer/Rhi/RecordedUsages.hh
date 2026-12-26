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

#ifndef MIKOTO_RENDERER_RHI_RECORDED_USAGES_HH
#define MIKOTO_RENDERER_RHI_RECORDED_USAGES_HH

#include <EASTL/optional.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/CommandList.hh>
#include <Renderer/Rhi/Types.hh>

namespace mikoto::renderer::rhi {

    class DeviceObject;
    class ITexture;

    /**
     * How one recording used its resources last, as its barriers said. The next barrier of a pass
     * starts from there. Usage never lives on a resource: another list may record it differently.
     */
    class RecordedUsages final {
    public:
        auto Clear() -> void;
        auto Reserve( core::usize count ) -> void;
        auto Record( const BarrierDescription &barriers ) -> void;

        /** Returns only usage recorded here; first imports need an explicit source scope. */
        MKT_NODISCARD auto GetUsage( const DeviceObject *resource ) const -> eastl::optional<ResourceUsage>;

        /** Returns a covering texture use, or no value for unknown/mixed subresources. */
        MKT_NODISCARD auto GetTextureUsage( const ITexture *texture, const TextureSubresourceSet &range ) const -> eastl::optional<ResourceUsage>;

    private:
        // [Internal types]
        struct TextureUsage {
            TextureSubresourceSet mSubresources{};
            ResourceUsage mUsage{};
        };

        struct Entry {
            eastl::optional<ResourceUsage> mUsage{};
            eastl::vector<TextureUsage> mTextureUsages{};
        };

    private:
        // Addresses only: whatever a recording names outlives it ( ResourceLifetimes ).
        ankerl::unordered_dense::map<const DeviceObject *, Entry> mEntries{};
    };
}

#endif// MIKOTO_RENDERER_RHI_RECORDED_USAGES_HH
