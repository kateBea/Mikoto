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

#ifndef MIKOTO_RENDERER_CORE_MATERIAL_GRAPH_PAYLOAD_HH
#define MIKOTO_RENDERER_CORE_MATERIAL_GRAPH_PAYLOAD_HH

#include <EASTL/vector.h>
#include <EASTL/unordered_map.h>

#include <Assets/AssetTexture.hh>
#include <Assets/AssetLoadRegistry.hh>

#include <Material/MaterialGraphRuntime.hh>
#include <Renderer/Core/FrameGraphTypes.hh>

namespace mikoto::renderer {
    class TransferContext;

    /** Per-view bindings appended to an existing material buffer, with the same graph dependencies. */
    class MaterialGraphPayload final {
    public:
        auto Begin() -> void;
        auto Upload( TransferContext& context, FGBufferHandle buffer, core::usize parameterBytes ) -> void;

        MKT_NODISCARD auto HasChanges() const -> bool;

        /** Resolves graph textures and appends executable instructions.
         * @param context Current preparation/upload pass; imported textures use normal sampled bindings.
         * @param program Last valid, material-owned program.
         * @return Packed constants with an offset token; resolve its program address after Prepare().
         */
        MKT_NODISCARD auto Append( TransferContext& context, const material::MaterialGraphProgram& program ) -> material::MaterialGraphBinding;

        /** Sizes the existing parameter buffer before any GPU addresses are published.
         * @return Device address of the appended instruction area.
         */
        MKT_NODISCARD auto Prepare( TransferContext& context, FGBufferHandle buffer, core::usize parameterBytes ) -> core::u64;

    private:
        // [Internal types]
        struct TextureBinding {
            asset::AssetHandle<asset::Texture> mRequest{};
            bool mUsed{};
            bool mRequested{};
        };

    private:
        core::u64 mUploadedAddress{};
        core::usize mUploadedOffset{};
        eastl::vector<std::byte> mBytes{};
        eastl::vector<std::byte> mUploadedBytes{};
        eastl::unordered_map<eastl::string, TextureBinding> mTextures{};
    };
}

#endif// MIKOTO_RENDERER_CORE_MATERIAL_GRAPH_PAYLOAD_HH
