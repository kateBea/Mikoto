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
#include <Material/SurfaceMaterial.hh>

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

    // OpenPBR's emission is a luminance in nits; Mikoto's emission strength is a multiplier,
    // as Standard Surface's emission weight. 1000 nits make a strength of 1.
    static constexpr core::f32 kOpenPbrNitsPerStrength{ 1000.0f };

    // OpenPBR authors thin-film thickness in micrometres, Mikoto's iridescence in nanometres.
    static constexpr core::f32 kNanometresPerMicrometre{ 1000.0f };

    // glTF PBR's alpha_mode: opaque, mask, blend.
    static constexpr core::i32 kGltfAlphaMask{ 1 };
    static constexpr core::i32 kGltfAlphaBlend{ 2 };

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
        std::optional<material::SubsurfaceSettings> mSubsurface{};
    };

    class MaterialXTranslator {
    public:
        MaterialXTranslator( MaterialDocument &document, std::filesystem::path directory, eastl::vector<eastl::string> &messages )
            : mDocument{ document }, mDirectory{ eastl::move( directory ) }, mMessages{ messages } {
        }

        auto MapSurface( const mx::NodePtr &shader, SurfaceProperties &properties ) -> void;
        auto Layout() -> void;

    private:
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
        auto Input( const mx::NodePtr &node, const std::string &name, const Scope &scope ) -> Operand;
        auto Source( const mx::InputPtr &input, const Scope &scope ) -> Operand;
        auto ToValue( const mx::ValueElementPtr &element ) -> Value;

        // Extra lobes are material properties: constants only.
        auto Constant( const mx::NodePtr &shader, const std::string &name, const Scope &scope ) -> std::optional<core::float4>;

        auto MapStandardSurface( const mx::NodePtr &shader, NodeID principled, SurfaceProperties &properties ) -> void;
        auto MapOpenPbr( const mx::NodePtr &shader, NodeID principled, SurfaceProperties &properties ) -> void;
        auto MapGltf( const mx::NodePtr &shader, NodeID principled, SurfaceProperties &properties ) -> void;
        auto MapUsdPreview( const mx::NodePtr &shader, NodeID principled, SurfaceProperties &properties ) -> void;

    private:
        MaterialDocument &mDocument;
        std::filesystem::path mDirectory{};
        eastl::vector<eastl::string> &mMessages;

        std::unordered_map<std::string, Operand> mTranslated{};
        std::unordered_map<std::string, NodeID> mGeometry{};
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
            Mapping{ "Nobject", "Input.WorldNormal", "World Normal" },
            Mapping{ "Pworld", "Input.WorldPosition", "World Position" },
            Mapping{ "Pobject", "Input.WorldPosition", "World Position" },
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

        if ( property.ends_with( "object" ) ) {
            mMessages.push_back( string::Format( "Object-space '{}' reads its world-space value.", property.c_str() ) );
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

        if ( value->isA<mx::Color3>() ) {
            const auto color{ value->asA<mx::Color3>() };
            return Value::Color( { color[0], color[1], color[2], 1.0f } );
        }

        if ( value->isA<mx::Color4>() ) {
            const auto color{ value->asA<mx::Color4>() };
            return Value::Color( { color[0], color[1], color[2], color[3] } );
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

            // Inside a document node graph: the graph's own interface input.
            if ( !interfaceName.empty() ) {
                if ( const auto outer{ input->getInterfaceInput() } ) {
                    return Source( outer, scope );
                }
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

            const auto index{ in( "index" ) };
            const auto component{ eastl::min<core::u32>( static_cast<core::u32>( index.mValue.AsFloat4().x ), kMaxComponents - 1 ) };

            if ( index.IsLinked() ) {
                Report( node, "a linked extract index is read as 0" );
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
        if ( category == "image" ) {
            const auto &type{ node->getType() };
            const bool rgba{ type == "color4" || type == "vector4" };
            const auto sampled{ Op( "Texture.Sample2D", { { "Texture", in( "file" ) }, { "UV", in( "texcoord" ) } }, rgba ? "Color" : "RGB" ) };

            if ( node->getInput( "uaddressmode" ) || node->getInput( "vaddressmode" ) || node->getInput( "filtertype" ) ) {
                Report( node, "address and filter modes use the material's sampler" );
            }

            return sampled;
        }

        // Geometry.
        if ( category == "texcoord" ) {
            const auto uv{ GeometryInput( "UV0" ) };
            const auto index{ in( "index" ) };

            if ( !index.IsLinked() && index.mValue.AsFloat4().x >= 1.0f ) {
                const auto node1{ Add( "Input.UV" ) };
                mDocument.FindNode( node1 )->mSettings.mOption = 1;
                return { .mNode = node1, .mPin = "UV" };
            }

            return uv;
        }

        if ( category == "position" ) {
            return GeometryInput( "Pworld" );
        }

        if ( category == "normal" ) {
            return GeometryInput( "Nworld" );
        }

        if ( category == "tangent" ) {
            return GeometryInput( "Tworld" );
        }

        if ( category == "geomcolor" ) {
            const auto node1{ Add( "Input.VertexColor" ) };
            return { .mNode = node1, .mPin = "Vertex Color" };
        }

        if ( category == "time" ) {
            const auto node1{ Add( "Input.Time" ) };
            return { .mNode = node1, .mPin = "Time" };
        }

        // Noise: Mikoto's own noise and cellular noise, with MaterialX's amplitude and pivot.
        if ( category == "noise2d" || category == "noise3d" ) {
            const auto position{ category == "noise3d" ? in( "position" ) :
                                                       Op( "Vector.Append", { { "A", in( "texcoord" ) }, { "B", constant( 0.0f ) } }, "Result" ) };
            const auto noise{ Op( "Procedural.Noise", { { "Position", position } }, "Value" ) };

            Report( node, "approximated by Mikoto's noise; the pattern differs" );
            return Op( "Math.Add", { { "A", Multiply( noise, in( "amplitude" ) ) }, { "B", in( "pivot" ) } }, "Result" );
        }

        if ( category == "worleynoise2d" || category == "worleynoise3d" || category == "cellnoise2d" || category == "cellnoise3d" ) {
            const bool flat{ category.ends_with( "2d" ) };
            const auto position{ flat ? Op( "Vector.Append", { { "A", in( "texcoord" ) }, { "B", constant( 0.0f ) } }, "Result" ) : in( "position" ) };

            Report( node, "approximated by Mikoto's Voronoi distance" );
            return Op( "Procedural.Voronoi", { { "Position", position } }, "Distance" );
        }

        // Anything else: its node-graph implementation in the data library, inlined.
        const auto definition{ node->getNodeDef() };
        const auto implementation{ definition ? definition->getImplementation() : mx::InterfaceElementPtr{} };

        if ( const auto graph{ implementation ? implementation->asA<mx::NodeGraph>() : mx::NodeGraphPtr{} } ) {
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
    // Surface shaders
    // =================================================

    auto MaterialXTranslator::Constant( const mx::NodePtr &shader, const std::string &name, const Scope &scope ) -> std::optional<core::float4> {
        const auto operand{ Input( shader, name, scope ) };

        if ( operand.IsLinked() ) {
            Report( shader, string::Format( "'{}' is driven by a node graph; Mikoto keeps it as a constant property, so it is left at its default", name.c_str() ) );
            return std::nullopt;
        }

        if ( !operand.HasValue() ) {
            return std::nullopt;
        }

        return operand.mValue.AsFloat4();
    }

    auto MaterialXTranslator::MapStandardSurface( const mx::NodePtr &shader, NodeID principled, SurfaceProperties &properties ) -> void {
        const auto in{ [&]( const std::string &name ) {
            return Input( shader, name, mRoot );
        } };
        const auto value{ [&]( const std::string &name ) {
            return Constant( shader, name, mRoot ).value_or( core::float4{ 0.0f } );
        } };

        Apply( principled, "Base Color", Multiply( in( "base_color" ), in( "base" ) ) );
        Apply( principled, "Metallic", in( "metalness" ) );
        Apply( principled, "Roughness", in( "specular_roughness" ) );
        Apply( principled, "Emission", in( "emission_color" ) );
        Apply( principled, "Emission Strength", in( "emission" ) );
        Apply( principled, "Opacity", in( "opacity" ) );

        if ( const auto normal{ in( "normal" ) }; normal.IsLinked() ) {
            Apply( principled, "Normal", normal );
        }

        auto &description{ properties.mDescription };

        // One shading model: transmission, then subsurface, then coat.
        if ( const auto transmission{ value( "transmission" ).x }; transmission > 0.0f ) {
            description.mShadingModel = material::ShadingModel::eDielectric;
            description.mDielectric.mTransmission = transmission;
            description.mDielectric.mIndexOfRefraction = Constant( shader, "specular_IOR", mRoot ).value_or( core::float4{ 1.5f } ).x;
            description.mDielectric.mAttenuationColor = core::float3{ Constant( shader, "transmission_color", mRoot ).value_or( core::float4{ 1.0f } ) };
        }
        else if ( const auto subsurface{ value( "subsurface" ).x }; subsurface > 0.0f ) {
            description.mShadingModel = material::ShadingModel::eSubsurfaceScattering;
            properties.mSubsurface = material::SubsurfaceSettings{};
            properties.mSubsurface->mStrength = subsurface;
            properties.mSubsurface->mColor = core::float3{ Constant( shader, "subsurface_color", mRoot ).value_or( core::float4{ 1.0f } ) };
        }
        else if ( const auto coat{ value( "coat" ).x }; coat > 0.0f ) {
            description.mShadingModel = material::ShadingModel::eClearCoat;
            description.mSurfaceShading.mCoatWeight = coat;
            description.mSurfaceShading.mCoatRoughness = Constant( shader, "coat_roughness", mRoot ).value_or( core::float4{ 0.1f } ).x;
        }

        if ( const auto sheen{ value( "sheen" ).x }; sheen > 0.0f ) {
            description.mSheen.mColorFactor = core::float3{ Constant( shader, "sheen_color", mRoot ).value_or( core::float4{ 1.0f } ) } * sheen;
            description.mSheen.mRoughnessFactor = Constant( shader, "sheen_roughness", mRoot ).value_or( core::float4{ 0.3f } ).x;
        }

        if ( const auto thickness{ value( "thin_film_thickness" ).x }; thickness > 0.0f ) {
            description.mIridescence.mFactor = 1.0f;
            description.mIridescence.mIOR = Constant( shader, "thin_film_IOR", mRoot ).value_or( core::float4{ 1.5f } ).x;
            description.mIridescence.mThicknessMinimum = thickness;
            description.mIridescence.mThicknessMaximum = thickness;
        }

        description.mSpecular.mEnabled = true;
        description.mSpecular.mFactor = Constant( shader, "specular", mRoot ).value_or( core::float4{ 1.0f } ).x;
        description.mSpecular.mColorFactor = core::float3{ Constant( shader, "specular_color", mRoot ).value_or( core::float4{ 1.0f } ) };
    }

    auto MaterialXTranslator::MapOpenPbr( const mx::NodePtr &shader, NodeID principled, SurfaceProperties &properties ) -> void {
        const auto in{ [&]( const std::string &name ) {
            return Input( shader, name, mRoot );
        } };
        const auto value{ [&]( const std::string &name ) {
            return Constant( shader, name, mRoot ).value_or( core::float4{ 0.0f } );
        } };

        Apply( principled, "Base Color", Multiply( in( "base_color" ), in( "base_weight" ) ) );
        Apply( principled, "Metallic", in( "base_metalness" ) );
        Apply( principled, "Roughness", in( "specular_roughness" ) );
        Apply( principled, "Emission", in( "emission_color" ) );
        Apply( principled, "Emission Strength", Multiply( in( "emission_luminance" ), Operand{ .mValue = Value::Float( 1.0f / kOpenPbrNitsPerStrength ) } ) );
        Apply( principled, "Opacity", in( "geometry_opacity" ) );

        if ( const auto normal{ in( "geometry_normal" ) }; normal.IsLinked() ) {
            Apply( principled, "Normal", normal );
        }

        auto &description{ properties.mDescription };

        if ( const auto transmission{ value( "transmission_weight" ).x }; transmission > 0.0f ) {
            description.mShadingModel = material::ShadingModel::eDielectric;
            description.mDielectric.mTransmission = transmission;
            description.mDielectric.mIndexOfRefraction = Constant( shader, "specular_ior", mRoot ).value_or( core::float4{ 1.5f } ).x;
            description.mDielectric.mAttenuationColor = core::float3{ Constant( shader, "transmission_color", mRoot ).value_or( core::float4{ 1.0f } ) };
        }
        else if ( const auto subsurface{ value( "subsurface_weight" ).x }; subsurface > 0.0f ) {
            description.mShadingModel = material::ShadingModel::eSubsurfaceScattering;
            properties.mSubsurface = material::SubsurfaceSettings{};
            properties.mSubsurface->mStrength = subsurface;
            properties.mSubsurface->mColor = core::float3{ Constant( shader, "subsurface_color", mRoot ).value_or( core::float4{ 1.0f } ) };
        }
        else if ( const auto coat{ value( "coat_weight" ).x }; coat > 0.0f ) {
            description.mShadingModel = material::ShadingModel::eClearCoat;
            description.mSurfaceShading.mCoatWeight = coat;
            description.mSurfaceShading.mCoatRoughness = Constant( shader, "coat_roughness", mRoot ).value_or( core::float4{ 0.0f } ).x;
        }

        // Fuzz is OpenPBR's sheen.
        if ( const auto fuzz{ value( "fuzz_weight" ).x }; fuzz > 0.0f ) {
            description.mSheen.mColorFactor = core::float3{ Constant( shader, "fuzz_color", mRoot ).value_or( core::float4{ 1.0f } ) } * fuzz;
            description.mSheen.mRoughnessFactor = Constant( shader, "fuzz_roughness", mRoot ).value_or( core::float4{ 0.5f } ).x;
        }

        if ( const auto film{ value( "thin_film_weight" ).x }; film > 0.0f ) {
            const auto thickness{ Constant( shader, "thin_film_thickness", mRoot ).value_or( core::float4{ 0.5f } ).x * kNanometresPerMicrometre };

            description.mIridescence.mFactor = film;
            description.mIridescence.mIOR = Constant( shader, "thin_film_ior", mRoot ).value_or( core::float4{ 1.4f } ).x;
            description.mIridescence.mThicknessMinimum = thickness;
            description.mIridescence.mThicknessMaximum = thickness;
        }

        description.mSpecular.mEnabled = true;
        description.mSpecular.mFactor = Constant( shader, "specular_weight", mRoot ).value_or( core::float4{ 1.0f } ).x;
        description.mSpecular.mColorFactor = core::float3{ Constant( shader, "specular_color", mRoot ).value_or( core::float4{ 1.0f } ) };
    }

    auto MaterialXTranslator::MapGltf( const mx::NodePtr &shader, NodeID principled, SurfaceProperties &properties ) -> void {
        const auto in{ [&]( const std::string &name ) {
            return Input( shader, name, mRoot );
        } };
        const auto value{ [&]( const std::string &name ) {
            return Constant( shader, name, mRoot ).value_or( core::float4{ 0.0f } );
        } };

        Apply( principled, "Base Color", in( "base_color" ) );
        Apply( principled, "Metallic", in( "metallic" ) );
        Apply( principled, "Roughness", in( "roughness" ) );
        Apply( principled, "Emission", in( "emissive" ) );
        Apply( principled, "Emission Strength", in( "emissive_strength" ) );
        Apply( principled, "Opacity", in( "alpha" ) );

        if ( const auto normal{ in( "normal" ) }; normal.IsLinked() ) {
            Apply( principled, "Normal", normal );
        }

        auto &description{ properties.mDescription };
        const auto mode{ static_cast<core::i32>( value( "alpha_mode" ).x ) };

        if ( mode == kGltfAlphaMask ) {
            description.mAlphaMask = material::AlphaMode::eMask;
            description.AlphaMaskCutoff = Constant( shader, "alpha_cutoff", mRoot ).value_or( core::float4{ 0.5f } ).x;
        }
        else if ( mode == kGltfAlphaBlend ) {
            description.mAlphaMask = material::AlphaMode::eBlend;
        }

        if ( const auto transmission{ value( "transmission" ).x }; transmission > 0.0f ) {
            description.mShadingModel = material::ShadingModel::eDielectric;
            description.mDielectric.mTransmission = transmission;
            description.mDielectric.mIndexOfRefraction = Constant( shader, "ior", mRoot ).value_or( core::float4{ 1.5f } ).x;
            description.mDielectric.mAttenuationColor = core::float3{ Constant( shader, "attenuation_color", mRoot ).value_or( core::float4{ 1.0f } ) };
        }
        else if ( const auto coat{ value( "clearcoat" ).x }; coat > 0.0f ) {
            description.mShadingModel = material::ShadingModel::eClearCoat;
            description.mSurfaceShading.mCoatWeight = coat;
            description.mSurfaceShading.mCoatRoughness = Constant( shader, "clearcoat_roughness", mRoot ).value_or( core::float4{ 0.0f } ).x;
        }

        description.mSheen.mColorFactor = core::float3{ value( "sheen_color" ) };
        description.mSheen.mRoughnessFactor = value( "sheen_roughness" ).x;

        if ( const auto iridescence{ value( "iridescence" ).x }; iridescence > 0.0f ) {
            const auto thickness{ Constant( shader, "iridescence_thickness", mRoot ).value_or( core::float4{ 400.0f } ).x };

            description.mIridescence.mFactor = iridescence;
            description.mIridescence.mIOR = Constant( shader, "iridescence_ior", mRoot ).value_or( core::float4{ 1.3f } ).x;
            description.mIridescence.mThicknessMinimum = thickness;
            description.mIridescence.mThicknessMaximum = thickness;
        }

        description.mSpecular.mEnabled = true;
        description.mSpecular.mFactor = Constant( shader, "specular", mRoot ).value_or( core::float4{ 1.0f } ).x;
        description.mSpecular.mColorFactor = core::float3{ Constant( shader, "specular_color", mRoot ).value_or( core::float4{ 1.0f } ) };
    }

    auto MaterialXTranslator::MapUsdPreview( const mx::NodePtr &shader, NodeID principled, SurfaceProperties &properties ) -> void {
        const auto in{ [&]( const std::string &name ) {
            return Input( shader, name, mRoot );
        } };
        const auto value{ [&]( const std::string &name ) {
            return Constant( shader, name, mRoot ).value_or( core::float4{ 0.0f } );
        } };

        Apply( principled, "Base Color", in( "diffuseColor" ) );
        Apply( principled, "Metallic", in( "metallic" ) );
        Apply( principled, "Roughness", in( "roughness" ) );
        Apply( principled, "Emission", in( "emissiveColor" ) );
        Apply( principled, "Opacity", in( "opacity" ) );

        // A tangent-space normal in [-1, 1]; the Normal Map node takes it encoded in [0, 1].
        if ( const auto normal{ in( "normal" ) }; normal.IsLinked() ) {
            const auto half{ Operand{ .mValue = Value::Float( 0.5f ) } };
            const auto encoded{ Op( "Math.Add", { { "A", Multiply( normal, half ) }, { "B", half } }, "Result" ) };
            Apply( principled, "Normal", Op( "Vector.NormalMap", { { "Color", encoded } }, "Normal" ) );
        }

        auto &description{ properties.mDescription };

        if ( const auto threshold{ value( "opacityThreshold" ).x }; threshold > 0.0f ) {
            description.mAlphaMask = material::AlphaMode::eMask;
            description.AlphaMaskCutoff = threshold;
        }

        if ( const auto coat{ value( "clearcoat" ).x }; coat > 0.0f ) {
            description.mShadingModel = material::ShadingModel::eClearCoat;
            description.mSurfaceShading.mCoatWeight = coat;
            description.mSurfaceShading.mCoatRoughness = Constant( shader, "clearcoatRoughness", mRoot ).value_or( core::float4{ 0.01f } ).x;
        }

        if ( value( "useSpecularWorkflow" ).x != 0.0f ) {
            Report( shader, "the specular workflow is read as metallic-roughness" );
        }
    }

    auto MaterialXTranslator::MapSurface( const mx::NodePtr &shader, SurfaceProperties &properties ) -> void {
        const auto principled{ Add( "Shader.Principled" ) };
        const auto *output{ mDocument.FindOutputNode() };
        mDocument.Connect( principled, "BSDF", output->mID, "Surface" );

        const auto &category{ shader->getCategory() };

        if ( category == "standard_surface" ) {
            MapStandardSurface( shader, principled, properties );
        }
        else if ( category == "open_pbr_surface" ) {
            MapOpenPbr( shader, principled, properties );
        }
        else if ( category == "gltf_pbr" ) {
            MapGltf( shader, principled, properties );
        }
        else if ( category == "UsdPreviewSurface" ) {
            MapUsdPreview( shader, principled, properties );
        }
        else {
            Report( shader, string::Format( "surface shader '{}' is not supported; the material keeps Principled defaults", category.c_str() ) );
        }

        // Anything below full opacity needs blending.
        if ( const auto *link{ mDocument.FindLinkTo( principled, "Opacity" ) } ) {
            ( void )link;

            if ( properties.mDescription.mAlphaMask == material::AlphaMode::eOpaque ) {
                properties.mDescription.mAlphaMask = material::AlphaMode::eBlend;
            }
        }
        else {
            const auto *node{ mDocument.FindNode( principled ) };

            for ( const auto &pin: mDocument.GetInputs( *node ) ) {
                if ( pin.mName == "Opacity" && mDocument.GetInputValue( *node, pin ).AsFloat4().x < 1.0f &&
                     properties.mDescription.mAlphaMask == material::AlphaMode::eOpaque ) {
                    properties.mDescription.mAlphaMask = material::AlphaMode::eBlend;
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

        for ( const auto &[name, shader]: surfaces ) {
            auto graph{ MaterialDocument::CreateDefault( MaterialDomain::eSurface ) };
            SurfaceProperties properties{};
            properties.mDescription.mName = name.c_str();

            MaterialXTranslator translator{ graph, directory, result.mMessages };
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

            if ( properties.mSubsurface ) {
                material.SetSubsurface( *properties.mSubsurface );
            }

            const auto target{ directory / ( source.stem().string() + "_" + ToFileName( name ) + ".mktmtl" ) };
            material.Serialize( filesystem::Path{ target } );
            result.mMaterials.emplace_back( target );
        }

        return result;
    }

}// namespace mikoto::editor
