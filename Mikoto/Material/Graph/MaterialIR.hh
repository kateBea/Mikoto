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
#ifndef MIKOTO_MATERIAL_GRAPH_MATERIAL_IR_HH
#define MIKOTO_MATERIAL_GRAPH_MATERIAL_IR_HH

#include <string>

#include <ankerl/unordered_dense.h>
#include <EASTL/fixed_vector.h>
#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Material/Graph/MaterialValue.hh>

namespace mikoto::material::graph {
    using NodeID = core::u64;
    inline constexpr NodeID kInvalidNodeID{ ~NodeID{} };

    /** An SSA value: the index of the instruction that computes it. */
    using IRValue = core::u32;
    inline constexpr IRValue kInvalidIRValue{ ~IRValue{} };

    inline constexpr core::u32 kMaxIRArguments{ 4 };
    inline constexpr core::u32 kMaxIRExtra{ 12 };

    /** Operations of the material IR. Both backends consume it: the register VM
     * ( MaterialGraph_Helpers.slang ) and the generated Slang of compiled materials.
     */
    enum class IROp : core::u16 {
        // Leaves
        eConstant, /**< mConstant */
        eInput, /**< mImmediate: MaterialInput */
        eParameter, /**< mImmediate: parameter index */
        eTexture, /**< mImmediate: texture slot */

        /** Component-wise math ( the result has the widest argument's width ) */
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
        eClamp, /**< value, minimum, maximum */
        eLerp, /**< a, b, t */
        eStep, /**< edge, value */
        eSmoothStep, /**< edge0, edge1, value */
        eSelect, /**< condition ( > 0.5 ), a, b */

        // Vector
        eDot,
        eCross,
        eNormalize,
        eLength,
        eComponent, /**< mImmediate: component index */
        eAppend, /**< concatenates the arguments' components */
        eSwizzle, /**< mImmediate: four 2-bit component indices, mType gives the count */
        eConvert, /**< to mType ( implicit link conversion ) */
        eTransform, /**< mImmediate: MaterialSpace pair ( from << 8 | to ) */

        /** Colour ( MaterialX's hsvtorgb and rgbtohsv, the OSL formulas ) */
        eHsvToRgb,
        eRgbToHsv,

        // Textures
        eSample2D, /**< texture, uv */
        eSampleCube, /**< texture, direction */
        eNormalMap, /**< encoded tangent-space normal ( 0..1 ), strength */

        // Procedural
        eNoise, /**< position, scale */
        eVoronoi, /**< position, scale */

        /** MaterialX's noise library ( mImmediate: PackMaterialXNoise ), exact in every backend */
        eMaterialXNoise, /**< position: Perlin */
        eMaterialXFractal, /**< position, lacunarity, diminish: Perlin octaves */
        eMaterialXCellNoise, /**< position */
        eMaterialXWorley, /**< position, jitter */

        // Closures
        eOpenPbr, /**< base color, metalness, specular roughness, normal; mExtra: the other kOpenPbrSurfacePins in order */
        eEmission, /**< color, strength */
        eVolume, /**< color, density */
        eMixClosure, /**< a, b, factor */
        eAddClosure, /**< a, b */

        eCount,
    };

    /** Built-in shading inputs, the eInput leaves. Domains allow a subset of them. */
    enum class MaterialInput : core::u32 {
        eUV0,
        eUV1,
        eWorldPosition,
        eWorldNormal,
        eTangent,
        eVertexColor,
        eCameraVector,
        eTime,
        eScreenPosition,
        eSceneColor,
        eSceneDepth,
        eSceneNormal,
        eParticleColor,
        eParticleAge,
        eDensity,
        eHeight,

        /**
         * MaterialX's default space for position and normal: the instance's own frame. Shaders
         * without a placement ( particles, volumes ) read the world values.
         */
        eObjectPosition,
        eObjectNormal,

        // Hair ( GroomComponent's material ); 0 elsewhere.
        eStrandPosition, /**< 0 at the root, 1 at the tip */
        eStrandRandom,   /**< 0 to 1, another for each strand */
        eStrandLength,   /**< metres */

        eCount,
    };

    /** The space a direction is given in. */
    enum class MaterialSpace : core::u32 {
        eTangent,
        eWorld,
        eView,
    };

    /**
     * eSample2D / eSampleCube immediate: the texture holds data ( roughness, masks, linear colour ),
     * so it is read without the sRGB decode colour textures get.
     */
    inline constexpr core::u32 kSampleLinearData{ 1u };

    /**
     * eSample2D immediate, after kSampleLinearData: MaterialX's address mode per axis
     * ( uaddressmode, vaddressmode ) and its nearest filter ( filtertype "closest" ). The node's
     * settings use the same bits; MaterialGraph_Helpers.slang mirrors them.
     */
    enum class SampleAddress : core::u32 {
        ePeriodic, /**< the material sampler's repeat */
        eClamp,
        eMirror,
        eConstant, /**< zero outside [0, 1] */
    };

    inline constexpr core::u32 kSampleAddressUShift{ 2 };
    inline constexpr core::u32 kSampleAddressVShift{ 4 };
    inline constexpr core::u32 kSampleAddressMask{ 3 };
    inline constexpr core::u32 kSampleClosest{ 1u << 6 };
    inline constexpr core::u32 kSampleAddressing{ kSampleAddressMask << kSampleAddressUShift | kSampleAddressMask << kSampleAddressVShift | kSampleClosest };

    MKT_NODISCARD constexpr auto PackSampleAddressing( SampleAddress u, SampleAddress v, bool closest ) -> core::u32 {
        return static_cast<core::u32>( u ) << kSampleAddressUShift | static_cast<core::u32>( v ) << kSampleAddressVShift | ( closest ? kSampleClosest : 0u );
    }

    MKT_NODISCARD constexpr auto GetSampleAddress( core::u32 immediate, core::u32 shift ) -> SampleAddress {
        return static_cast<SampleAddress>( ( immediate >> shift ) & kSampleAddressMask );
    }

    /** Immediates of the MaterialX noise operations; MaterialGraph_Helpers.slang mirrors them. */
    inline constexpr core::u32 kMaterialXNoiseDimensionMask{ 0xF };// 2 reads Position.xy ( the texcoord nodes ), 3 Position
    inline constexpr core::u32 kMaterialXNoiseWidthShift{ 4 };      // result components, 1 to 3
    inline constexpr core::u32 kMaterialXNoiseWidthMask{ 0xF };
    inline constexpr core::u32 kMaterialXNoiseSolidBit{ 1u << 8 }; // Worley: the nearest cell's random value, not distances
    inline constexpr core::u32 kMaterialXNoiseOctavesShift{ 12 };  // fractal octaves
    inline constexpr core::u32 kMaterialXNoiseOctavesMask{ 0x3F };
    inline constexpr core::u32 kMaterialXNoiseMaxWidth{ 3 };

    MKT_NODISCARD constexpr auto PackMaterialXNoise( core::u32 dimensions, core::u32 width, bool solid, core::u32 octaves ) -> core::u32 {
        return ( dimensions & kMaterialXNoiseDimensionMask ) | ( ( width & kMaterialXNoiseWidthMask ) << kMaterialXNoiseWidthShift ) |
               ( solid ? kMaterialXNoiseSolidBit : 0u ) | ( ( octaves & kMaterialXNoiseOctavesMask ) << kMaterialXNoiseOctavesShift );
    }

    /** One operation on earlier results. */
    struct IRInstruction {
        IROp mOp{ IROp::eConstant };
        ValueType mType{ ValueType::eNone };

        // Operands.
        eastl::fixed_vector<IRValue, kMaxIRArguments, false> mArguments{};
        eastl::fixed_vector<IRValue, kMaxIRExtra, false> mExtra{}; /**< OpenPBR: the pins after the fixed arguments */

        core::u32 mImmediate{};
        Value mConstant{};
        NodeID mSource{ kInvalidNodeID }; /**< For diagnostics. */

        MKT_NODISCARD auto operator==( const IRInstruction &other ) const -> bool;
    };

    inline constexpr core::u32 kNoTextureSlot{ ~0u };

    /** A value that can change without compiling again. */
    struct IRParameter {
        eastl::string mName{};
        eastl::string mGroup{};
        Value mDefault{};
        core::u32 mTextureSlot{ kNoTextureSlot }; /**< A texture parameter's own entry in MaterialIR::mTextures. */
        eastl::string mCollection{}; /**< Set when the value comes from this parameter collection, not the material. */
    };

    /** Which result goes into which of the material's inputs. */
    struct IROutput {
        eastl::string mName{}; /**< The domain output pin. */
        IRValue mValue{ kInvalidIRValue };
    };

    /** A message about a node. */
    struct IRDiagnostic {
        NodeID mNode{ kInvalidNodeID };
        eastl::string mMessage{};
    };

    /** A compiled material: SSA instructions in dependency order, the domain outputs,
     * the parameters ( instance values override their defaults ) and the textures.
     */
    struct MaterialIR {
        eastl::vector<IRInstruction> mInstructions{};
        eastl::vector<IROutput> mOutputs{};
        eastl::vector<IRParameter> mParameters{};
        eastl::vector<filesystem::Path> mTextures{};

        MKT_NODISCARD auto FindOutput( eastl::string_view name ) const -> IRValue;
        MKT_NODISCARD auto IsConstant( IRValue value ) const -> bool;
    };

    MKT_NODISCARD auto GetOpName( IROp op ) -> eastl::string_view;

    /** Builds a MaterialIR with constant folding and common subexpression elimination.
     * Emitting an operation infers its type from the arguments and records an error
     * when they do not fit.
     */
    class IRBuilder {
    public:
        auto SetSource( NodeID node ) -> void { mSource = node; }

        /** Extra closure inputs ( OpenPBR ). */
        auto AttachExtra( IRValue closure, eastl::span<const IRValue> extra ) -> void;

        auto Error( eastl::string_view message ) -> void;
        auto AddOutput( eastl::string_view name, IRValue value ) -> void;

        MKT_NODISCARD auto Input( MaterialInput input ) -> IRValue;
        MKT_NODISCARD auto Constant( const Value &value ) -> IRValue;
        MKT_NODISCARD auto Texture( const Value &texture ) -> IRValue;
        MKT_NODISCARD auto Parameter( const IRParameter &parameter ) -> IRValue;

        /** A texture parameter: an own texture slot that instance values replace. */
        MKT_NODISCARD auto TextureParameter( const IRParameter &parameter ) -> IRValue;

        /** An operation on typed arguments; mismatched arguments are an error and yield kInvalidIRValue. */
        MKT_NODISCARD auto Emit( IROp op, eastl::span<const IRValue> arguments, core::u32 immediate = 0 ) -> IRValue;

        /** @p value seen as @p type ( identity when already of that type ). */
        MKT_NODISCARD auto Convert( IRValue value, ValueType type ) -> IRValue;
        MKT_NODISCARD auto Swizzle( IRValue value, eastl::string_view components ) -> IRValue;

        /** Re-emits an instruction of @p source with remapped arguments, leaves included
         * ( passes that rewrite an IR copy it through a new builder ).
         */
        MKT_NODISCARD auto Copy( const MaterialIR &source, const IRInstruction &instruction, eastl::span<const IRValue> arguments ) -> IRValue;

        MKT_NODISCARD auto GetType( IRValue value ) const -> ValueType;
        MKT_NODISCARD auto GetDiagnostics() const -> const eastl::vector<IRDiagnostic> & { return mDiagnostics; }

        /** Drops instructions no output uses and returns the result. */
        MKT_NODISCARD auto Finish() -> MaterialIR;

    private:
        // [Internal usage]

        /** Index of the parameter named like @p parameter, added when new; nullopt on a type clash. */
        MKT_NODISCARD auto AddParameter( const IRParameter &parameter ) -> eastl::optional<core::u32>;
        MKT_NODISCARD auto IsParameterTexture( core::u32 slot ) const -> bool;

        MKT_NODISCARD auto Push( IRInstruction instruction ) -> IRValue;
        MKT_NODISCARD auto Fold( const IRInstruction &instruction ) const -> eastl::optional<Value>;
        MKT_NODISCARD auto InferType( IROp op, eastl::span<IRValue> arguments, core::u32 immediate ) -> ValueType;

    private:
        MaterialIR mIR{};
        ankerl::unordered_dense::map<std::string, IRValue> mKnown{};// Common subexpressions.
        eastl::vector<IRDiagnostic> mDiagnostics{};
        NodeID mSource{ kInvalidNodeID };
    };
}// namespace mikoto::material::graph

#endif// MIKOTO_MATERIAL_GRAPH_MATERIAL_IR_HH
