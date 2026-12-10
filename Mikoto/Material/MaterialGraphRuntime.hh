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

#ifndef MIKOTO_MATERIAL_MATERIAL_GRAPH_RUNTIME_HH
#define MIKOTO_MATERIAL_MATERIAL_GRAPH_RUNTIME_HH

#include <EASTL/array.h>
#include <EASTL/vector.h>

#include <Core/Types.hh>
#include <Core/Core.hh>
#include <Filesystem/Path.hh>

namespace mikoto::material {
    // Shared with MaterialGraph_Helpers.slang. Postfix expressions keep a small
    // bounded evaluation stack; compilation rejects expressions exceeding it.
    inline constexpr core::u32 kMaterialGraphStackSize{ 8 };
    inline constexpr core::u32 kMaterialGraphOutputCount{ 8 };
    inline constexpr core::u32 kMaterialGraphMaxInstructions{ 4096 };
    inline constexpr core::u32 kMaterialGraphColorTextureBit{ 1u << 0 };
    inline constexpr core::u32 kMaterialGraphTextureGradientBit{ 1u << 1 };

    enum class MaterialGraphOutput : core::u32 {
        eColor,
        eMetallic,
        eRoughness,
        eEmissionStrength,
        eEmissionColor,
        eOpacity,
        eNormal,
        eDensity,
    };

    enum class MaterialGraphOperation : core::u32 {
        eLiteral,
        eUV,
        eWorldPosition,
        eWorldNormal,
        eTangent,
        eVertexColor,
        eInputColor,
        eDepth,
        eParticleAge,
        eDensity,
        eHeight,
        eAdd,
        eSubtract,
        eMultiply,
        eDivide,
        ePower,
        eClamp,
        eLerp,
        eTexture2D,
        eTextureCube,
        eNormalMap,
        eStore,
    };

    struct MaterialGraphInstruction {
        // Opcode, destination output, texture binding/type, reserved.
        core::uint4 mOperation{};
        core::float4 mValue{};
    };

    struct MaterialGraphProgramHeader {
        // Instruction count, authored outputs, constant outputs, connected inputs.
        core::uint4 mOptions{};
        eastl::array<core::float4, kMaterialGraphOutputCount> mValues{};
    };

    /** CPU/GPU binding; constant graphs use these values without a program allocation. */
    struct MaterialGraphBinding {
        core::u64 mProgram{};
        core::u32 mConstantMask{};
        core::u32 mConnectedMask{};
        core::float4 mColorOpacity{};
        core::float4 mSurface{};// Metallic, roughness, emission strength, density.
        core::float4 mEmission{};
        core::float4 mNormal{};
    };

    /** Immutable CPU program; renderer bindings and GPU addresses remain per view. */
    struct MaterialGraphProgram {
        MaterialGraphProgramHeader mHeader{};
        eastl::vector<MaterialGraphInstruction> mInstructions{};
        eastl::vector<filesystem::Path> mTextures{};

        // CPU-only native settings. Never uploaded with graph bytecode.
        eastl::string mProperties{};

        MKT_NODISCARD auto HasOutput( MaterialGraphOutput output ) const -> bool;
        MKT_NODISCARD auto IsConstant( MaterialGraphOutput output ) const -> bool;
        MKT_NODISCARD auto IsConnected( MaterialGraphOutput output ) const -> bool;
        MKT_NODISCARD auto operator==( const MaterialGraphProgram& other ) const -> bool;
        MKT_NODISCARD auto GetValue( MaterialGraphOutput output, core::float4 fallback ) const -> core::float4;

        /** Builds an address-free GPU binding; the renderer supplies its view-local program address.
         * @return Packed constants and authored connection mask.
         */
        MKT_NODISCARD auto GetBinding() const -> MaterialGraphBinding;
    };
}

#endif// MIKOTO_MATERIAL_MATERIAL_GRAPH_RUNTIME_HH
