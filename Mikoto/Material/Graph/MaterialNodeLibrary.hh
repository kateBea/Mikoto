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
#ifndef MIKOTO_MATERIAL_GRAPH_MATERIAL_NODE_LIBRARY_HH
#define MIKOTO_MATERIAL_GRAPH_MATERIAL_NODE_LIBRARY_HH

#include <EASTL/array.h>
#include <EASTL/fixed_vector.h>
#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Material/Graph/MaterialIR.hh>
#include <Material/Graph/MaterialValue.hh>
#include <Material/MaterialGraphRuntime.hh>

namespace mikoto::material::graph {
    /** What a material renders as. Each domain has one output node and allows a subset of inputs. */
    enum class MaterialDomain : core::u8 {
        eSurface,
        eVolume,
        eTerrain,
        eSkybox,
        ePostProcess,
        eParticle,
        eText,
        eVideo,

        eCount,
    };

    /** The Video Output node's pins: settings a video material's graph replaces ( VideoMaterial ). */
    inline constexpr eastl::string_view kVideoTintOutput{ "Tint" };
    inline constexpr eastl::string_view kVideoLuminanceOutput{ "Luminance" };

    /**
     * The OpenPBR Surface node: the OpenPBR parameters a graph drives per pixel, named as the spec
     * names them. A linked pin replaces the material's own value; the material decides the rest.
     * https://academysoftwarefoundation.github.io/OpenPBR/
     */
    inline constexpr eastl::string_view kOpenPbrSurfaceNode{ "Shader.OpenPbr" };
    inline constexpr eastl::string_view kOpenPbrSurfaceOutput{ "BSDF" };
    inline constexpr eastl::string_view kOpenPbrBaseColorPin{ "Base Color" };
    inline constexpr eastl::string_view kOpenPbrBaseMetalnessPin{ "Base Metalness" };
    inline constexpr eastl::string_view kOpenPbrSpecularRoughnessPin{ "Specular Roughness" };
    inline constexpr eastl::string_view kOpenPbrGeometryNormalPin{ "Geometry Normal" };
    inline constexpr eastl::string_view kOpenPbrEmissionColorPin{ "Emission Color" };
    inline constexpr eastl::string_view kOpenPbrEmissionLuminancePin{ "Emission Luminance" };// nits
    inline constexpr eastl::string_view kOpenPbrGeometryOpacityPin{ "Geometry Opacity" };
    inline constexpr eastl::string_view kOpenPbrSpecularWeightPin{ "Specular Weight" };
    inline constexpr eastl::string_view kOpenPbrCoatWeightPin{ "Coat Weight" };
    inline constexpr eastl::string_view kOpenPbrCoatRoughnessPin{ "Coat Roughness" };
    inline constexpr eastl::string_view kOpenPbrFuzzWeightPin{ "Fuzz Weight" };
    inline constexpr eastl::string_view kOpenPbrFuzzColorPin{ "Fuzz Color" };
    inline constexpr eastl::string_view kOpenPbrTransmissionWeightPin{ "Transmission Weight" };
    inline constexpr eastl::string_view kOpenPbrSubsurfaceWeightPin{ "Subsurface Weight" };
    inline constexpr eastl::string_view kOpenPbrThinFilmWeightPin{ "Thin Film Weight" };
    /** Mikoto's own: the base is an iris that faces along Geometry Normal, lit through the coat as its cornea. */
    inline constexpr eastl::string_view kOpenPbrIrisWeightPin{ "Iris Weight" };

    /** Ties a pin of the OpenPBR Surface node to the output it sets. */
    struct OpenPbrSurfacePin {
        eastl::string_view mName{};
        MaterialGraphOutput mOutput{};
    };

    /** The first pins are the closure's fixed arguments ( IROp::eOpenPbr ), the rest its extras. */
    inline constexpr core::usize kOpenPbrSurfaceFixedPins{ 4 };

    /** The node's pins in order, with the graph output each drives. */
    inline constexpr eastl::array<OpenPbrSurfacePin, 16> kOpenPbrSurfacePins{ {
        { kOpenPbrBaseColorPin, MaterialGraphOutput::eColor },
        { kOpenPbrBaseMetalnessPin, MaterialGraphOutput::eMetallic },
        { kOpenPbrSpecularRoughnessPin, MaterialGraphOutput::eRoughness },
        { kOpenPbrGeometryNormalPin, MaterialGraphOutput::eNormal },
        { kOpenPbrEmissionColorPin, MaterialGraphOutput::eEmissionColor },
        { kOpenPbrEmissionLuminancePin, MaterialGraphOutput::eEmissionStrength },
        { kOpenPbrGeometryOpacityPin, MaterialGraphOutput::eOpacity },
        { kOpenPbrSpecularWeightPin, MaterialGraphOutput::eSpecularWeight },
        { kOpenPbrCoatWeightPin, MaterialGraphOutput::eCoatWeight },
        { kOpenPbrCoatRoughnessPin, MaterialGraphOutput::eCoatRoughness },
        { kOpenPbrFuzzWeightPin, MaterialGraphOutput::eFuzzWeight },
        { kOpenPbrFuzzColorPin, MaterialGraphOutput::eFuzzColor },
        { kOpenPbrTransmissionWeightPin, MaterialGraphOutput::eTransmissionWeight },
        { kOpenPbrSubsurfaceWeightPin, MaterialGraphOutput::eSubsurfaceWeight },
        { kOpenPbrThinFilmWeightPin, MaterialGraphOutput::eThinFilmWeight },
        { kOpenPbrIrisWeightPin, MaterialGraphOutput::eDensity },
    } };

    using DomainMask = core::u32;

    MKT_NODISCARD constexpr auto DomainBit( MaterialDomain domain ) -> DomainMask {
        return DomainMask{ 1 } << static_cast<core::u32>( domain );
    }

    inline constexpr DomainMask kAllDomains{ ( DomainMask{ 1 } << static_cast<core::u32>( MaterialDomain::eCount ) ) - 1 };

    MKT_NODISCARD auto GetDomainName( MaterialDomain domain ) -> eastl::string_view;
    MKT_NODISCARD auto ParseDomain( eastl::string_view name ) -> eastl::optional<MaterialDomain>;

    /** The sections of the node menu. */
    enum class NodeCategory : core::u8 {
        eInput,
        eConstant,
        eParameter,
        eMath,
        eVector,
        eTexture,
        eProcedural,
        eShader,
        eUtility,
        eFunction,
        eOutput,
    };

    MKT_NODISCARD auto GetCategoryName( NodeCategory category ) -> eastl::string_view;

    /** One stop of a Color Ramp. */
    struct ColorStop {
        core::f32 mPosition{};
        core::float4 mColor{ 1.0f };

        MKT_NODISCARD auto operator==( const ColorStop &other ) const -> bool = default;
    };

    /** Settings a node keeps besides its pins. Each node type documents which it reads. */
    struct NodeSettings {
        Value mValue{}; /**< Constants and parameter defaults. */
        eastl::string mName{}; /**< Parameter name, swizzle mask, function asset path. */
        eastl::string mGroup{}; /**< Parameter group. */
        core::u32 mOption{}; /**< Input variant ( UV set ), component, transform spaces. */
        eastl::vector<ColorStop> mRamp{}; /**< Color Ramp stops, sorted by position. */
        eastl::string mEntry{}; /**< Collection nodes: the entry they read ( mName holds the collection path ). */

        MKT_NODISCARD auto operator==( const NodeSettings &other ) const -> bool = default;
    };

    /** A pin that every node of a type has. */
    struct PinDescriptor {
        eastl::string_view mName{};
        ValueType mType{ ValueType::eNone }; /**< eNone: any number; the node types its result from the link. */
        Value mDefault{}; /**< Used when the input is not linked. */
        eastl::optional<MaterialInput> mDefaultInput{}; /**< Or this built-in input ( UVs, the geometric normal ). */
    };

    inline constexpr core::usize kMaxNodePins{ 16 };
    using PinList = eastl::fixed_vector<PinDescriptor, kMaxNodePins, false>;

    /** What a node's emitter sees: its input values ( already converted to the pins' types )
     * and its settings. It fills one value per output.
     */
    struct NodeEmitContext {
        IRBuilder &mBuilder;
        const NodeSettings &mSettings;
        eastl::span<const IRValue> mInputs;
        eastl::fixed_vector<IRValue, kMaxNodePins, false> mOutputs{};
    };

    using NodeEmitter = void ( * )( NodeEmitContext &context );

    /** A type of node: its pins, where it may be used and what it compiles to. */
    struct NodeDescriptor {
        eastl::string_view mType{};// Stable key stored in documents, e.g. "Math.Add".
        eastl::string_view mLabel{};

        // Where it can be used.
        NodeCategory mCategory{};
        DomainMask mDomains{ kAllDomains };

        // Pins, and the code it becomes.
        PinList mInputs{};
        PinList mOutputs{};
        NodeEmitter mEmit{}; /**< Null for nodes the compiler expands itself ( functions, static switches ). */
    };

    /** An eyeball: the iris lies behind the cornea and moves against it as the view changes. */
    inline constexpr eastl::string_view kEyeNode{ "Procedural.Eye" };
    inline constexpr eastl::string_view kEyeColorPin{ "Color" };
    inline constexpr eastl::string_view kEyeIrisPin{ "Iris" };
    inline constexpr eastl::string_view kEyeNormalPin{ "Normal" };

    /** How far a surface turns away from the viewer: Base where it faces them, 1 at its outline. */
    inline constexpr eastl::string_view kFresnelNode{ "Utility.Fresnel" };
    inline constexpr eastl::string_view kFresnelExponentPin{ "Exponent" };
    inline constexpr eastl::string_view kFresnelBasePin{ "Base" };
    inline constexpr eastl::string_view kFresnelNormalPin{ "Normal" };

    // Node types the compiler handles itself.
    inline constexpr eastl::string_view kFunctionCallNode{ "Function.Call" };
    inline constexpr eastl::string_view kCollectionScalarNode{ "Parameter.CollectionScalar" };
    inline constexpr eastl::string_view kCollectionVectorNode{ "Parameter.CollectionVector" };
    inline constexpr eastl::string_view kGroupInputNode{ "Function.GroupInput" };
    inline constexpr eastl::string_view kGroupOutputNode{ "Function.GroupOutput" };
    inline constexpr eastl::string_view kStaticSwitchNode{ "Parameter.StaticSwitch" };
    inline constexpr eastl::string_view kRerouteNode{ "Utility.Reroute" };

    /**
     * Texture.Sample2D ( NodeSettings::mOption ): read the texture as linear data, without sRGB
     * decode; the IR's addressing bits ( kSampleAddressing, MaterialIR.hh ) above it.
     */
    inline constexpr core::u32 kSampleLinearBit{ 1u << 0 };

    /**
     * MaterialX noise nodes ( Procedural.PerlinNoise, FractalNoise, CellNoise, WorleyNoise ):
     * NodeSettings::mOption holds these fields.
     */
    inline constexpr core::u32 kNoisePlanarBit{ 1u << 0 };    // read Position.xy, as MaterialX's 2D ( texcoord ) nodes
    inline constexpr core::u32 kNoiseSolidCellsBit{ 1u << 1 };// Worley: each cell's random value instead of distances
    inline constexpr core::u32 kNoiseOctavesShift{ 8 };       // Fractal: octaves, 0 reads as the default
    inline constexpr core::u32 kNoiseOctavesMask{ 0xFF };
    inline constexpr core::u32 kNoiseDefaultOctaves{ 3 };     // MaterialX's fractal3d default
    inline constexpr core::u32 kNoiseMaxOctaves{ 16 };

    MKT_NODISCARD constexpr auto GetNoiseOctaves( core::u32 option ) -> core::u32 {
        const auto octaves{ ( option >> kNoiseOctavesShift ) & kNoiseOctavesMask };
        return octaves == 0 ? kNoiseDefaultOctaves : ( octaves < kNoiseMaxOctaves ? octaves : kNoiseMaxOctaves );
    }

    /** Every node type, defined in data: the editor's Add menu and search, validation and
     * the compiler all read it.
     */
    class NodeLibrary {
    public:
        MKT_NODISCARD auto Find( eastl::string_view type ) const -> const NodeDescriptor *;
        MKT_NODISCARD auto GetNodes() const -> eastl::span<const NodeDescriptor> { return mNodes; }

        MKT_NODISCARD static auto Get() -> const NodeLibrary &;

        /** The output node type of a domain. */
        MKT_NODISCARD static auto GetOutputNode( MaterialDomain domain ) -> eastl::string_view;

    private:
        // [Internal usage]
        NodeLibrary();

    private:
        eastl::vector<NodeDescriptor> mNodes{};
    };
}// namespace mikoto::material::graph

#endif// MIKOTO_MATERIAL_GRAPH_MATERIAL_NODE_LIBRARY_HH
