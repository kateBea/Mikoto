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

#include <Material/Graph/MaterialIR.hh>

namespace mikoto::material {
    /**
     * Shared with MaterialGraph_Helpers.slang: a register VM over float4 values. Scalars
     * are kept splatted across all four components.
     */
    inline constexpr core::u32 kMaterialGraphRegisterCount{ 12 };
    inline constexpr core::u32 kMaterialGraphNoRegister{ 0xFF };
    inline constexpr core::u32 kMaterialGraphOutputCount{ 16 };
    inline constexpr core::u32 kMaterialGraphMaxInstructions{ 4096 };
    inline constexpr core::u32 kMaterialGraphColorTextureBit{ 1u << 0 };

    /**
     * MaterialGraphInstruction::mOperation.x packs the opcode and, above it, the outputs the
     * instruction contributes to ( passes evaluating a subset skip the rest ). .y packs the
     * destination register and the first two sources; .z holds the other two sources, or a
     * sample's texture.
     */
    inline constexpr core::u32 kMaterialGraphOpcodeMask{ 0xFF };
    inline constexpr core::u32 kMaterialGraphOutputMaskShift{ 8 };
    inline constexpr core::u32 kMaterialGraphDestinationShift{ 0 };
    inline constexpr core::u32 kMaterialGraphSource0Shift{ 16 };
    inline constexpr core::u32 kMaterialGraphSource1Shift{ 24 };
    inline constexpr core::u32 kMaterialGraphSource2Shift{ 0 };
    inline constexpr core::u32 kMaterialGraphSource3Shift{ 8 };
    inline constexpr core::u32 kMaterialGraphFieldMask{ 0xFF };

    /**
     * MaterialGraphBinding::mConnectedMask keeps the output bits low, the compiled shape
     * number ( 0: interpret ) above them, and in its top bit whether the graph reads object
     * space ( the shaders then supply the instance's placement ). Shaders test outputs with
     * single-bit masks.
     */
    inline constexpr core::u32 kMaterialGraphCompiledShapeShift{ 16 };
    inline constexpr core::u32 kMaterialGraphMaxCompiledShapes{ 256 };
    inline constexpr core::u32 kMaterialGraphObjectSpaceBit{ 1u << 31 };

    /**
     * The OpenPBR parameters a graph can drive ( graph::kOpenPbrSurfacePins ), each replacing the
     * material's own value where the graph decides it. At most 16: mConnectedMask keeps them below
     * kMaterialGraphCompiledShapeShift.
     */
    enum class MaterialGraphOutput : core::u32 {
        eColor,
        eMetallic,
        eRoughness,
        eEmissionStrength,
        eEmissionColor,
        eOpacity,
        eNormal,
        eDensity, /**< in a volume; in a surface, how much of it is an iris under the coat */
        eCoatWeight,
        eFuzzWeight,
        eTransmissionWeight,
        eThinFilmWeight,
        eSpecularWeight,
        eCoatRoughness,
        eSubsurfaceWeight,
        eFuzzColor,
    };

    /** What an instruction does. The numbers are shared with the shaders. */
    enum class MaterialGraphOperation : core::u32 {
        eLiteral, /**< mValue */
        eInput, /**< .w: graph::MaterialInput */
        eAdd,
        eSubtract,
        eMultiply,
        eDivide,
        ePower,
        eMinimum,
        eMaximum,
        eAbsolute,
        eFloor,
        eFraction,
        eSaturate,
        eOneMinus,
        eSine,
        eCosine,
        eClamp,
        eLerp,
        eStep,
        eSmoothStep,
        eSelect,
        eDot, /**< .w: width */
        eCross,
        eNormalize, /**< .w: width */
        eLength, /**< .w: width */
        eComponent, /**< .w: index */
        eAppend, /**< .w: first width | second width << 4 */
        eSwizzle, /**< .w: count << 8 | four 2-bit indices */
        eConvert, /**< .w: from width | to width << 4 | color << 8 */
        eTransform, /**< .w: from space << 8 | to space */
        eTexture2D, /**< .z: texture, .w: kMaterialGraphColorTextureBit | graph::kSampleAddressing */
        eTextureCube,
        eNormalMap,
        eNoise,
        eVoronoi,
        eStore, /**< .w: MaterialGraphOutput */

        // .w: graph::PackMaterialXNoise
        eMaterialXNoise,
        eMaterialXFractal,
        eMaterialXCellNoise,
        eMaterialXWorley,

        eHsvToRgb,
        eRgbToHsv,
    };

    /** An instruction as shaders read it. */
    struct MaterialGraphInstruction {
        /** Opcode and outputs, packed registers, sources or texture, immediate. */
        core::uint4 mOperation{};
        core::float4 mValue{};

        MKT_NODISCARD auto GetOperation() const -> MaterialGraphOperation {
            return static_cast<MaterialGraphOperation>( mOperation.x & kMaterialGraphOpcodeMask );
        }

        /** MaterialGraphOutput bits this instruction contributes to. */
        MKT_NODISCARD auto GetOutputs() const -> core::u32 {
            return mOperation.x >> kMaterialGraphOutputMaskShift;
        }
    };

    /** The start of a program: its size, which outputs it sets, and the values of those that are constant. */
    struct MaterialGraphProgramHeader {
        // Instruction count, authored outputs, constant outputs, connected inputs.
        core::uint4 mOptions{};
        eastl::array<core::float4, kMaterialGraphOutputCount> mValues{};
    };

    /** CPU/GPU binding; constant graphs use these values without a program allocation. */
    struct MaterialGraphBinding {
        // The program, and which outputs it drives.
        core::u64 mProgram{};
        core::u32 mConstantMask{};
        core::u32 mConnectedMask{};

        // Values of outputs that are constant.
        core::float4 mColorOpacity{};
        core::float4 mSurface{}; /**< Metallic, roughness, emission strength, density. */
        core::float4 mEmission{};
        core::float4 mNormal{};
        core::float4 mLayers{}; /**< Coat, fuzz, transmission and thin-film weights. */
        core::float4 mLobes{}; /**< Specular weight, coat roughness, subsurface weight. */
        core::float4 mFuzzColor{};
    };

    /** Immutable CPU program; renderer bindings and GPU addresses remain per view. */
    struct MaterialGraphProgram {
        MaterialGraphProgramHeader mHeader{};
        eastl::vector<MaterialGraphInstruction> mInstructions{};
        eastl::vector<filesystem::Path> mTextures{};
        core::u64 mShapeHash{}; /**< The encoder's HashProgramShape, for compiled materials. */

        /** CPU-only native settings. Never uploaded with graph bytecode. */
        eastl::string mProperties{};

        MKT_NODISCARD auto HasOutput( MaterialGraphOutput output ) const -> bool;
        MKT_NODISCARD auto IsConstant( MaterialGraphOutput output ) const -> bool;
        MKT_NODISCARD auto IsConnected( MaterialGraphOutput output ) const -> bool;
        /** Whether the code for any of @p outputs ( MaterialGraphOutput bits ) reads @p input.
         * Normal maps and transforms read the tangent frame ( tangent and world normal ).
         */
        MKT_NODISCARD auto ReadsInput( graph::MaterialInput input, core::u32 outputs = ~core::u32{} ) const -> bool;
        MKT_NODISCARD auto operator==( const MaterialGraphProgram& other ) const -> bool;
        MKT_NODISCARD auto GetValue( MaterialGraphOutput output, core::float4 fallback ) const -> core::float4;

        /** Builds an address-free GPU binding; the renderer supplies its view-local program address.
         * @return Packed constants and authored connection mask.
         */
        MKT_NODISCARD auto GetBinding() const -> MaterialGraphBinding;
    };
}

#endif// MIKOTO_MATERIAL_MATERIAL_GRAPH_RUNTIME_HH
