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

#include <filesystem>
#include <initializer_list>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include <MaterialXCore/Document.h>
#include <MaterialXCore/Material.h>
#include <MaterialXFormat/Util.h>
#include <MaterialXFormat/XmlIo.h>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/initializer_list.h>
#include <EASTL/unordered_map.h>

#include <Core/Exception.hh>
#include <Core/String.hh>

#include <Material/Graph/MaterialDocument.hh>
#include <Material/Graph/MaterialNodeLibrary.hh>
#include <Material/OpenPbr.hh>
#include <Material/SurfaceMaterial.hh>

#include <Renderer/Core/LightUnits.hh>

#include <Application/MaterialFunctionFile.hh>
#include <Application/MaterialXImport.hh>

namespace mx = MaterialX;

namespace mikoto::editor {

    using namespace material::graph;

    // Where the editor deploys MaterialX's data library ( the node definitions and their
    // node-graph implementations ), relative to the working directory.
    static constexpr core::cstr kLibraryRoot{ "Resources/MaterialX" };
    static constexpr core::cstr kLibraryFolder{ "libraries" };

    // Graph layout of the imported nodes, in editor units.
    static constexpr core::f32 kColumnWidth{ 280.0f };
    static constexpr core::f32 kRowHeight{ 170.0f };

    // Standard Surface's emission and glTF's emissive_strength of one are radiance one in the shaders:
    // 10,000 nits ( LightUnits.hh ). OpenPBR's emission_luminance, and the surface node's pin, are nits.
    static constexpr core::f32 kNitsPerEmissionStrength{ renderer::ShaderToLuminance( 1.0f ) };

    // Standard Surface's thin-film thickness is in nanometres, OpenPBR's in micrometres.
    static constexpr core::f32 kMicrometresPerNanometre{ 0.001f };

    // glTF PBR's alpha_mode: opaque, mask, blend.
    static constexpr core::i32 kGltfAlphaMask{ 1 };
    static constexpr core::i32 kGltfAlphaBlend{ 2 };

    // The surface shaders' own defaults, from their node definitions in libraries/bxdf.
    static constexpr core::f32 kDefaultIOR{ 1.5f };
    static constexpr core::f32 kStandardSurfaceCoatRoughness{ 0.1f };
    static constexpr core::f32 kStandardSurfaceSheenRoughness{ 0.3f };
    static constexpr core::f32 kStandardSurfaceThinFilmIOR{ 1.5f };
    static constexpr core::f32 kUsdCoatRoughness{ 0.01f };
    static constexpr core::f32 kGltfAlphaCutoff{ 0.5f };
    static constexpr core::f32 kGltfFilmThickness{ 100.0f };// nanometres
    static constexpr core::f32 kGltfFilmIOR{ 1.3f };

    // Disney's principled BRDF ( MapDisneyPrincipled ): its defaults, its quarter-strength coat
    // and the coat's alpha range, the anisotropic stretch ( alpha_y / alpha_x = 1 - 0.9 a ),
    // the luminance weights of its tint and the fuzz roughness its sheen is read with.
    static constexpr core::f32 kDisneySpecular{ 0.5f };
    static constexpr core::f32 kDisneySheenTint{ 0.5f };
    static constexpr core::float4 kDisneyBaseColor{ 0.16f, 0.16f, 0.16f, 1.0f };
    static constexpr core::f32 kDisneyCoatStrength{ 0.25f };
    static constexpr core::f32 kDisneyCoatAlphaRough{ 0.1f };
    static constexpr core::f32 kDisneyCoatAlphaGlossy{ 0.001f };
    static constexpr core::f32 kDisneyAnisotropyStretch{ 0.9f };
    static constexpr core::float3 kDisneyLuminance{ 0.3f, 0.6f, 0.1f };
    static constexpr core::f32 kDisneySheenRoughness{ 0.5f };

    // glTF anisotropy under a roughness texture is matched at this perceptual roughness.
    static constexpr core::f32 kGltfTexturedRoughness{ 0.5f };

    // The data library's definitions become material functions in this folder beside the document.
    static constexpr core::cstr kLibraryFunctionFolder{ "MaterialX_Library" };

    // Material parameters are nodes of these types ( Parameter.Scalar, Parameter.Vector, ... ).
    static constexpr core::cstr kParameterPrefix{ "Parameter." };

    // =================================================
    // Colour spaces
    // =================================================

    // Mikoto shades in linear Rec.709 ( MaterialX's lin_rec709 ). MaterialX's colour-management
    // library ( libraries/cmlib ) defines every other space as a transfer curve followed by a
    // primaries matrix to lin_rec709; the matrices are its values, as rows: out[k] = dot( row k, in ).
    enum class TransferCurve : core::u8 {
        eLinear,
        eSrgb, // IEC 61966-2-1: c / 12.92 below 0.04045, ( ( c + 0.055 ) / 1.055 )^2.4 above
        eGamma,// max( c, 0 )^gamma
    };

    using Primaries = eastl::array<eastl::array<core::f32, 3>, 3>;

    static constexpr Primaries kAp1ToRec709{ { { 1.705050992658f, -0.621792120657f, -0.083258872001f },
        { -0.130256417507f, 1.140804736575f, -0.010548319068f },
        { -0.024003356805f, -0.128968976065f, 1.15297233287f } } };

    static constexpr Primaries kAdobeToRec709{ { { 1.39835574f, -0.398355744f, 0.0f },
        { 0.0f, 1.0f, 0.0f },
        { 0.0f, -0.0429289893f, 1.04292899f } } };

    static constexpr Primaries kDisplayP3ToRec709{ { { 1.22493029f, -0.22492968f, 0.00000006f },
        { -0.04205868f, 1.04205894f, -0.00000001f },
        { -0.01964128f, -0.07864794f, 1.09828925f } } };

    static constexpr core::f32 kSrgbThreshold{ 0.04045f };
    static constexpr core::f32 kSrgbLinearSlope{ 12.92f };
    static constexpr core::f32 kSrgbOffset{ 0.055f };
    static constexpr core::f32 kSrgbExponent{ 2.4f };
    static constexpr core::f32 kAdobeGamma{ 563.0f / 256.0f };

    struct ColorSpace {
        core::cstr mName{};
        TransferCurve mCurve{ TransferCurve::eLinear };
        core::f32 mGamma{ 1.0f };
        const Primaries *mPrimaries{};
    };

    static constexpr eastl::array kColorSpaces{
        ColorSpace{ "lin_rec709" },
        ColorSpace{ "raw" },
        ColorSpace{ "srgb_texture", TransferCurve::eSrgb },
        ColorSpace{ "g22_rec709", TransferCurve::eGamma, 2.2f },
        ColorSpace{ "g18_rec709", TransferCurve::eGamma, 1.8f },
        ColorSpace{ "rec709_display", TransferCurve::eGamma, 2.4f },
        ColorSpace{ "acescg", TransferCurve::eLinear, 1.0f, &kAp1ToRec709 },
        ColorSpace{ "lin_ap1", TransferCurve::eLinear, 1.0f, &kAp1ToRec709 },
        ColorSpace{ "g22_ap1", TransferCurve::eGamma, 2.2f, &kAp1ToRec709 },
        ColorSpace{ "lin_adobergb", TransferCurve::eLinear, 1.0f, &kAdobeToRec709 },
        ColorSpace{ "adobergb", TransferCurve::eGamma, kAdobeGamma, &kAdobeToRec709 },
        ColorSpace{ "lin_displayp3", TransferCurve::eLinear, 1.0f, &kDisplayP3ToRec709 },
        ColorSpace{ "srgb_displayp3", TransferCurve::eSrgb, 1.0f, &kDisplayP3ToRec709 },
    };

    /** The space named @p name; no name is the working space. Null for a space Mikoto does not know. */
    static auto FindColorSpace( const std::string &name ) -> const ColorSpace * {
        if ( name.empty() ) {
            return &kColorSpaces.front();
        }

        const auto found{ eastl::find_if( kColorSpaces.begin(), kColorSpaces.end(), [&name]( const ColorSpace &space ) {
            return name == space.mName;
        } ) };

        return found != kColorSpaces.end() ? &*found : nullptr;
    }

    static auto ToLinearRec709( const core::float3 &color, const ColorSpace &space ) -> core::float3 {
        core::float3 linear{ color };

        for ( core::u32 channel{}; channel < 3; ++channel ) {
            const auto c{ color[channel] };

            if ( space.mCurve == TransferCurve::eSrgb ) {
                linear[channel] = c <= kSrgbThreshold ? c / kSrgbLinearSlope : glm::pow( ( c + kSrgbOffset ) / ( 1.0f + kSrgbOffset ), kSrgbExponent );
            }
            else if ( space.mCurve == TransferCurve::eGamma ) {
                linear[channel] = glm::pow( glm::max( c, 0.0f ), space.mGamma );
            }
        }

        if ( !space.mPrimaries ) {
            return linear;
        }

        const auto &rows{ *space.mPrimaries };
        return {
            rows[0][0] * linear.x + rows[0][1] * linear.y + rows[0][2] * linear.z,
            rows[1][0] * linear.x + rows[1][1] * linear.y + rows[1][2] * linear.z,
            rows[2][0] * linear.x + rows[2][1] * linear.y + rows[2][2] * linear.z,
        };
    }

    // A value, or the output pin of a Mikoto node.
    struct Operand {
        NodeID mNode{ kInvalidNodeID };
        eastl::string mPin{};
        Value mValue{};

        MKT_NODISCARD auto IsLinked() const -> bool { return mNode != kInvalidNodeID; }
        MKT_NODISCARD auto HasValue() const -> bool { return mValue.mType != ValueType::eNone; }
    };

    // A MaterialX node evaluated inside the node-graph implementation of a calling node: inner
    // inputs with an interface name read the caller's inputs, in the caller's own scope.
    struct Scope {
        const Scope *mParent{};
        mx::NodePtr mCall{};
        std::string mId{};
    };

    // Surface properties Mikoto keeps on the material rather than in the graph.
    struct SurfaceProperties {
        material::SurfaceMaterialDescription mDescription{};
    };

    // A layer's weight; a driven one is on at full weight, the graph scaling it per pixel.
    struct SurfaceLayerWeight {
        core::f32 mWeight{};
        bool mIsDriven{};
    };

    // A material function written for a node definition of the document.
    struct FunctionFile {
        filesystem::Path mPath{};// empty: the definition is inlined instead
        MaterialInterface mInterface{};
    };

    // What every translator of one import shares.
    struct ImportContext {
        std::string mSourceUri{};// the document's own elements; library elements come from elsewhere
        std::string mStem{};     // file names start with the document's name
        std::unordered_set<std::string> mVariantInputs{};// inputs some variant overrides: parameters
        std::unordered_map<std::string, FunctionFile> mFunctions{};// by node definition name
    };

    class MaterialXTranslator {
    public:
        MaterialXTranslator( MaterialDocument &document, std::filesystem::path directory, eastl::vector<eastl::string> &messages, ImportContext &context )
            : mDocument{ document }, mDirectory{ eastl::move( directory ) }, mMessages{ messages }, mContext{ context } {
        }

        auto Layout() -> void;
        auto MapSurface( const mx::NodePtr &shader, SurfaceProperties &properties ) -> void;
        auto MirrorUnlinkedSurface( NodeID surface, material::SurfaceMaterialDescription &description ) const -> void;

        auto ToValue( const mx::ValueElementPtr &element ) -> Value;

        /** A value as the parameter node of its type stores it; nullopt for types with no parameter node. */
        MKT_NODISCARD static auto ToParameterValue( const Value &value ) -> eastl::optional<eastl::pair<eastl::string_view, Value>>;

    private:
        // [Internal usage]

        // Nodes and pins.
        auto Add( eastl::string_view type ) -> NodeID;
        auto Apply( NodeID node, eastl::string_view pin, const Operand &operand ) -> void;
        auto Op( eastl::string_view type, std::initializer_list<eastl::pair<eastl::string_view, Operand>> inputs, eastl::string_view output ) -> Operand;
        auto Multiply( const Operand &a, const Operand &b ) -> Operand;
        auto GeometryInput( const std::string &property ) -> Operand;
        auto Report( const mx::ElementPtr &element, eastl::string_view what ) -> void;

        // MaterialX graph traversal.
        auto Translate( const mx::NodePtr &node, const std::string &output, const Scope &scope ) -> Operand;
        auto TranslateNode( const mx::NodePtr &node, const std::string &output, const Scope &scope ) -> Operand;
        auto TranslateOutput( const mx::OutputPtr &output, const Scope &scope ) -> Operand;
        auto TranslateNoise( const mx::NodePtr &node, const Scope &scope ) -> Operand;
        auto Narrow( const Operand &vector, core::u32 width ) -> Operand;
        auto Input( const mx::NodePtr &node, const std::string &name, const Scope &scope ) -> Operand;
        auto Source( const mx::InputPtr &input, const Scope &scope ) -> Operand;

        // Material parameters: node-graph interface inputs and inputs a variant overrides.
        auto Parameter( const std::string &name, const Value &value ) -> Operand;

        // Node definitions of the document itself become material functions.
        auto CallFunction( const mx::NodePtr &node, const std::string &output, const Scope &scope,
            const mx::NodeDefPtr &definition, const mx::NodeGraphPtr &graph ) -> eastl::optional<Operand>;
        auto WriteFunction( const mx::NodeDefPtr &definition, const mx::NodeGraphPtr &graph ) -> FunctionFile;

        // Extra lobes are material properties: constants only.
        auto Constant( const mx::NodePtr &shader, const std::string &name, const Scope &scope ) -> std::optional<core::float4>;

        // A uniform setting ( octaves, a style, an index ): constants and material parameters fold
        // to their value; anything else stays linked.
        auto Uniform( const mx::NodePtr &node, const std::string &name, const Scope &scope ) -> Operand;

        // Shared by the surface shaders.
        auto LayerWeight( const mx::NodePtr &shader, const std::string &name, NodeID surface, eastl::string_view pin ) -> SurfaceLayerWeight;
        auto ReportDropped( const mx::NodePtr &shader, std::initializer_list<core::cstr> names ) -> void;
        auto ApplyOpacity( const mx::NodePtr &shader, const std::string &name, NodeID surface, material::SurfaceMaterialDescription &description ) -> void;
        auto GetImageAddressing( const mx::NodePtr &node, const Scope &scope ) -> core::u32;
        auto GetString( const mx::NodePtr &node, const std::string &name, const Scope &scope ) -> std::string;

        auto MapGltf( const mx::NodePtr &shader, NodeID surface, SurfaceProperties &properties ) -> void;
        auto MapOpenPbr( const mx::NodePtr &shader, NodeID surface, SurfaceProperties &properties ) -> void;
        auto MapUsdPreview( const mx::NodePtr &shader, NodeID surface, SurfaceProperties &properties ) -> void;
        auto MapStandardSurface( const mx::NodePtr &shader, NodeID surface, SurfaceProperties &properties ) -> void;
        auto MapDisneyPrincipled( const mx::NodePtr &shader, NodeID surface, SurfaceProperties &properties ) -> void;

    private:
        MaterialDocument &mDocument;
        std::filesystem::path mDirectory{};
        eastl::vector<eastl::string> &mMessages;

        ImportContext &mContext;

        std::unordered_map<std::string, Operand> mTranslated{};
        std::unordered_map<std::string, NodeID> mGeometry{};
        std::unordered_map<std::string, Operand> mParameters{};
        std::unordered_map<std::string, NodeID> mCalls{};
        NodeID mGroupInput{ kInvalidNodeID };// in a material function: its interface inputs
        bool mConstantOnly{};                // reading a material property: values, never parameters
        Scope mRoot{};
    };

    // =================================================
    // Nodes and pins
    // =================================================

    auto MaterialXTranslator::Report( const mx::ElementPtr &element, eastl::string_view what ) -> void {
        const auto path{ element ? element->getNamePath() : std::string{} };
        mMessages.push_back( string::Format( "{}: {}", path.c_str(), eastl::string{ what }.c_str() ) );
    }

    auto MaterialXTranslator::Add( eastl::string_view type ) -> NodeID {
        // Every node the importer adds exists in the surface domain.
        return mDocument.AddNode( type, {} );
    }

    // Links an operand to a pin, or sets the pin's value converted to the pin's type.
    auto MaterialXTranslator::Apply( NodeID node, eastl::string_view pin, const Operand &operand ) -> void {
        if ( operand.IsLinked() ) {
            if ( !mDocument.Connect( operand.mNode, operand.mPin, node, pin ) ) {
                mMessages.push_back( string::Format( "Cannot link '{}' to '{}': the types do not convert.", operand.mPin.c_str(), eastl::string{ pin }.c_str() ) );
            }

            return;
        }

        if ( !operand.HasValue() ) {
            return;
        }

        const auto *target{ mDocument.FindNode( node ) };

        for ( const auto &info: mDocument.GetInputs( *target ) ) {
            if ( info.mName != pin ) {
                continue;
            }

            if ( info.mType == ValueType::eNone || info.mType == operand.mValue.mType ) {
                mDocument.SetInputValue( node, pin, operand.mValue );
            }
            else if ( CanConvert( operand.mValue.mType, info.mType ) ) {
                mDocument.SetInputValue( node, pin, operand.mValue.Convert( info.mType ) );
            }

            return;
        }
    }

    auto MaterialXTranslator::Op( eastl::string_view type, std::initializer_list<eastl::pair<eastl::string_view, Operand>> inputs, eastl::string_view output ) -> Operand {
        const auto node{ Add( type ) };

        for ( const auto &[pin, operand]: inputs ) {
            Apply( node, pin, operand );
        }

        return { .mNode = node, .mPin = eastl::string{ output } };
    }

    // Constant products fold, so weights that are plain numbers add no nodes.
    auto MaterialXTranslator::Multiply( const Operand &a, const Operand &b ) -> Operand {
        if ( !a.IsLinked() && !b.IsLinked() && IsNumeric( a.mValue.mType ) && IsNumeric( b.mValue.mType ) ) {
            const auto widthA{ GetComponentCount( a.mValue.mType ) };
            const auto widthB{ GetComponentCount( b.mValue.mType ) };
            const auto &wide{ widthA >= widthB ? a.mValue : b.mValue };

            // A scalar scales every component.
            const auto factorA{ widthA == 1 ? core::float4{ a.mValue.AsFloat4().x } : a.mValue.AsFloat4() };
            const auto factorB{ widthB == 1 ? core::float4{ b.mValue.AsFloat4().x } : b.mValue.AsFloat4() };
            const auto product{ factorA * factorB };

            if ( GetComponentCount( wide.mType ) == 1 ) {
                return { .mValue = Value::Float( product.x ) };
            }

            auto value{ wide };
            value.mNumber = product;

            // A colour weighted by a scalar keeps its alpha.
            if ( value.mType == ValueType::eColor && ( widthA == 1 || widthB == 1 ) ) {
                value.mNumber.w = wide.mNumber.w;
            }

            return { .mValue = value };
        }

        return Op( "Math.Multiply", { { "A", a }, { "B", b } }, "Result" );
    }

    // MaterialX's default geometric properties ( defaultgeomprop ) as Mikoto input nodes, one each.
    auto MaterialXTranslator::GeometryInput( const std::string &property ) -> Operand {
        struct Mapping {
            core::cstr mProperty;
            core::cstr mType;
            core::cstr mPin;
        };

        static constexpr eastl::array kMappings{
            Mapping{ "UV0", "Input.UV", "UV" },
            Mapping{ "Nworld", "Input.WorldNormal", "World Normal" },
            Mapping{ "Nobject", "Input.ObjectNormal", "Object Normal" },
            Mapping{ "Pworld", "Input.WorldPosition", "World Position" },
            Mapping{ "Pobject", "Input.ObjectPosition", "Object Position" },
            Mapping{ "Tworld", "Input.Tangent", "Tangent" },
            Mapping{ "Tobject", "Input.Tangent", "Tangent" },
        };

        const auto found{ eastl::find_if( kMappings.begin(), kMappings.end(), [&property]( const Mapping &mapping ) {
            return property == mapping.mProperty;
        } ) };

        if ( found == kMappings.end() ) {
            mMessages.push_back( string::Format( "Geometric property '{}' has no Mikoto input; it reads zero.", property.c_str() ) );
            return {};
        }

        // Mikoto has object-space position and normal inputs, but no object-space tangent.
        if ( property == "Tobject" ) {
            mMessages.push_back( "Object-space tangents read the world-space tangent." );
        }

        auto [entry, added]{ mGeometry.try_emplace( found->mType, kInvalidNodeID ) };

        if ( added ) {
            entry->second = Add( found->mType );
        }

        return { .mNode = entry->second, .mPin = found->mPin };
    }

    // =================================================
    // MaterialX values and connections
    // =================================================

    auto MaterialXTranslator::ToValue( const mx::ValueElementPtr &element ) -> Value {
        const auto &type{ element->getType() };

        if ( type == mx::FILENAME_TYPE_STRING ) {
            // Relative to the document, after its file prefixes.
            const auto file{ element->getResolvedValueString() };

            if ( file.empty() ) {
                return {};
            }

            const auto path{ ( mDirectory / std::filesystem::u8path( file ) ).lexically_normal() };
            return Value::Texture( ValueType::eTexture2D, filesystem::Path{ path } );
        }

        const auto value{ element->getValue() };

        if ( !value ) {
            return {};
        }

        if ( value->isA<float>() ) {
            return Value::Float( value->asA<float>() );
        }

        if ( value->isA<int>() ) {
            return Value::Int( value->asA<int>() );
        }

        if ( value->isA<bool>() ) {
            return Value::Bool( value->asA<bool>() );
        }

        // Colours convert from their colour space ( the element's, or the nearest ancestor's ).
        const auto linear{ [&]( const core::float3 &color ) {
            const auto &name{ element->getActiveColorSpace() };
            const auto *space{ FindColorSpace( name ) };

            if ( !space ) {
                Report( element, string::Format( "colour space '{}' is not converted", name.c_str() ) );
                return color;
            }

            return ToLinearRec709( color, *space );
        } };

        if ( value->isA<mx::Color3>() ) {
            const auto color{ value->asA<mx::Color3>() };
            return Value::Color( core::float4{ linear( { color[0], color[1], color[2] } ), 1.0f } );
        }

        if ( value->isA<mx::Color4>() ) {
            const auto color{ value->asA<mx::Color4>() };
            return Value::Color( core::float4{ linear( { color[0], color[1], color[2] } ), color[3] } );
        }

        if ( value->isA<mx::Vector2>() ) {
            const auto vector{ value->asA<mx::Vector2>() };
            return Value::Vector( 2, { vector[0], vector[1], 0.0f, 0.0f } );
        }

        if ( value->isA<mx::Vector3>() ) {
            const auto vector{ value->asA<mx::Vector3>() };
            return Value::Vector( 3, { vector[0], vector[1], vector[2], 0.0f } );
        }

        if ( value->isA<mx::Vector4>() ) {
            const auto vector{ value->asA<mx::Vector4>() };
            return Value::Vector( 4, { vector[0], vector[1], vector[2], vector[3] } );
        }

        Report( element, string::Format( "values of type '{}' are not supported", type.c_str() ) );
        return {};
    }

    // Where an input's value comes from: a node-graph output, another node, or its value.
    auto MaterialXTranslator::Source( const mx::InputPtr &input, const Scope &scope ) -> Operand {
        if ( input->hasNodeGraphString() ) {
            if ( const auto output{ input->getConnectedOutput() } ) {
                return TranslateOutput( output, scope );
            }
        }

        if ( const auto node{ input->getConnectedNode() } ) {
            return Translate( node, input->getOutputString(), scope );
        }

        return { .mValue = ToValue( input ) };
    }

    auto MaterialXTranslator::Input( const mx::NodePtr &node, const std::string &name, const Scope &scope ) -> Operand {
        if ( const auto input{ node->getInput( name ) } ) {
            const auto &interfaceName{ input->getInterfaceName() };

            // Inside an implementation: the calling node's input, in the caller's scope.
            if ( !interfaceName.empty() && scope.mCall ) {
                return Input( scope.mCall, interfaceName, *scope.mParent );
            }

            // Inside a material function: the function's own input.
            if ( !interfaceName.empty() && mGroupInput != kInvalidNodeID ) {
                return { .mNode = mGroupInput, .mPin = interfaceName.c_str() };
            }

            // Inside a document node graph: the graph's interface input, a material parameter
            // unless something drives it.
            if ( !interfaceName.empty() ) {
                if ( const auto outer{ input->getInterfaceInput() } ) {
                    if ( mConstantOnly || outer->hasNodeName() || outer->hasNodeGraphString() || outer->hasOutputString() ) {
                        return Source( outer, scope );
                    }

                    return Parameter( outer->getName(), ToValue( outer ) );
                }
            }

            // An input some variant overrides becomes a parameter, so the variant's instance can set it.
            if ( !scope.mCall && !mConstantOnly && input->hasValue() && mContext.mVariantInputs.contains( name ) ) {
                return Parameter( name, ToValue( input ) );
            }

            if ( input->hasNodeName() || input->hasNodeGraphString() || input->hasValue() ) {
                return Source( input, scope );
            }
        }

        // Unset: the node definition's default, which may be a geometric property.
        const auto definition{ node->getNodeDef() };
        const auto fallback{ definition ? definition->getActiveInput( name ) : mx::InputPtr{} };

        if ( !fallback ) {
            return {};
        }

        if ( const auto &property{ fallback->getDefaultGeomPropString() }; !property.empty() ) {
            return GeometryInput( property );
        }

        return { .mValue = ToValue( fallback ) };
    }

    auto MaterialXTranslator::TranslateOutput( const mx::OutputPtr &output, const Scope &scope ) -> Operand {
        if ( const auto node{ output->getConnectedNode() } ) {
            return Translate( node, output->getOutputString(), scope );
        }

        return { .mValue = ToValue( output ) };
    }

    auto MaterialXTranslator::Translate( const mx::NodePtr &node, const std::string &output, const Scope &scope ) -> Operand {
        // A node read twice ( two outputs to the same node, or a shared input ) is translated once.
        const auto key{ scope.mId + "|" + node->getNamePath() + "|" + output };

        if ( const auto found{ mTranslated.find( key ) }; found != mTranslated.end() ) {
            return found->second;
        }

        auto result{ TranslateNode( node, output, scope ) };
        mTranslated[key] = result;
        return result;
    }

    // =================================================
    // Pattern nodes
    // =================================================

    // =================================================
    // Noise
    // =================================================

    // A geometric node's space: its own input, else its definition's default ( object ).
    static auto GetGeometrySpace( const mx::NodePtr &node ) -> std::string {
        if ( const auto input{ node->getInput( "space" ) }; input && input->hasValueString() ) {
            return input->getValueString();
        }

        const auto definition{ node->getNodeDef() };
        const auto fallback{ definition ? definition->getActiveInput( "space" ) : mx::InputPtr{} };
        return fallback && fallback->hasValueString() ? fallback->getValueString() : std::string{ "object" };
    }

    static auto IsMaterialXNoise( const std::string &category ) -> bool {
        return category == "noise2d" || category == "noise3d" || category == "fractal2d" || category == "fractal3d" ||
               category == "cellnoise2d" || category == "cellnoise3d" || category == "worleynoise2d" || category == "worleynoise3d";
    }

    // Components of a MaterialX type: float 1, vector2 2, colour3 and vector3 3, the rest 4.
    static auto GetComponents( const std::string &type ) -> core::u32 {
        if ( type == "float" ) {
            return 1;
        }

        if ( type == "vector2" ) {
            return 2;
        }

        return type == "vector3" || type == "color3" ? 3 : 4;
    }

    // MaterialX samples the extra scalar of its 4-wide noise ( and fractal's second component )
    // at these fixed offsets ( mx_noise3d_vector4, mx_fractal3d_noise_vec2 ).
    static constexpr core::float4 kNoiseFourthOffset{ 19.0f, 73.0f, 29.0f, 0.0f };
    static constexpr core::float4 kFractalExtraOffset{ 19.0f, 193.0f, 17.0f, 0.0f };

    // Worley's style input: 1 shades each cell with its random value.
    static constexpr core::i32 kWorleySolidStyle{ 1 };

    auto MaterialXTranslator::Narrow( const Operand &vector, core::u32 width ) -> Operand {
        if ( width >= 3 ) {
            return vector;
        }

        const auto split{ Op( "Vector.Split", { { "Vector", vector } }, "X" ) };
        return width == 1 ? split : Op( "Vector.Append", { { "A", split }, { "B", { .mNode = split.mNode, .mPin = "Y" } } }, "Result" );
    }

    auto MaterialXTranslator::TranslateNoise( const mx::NodePtr &node, const Scope &scope ) -> Operand {
        const auto &category{ node->getCategory() };
        const auto in{ [&]( const std::string &name ) {
            return Input( node, name, scope );
        } };

        const bool planar{ category.ends_with( "2d" ) };
        const auto kind{ category.substr( 0, category.size() - 2 ) };
        const auto width{ GetComponents( node->getType() ) };
        const auto position{ in( planar ? "texcoord" : "position" ) };

        // The node's settings: 2D reads Position.xy; fractal octaves and Worley's style are uniforms.
        core::u32 option{ planar ? kNoisePlanarBit : 0u };

        if ( kind == "fractal" ) {
            // Constants and material parameters fold; a count the graph computes cannot size a loop.
            const auto octaves{ Uniform( node, "octaves", scope ) };

            if ( octaves.IsLinked() ) {
                Report( node, "an octave count computed by the graph reads as 3" );
            }

            const auto count{ octaves.IsLinked() ? kNoiseDefaultOctaves : static_cast<core::u32>( glm::max( octaves.mValue.AsFloat4().x, 1.0f ) ) };
            option |= glm::min( count, kNoiseMaxOctaves ) << kNoiseOctavesShift;
        }

        if ( kind == "worleynoise" ) {
            const auto style{ Uniform( node, "style", scope ) };

            if ( style.IsLinked() ) {
                Report( node, "a cell style computed by the graph reads as distance" );
            }
            else if ( static_cast<core::i32>( style.mValue.AsFloat4().x ) == kWorleySolidStyle ) {
                option |= kNoiseSolidCellsBit;
            }
        }

        const auto create{ [&]( const Operand &at, bool vector ) {
            Operand result{};

            if ( kind == "noise" ) {
                result = Op( "Procedural.PerlinNoise", { { "Position", at } }, vector ? "Vector" : "Value" );
            }
            else if ( kind == "fractal" ) {
                result = Op( "Procedural.FractalNoise", { { "Position", at }, { "Lacunarity", in( "lacunarity" ) }, { "Diminish", in( "diminish" ) } }, vector ? "Vector" : "Value" );
            }
            else if ( kind == "cellnoise" ) {
                result = Op( "Procedural.CellNoise", { { "Position", at } }, vector ? "Vector" : "Value" );
            }
            else {
                result = Op( "Procedural.WorleyNoise", { { "Position", at }, { "Jitter", in( "jitter" ) } }, vector ? "Distances" : "Distance" );
            }

            mDocument.FindNode( result.mNode )->mSettings.mOption = option;
            return result;
        } };

        const auto shifted{ [&]( const core::float4 &offset ) {
            const auto value{ planar ? Value::Vector( 2, offset ) : Value::Vector( 3, offset ) };
            return Op( "Math.Add", { { "A", position }, { "B", Operand{ .mValue = value } } }, "Result" );
        } };

        Operand value{};

        if ( width == 1 ) {
            value = create( position, false );
        }
        else if ( kind == "fractal" && width == 2 ) {
            value = Op( "Vector.Append", { { "A", create( position, false ) }, { "B", create( shifted( kFractalExtraOffset ), false ) } }, "Result" );
        }
        else if ( width == 4 && ( kind == "noise" || kind == "fractal" ) ) {
            const auto fourth{ create( shifted( kind == "noise" ? kNoiseFourthOffset : kFractalExtraOffset ), false ) };
            value = Op( "Vector.Append", { { "A", create( position, true ) }, { "B", fourth } }, "Result" );
        }
        else {
            value = Narrow( create( position, true ), width );
        }

        if ( kind == "noise" ) {
            return Op( "Math.Add", { { "A", Multiply( value, in( "amplitude" ) ) }, { "B", in( "pivot" ) } }, "Result" );
        }

        if ( kind == "fractal" ) {
            return Multiply( value, in( "amplitude" ) );
        }

        return value;
    }

    // A string input ( Mikoto's values have no strings ): through an implementation's interface to
    // the caller, a document graph's interface input, or the definition's default.
    auto MaterialXTranslator::GetString( const mx::NodePtr &node, const std::string &name, const Scope &scope ) -> std::string {
        if ( const auto input{ node->getInput( name ) } ) {
            const auto &interfaceName{ input->getInterfaceName() };

            if ( !interfaceName.empty() && scope.mCall ) {
                return GetString( scope.mCall, interfaceName, *scope.mParent );
            }

            if ( !interfaceName.empty() ) {
                const auto outer{ input->getInterfaceInput() };
                return outer ? outer->getValueString() : std::string{};
            }

            return input->getValueString();
        }

        const auto definition{ node->getNodeDef() };
        const auto fallback{ definition ? definition->getActiveInput( name ) : mx::InputPtr{} };
        return fallback ? fallback->getValueString() : std::string{};
    }

    // An image's uaddressmode, vaddressmode and filtertype as Texture.Sample2D settings.
    // Cubic filtering reads as linear; a constant border reads zero, not the node's default.
    auto MaterialXTranslator::GetImageAddressing( const mx::NodePtr &node, const Scope &scope ) -> core::u32 {
        static constexpr eastl::array<eastl::pair<core::cstr, SampleAddress>, 4> kModes{ {
            { "periodic", SampleAddress::ePeriodic },
            { "clamp", SampleAddress::eClamp },
            { "mirror", SampleAddress::eMirror },
            { "constant", SampleAddress::eConstant },
        } };

        const auto mode{ [&]( const std::string &name ) {
            const auto text{ GetString( node, name, scope ) };
            const auto *found{ eastl::find_if( kModes.begin(), kModes.end(), [&text]( const auto &entry ) {
                return text == entry.first;
            } ) };

            if ( found == kModes.end() ) {
                if ( !text.empty() ) {
                    Report( node, string::Format( "address mode '{}' reads as periodic", text.c_str() ) );
                }

                return SampleAddress::ePeriodic;
            }

            if ( found->second == SampleAddress::eConstant && glm::any( glm::notEqual( Uniform( node, "default", scope ).mValue.AsFloat4(), core::float4{ 0.0f } ) ) ) {
                Report( node, "a constant border reads zero, not the node's default value" );
            }

            return found->second;
        } };

        const auto filterName{ GetString( node, "filtertype", scope ) };

        if ( filterName == "cubic" ) {
            Report( node, "cubic filtering reads as linear" );
        }

        return PackSampleAddressing( mode( "uaddressmode" ), mode( "vaddressmode" ), filterName == "closest" );
    }

    auto MaterialXTranslator::TranslateNode( const mx::NodePtr &node, const std::string &output, const Scope &scope ) -> Operand {
        const auto &category{ node->getCategory() };
        const auto in{ [&]( const std::string &name ) {
            return Input( node, name, scope );
        } };

        const auto binary{ [&]( eastl::string_view type ) {
            return Op( type, { { "A", in( "in1" ) }, { "B", in( "in2" ) } }, "Result" );
        } };

        const auto unary{ [&]( eastl::string_view type ) {
            return Op( type, { { "Value", in( "in" ) } }, "Result" );
        } };

        const auto constant{ []( core::f32 value ) {
            return Operand{ .mValue = Value::Float( value ) };
        } };

        // Arithmetic.
        if ( category == "add" ) {
            return binary( "Math.Add" );
        }

        if ( category == "subtract" ) {
            return binary( "Math.Subtract" );
        }

        if ( category == "multiply" ) {
            return binary( "Math.Multiply" );
        }

        if ( category == "divide" ) {
            return binary( "Math.Divide" );
        }

        if ( category == "power" ) {
            return binary( "Math.Power" );
        }

        if ( category == "min" ) {
            return binary( "Math.Minimum" );
        }

        if ( category == "max" ) {
            return binary( "Math.Maximum" );
        }

        if ( category == "absval" ) {
            return unary( "Math.Absolute" );
        }

        if ( category == "floor" ) {
            return unary( "Math.Floor" );
        }

        if ( category == "sin" ) {
            return unary( "Math.Sine" );
        }

        if ( category == "cos" ) {
            return unary( "Math.Cosine" );
        }

        // ceil( x ) = -floor( -x ).
        if ( category == "ceil" ) {
            const auto negated{ Multiply( in( "in" ), constant( -1.0f ) ) };
            return Multiply( Op( "Math.Floor", { { "Value", negated } }, "Result" ), constant( -1.0f ) );
        }

        if ( category == "sqrt" ) {
            return Op( "Math.Power", { { "A", in( "in" ) }, { "B", constant( 0.5f ) } }, "Result" );
        }

        // modulo( a, b ) = a - b * floor( a / b ).
        if ( category == "modulo" ) {
            const auto a{ in( "in1" ) };
            const auto b{ in( "in2" ) };
            const auto ratio{ Op( "Math.Divide", { { "A", a }, { "B", b } }, "Result" ) };
            const auto whole{ Op( "Math.Floor", { { "Value", ratio } }, "Result" ) };
            return Op( "Math.Subtract", { { "A", a }, { "B", Multiply( b, whole ) } }, "Result" );
        }

        if ( category == "invert" ) {
            return Op( "Math.Subtract", { { "A", in( "amount" ) }, { "B", in( "in" ) } }, "Result" );
        }

        if ( category == "clamp" ) {
            return Op( "Math.Clamp", { { "Value", in( "in" ) }, { "Minimum", in( "low" ) }, { "Maximum", in( "high" ) } }, "Result" );
        }

        // mix: fg * mix + bg * ( 1 - mix ).
        if ( category == "mix" ) {
            return Op( "Math.Lerp", { { "A", in( "bg" ) }, { "B", in( "fg" ) }, { "Alpha", in( "mix" ) } }, "Result" );
        }

        if ( category == "smoothstep" ) {
            return Op( "Math.SmoothStep", { { "Edge 0", in( "low" ) }, { "Edge 1", in( "high" ) }, { "Value", in( "in" ) } }, "Result" );
        }

        if ( category == "remap" ) {
            return Op( "Math.Remap", { { "Value", in( "in" ) }, { "From Min", in( "inlow" ) }, { "From Max", in( "inhigh" ) },
                { "To Min", in( "outlow" ) }, { "To Max", in( "outhigh" ) } }, "Result" );
        }

        // Conditionals: Step( edge, value ) is 1 when value >= edge.
        if ( category == "ifgreater" || category == "ifgreatereq" ) {
            const auto condition{ Op( "Math.Step", { { "Edge", in( "value2" ) }, { "Value", in( "value1" ) } }, "Result" ) };
            return Op( "Math.Select", { { "Condition", condition }, { "True", in( "in1" ) }, { "False", in( "in2" ) } }, "Result" );
        }

        if ( category == "ifequal" ) {
            const auto above{ Op( "Math.Step", { { "Edge", in( "value2" ) }, { "Value", in( "value1" ) } }, "Result" ) };
            const auto below{ Op( "Math.Step", { { "Edge", in( "value1" ) }, { "Value", in( "value2" ) } }, "Result" ) };
            return Op( "Math.Select", { { "Condition", Multiply( above, below ) }, { "True", in( "in1" ) }, { "False", in( "in2" ) } }, "Result" );
        }

        // Vectors.
        if ( category == "dotproduct" ) {
            return binary( "Vector.Dot" );
        }

        if ( category == "crossproduct" ) {
            return binary( "Vector.Cross" );
        }

        if ( category == "normalize" ) {
            return Op( "Vector.Normalize", { { "Vector", in( "in" ) } }, "Result" );
        }

        if ( category == "magnitude" ) {
            return Op( "Vector.Length", { { "Vector", in( "in" ) } }, "Result" );
        }

        if ( category == "separate2" || category == "separate3" || category == "separate4" ) {
            static constexpr eastl::array<eastl::pair<core::cstr, core::cstr>, 8> kComponents{ {
                { "outx", "X" }, { "outy", "Y" }, { "outz", "Z" }, { "outw", "W" },
                { "outr", "X" }, { "outg", "Y" }, { "outb", "Z" }, { "outa", "W" },
            } };

            const auto split{ Op( "Vector.Split", { { "Vector", in( "in" ) } }, "X" ) };

            for ( const auto &[name, pin]: kComponents ) {
                if ( output == name ) {
                    return { .mNode = split.mNode, .mPin = pin };
                }
            }

            return split;
        }

        if ( category == "extract" ) {
            static constexpr eastl::array<core::cstr, kMaxComponents> kPins{ "X", "Y", "Z", "W" };

            const auto index{ Uniform( node, "index", scope ) };
            const auto component{ eastl::min<core::u32>( static_cast<core::u32>( index.mValue.AsFloat4().x ), kMaxComponents - 1 ) };

            if ( index.IsLinked() ) {
                Report( node, "an extract index computed by the graph reads as 0" );
            }

            const auto split{ Op( "Vector.Split", { { "Vector", in( "in" ) } }, "X" ) };
            return { .mNode = split.mNode, .mPin = kPins[index.IsLinked() ? 0 : component] };
        }

        if ( category == "combine2" || category == "combine3" || category == "combine4" ) {
            const auto count{ static_cast<core::u32>( category.back() - '0' ) };
            auto result{ in( "in1" ) };

            for ( core::u32 index{ 2 }; index <= count; ++index ) {
                result = Op( "Vector.Append", { { "A", result }, { "B", in( "in" + std::to_string( index ) ) } }, "Result" );
            }

            return result;
        }

        // Colour conversions on RGB; a colour4's alpha passes through.
        if ( category == "hsvtorgb" || category == "rgbtohsv" ) {
            const bool toRgb{ category == "hsvtorgb" };
            const auto converted{ Op( toRgb ? "Color.HSVToRGB" : "Color.RGBToHSV", { { toRgb ? "HSV" : "RGB", in( "in" ) } }, toRgb ? "RGB" : "HSV" ) };

            if ( GetComponents( node->getType() ) < kMaxComponents ) {
                return converted;
            }

            const auto alpha{ Op( "Vector.Split", { { "Vector", in( "in" ) } }, "W" ) };
            return Op( "Vector.Append", { { "A", converted }, { "B", alpha } }, "Result" );
        }

        // ramplr and ramptb: a blend across U or V, clamped to the unit square ( stdlib's mx_ramplr ).
        if ( category == "ramplr" || category == "ramptb" ) {
            const bool across{ category == "ramplr" };
            const auto coordinate{ Op( "Vector.Split", { { "Vector", in( "texcoord" ) } }, across ? "X" : "Y" ) };
            const auto alpha{ Op( "Math.Saturate", { { "Value", coordinate } }, "Result" ) };
            return Op( "Math.Lerp", { { "A", in( across ? "valuel" : "valuet" ) }, { "B", in( across ? "valuer" : "valueb" ) }, { "Alpha", alpha } }, "Result" );
        }

        // luminance: a weighted sum, MaterialX's lumacoeffs.
        if ( category == "luminance" ) {
            return Op( "Vector.Dot", { { "A", in( "in" ) }, { "B", in( "lumacoeffs" ) } }, "Result" );
        }

        if ( category == "normalmap" ) {
            return Op( "Vector.NormalMap", { { "Color", in( "in" ) }, { "Strength", in( "scale" ) } }, "Normal" );
        }

        // Passthroughs: types convert on the link.
        if ( category == "dot" || category == "convert" ) {
            return in( "in" );
        }

        if ( category == "constant" ) {
            return in( "value" );
        }

        // Textures: one sampler; colour3 reads RGB, colour4 RGBA, scalars their first channel.
        // hextiledimage ( Mikkelsen's hex tiling, implemented only in the library's shading
        // languages ) reads as a plain repeating image at its tiling, without the per-tile
        // rotation, scale and blend. https://jcgt.org/published/0011/03/05/
        if ( category == "image" || category == "hextiledimage" ) {
            const bool hexTiled{ category == "hextiledimage" };

            if ( hexTiled ) {
                Report( node, "hex tiling reads as a plain repeating image" );
            }

            const auto texcoord{ hexTiled ? Multiply( in( "texcoord" ), in( "tiling" ) ) : in( "texcoord" ) };
            const auto &type{ node->getType() };
            const bool rgba{ type == "color4" || type == "vector4" };
            const bool color{ type == "color3" || type == "color4" };


            // Only colour images have a colour space; everything else is linear data.
            const auto *space{ &kColorSpaces.front() };

            if ( color ) {
                const auto file{ node->getInput( "file" ) };
                const auto &name{ file ? file->getActiveColorSpace() : node->getActiveColorSpace() };
                space = FindColorSpace( name );

                if ( !space ) {
                    Report( node, string::Format( "colour space '{}' is not converted; the image is read as linear", name.c_str() ) );
                    space = &kColorSpaces.front();
                }
            }

            // The sampler decodes sRGB itself; any other curve and the primaries follow in the graph.
            const bool decode{ space->mCurve == TransferCurve::eSrgb };
            const auto sample{ Add( "Texture.Sample2D" ) };
            Apply( sample, "Texture", in( "file" ) );
            Apply( sample, "UV", texcoord );
            mDocument.FindNode( sample )->mSettings.mOption = ( decode ? 0u : kSampleLinearBit ) | GetImageAddressing( node, scope );

            Operand rgb{ .mNode = sample, .mPin = "RGB" };

            if ( space->mCurve == TransferCurve::eGamma ) {
                rgb = Op( "Math.Power", { { "A", rgb }, { "B", constant( space->mGamma ) } }, "Result" );
            }

            if ( space->mPrimaries ) {
                const auto &rows{ *space->mPrimaries };
                const auto row{ [&]( core::u32 index ) {
                    const auto weights{ Operand{ .mValue = Value::Vector( 3, { rows[index][0], rows[index][1], rows[index][2], 0.0f } ) } };
                    return Op( "Vector.Dot", { { "A", rgb }, { "B", weights } }, "Result" );
                } };

                const auto rg{ Op( "Vector.Append", { { "A", row( 0 ) }, { "B", row( 1 ) } }, "Result" ) };
                rgb = Op( "Vector.Append", { { "A", rg }, { "B", row( 2 ) } }, "Result" );
            }

            const bool transformed{ rgb.mNode != sample };

            if ( !rgba ) {
                return rgb;
            }

            return transformed ? Op( "Vector.Append", { { "A", rgb }, { "B", { .mNode = sample, .mPin = "Alpha" } } }, "Result" ) : Operand{ .mNode = sample, .mPin = "Color" };
        }

        // Geometry.
        if ( category == "texcoord" ) {
            const auto index{ Uniform( node, "index", scope ) };

            // The second UV set; MaterialX's other sets have no Mikoto equivalent.
            if ( !index.IsLinked() && index.mValue.AsFloat4().x >= 1.0f ) {
                const auto secondary{ Add( "Input.UV" ) };
                mDocument.FindNode( secondary )->mSettings.mOption = 1;
                return { .mNode = secondary, .mPin = "UV" };
            }

            return GeometryInput( "UV0" );
        }

        // Position, normal and tangent honour their space input; MaterialX defaults to object
        // space, so a 3D pattern stays on a moving object. Model space reads object space: Mikoto
        // places each instance with one transform.
        if ( category == "position" || category == "normal" || category == "tangent" ) {
            const auto space{ GetGeometrySpace( node ) };

            if ( space == "model" ) {
                Report( node, "model space reads object space" );
            }

            // MaterialX's geometric property names: P, N or T, then the space.
            const std::string property{ category == "position" ? "P" : category == "normal" ? "N" : "T" };
            return GeometryInput( property + ( space == "world" ? "world" : "object" ) );
        }

        if ( category == "geomcolor" ) {
            const auto node1{ Add( "Input.VertexColor" ) };
            return { .mNode = node1, .mPin = "Vertex Color" };
        }

        if ( category == "time" ) {
            const auto node1{ Add( "Input.Time" ) };
            return { .mNode = node1, .mPin = "Time" };
        }

        // MaterialX's noise library: Mikoto's MaterialX noise nodes compute the same functions
        // ( MaterialXNoise_Helpers.slang ), so the patterns match other MaterialX renderers.
        if ( IsMaterialXNoise( category ) ) {
            return TranslateNoise( node, scope );
        }

        // Anything else: its node-graph implementation, as a material function. The document's own
        // definitions are written beside it; the data library's ( place2d, checkerboard, ramp4, ... )
        // once into a folder every document there shares. A definition whose pins
        // functions cannot carry is inlined instead.
        const auto definition{ node->getNodeDef() };
        const auto implementation{ definition ? definition->getImplementation() : mx::InterfaceElementPtr{} };

        if ( const auto graph{ implementation ? implementation->asA<mx::NodeGraph>() : mx::NodeGraphPtr{} } ) {
            if ( auto called{ CallFunction( node, output, scope, definition, graph ) } ) {
                return *called;
            }

            const auto outputs{ graph->getOutputs() };
            auto selected{ output.empty() ? mx::OutputPtr{} : graph->getOutput( output ) };

            if ( !selected && !outputs.empty() ) {
                selected = outputs.front();
            }

            if ( selected ) {
                const Scope inner{ .mParent = &scope, .mCall = node, .mId = scope.mId + "/" + node->getNamePath() };
                return TranslateOutput( selected, inner );
            }
        }

        Report( node, string::Format( "'{}' has no Mikoto equivalent; its output reads zero", category.c_str() ) );
        return {};
    }

    // =================================================
    // Parameters
    // =================================================

    auto MaterialXTranslator::ToParameterValue( const Value &value ) -> eastl::optional<eastl::pair<eastl::string_view, Value>> {
        switch ( value.mType ) {
            case ValueType::eBool:
            case ValueType::eInt:
            case ValueType::eFloat:
                return eastl::make_pair( eastl::string_view{ "Parameter.Scalar" }, value.Convert( ValueType::eFloat ) );
            case ValueType::eFloat2:
            case ValueType::eFloat3:
            case ValueType::eFloat4:
            case ValueType::eColor:
                return eastl::make_pair( eastl::string_view{ "Parameter.Vector" }, value.Convert( ValueType::eFloat4 ) );
            case ValueType::eTexture2D:
                return eastl::make_pair( eastl::string_view{ "Parameter.Texture2D" }, value );
            default:
                return eastl::nullopt;
        }
    }

    auto MaterialXTranslator::Parameter( const std::string &name, const Value &value ) -> Operand {
        if ( const auto found{ mParameters.find( name ) }; found != mParameters.end() ) {
            return found->second;
        }

        const auto parameter{ ToParameterValue( value ) };

        // Types with no parameter node ( strings, matrices ) stay values.
        if ( !parameter ) {
            return { .mValue = value };
        }

        const auto node{ Add( parameter->first ) };
        auto &settings{ mDocument.FindNode( node )->mSettings };
        settings.mName = name.c_str();
        settings.mValue = parameter->second;

        const Operand operand{ .mNode = node, .mPin = parameter->second.mType == ValueType::eTexture2D ? "Texture" : "Value" };
        mParameters.emplace( name, operand );
        return operand;
    }

    // =================================================
    // Surface shaders
    // =================================================

    auto MaterialXTranslator::Constant( const mx::NodePtr &shader, const std::string &name, const Scope &scope ) -> std::optional<core::float4> {
        mConstantOnly = true;
        const auto operand{ Input( shader, name, scope ) };
        mConstantOnly = false;

        if ( mContext.mVariantInputs.contains( name ) ) {
            Report( shader, string::Format( "'{}' is a material property: variants cannot change it", name.c_str() ) );
        }

        if ( operand.IsLinked() ) {
            Report( shader, string::Format( "'{}' is driven by a node graph; Mikoto keeps it as a constant property, so it is left at its default", name.c_str() ) );
            return std::nullopt;
        }

        if ( !operand.HasValue() ) {
            return std::nullopt;
        }

        return operand.mValue.AsFloat4();
    }

    // =================================================
    // Surface lobes
    // =================================================

    auto MaterialXTranslator::Uniform( const mx::NodePtr &node, const std::string &name, const Scope &scope ) -> Operand {
        const bool constantOnly{ mConstantOnly };
        mConstantOnly = true;
        const auto operand{ Input( node, name, scope ) };
        mConstantOnly = constantOnly;

        // A material parameter folds to the value it holds.
        if ( operand.IsLinked() ) {
            if ( const auto *source{ mDocument.FindNode( operand.mNode ) }; source != nullptr && source->mType.find( kParameterPrefix ) == 0 ) {
                return { .mValue = source->mSettings.mValue };
            }
        }

        return operand;
    }

    // A layer's weight. A graph drives the surface node's weight pin, and the layer is on at full weight
    // for the graph to scale per pixel; otherwise the weight is a constant.
    auto MaterialXTranslator::LayerWeight( const mx::NodePtr &shader, const std::string &name, NodeID surface, eastl::string_view pin ) -> SurfaceLayerWeight {
        const auto operand{ Input( shader, name, mRoot ) };

        if ( operand.IsLinked() ) {
            Apply( surface, pin, operand );
            return { .mWeight = 1.0f, .mIsDriven = true };
        }

        return { .mWeight = operand.HasValue() ? operand.mValue.AsFloat4().x : 0.0f };
    }

    // Inputs with no Mikoto lobe, reported when authored: linked, or set to other than the default.
    auto MaterialXTranslator::ReportDropped( const mx::NodePtr &shader, std::initializer_list<core::cstr> names ) -> void {
        const auto definition{ shader->getNodeDef() };

        for ( const auto *name: names ) {
            const auto input{ shader->getInput( name ) };

            if ( !input ) {
                continue;
            }

            const auto fallback{ definition ? definition->getActiveInput( name ) : mx::InputPtr{} };
            const bool linked{ input->hasNodeName() || input->hasNodeGraphString() || input->hasInterfaceName() || input->hasOutputString() };

            if ( !linked && fallback && fallback->hasValue() && ToValue( input ).AsFloat4() == ToValue( fallback ).AsFloat4() ) {
                continue;
            }

            Report( shader, string::Format( "'{}' has no Mikoto lobe and is dropped", name ) );
        }
    }

    // MaterialX has no alpha cutoff: an opacity of ifgreatereq( alpha, cutoff, 1, 0 ), the way
    // MaterialXExport writes alpha masking, reads back as a mask on alpha.
    auto MaterialXTranslator::ApplyOpacity( const mx::NodePtr &shader, const std::string &name, NodeID surface, material::SurfaceMaterialDescription &description ) -> void {
        const auto input{ shader->getInput( name ) };
        const auto output{ input ? input->getConnectedOutput() : mx::OutputPtr{} };
        const auto node{ output ? output->getConnectedNode() : input ? input->getConnectedNode() : mx::NodePtr{} };

        const auto constant{ [&]( const std::string &pin ) -> std::optional<core::f32> {
            const auto port{ node->getInput( pin ) };

            if ( !port || !port->hasValue() || port->hasNodeName() || port->hasInterfaceName() ) {
                return std::nullopt;
            }

            return ToValue( port ).AsFloat4().x;
        } };

        if ( node && node->getCategory() == "ifgreatereq" && constant( "in1" ) == 1.0f && constant( "in2" ) == 0.0f ) {
            if ( const auto cutoff{ constant( "value2" ) } ) {
                description.mAlphaMode = material::AlphaMode::eMask;
                description.mAlphaCutoff = *cutoff;
                Apply( surface, kOpenPbrGeometryOpacityPin, Input( node, "value1", mRoot ) );
                return;
            }
        }

        Apply( surface, kOpenPbrGeometryOpacityPin, Input( shader, name, mRoot ) );
    }

    // Standard Surface is OpenPBR's ancestor: most inputs map by name, with its radius a colour
    // and its scale a float, its film thickness in nanometres and its dispersion the Abbe number.
    // https://autodesk.github.io/standard-surface/
    auto MaterialXTranslator::MapStandardSurface( const mx::NodePtr &shader, NodeID surface, SurfaceProperties &properties ) -> void {
        const auto in{ [&]( const std::string &name ) {
            return Input( shader, name, mRoot );
        } };
        const auto value{ [&]( const std::string &name, core::f32 fallback = 0.0f ) {
            return Constant( shader, name, mRoot ).value_or( core::float4{ fallback } );
        } };

        auto &p{ properties.mDescription.mOpenPbr };

        // The base weight multiplies the colour on the surface node's pin.
        Apply( surface, kOpenPbrBaseColorPin, Multiply( in( "base_color" ), in( "base" ) ) );
        Apply( surface, kOpenPbrBaseMetalnessPin, in( "metalness" ) );
        Apply( surface, kOpenPbrSpecularRoughnessPin, in( "specular_roughness" ) );
        Apply( surface, kOpenPbrEmissionColorPin, in( "emission_color" ) );
        Apply( surface, kOpenPbrEmissionLuminancePin, Multiply( in( "emission" ), Operand{ .mValue = Value::Float( kNitsPerEmissionStrength ) } ) );
        ApplyOpacity( shader, "opacity", surface, properties.mDescription );

        if ( const auto normal{ in( "normal" ) }; normal.IsLinked() ) {
            Apply( surface, kOpenPbrGeometryNormalPin, normal );
        }

        p.mBase.mDiffuseRoughness = value( "diffuse_roughness" ).x;
        p.mSpecular.mWeight = value( "specular", 1.0f ).x;
        p.mSpecular.mColor = core::float3{ value( "specular_color", 1.0f ) };
        p.mSpecular.mIor = value( "specular_IOR", kDefaultIOR ).x;
        p.mSpecular.mRoughnessAnisotropy = value( "specular_anisotropy" ).x;
        p.mSpecular.mAnisotropyRotation = value( "specular_rotation" ).x;

        p.mTransmission.mWeight = LayerWeight( shader, "transmission", surface, kOpenPbrTransmissionWeightPin ).mWeight;
        p.mTransmission.mColor = core::float3{ value( "transmission_color", 1.0f ) };
        p.mTransmission.mDepth = value( "transmission_depth" ).x;
        p.mTransmission.mScatter = core::float3{ value( "transmission_scatter" ) };
        p.mTransmission.mScatterAnisotropy = value( "transmission_scatter_anisotropy" ).x;

        // The Abbe number itself; zero disperses nothing.
        if ( const auto abbe{ value( "transmission_dispersion" ).x }; abbe > 0.0f ) {
            p.mTransmission.mDispersionScale = 1.0f;
            p.mTransmission.mDispersionAbbeNumber = abbe;
        }

        // A colour radius times a float scale: OpenPBR's radius is the longest channel.
        const auto radius{ core::float3{ value( "subsurface_radius", 1.0f ) } * value( "subsurface_scale", 1.0f ).x };
        const auto longest{ glm::max( radius.x, glm::max( radius.y, radius.z ) ) };
        p.mSubsurface.mWeight = value( "subsurface" ).x;
        p.mSubsurface.mColor = core::float3{ value( "subsurface_color", 1.0f ) };
        p.mSubsurface.mRadius = longest;
        p.mSubsurface.mRadiusScale = longest > 0.0f ? radius / longest : core::float3{ 1.0f };
        p.mSubsurface.mScatterAnisotropy = value( "subsurface_anisotropy" ).x;
        p.mSubsurface.mIsTextured = false;

        p.mCoat.mWeight = LayerWeight( shader, "coat", surface, kOpenPbrCoatWeightPin ).mWeight;
        p.mCoat.mColor = core::float3{ value( "coat_color", 1.0f ) };
        p.mCoat.mRoughness = value( "coat_roughness", kStandardSurfaceCoatRoughness ).x;
        p.mCoat.mRoughnessAnisotropy = value( "coat_anisotropy" ).x;
        p.mCoat.mAnisotropyRotation = value( "coat_rotation" ).x;
        p.mCoat.mIor = value( "coat_IOR", kDefaultIOR ).x;

        // Sheen is OpenPBR's fuzz.
        p.mFuzz.mWeight = LayerWeight( shader, "sheen", surface, kOpenPbrFuzzWeightPin ).mWeight;
        p.mFuzz.mColor = core::float3{ value( "sheen_color", 1.0f ) };
        p.mFuzz.mRoughness = value( "sheen_roughness", kStandardSurfaceSheenRoughness ).x;

        // The film has no weight: a thickness turns it on.
        if ( const auto thickness{ value( "thin_film_thickness" ).x }; thickness > 0.0f ) {
            p.mThinFilm.mWeight = 1.0f;
            p.mThinFilm.mThickness = thickness * kMicrometresPerNanometre;
            p.mThinFilm.mIor = value( "thin_film_IOR", kStandardSurfaceThinFilmIOR ).x;
        }

        p.mGeometry.mThinWalled = value( "thin_walled" ).x != 0.0f;

        ReportDropped( shader, { "transmission_extra_roughness", "coat_affect_color", "coat_affect_roughness", "coat_normal", "tangent" } );
    }

    // OpenPBR is Mikoto's surface model: every parameter maps as it is.
    // https://academysoftwarefoundation.github.io/OpenPBR/
    auto MaterialXTranslator::MapOpenPbr( const mx::NodePtr &shader, NodeID surface, SurfaceProperties &properties ) -> void {
        const auto in{ [&]( const std::string &name ) {
            return Input( shader, name, mRoot );
        } };
        const auto value{ [&]( const std::string &name, core::f32 fallback = 0.0f ) {
            return Constant( shader, name, mRoot ).value_or( core::float4{ fallback } );
        } };
        const auto color{ [&]( const std::string &name, const core::float3 &fallback ) {
            return core::float3{ Constant( shader, name, mRoot ).value_or( core::float4{ fallback, 0.0f } ) };
        } };

        auto &p{ properties.mDescription.mOpenPbr };
        const material::OpenPbrParameters defaults{};

        Apply( surface, kOpenPbrBaseColorPin, Multiply( in( "base_color" ), in( "base_weight" ) ) );
        Apply( surface, kOpenPbrBaseMetalnessPin, in( "base_metalness" ) );
        Apply( surface, kOpenPbrSpecularRoughnessPin, in( "specular_roughness" ) );
        Apply( surface, kOpenPbrEmissionColorPin, in( "emission_color" ) );
        Apply( surface, kOpenPbrEmissionLuminancePin, in( "emission_luminance" ) );
        ApplyOpacity( shader, "geometry_opacity", surface, properties.mDescription );

        if ( const auto normal{ in( "geometry_normal" ) }; normal.IsLinked() ) {
            Apply( surface, kOpenPbrGeometryNormalPin, normal );
        }

        // The pins past the layer weights, driven where the document links them.
        const auto drive{ [&]( const std::string &name, eastl::string_view pin ) {
            if ( const auto operand{ in( name ) }; operand.IsLinked() ) {
                Apply( surface, pin, operand );
            }
        } };

        drive( "specular_weight", kOpenPbrSpecularWeightPin );
        drive( "coat_roughness", kOpenPbrCoatRoughnessPin );
        drive( "fuzz_color", kOpenPbrFuzzColorPin );
        drive( "subsurface_weight", kOpenPbrSubsurfaceWeightPin );

        p.mBase.mDiffuseRoughness = value( "base_diffuse_roughness" ).x;

        p.mSpecular.mWeight = value( "specular_weight", defaults.mSpecular.mWeight ).x;
        p.mSpecular.mColor = color( "specular_color", defaults.mSpecular.mColor );
        p.mSpecular.mIor = value( "specular_ior", defaults.mSpecular.mIor ).x;
        p.mSpecular.mRoughnessAnisotropy = value( "specular_roughness_anisotropy" ).x;

        p.mTransmission.mWeight = LayerWeight( shader, "transmission_weight", surface, kOpenPbrTransmissionWeightPin ).mWeight;
        p.mTransmission.mColor = color( "transmission_color", defaults.mTransmission.mColor );
        p.mTransmission.mDepth = value( "transmission_depth" ).x;
        p.mTransmission.mScatter = color( "transmission_scatter", defaults.mTransmission.mScatter );
        p.mTransmission.mScatterAnisotropy = value( "transmission_scatter_anisotropy" ).x;
        p.mTransmission.mDispersionScale = value( "transmission_dispersion_scale" ).x;
        p.mTransmission.mDispersionAbbeNumber = value( "transmission_dispersion_abbe_number", defaults.mTransmission.mDispersionAbbeNumber ).x;

        p.mSubsurface.mWeight = value( "subsurface_weight" ).x;
        p.mSubsurface.mColor = color( "subsurface_color", defaults.mSubsurface.mColor );
        p.mSubsurface.mRadius = value( "subsurface_radius", defaults.mSubsurface.mRadius ).x;
        p.mSubsurface.mRadiusScale = color( "subsurface_radius_scale", defaults.mSubsurface.mRadiusScale );
        p.mSubsurface.mScatterAnisotropy = value( "subsurface_scatter_anisotropy" ).x;
        p.mSubsurface.mIsTextured = false;

        p.mCoat.mWeight = LayerWeight( shader, "coat_weight", surface, kOpenPbrCoatWeightPin ).mWeight;
        p.mCoat.mColor = color( "coat_color", defaults.mCoat.mColor );
        p.mCoat.mRoughness = value( "coat_roughness" ).x;
        p.mCoat.mRoughnessAnisotropy = value( "coat_roughness_anisotropy" ).x;
        p.mCoat.mIor = value( "coat_ior", defaults.mCoat.mIor ).x;
        p.mCoat.mDarkening = value( "coat_darkening", defaults.mCoat.mDarkening ).x;

        p.mFuzz.mWeight = LayerWeight( shader, "fuzz_weight", surface, kOpenPbrFuzzWeightPin ).mWeight;
        p.mFuzz.mColor = color( "fuzz_color", defaults.mFuzz.mColor );
        p.mFuzz.mRoughness = value( "fuzz_roughness", defaults.mFuzz.mRoughness ).x;

        p.mThinFilm.mWeight = LayerWeight( shader, "thin_film_weight", surface, kOpenPbrThinFilmWeightPin ).mWeight;
        p.mThinFilm.mThickness = value( "thin_film_thickness", defaults.mThinFilm.mThickness ).x;
        p.mThinFilm.mIor = value( "thin_film_ior", defaults.mThinFilm.mIor ).x;

        p.mGeometry.mThinWalled = value( "geometry_thin_walled" ).x != 0.0f;

        // OpenPBR turns anisotropy by a tangent field; Mikoto's follows the first UV set and an angle.
        ReportDropped( shader, { "geometry_coat_normal", "geometry_coat_tangent", "geometry_tangent" } );
    }

    // glTF PBR goes through the Khronos glTF to OpenPBR table ( MapGltfToOpenPbr ), as glTF files do.
    auto MaterialXTranslator::MapGltf( const mx::NodePtr &shader, NodeID surface, SurfaceProperties &properties ) -> void {
        const auto in{ [&]( const std::string &name ) {
            return Input( shader, name, mRoot );
        } };
        const auto value{ [&]( const std::string &name, core::f32 fallback = 0.0f ) {
            return Constant( shader, name, mRoot ).value_or( core::float4{ fallback } );
        } };

        Apply( surface, kOpenPbrBaseColorPin, in( "base_color" ) );
        Apply( surface, kOpenPbrBaseMetalnessPin, in( "metallic" ) );
        Apply( surface, kOpenPbrSpecularRoughnessPin, in( "roughness" ) );
        Apply( surface, kOpenPbrEmissionColorPin, in( "emissive" ) );
        Apply( surface, kOpenPbrEmissionLuminancePin, Multiply( in( "emissive_strength" ), Operand{ .mValue = Value::Float( kNitsPerEmissionStrength ) } ) );
        Apply( surface, kOpenPbrGeometryOpacityPin, in( "alpha" ) );

        if ( const auto normal{ in( "normal" ) }; normal.IsLinked() ) {
            Apply( surface, kOpenPbrGeometryNormalPin, normal );
        }

        auto &description{ properties.mDescription };
        const auto mode{ static_cast<core::i32>( value( "alpha_mode" ).x ) };

        if ( mode == kGltfAlphaMask ) {
            description.mAlphaMode = material::AlphaMode::eMask;
            description.mAlphaCutoff = value( "alpha_cutoff", kGltfAlphaCutoff ).x;
        }
        else if ( mode == kGltfAlphaBlend ) {
            description.mAlphaMode = material::AlphaMode::eBlend;
        }

        // A roughness texture leaves anisotropy's match at a typical roughness.
        const auto roughness{ Uniform( shader, "roughness", mRoot ) };

        material::GltfPbrInputs inputs{
            .mRoughness = roughness.IsLinked() || !roughness.HasValue() ? kGltfTexturedRoughness : roughness.mValue.AsFloat4().x,
            .mIor = value( "ior", kDefaultIOR ).x,
            .mSpecular = value( "specular", 1.0f ).x,
            .mSpecularColor = core::float3{ value( "specular_color", 1.0f ) },
            .mClearcoat = LayerWeight( shader, "clearcoat", surface, kOpenPbrCoatWeightPin ).mWeight,
            .mClearcoatRoughness = value( "clearcoat_roughness" ).x,
            .mSheenColor = core::float3{ value( "sheen_color" ) },
            .mSheenRoughness = value( "sheen_roughness" ).x,
            .mTransmission = LayerWeight( shader, "transmission", surface, kOpenPbrTransmissionWeightPin ).mWeight,
            .mHasVolume = value( "thickness" ).x > 0.0f,
            .mThickness = value( "thickness" ).x,
            .mAttenuationColor = core::float3{ value( "attenuation_color", 1.0f ) },
            .mAttenuationDistance = value( "attenuation_distance" ).x,
            .mIridescence = LayerWeight( shader, "iridescence", surface, kOpenPbrThinFilmWeightPin ).mWeight,
            .mIridescenceIor = value( "iridescence_ior", kGltfFilmIOR ).x,
            .mIridescenceThicknessMaximum = value( "iridescence_thickness", kGltfFilmThickness ).x,
            .mAnisotropyStrength = value( "anisotropy_strength" ).x,
            .mAnisotropyRotation = value( "anisotropy_rotation" ).x,
            .mDispersion = value( "dispersion" ).x,
        };

        // The pins carry the base, metal, roughness and emission; the table fills the rest.
        description.mOpenPbr = material::MapGltfToOpenPbr( inputs, kNitsPerEmissionStrength );

        ReportDropped( shader, { "tangent" } );
    }

    auto MaterialXTranslator::MapUsdPreview( const mx::NodePtr &shader, NodeID surface, SurfaceProperties &properties ) -> void {
        const auto in{ [&]( const std::string &name ) {
            return Input( shader, name, mRoot );
        } };
        const auto value{ [&]( const std::string &name, core::f32 fallback = 0.0f ) {
            return Constant( shader, name, mRoot ).value_or( core::float4{ fallback } );
        } };

        Apply( surface, kOpenPbrBaseColorPin, in( "diffuseColor" ) );
        Apply( surface, kOpenPbrBaseMetalnessPin, in( "metallic" ) );
        Apply( surface, kOpenPbrSpecularRoughnessPin, in( "roughness" ) );
        Apply( surface, kOpenPbrEmissionColorPin, in( "emissiveColor" ) );
        Apply( surface, kOpenPbrGeometryOpacityPin, in( "opacity" ) );

        // A tangent-space normal in [-1, 1]; the Normal Map node takes it encoded in [0, 1].
        if ( const auto normal{ in( "normal" ) }; normal.IsLinked() ) {
            const auto half{ Operand{ .mValue = Value::Float( 0.5f ) } };
            const auto encoded{ Op( "Math.Add", { { "A", Multiply( normal, half ) }, { "B", half } }, "Result" ) };
            Apply( surface, kOpenPbrGeometryNormalPin, Op( "Vector.NormalMap", { { "Color", encoded } }, "Normal" ) );
        }

        auto &description{ properties.mDescription };

        if ( const auto threshold{ value( "opacityThreshold" ).x }; threshold > 0.0f ) {
            description.mAlphaMode = material::AlphaMode::eMask;
            description.mAlphaCutoff = threshold;
        }

        description.mOpenPbr.mSpecular.mIor = value( "ior", kDefaultIOR ).x;
        description.mOpenPbr.mCoat.mWeight = value( "clearcoat" ).x;
        description.mOpenPbr.mCoat.mRoughness = value( "clearcoatRoughness", kUsdCoatRoughness ).x;

        if ( value( "useSpecularWorkflow" ).x != 0.0f ) {
            Report( shader, "the specular workflow is read as metallic-roughness" );
        }
    }

    // Disney's principled BRDF ( Burley 2012 ) onto OpenPBR. Exact where the models agree: the
    // specular amount ( 0.5 is F0 0.04 ), anisotropy's stretch ( Disney's alpha_y / alpha_x =
    // 1 - 0.9 a, OpenPBR's 1 - a ) and the coat ( a quarter-strength layer, alpha = mix( 0.1, 0.001, gloss ) ).
    // Its sheen ( as fuzz ) and its subsurface ( a volume of subsurfaceDistance's mean free path )
    // are approximations, and reported.
    // https://media.disneyanimation.com/uploads/production/publication_asset/48/asset/s2012_pbs_disney_brdf_notes_v3.pdf
    auto MaterialXTranslator::MapDisneyPrincipled( const mx::NodePtr &shader, NodeID surface, SurfaceProperties &properties ) -> void {
        const auto in{ [&]( const std::string &name ) {
            return Input( shader, name, mRoot );
        } };
        const auto value{ [&]( const std::string &name, core::f32 fallback = 0.0f ) {
            return Constant( shader, name, mRoot ).value_or( core::float4{ fallback } );
        } };

        auto &p{ properties.mDescription.mOpenPbr };

        Apply( surface, kOpenPbrBaseColorPin, in( "baseColor" ) );
        Apply( surface, kOpenPbrBaseMetalnessPin, in( "metallic" ) );
        Apply( surface, kOpenPbrSpecularRoughnessPin, in( "roughness" ) );

        // The base colour's hue, luminance normalized, tints specular and sheen.
        const auto base{ core::float3{ Constant( shader, "baseColor", mRoot ).value_or( kDisneyBaseColor ) } };
        const auto luminance{ glm::dot( base, kDisneyLuminance ) };
        const auto hue{ luminance > 0.0f ? base / luminance : core::float3{ 1.0f } };

        p.mSpecular.mWeight = value( "specular", kDisneySpecular ).x / kDisneySpecular;
        p.mSpecular.mColor = glm::mix( core::float3{ 1.0f }, hue, value( "specularTint" ).x );
        p.mSpecular.mIor = value( "ior", kDefaultIOR ).x;
        p.mSpecular.mRoughnessAnisotropy = kDisneyAnisotropyStretch * value( "anisotropic" ).x;

        p.mTransmission.mWeight = LayerWeight( shader, "specTrans", surface, kOpenPbrTransmissionWeightPin ).mWeight;

        if ( const auto subsurface{ value( "subsurface" ).x }; subsurface > 0.0f ) {
            p.mSubsurface.mWeight = subsurface;
            p.mSubsurface.mColor = base;
            p.mSubsurface.mRadius = value( "subsurfaceDistance", 1.0f ).x;
            p.mSubsurface.mRadiusScale = core::float3{ 1.0f };
            Report( shader, "Disney's subsurface flattens the diffuse lobe; it is read as a volume with subsurfaceDistance as its mean free path" );
        }

        if ( const auto coat{ value( "clearcoat" ).x }; coat > 0.0f ) {
            const auto alpha{ glm::mix( kDisneyCoatAlphaRough, kDisneyCoatAlphaGlossy, value( "clearcoatGloss", 1.0f ).x ) };
            p.mCoat.mWeight = kDisneyCoatStrength * coat;
            p.mCoat.mRoughness = glm::sqrt( alpha );
        }

        if ( const auto sheen{ value( "sheen" ).x }; sheen > 0.0f ) {
            p.mFuzz.mWeight = sheen;
            p.mFuzz.mColor = glm::mix( core::float3{ 1.0f }, hue, value( "sheenTint", kDisneySheenTint ).x );
            p.mFuzz.mRoughness = kDisneySheenRoughness;
            Report( shader, "Disney's Schlick sheen is read as OpenPBR's fuzz" );
        }
    }

    // The renderer takes only linked surface pins from the graph; the others fall back to the
    // material's own settings ( MaterialGraphState::GetConnectedOutputs ). A document's constants
    // land on unlinked pins, so they become those settings too: a constant-only document such
    // as physicallybased.info's set would otherwise render with white defaults.
    auto MaterialXTranslator::MirrorUnlinkedSurface( const NodeID surface, material::SurfaceMaterialDescription &description ) const -> void {
        const auto *node{ mDocument.FindNode( surface ) };

        if ( !node ) {
            return;
        }

        auto &p{ description.mOpenPbr };

        for ( const auto &pin: mDocument.GetInputs( *node ) ) {
            if ( mDocument.FindLinkTo( surface, pin.mName ) ) {
                continue;
            }

            const auto value{ mDocument.GetInputValue( *node, pin ).AsFloat4() };

            if ( pin.mName == kOpenPbrBaseColorPin ) {
                p.mBase.mColor = core::float3{ value };
            }
            else if ( pin.mName == kOpenPbrGeometryOpacityPin ) {
                p.mGeometry.mOpacity = value.x;
            }
            else if ( pin.mName == kOpenPbrBaseMetalnessPin ) {
                p.mBase.mMetalness = value.x;
            }
            else if ( pin.mName == kOpenPbrSpecularRoughnessPin ) {
                p.mSpecular.mRoughness = value.x;
            }
            else if ( pin.mName == kOpenPbrEmissionColorPin ) {
                p.mEmission.mColor = core::float3{ value };
            }
            else if ( pin.mName == kOpenPbrEmissionLuminancePin ) {
                p.mEmission.mLuminance = value.x;
            }
        }
    }

    auto MaterialXTranslator::MapSurface( const mx::NodePtr &shader, SurfaceProperties &properties ) -> void {
        const auto surface{ Add( kOpenPbrSurfaceNode ) };
        const auto *output{ mDocument.FindOutputNode() };
        mDocument.Connect( surface, kOpenPbrSurfaceOutput, output->mID, "Surface" );

        const auto &category{ shader->getCategory() };

        if ( category == "standard_surface" ) {
            MapStandardSurface( shader, surface, properties );
        }
        else if ( category == "open_pbr_surface" ) {
            MapOpenPbr( shader, surface, properties );
        }
        else if ( category == "gltf_pbr" ) {
            MapGltf( shader, surface, properties );
        }
        else if ( category == "disney_principled" ) {
            MapDisneyPrincipled( shader, surface, properties );
        }
        else if ( category == "UsdPreviewSurface" ) {
            MapUsdPreview( shader, surface, properties );
        }
        else {
            Report( shader, string::Format( "surface shader '{}' is not supported; the material keeps OpenPBR defaults", category.c_str() ) );
        }

        MirrorUnlinkedSurface( surface, properties.mDescription );

        // Anything below full opacity needs blending.
        if ( const auto *link{ mDocument.FindLinkTo( surface, kOpenPbrGeometryOpacityPin ) } ) {
            ( void )link;

            if ( properties.mDescription.mAlphaMode == material::AlphaMode::eOpaque ) {
                properties.mDescription.mAlphaMode = material::AlphaMode::eBlend;
            }
        }
        else {
            const auto *node{ mDocument.FindNode( surface ) };

            for ( const auto &pin: mDocument.GetInputs( *node ) ) {
                if ( pin.mName == kOpenPbrGeometryOpacityPin && mDocument.GetInputValue( *node, pin ).AsFloat4().x < 1.0f &&
                     properties.mDescription.mAlphaMode == material::AlphaMode::eOpaque ) {
                    properties.mDescription.mAlphaMode = material::AlphaMode::eBlend;
                }
            }
        }
    }

    // Columns by distance from the output, so the graph reads left to right like an authored one.
    auto MaterialXTranslator::Layout() -> void {
        const auto *output{ mDocument.FindOutputNode() };

        if ( !output ) {
            return;
        }

        eastl::unordered_map<NodeID, core::u32> depth{};
        eastl::vector<NodeID> pending{ output->mID };
        depth[output->mID] = 0;

        // Longest path: a node moves further left each time a deeper consumer reaches it.
        while ( !pending.empty() ) {
            const auto node{ pending.back() };
            pending.pop_back();

            for ( const auto &link: mDocument.GetLinks() ) {
                if ( link.mToNode != node ) {
                    continue;
                }

                const auto next{ depth[node] + 1 };
                auto [entry, added]{ depth.try_emplace( link.mFromNode, next ) };

                if ( added || entry->second < next ) {
                    entry->second = next;
                    pending.push_back( link.mFromNode );
                }
            }
        }

        eastl::unordered_map<core::u32, core::u32> rows{};

        for ( auto &node: mDocument.GetNodes() ) {
            const auto found{ depth.find( node.mID ) };
            const auto column{ found != depth.end() ? found->second : 0u };
            const auto row{ rows[column]++ };

            node.mPosition = { -kColumnWidth * static_cast<core::f32>( column ), kRowHeight * static_cast<core::f32>( row ) };
        }
    }

    // =================================================
    // Import
    // =================================================

    // A material name as a file name: letters, digits, '-' and '_'.
    static auto ToFileName( const std::string &name ) -> std::string {
        std::string result{ name };

        for ( auto &character: result ) {
            const bool keep{ ( character >= 'a' && character <= 'z' ) || ( character >= 'A' && character <= 'Z' ) ||
                             ( character >= '0' && character <= '9' ) || character == '-' || character == '_' };

            if ( !keep ) {
                character = '_';
            }
        }

        return result;
    }

    // =================================================
    // Material functions
    // =================================================

    static auto ToValueType( const std::string &type ) -> ValueType {
        if ( type == "float" ) {
            return ValueType::eFloat;
        }

        if ( type == "integer" ) {
            return ValueType::eInt;
        }

        if ( type == "boolean" ) {
            return ValueType::eBool;
        }

        if ( type == "vector2" ) {
            return ValueType::eFloat2;
        }

        if ( type == "vector3" ) {
            return ValueType::eFloat3;
        }

        if ( type == "vector4" ) {
            return ValueType::eFloat4;
        }

        if ( type == "color3" || type == "color4" ) {
            return ValueType::eColor;
        }

        return type == mx::FILENAME_TYPE_STRING ? ValueType::eTexture2D : ValueType::eNone;
    }

    auto MaterialXTranslator::WriteFunction( const mx::NodeDefPtr &definition, const mx::NodeGraphPtr &graph ) -> FunctionFile {
        MaterialInterface pins{};

        for ( const auto &input: definition->getActiveInputs() ) {
            const auto type{ ToValueType( input->getType() ) };

            if ( type == ValueType::eNone ) {
                Report( definition, string::Format( "input '{}' of type '{}' has no function pin; the definition is inlined", input->getName().c_str(), input->getType().c_str() ) );
                return {};
            }

            const auto value{ ToValue( input ) };
            pins.mInputs.push_back( { .mName = input->getName().c_str(), .mType = type, .mDefault = value.mType == ValueType::eNone ? value : value.Convert( type ) } );
        }

        for ( const auto &output: definition->getActiveOutputs() ) {
            const auto type{ ToValueType( output->getType() ) };

            if ( type == ValueType::eNone || type == ValueType::eTexture2D ) {
                Report( definition, string::Format( "output '{}' of type '{}' has no function pin; the definition is inlined", output->getName().c_str(), output->getType().c_str() ) );
                return {};
            }

            pins.mOutputs.push_back( { .mName = output->getName().c_str(), .mType = type, .mDefault = Value{} } );
        }

        auto function{ MaterialDocument::CreateFunction( MaterialDomain::eSurface ) };
        function.SetInterface( pins );

        NodeID groupInput{ kInvalidNodeID };
        NodeID groupOutput{ kInvalidNodeID };

        for ( const auto &node: function.GetNodes() ) {
            groupInput = node.mType == kGroupInputNode ? node.mID : groupInput;
            groupOutput = node.mType == kGroupOutputNode ? node.mID : groupOutput;
        }

        // The graph's body, with its interface inputs reading the function's inputs.
        MaterialXTranslator body{ function, mDirectory, mMessages, mContext };
        body.mGroupInput = groupInput;

        for ( const auto &pin: pins.mOutputs ) {
            if ( const auto output{ graph->getOutput( pin.mName.c_str() ) } ) {
                body.Apply( groupOutput, pin.mName, body.TranslateOutput( output, body.mRoot ) );
            }
        }

        body.Layout();

        // A library definition's name carries its types ( ND_ramp4_color3 ), so each typed
        // variant has its own file.
        const bool library{ definition->getActiveSourceUri() != mContext.mSourceUri };
        const auto folder{ library ? mDirectory / kLibraryFunctionFolder : mDirectory };
        const auto name{ library ? ToFileName( definition->getName() ) : mContext.mStem + "_" + ToFileName( definition->getNodeString() ) };
        const auto path{ folder / ( name + ".mfunc" ) };
        std::filesystem::create_directories( folder );
        return { .mPath = WriteMaterialFunction( function, filesystem::Path{ path } ), .mInterface = eastl::move( pins ) };
    }

    auto MaterialXTranslator::CallFunction( const mx::NodePtr &node, const std::string &output, const Scope &scope,
        const mx::NodeDefPtr &definition, const mx::NodeGraphPtr &graph ) -> eastl::optional<Operand> {
        auto [entry, added]{ mContext.mFunctions.try_emplace( definition->getName() ) };

        if ( added ) {
            entry->second = WriteFunction( definition, graph );
        }

        const auto &function{ entry->second };

        if ( function.mPath.IsEmpty() || function.mInterface.mOutputs.empty() ) {
            return eastl::nullopt;
        }

        // One call per node, whichever of its outputs is read.
        const auto key{ scope.mId + "/" + node->getNamePath() };
        auto [call, created]{ mCalls.try_emplace( key, kInvalidNodeID ) };

        if ( created ) {
            call->second = Add( kFunctionCallNode );
            ( void )mDocument.SetCall( call->second, function.mPath.GetC_Str(), function.mInterface );

            for ( const auto &pin: function.mInterface.mInputs ) {
                Apply( call->second, pin.mName, Input( node, pin.mName.c_str(), scope ) );
            }
        }

        const auto pin{ output.empty() ? function.mInterface.mOutputs.front().mName : eastl::string{ output.c_str() } };
        return Operand{ .mNode = call->second, .mPin = pin };
    }

    // =================================================
    // Variants
    // =================================================

    // Each variant becomes an instance of every imported material it can change.
    static auto WriteVariantInstances( const mx::DocumentPtr &document, MaterialXTranslator &translator, const std::filesystem::path &parent,
        const material::SurfaceMaterialDescription &description, MaterialXImportResult &result ) -> void {
        material::SurfaceMaterial base{ description };
        base.Deserialize( filesystem::Path{ parent } );
        const auto &parameters{ base.GetGraph()->GetParameters() };

        for ( const auto &set: document->getVariantSets() ) {
            for ( const auto &variant: set->getVariants() ) {
                eastl::vector<eastl::pair<eastl::string, Value>> overrides{};

                for ( const auto &input: variant->getInputs() ) {
                    const auto known{ eastl::any_of( parameters.begin(), parameters.end(), [&input]( const IRParameter &parameter ) {
                        return parameter.mName == input->getName().c_str();
                    } ) };
                    const auto value{ MaterialXTranslator::ToParameterValue( translator.ToValue( input ) ) };

                    if ( known && value ) {
                        overrides.emplace_back( input->getName().c_str(), value->second );
                    }
                }

                if ( overrides.empty() ) {
                    continue;
                }

                material::SurfaceMaterial instance{ description };

                if ( !instance.GetGraph()->SetParent( filesystem::Path{ parent }.GetC_Str() ) ) {
                    result.mMessages.push_back( string::Format( "Variant '{}': the parent material could not be loaded.", variant->getName().c_str() ) );
                    continue;
                }

                // Parameter values need the compiled parameter list, which only Apply() builds.
                try {
                    instance.ApplyGraph();
                } catch ( const std::exception &error ) {
                    result.mMessages.push_back( string::Format( "Variant '{}': the parent's graph does not compile: {}", variant->getName().c_str(), error.what() ) );
                    continue;
                }

                for ( const auto &[name, value]: overrides ) {
                    if ( !instance.GetGraph()->SetParameterValue( name, value ) ) {
                        result.mMessages.push_back( string::Format( "Variant '{}': '{}' does not fit its parameter.", variant->getName().c_str(), name.c_str() ) );
                    }
                }

                const auto target{ parent.parent_path() / ( parent.stem().string() + "_" + ToFileName( set->getName() ) + "_" + ToFileName( variant->getName() ) + ".mktmtl" ) };
                instance.Serialize( filesystem::Path{ target } );
                result.mMaterials.emplace_back( target );
                result.mMessages.push_back( string::Format( "Variant '{}' of '{}' written as an instance of '{}'.", variant->getName().c_str(),
                    set->getName().c_str(), parent.filename().string().c_str() ) );
            }
        }
    }

    auto ImportMaterialX( const filesystem::Path &file ) -> MaterialXImportResult {
        MaterialXImportResult result{};

        const auto source{ file.ToAbsolute().GetPathTyped<std::filesystem::path>() };
        const auto directory{ source.parent_path() };

        if ( !std::filesystem::exists( std::filesystem::path{ kLibraryRoot } / kLibraryFolder ) ) {
            MKT_THROW_RUNTIME_ERROR( "The MaterialX data library is missing ( Resources/MaterialX/libraries ); rebuild the editor to deploy it." );
        }

        // The data library: node definitions, and the node-graph implementations the importer inlines.
        const auto library{ mx::createDocument() };
        mx::loadLibraries( mx::FilePathVec{ kLibraryFolder }, mx::FileSearchPath{ kLibraryRoot }, library );

        const auto document{ mx::createDocument() };
        mx::readFromXmlFile( document, mx::FilePath{ source.string() }, mx::FileSearchPath{ directory.string() } );
        document->importLibrary( library );

        if ( std::string message{}; !document->validate( &message ) ) {
            result.mMessages.push_back( string::Format( "MaterialX validation: {}", message.c_str() ) );
        }

        // Materials and their surface shaders; a document of bare surface shaders imports each one.
        eastl::vector<eastl::pair<std::string, mx::NodePtr>> surfaces{};

        for ( const auto &material: document->getMaterialNodes() ) {
            const auto shaders{ mx::getShaderNodes( material, mx::SURFACE_SHADER_TYPE_STRING ) };

            if ( shaders.empty() ) {
                result.mMessages.push_back( string::Format( "{}: no surface shader.", material->getName().c_str() ) );
                continue;
            }

            surfaces.emplace_back( material->getName(), shaders.front() );
        }

        if ( surfaces.empty() ) {
            for ( const auto &node: document->getNodes() ) {
                if ( node->getType() == mx::SURFACE_SHADER_TYPE_STRING ) {
                    surfaces.emplace_back( node->getName(), node );
                }
            }
        }

        ImportContext context{ .mSourceUri = document->getSourceUri(), .mStem = source.stem().string() };

        for ( const auto &set: document->getVariantSets() ) {
            for ( const auto &variant: set->getVariants() ) {
                for ( const auto &input: variant->getInputs() ) {
                    context.mVariantInputs.insert( input->getName() );
                }
            }
        }

        for ( const auto &[name, shader]: surfaces ) {
            auto graph{ MaterialDocument::CreateDefault( MaterialDomain::eSurface ) };
            SurfaceProperties properties{};
            properties.mDescription.mName = name.c_str();

            MaterialXTranslator translator{ graph, directory, result.mMessages, context };
            translator.MapSurface( shader, properties );
            translator.Layout();

            material::SurfaceMaterial material{ properties.mDescription };
            material.GetGraph()->SetDocument( eastl::move( graph ) );

            // A graph that does not compile is still written, so it can be fixed in the editor.
            try {
                material.ApplyGraph();
            } catch ( const std::exception &error ) {
                result.mMessages.push_back( string::Format( "{}: the graph does not compile: {}", name.c_str(), error.what() ) );
            }

            const auto target{ directory / ( source.stem().string() + "_" + ToFileName( name ) + ".mktmtl" ) };
            material.Serialize( filesystem::Path{ target } );
            result.mMaterials.emplace_back( target );

            if ( !context.mVariantInputs.empty() ) {
                WriteVariantInstances( document, translator, target, properties.mDescription, result );
            }
        }

        return result;
    }

}// namespace mikoto::editor
