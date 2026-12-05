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

#ifndef MIKOTO_RENDERER_RHI_COMMAND_LIST_RESOURCES_HH
#define MIKOTO_RENDERER_RHI_COMMAND_LIST_RESOURCES_HH

#include <EASTL/optional.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <Renderer/Rhi/CommandList.hh>

namespace mikoto::renderer::rhi {

    struct RecordedTextureUsage {
        TextureSubresourceSet mSubresources{};
        ResourceUsage mUsage{};
    };

    struct RecordedResource {
        DeviceObjectHandle mResource{};
        eastl::optional<ResourceUsage> mUsage{};
        eastl::vector<RecordedTextureUsage> mTextureUsages{};
    };

    /** References and fine-grained uses owned by one command-buffer recording. */
    class CommandListResources {
    public:
        auto Reserve( core::usize count ) -> void;
        auto Retain( const DeviceObject* resource ) -> void;
        auto Record( const BarrierDescription& barriers ) -> void;
        auto Clear() -> void;

        /** Returns only usage recorded here; first imports need an explicit source scope. */
        MKT_NODISCARD auto GetUsage( const DeviceObject* resource ) const -> eastl::optional<ResourceUsage>;

        /** Returns a covering texture use, or no value for unknown/mixed subresources. */
        MKT_NODISCARD auto GetTextureUsage( const ITexture* texture, const TextureSubresourceSet& range ) const -> eastl::optional<ResourceUsage>;
        MKT_NODISCARD auto GetSize() const -> core::usize;

    private:
        ankerl::unordered_dense::map<const DeviceObject*, RecordedResource> mResources{};
    };
}

#endif// MIKOTO_RENDERER_RHI_COMMAND_LIST_RESOURCES_HH
