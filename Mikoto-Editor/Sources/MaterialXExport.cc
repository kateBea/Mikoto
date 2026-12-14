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

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <MaterialXCore/Document.h>
#include <MaterialXCore/Util.h>
#include <MaterialXFormat/Util.h>
#include <MaterialXFormat/XmlIo.h>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <Core/Exception.hh>
#include <Core/String.hh>

#include <Material/Graph/MaterialDocument.hh>
#include <Material/Graph/MaterialGraphState.hh>
#include <Material/Graph/MaterialNodeLibrary.hh>
#include <Material/SurfaceMaterial.hh>

#include <Application/MaterialXExport.hh>
#include <Application/MaterialXImport.hh>

namespace mx = MaterialX;

namespace mikoto::editor {

    using namespace material::graph;

    // Where the editor deploys MaterialX's data library, relative to the working directory.
    static constexpr core::cstr kLibraryRoot{ "Resources/MaterialX" };
    static constexpr core::cstr kLibraryFolder{ "libraries" };

    static constexpr core::cstr kValidationReport{ "materialx-validation.txt" };
    static constexpr core::cstr kValidationFolder{ "materialx-validation" };

    // Mikoto's Select takes True for a condition of 1 ( a Step result ), False for 0.
    static constexpr core::f32 kSelectThreshold{ 0.5f };

    // Mikoto's Principled base colour is the full albedo: Standard Surface's base weight is 1.
    static constexpr core::f32 kBaseWeight{ 1.0f };

    // Mikoto's colours carry alpha; the texture's alpha is its fourth channel.
    static constexpr core::i32 kAlphaChannel{ 3 };

    // Mikoto narrows a vector to a scalar by keeping its first component.
    static constexpr core::i32 kFirstChannel{ 0 };

    static auto LoadLibrary() -> mx::DocumentPtr {
        if ( !std::filesystem::exists( std::filesystem::path{ kLibraryRoot } / kLibraryFolder ) ) {
            MKT_THROW_RUNTIME_ERROR( "The MaterialX data library is missing ( Resources/MaterialX/libraries ); rebuild the editor to deploy it." );
        }

        const auto library{ mx::createDocument() };
        mx::loadLibraries( mx::FilePathVec{ kLibraryFolder }, mx::FileSearchPath{ kLibraryRoot }, library );
        return library;
    }

    // =================================================
    // Types
    // =================================================

    static auto GetWidth( const std::string &type ) -> core::u32 {
        if ( type == "float" ) {
            return 1;
        }

        if ( type == "vector2" ) {
            return 2;
        }

        if ( type == "vector3" || type == "color3" ) {
            return 3;
        }

        if ( type == "vector4" || type == "color4" ) {
            return 4;
        }

        return 0;
    }

    static auto IsColor( const std::string &type ) -> bool {
        return type == "color3" || type == "color4";
    }

    // MaterialX names a 3- or 4-wide value a colour or a vector; scalars and pairs are neither.
    static auto MakeType( const core::u32 width, const bool color ) -> std::string {
        switch ( width ) {
            case 2:
                return "vector2";
            case 3:
                return color ? "color3" : "vector3";
            case 4:
                return color ? "color4" : "vector4";
            default:
                return "float";
        }
    }

    static auto ToMaterialXType( const ValueType type ) -> std::string {
        switch ( type ) {
            case ValueType::eBool:
            case ValueType::eInt:
            case ValueType::eFloat:
                return "float";
            case ValueType::eFloat2:
                return "vector2";
            case ValueType::eFloat3:
                return "vector3";
            case ValueType::eFloat4:
                return "vector4";
            case ValueType::eColor:
                return "color4";
            case ValueType::eTexture2D:
                return "filename";
            default:
                return {};
        }
    }

    // A value, a node output or a node-graph input, as MaterialX sees it.
    struct Source {
        mx::NodePtr mNode{};
        std::string mOutput{};   // the node's output, empty for its single "out"
        std::string mInterface{};// or a node-graph input
        Value mValue{};          // or a constant
        std::string mType{};     // empty: nothing to write, MaterialX's default applies

        MKT_NODISCARD auto IsConstant() const -> bool { return !mNode && mInterface.empty(); }
    };

    // A material function, written once per exported document as a MaterialX node definition
    // ( its interface ) and the node graph implementing it ( its body ).
    struct ExportedFunction {
        std::string mCategory{};                                   // the node name its calls use
        std::vector<std::pair<std::string, std::string>> mInputs{};// name, MaterialX type
        std::vector<std::pair<std::string, std::string>> mOutputs{};
        bool mWritten{};                                           // false while its body is exported
    };

    // What every exporter of one document shares.
    struct ExportContext {
        mx::DocumentPtr mLibrary{};                                      // its node names are taken
        std::unordered_map<std::string, ExportedFunction> mFunctions{};// by function path
    };

    // A function named like a data-library node ( "add", "mix" ) gets this prefix.
    static constexpr core::cstr kFunctionPrefix{ "mikoto_" };

    // =================================================
    // Graph export
    // =================================================

    class MaterialXExporter {
    public:
        MaterialXExporter( const MaterialDocument &document, mx::NodeGraphPtr graph, std::filesystem::path directory, eastl::vector<eastl::string> &messages,
            ExportContext &context, const MaterialInterface *function = nullptr )
            : mDocument{ document }, mGraph{ eastl::move( graph ) }, mDirectory{ eastl::move( directory ) }, mMessages{ messages },
              mContext{ context }, mFunction{ function } {
        }

        /** The value reaching @p pin of @p node: its linked source, or the pin's own value. */
        auto Read( const GraphNode &node, eastl::string_view pin ) -> Source;

        /** Adds input @p name of @p type to @p target, fed by @p source. */
        auto Bind( const mx::NodePtr &target, const std::string &name, const std::string &type, const Source &source ) -> void;

        /** @p source as @p type, through a convert node when it is not a constant. */
        auto Convert( const Source &source, const std::string &type ) -> Source;

        /** A node source for @p source, so a node-graph output can connect to it. */
        auto AsNode( const Source &source ) -> Source;

    private:
        auto Export( const GraphNode &node, eastl::string_view pin ) -> Source;
        auto ExportNode( const GraphNode &node, eastl::string_view pin ) -> Source;
        auto ExportTable( const GraphNode &node ) -> eastl::optional<Source>;
        auto ExportTexture( const GraphNode &node, eastl::string_view pin ) -> Source;
        auto ExportParameter( const GraphNode &node ) -> Source;
        auto ExportCall( const GraphNode &node, eastl::string_view pin ) -> Source;
        auto ExportFunction( const GraphNode &call ) -> const ExportedFunction *;
        auto Add( const std::string &category, const std::string &type ) -> mx::NodePtr;
        auto Report( const GraphNode &node, eastl::string_view what ) -> void;

        static auto SetValue( const mx::InputPtr &input, const Value &value, const std::string &type ) -> void;
        auto GetFileName( const Value &value ) const -> std::string;

        const MaterialDocument &mDocument;
        mx::NodeGraphPtr mGraph{};
        std::filesystem::path mDirectory{};
        eastl::vector<eastl::string> &mMessages;
        ExportContext &mContext;
        const MaterialInterface *mFunction{};// set while exporting a function's body
        std::unordered_map<std::string, Source> mExported{};
    };

    auto MaterialXExporter::Report( const GraphNode &node, eastl::string_view what ) -> void {
        mMessages.push_back( string::Format( "{} ( node {} ): {}", node.mType.c_str(), node.mID, what ) );
    }

    auto MaterialXExporter::Add( const std::string &category, const std::string &type ) -> mx::NodePtr {
        return mGraph->addNode( category, mGraph->createValidChildName( category ), type );
    }

    auto MaterialXExporter::GetFileName( const Value &value ) const -> std::string {
        auto path{ value.mTexture.GetPathTyped<std::filesystem::path>() };

        // Relative to the document, as MaterialX resolves file names.
        if ( path.is_absolute() ) {
            path = path.lexically_relative( mDirectory );
        }

        return path.generic_string();
    }

    auto MaterialXExporter::SetValue( const mx::InputPtr &input, const Value &value, const std::string &type ) -> void {
        const auto width{ GetWidth( type ) };
        const auto converted{ CanConvert( value.mType, GetVectorType( width ) ) ? value.Convert( GetVectorType( width ) ) : value };
        const auto v{ converted.AsFloat4() };

        if ( type == "float" ) {
            input->setValue( v.x );
        }
        else if ( type == "vector2" ) {
            input->setValue( mx::Vector2{ v.x, v.y } );
        }
        else if ( type == "vector3" ) {
            input->setValue( mx::Vector3{ v.x, v.y, v.z } );
        }
        else if ( type == "vector4" ) {
            input->setValue( mx::Vector4{ v.x, v.y, v.z, v.w } );
        }
        else if ( type == "color3" ) {
            input->setValue( mx::Color3{ v.x, v.y, v.z } );
        }
        else if ( type == "color4" ) {
            input->setValue( mx::Color4{ v.x, v.y, v.z, v.w } );
        }
    }

    auto MaterialXExporter::Read( const GraphNode &node, eastl::string_view pin ) -> Source {
        if ( const auto *link{ mDocument.FindLinkTo( node.mID, pin ) } ) {
            if ( const auto *from{ mDocument.FindNode( link->mFromNode ) } ) {
                return Export( *from, link->mFromPin );
            }
        }

        const bool overridden{ eastl::any_of( node.mDefaults.begin(), node.mDefaults.end(), [pin]( const auto &entry ) {
            return entry.first == pin;
        } ) };

        for ( const auto &input: mDocument.GetInputs( node ) ) {
            if ( input.mName != pin ) {
                continue;
            }

            // A built-in default ( UVs, the shading normal ) is MaterialX's default too.
            if ( input.mDefaultInput && !overridden ) {
                return {};
            }

            const auto value{ mDocument.GetInputValue( node, input ) };

            if ( value.mType == ValueType::eTexture2D ) {
                return { .mValue = value, .mType = value.mTexture.IsEmpty() ? std::string{} : std::string{ "filename" } };
            }

            return { .mValue = value, .mType = ToMaterialXType( value.mType ) };
        }

        return {};
    }

    auto MaterialXExporter::Convert( const Source &source, const std::string &type ) -> Source {
        if ( source.mType == type || source.mType.empty() || type == "filename" ) {
            return source;
        }

        if ( source.IsConstant() ) {
            auto converted{ source };
            converted.mType = type;
            return converted;
        }

        // MaterialX's convert never narrows to a scalar ( there is no convert_color4_float ):
        // extract the first component, as Mikoto's own link conversion does.
        if ( GetWidth( type ) == 1 && GetWidth( source.mType ) > 1 ) {
            const auto extract{ Add( "extract", type ) };
            Bind( extract, "in", source.mType, source );
            extract->addInput( "index", "integer" )->setValue( kFirstChannel );
            return { .mNode = extract, .mType = type };
        }

        const auto convert{ Add( "convert", type ) };
        Bind( convert, "in", source.mType, source );
        return { .mNode = convert, .mType = type };
    }

    auto MaterialXExporter::AsNode( const Source &source ) -> Source {
        if ( source.mNode || source.mType.empty() ) {
            return source;
        }

        // A pass-through, so a node-graph output can read a constant or a graph input.
        const auto dot{ Add( "dot", source.mType ) };
        Bind( dot, "in", source.mType, source );
        return { .mNode = dot, .mType = source.mType };
    }

    auto MaterialXExporter::Bind( const mx::NodePtr &target, const std::string &name, const std::string &type, const Source &source ) -> void {
        if ( source.mType.empty() ) {
            return;
        }

        const auto converted{ Convert( source, type ) };
        const auto input{ target->addInput( name, type ) };

        if ( converted.mNode ) {
            input->setConnectedNode( converted.mNode );

            if ( !converted.mOutput.empty() ) {
                input->setOutputString( converted.mOutput );
            }
        }
        else if ( !converted.mInterface.empty() ) {
            input->setInterfaceName( converted.mInterface );
        }
        else if ( type == "filename" ) {
            input->setValueString( GetFileName( converted.mValue ) );
        }
        else {
            SetValue( input, converted.mValue, type );
        }
    }

    auto MaterialXExporter::Export( const GraphNode &node, eastl::string_view pin ) -> Source {
        const auto key{ std::to_string( node.mID ) + ":" + std::string{ pin.data(), pin.size() } };

        if ( const auto found{ mExported.find( key ) }; found != mExported.end() ) {
            return found->second;
        }

        auto source{ ExportNode( node, pin ) };
        mExported.emplace( key, source );
        return source;
    }

    // Mikoto nodes with one MaterialX counterpart. Pins typed nullptr take the node's common type:
    // the widest of them, a colour when a colour feeds them ( and the node accepts colours ).
    enum class ResultKind : core::u8 {
        eCommon,      // the common type
        eCommonVector,// the common type as a vector
        eFloat,       // a scalar of vector inputs
        eFixed,       // mFixed
    };

    struct PinMapping {
        core::cstr mMikoto{};
        core::cstr mMaterialX{};
        core::cstr mType{};
    };

    struct NodeMapping {
        core::cstr mType{};
        core::cstr mCategory{};
        eastl::array<PinMapping, 5> mPins{};
        ResultKind mResult{ ResultKind::eCommon };
        core::cstr mFixed{};
    };

    static constexpr eastl::array kNodeMappings{
        NodeMapping{ "Math.Add", "add", { { { "A", "in1" }, { "B", "in2" } } } },
        NodeMapping{ "Math.Subtract", "subtract", { { { "A", "in1" }, { "B", "in2" } } } },
        NodeMapping{ "Math.Multiply", "multiply", { { { "A", "in1" }, { "B", "in2" } } } },
        NodeMapping{ "Math.Divide", "divide", { { { "A", "in1" }, { "B", "in2" } } } },
        NodeMapping{ "Math.Power", "power", { { { "A", "in1" }, { "B", "in2" } } } },
        NodeMapping{ "Math.Minimum", "min", { { { "A", "in1" }, { "B", "in2" } } } },
        NodeMapping{ "Math.Maximum", "max", { { { "A", "in1" }, { "B", "in2" } } } },
        NodeMapping{ "Math.Absolute", "absval", { { { "Value", "in" } } } },
        NodeMapping{ "Math.Floor", "floor", { { { "Value", "in" } } } },
        NodeMapping{ "Math.Sine", "sin", { { { "Value", "in" } } } },
        NodeMapping{ "Math.Cosine", "cos", { { { "Value", "in" } } } },
        NodeMapping{ "Math.Clamp", "clamp", { { { "Value", "in" }, { "Minimum", "low" }, { "Maximum", "high" } } } },
        NodeMapping{ "Math.Lerp", "mix", { { { "A", "bg" }, { "B", "fg" }, { "Alpha", "mix", "float" } } } },
        NodeMapping{ "Math.SmoothStep", "smoothstep", { { { "Value", "in" }, { "Edge 0", "low" }, { "Edge 1", "high" } } } },
        NodeMapping{ "Math.Remap", "remap", { { { "Value", "in" }, { "From Min", "inlow" }, { "From Max", "inhigh" }, { "To Min", "outlow" }, { "To Max", "outhigh" } } } },
        NodeMapping{ "Vector.Dot", "dotproduct", { { { "A", "in1" }, { "B", "in2" } } }, ResultKind::eFloat },
        NodeMapping{ "Vector.Cross", "crossproduct", { { { "A", "in1", "vector3" }, { "B", "in2", "vector3" } } }, ResultKind::eFixed, "vector3" },
        NodeMapping{ "Vector.Normalize", "normalize", { { { "Vector", "in" } } }, ResultKind::eCommonVector },
        NodeMapping{ "Vector.Length", "magnitude", { { { "Vector", "in" } } }, ResultKind::eFloat },
        NodeMapping{ "Vector.NormalMap", "normalmap", { { { "Color", "in", "vector3" }, { "Strength", "scale", "float" } } }, ResultKind::eFixed, "vector3" },
    };

    auto MaterialXExporter::ExportTable( const GraphNode &node ) -> eastl::optional<Source> {
        const auto *mapping{ eastl::find_if( kNodeMappings.begin(), kNodeMappings.end(), [&node]( const NodeMapping &entry ) {
            return node.mType == entry.mType;
        } ) };

        if ( mapping == kNodeMappings.end() ) {
            return eastl::nullopt;
        }

        // Sources first: they decide the common type.
        eastl::array<Source, 5> sources{};
        core::u32 width{ 1 };
        bool color{};

        for ( core::usize index{}; index < mapping->mPins.size() && mapping->mPins[index].mMikoto; ++index ) {
            sources[index] = Read( node, mapping->mPins[index].mMikoto );

            if ( !mapping->mPins[index].mType ) {
                width = eastl::max( width, GetWidth( sources[index].mType ) );
                color |= IsColor( sources[index].mType );
            }
        }

        const bool vectorOnly{ mapping->mResult != ResultKind::eCommon };
        const auto common{ MakeType( vectorOnly ? eastl::max( width, 2u ) : width, color && !vectorOnly ) };

        std::string result{ common };

        if ( mapping->mResult == ResultKind::eFloat ) {
            result = "float";
        }
        else if ( mapping->mResult == ResultKind::eFixed ) {
            result = mapping->mFixed;
        }

        const auto created{ Add( mapping->mCategory, result ) };

        for ( core::usize index{}; index < mapping->mPins.size() && mapping->mPins[index].mMikoto; ++index ) {
            const auto &pin{ mapping->mPins[index] };
            Bind( created, pin.mMaterialX, pin.mType ? std::string{ pin.mType } : common, sources[index] );
        }

        return Source{ .mNode = created, .mType = result };
    }

    auto MaterialXExporter::ExportTexture( const GraphNode &node, eastl::string_view pin ) -> Source {
        // One image node per sample; its RGB and alpha are views of the RGBA result.
        const auto key{ std::to_string( node.mID ) + ":image" };
        auto found{ mExported.find( key ) };

        if ( found == mExported.end() ) {
            const auto image{ Add( "image", "color4" ) };
            Bind( image, "file", "filename", Read( node, "Texture" ) );
            Bind( image, "texcoord", "vector2", Read( node, "UV" ) );

            // Mikoto decodes colour textures from sRGB unless the sample reads linear data.
            if ( const auto file{ image->getInput( "file" ) } ) {
                file->setColorSpace( ( node.mSettings.mOption & kSampleLinearBit ) != 0 ? "lin_rec709" : "srgb_texture" );
            }
            found = mExported.emplace( key, Source{ .mNode = image, .mType = "color4" } ).first;
        }

        const auto &image{ found->second };

        if ( pin == "RGB" ) {
            return Convert( image, "color3" );
        }

        if ( pin == "Alpha" ) {
            const auto extract{ Add( "extract", "float" ) };
            Bind( extract, "in", "color4", image );
            extract->addInput( "index", "integer" )->setValue( kAlphaChannel );
            return { .mNode = extract, .mType = "float" };
        }

        return image;
    }

    auto MaterialXExporter::ExportCall( const GraphNode &node, eastl::string_view pin ) -> Source {
        const auto *function{ ExportFunction( node ) };

        if ( !function ) {
            return {};
        }

        const auto output{ std::find_if( function->mOutputs.begin(), function->mOutputs.end(), [pin]( const auto &entry ) {
            return entry.first == std::string_view{ pin.data(), pin.size() };
        } ) };

        if ( output == function->mOutputs.end() ) {
            Report( node, "reads an output the function does not have" );
            return {};
        }

        const bool single{ function->mOutputs.size() == 1 };

        // One node per call, whichever of its outputs are read.
        const auto key{ std::to_string( node.mID ) + ":call" };
        auto found{ mExported.find( key ) };

        if ( found == mExported.end() ) {
            const auto call{ Add( function->mCategory, single ? function->mOutputs.front().second : mx::MULTI_OUTPUT_TYPE_STRING ) };

            // Unlinked inputs left out take the definition's defaults.
            for ( const auto &[name, type]: function->mInputs ) {
                Bind( call, name, type, Read( node, name.c_str() ) );
            }

            found = mExported.emplace( key, Source{ .mNode = call } ).first;
        }

        return { .mNode = found->second.mNode, .mOutput = single ? std::string{} : output->first, .mType = output->second };
    }

    auto MaterialXExporter::ExportFunction( const GraphNode &call ) -> const ExportedFunction * {
        const std::string path{ call.mSettings.mName.c_str() };

        if ( const auto found{ mContext.mFunctions.find( path ) }; found != mContext.mFunctions.end() ) {
            if ( !found->second.mWritten ) {
                Report( call, "the material function calls itself; MaterialX node graphs cannot recurse" );
                return nullptr;
            }

            return &found->second;
        }

        const auto *function{ MaterialGraphState::ResolveFunction( call.mSettings.mName ) };

        if ( !function || !function->IsFunction() ) {
            Report( call, "the material function cannot be loaded" );
            return nullptr;
        }

        // Every pin needs a MaterialX type before anything is written; outputs cannot be files.
        const auto &signature{ function->GetInterface() };
        ExportedFunction exported{};

        for ( const auto &pin: signature.mInputs ) {
            exported.mInputs.emplace_back( pin.mName.c_str(), ToMaterialXType( pin.mType ) );
        }

        for ( const auto &pin: signature.mOutputs ) {
            exported.mOutputs.emplace_back( pin.mName.c_str(), ToMaterialXType( pin.mType ) );
        }

        const auto typed{ [&]( const auto &pins, bool output ) {
            return std::all_of( pins.begin(), pins.end(), [output]( const auto &entry ) {
                return !entry.second.empty() && !( output && entry.second == "filename" );
            } );
        } };

        if ( exported.mOutputs.empty() || !typed( exported.mInputs, false ) || !typed( exported.mOutputs, true ) ) {
            Report( call, "the material function has a pin MaterialX cannot type" );
            return nullptr;
        }

        // The function's file name, unless the data library already uses it.
        exported.mCategory = mx::createValidName( std::filesystem::u8path( path ).stem().string() );

        if ( !mContext.mLibrary->getMatchingNodeDefs( exported.mCategory ).empty() ) {
            exported.mCategory = kFunctionPrefix + exported.mCategory;
        }

        // The interface: a node definition with the function's defaults.
        const auto document{ mGraph->getDocument() };
        const auto definition{ document->addNodeDef( "ND_" + exported.mCategory, mx::EMPTY_STRING, exported.mCategory ) };

        for ( core::usize index{}; index < signature.mInputs.size(); ++index ) {
            const auto &[name, type]{ exported.mInputs[index] };
            const auto &fallback{ signature.mInputs[index].mDefault };
            const auto input{ definition->addInput( name, type ) };

            if ( type == "filename" ) {
                input->setValueString( GetFileName( fallback ) );
            }
            else if ( fallback.mType != ValueType::eNone ) {
                SetValue( input, fallback, type );
            }
        }

        for ( const auto &[name, type]: exported.mOutputs ) {
            definition->addOutput( name, type );
        }

        // Registered before the body, so a call back into it is caught instead of recursing.
        auto &entry{ mContext.mFunctions.emplace( path, eastl::move( exported ) ).first->second };

        // The body: the function's graph, its group inputs reading the definition's inputs.
        const auto implementation{ document->addNodeGraph( "NG_" + entry.mCategory ) };
        implementation->setNodeDef( definition );

        MaterialXExporter body{ *function, implementation, mDirectory, mMessages, mContext, &signature };
        const auto *outputNode{ function->FindOutputNode() };

        for ( const auto &[name, type]: entry.mOutputs ) {
            auto source{ outputNode ? body.Read( *outputNode, name.c_str() ) : Source{} };

            // An output nothing drives is zero, as in Mikoto.
            if ( source.mType.empty() ) {
                source = { .mValue = Value::Float( 0.0f ), .mType = type };
            }

            source = body.AsNode( body.Convert( source, type ) );

            const auto result{ implementation->addOutput( name, type ) };
            result->setConnectedNode( source.mNode );

            if ( !source.mOutput.empty() ) {
                result->setOutputString( source.mOutput );
            }
        }

        entry.mWritten = true;
        return &entry;
    }

    auto MaterialXExporter::ExportParameter( const GraphNode &node ) -> Source {
        const auto &settings{ node.mSettings };
        const auto name{ mx::createValidName( settings.mName.empty() ? "parameter_" + std::to_string( node.mID ) : std::string{ settings.mName.c_str() } ) };
        const auto type{ settings.mValue.mType == ValueType::eTexture2D ? std::string{ "filename" } : ToMaterialXType( settings.mValue.mType ) };

        if ( type.empty() ) {
            Report( node, "this parameter type has no MaterialX input" );
            return {};
        }

        // A node definition's graph may only read the definition's own inputs.
        if ( mFunction ) {
            Report( node, "a parameter inside a material function exports as its value" );
            return { .mValue = settings.mValue, .mType = type };
        }

        // A material parameter is a node-graph input: MaterialX's interface for overrides.
        if ( !mGraph->getInput( name ) ) {
            const auto input{ mGraph->addInput( name, type ) };

            if ( type == "filename" ) {
                input->setValueString( GetFileName( settings.mValue ) );
            }
            else {
                SetValue( input, settings.mValue, type );
            }
        }

        return { .mInterface = name, .mType = type };
    }

    auto MaterialXExporter::ExportNode( const GraphNode &node, eastl::string_view pin ) -> Source {
        if ( auto mapped{ ExportTable( node ) } ) {
            return *mapped;
        }

        const auto &type{ node.mType };

        if ( eastl::string_view{ type } == kFunctionCallNode ) {
            return ExportCall( node, pin );
        }

        // Inside a function's body: the definition's input of the same name.
        if ( eastl::string_view{ type } == kGroupInputNode && mFunction ) {
            const auto input{ eastl::find_if( mFunction->mInputs.begin(), mFunction->mInputs.end(), [pin]( const InterfacePin &entry ) {
                return entry.mName == pin;
            } ) };

            if ( input != mFunction->mInputs.end() ) {
                return { .mInterface = std::string{ pin.data(), pin.size() }, .mType = ToMaterialXType( input->mType ) };
            }
        }

        if ( eastl::string_view{ type }.starts_with( "Constant." ) ) {
            return { .mValue = node.mSettings.mValue, .mType = ToMaterialXType( node.mSettings.mValue.mType ) };
        }

        if ( type == "Parameter.Scalar" || type == "Parameter.Vector" || type == "Parameter.Texture2D" ) {
            return ExportParameter( node );
        }

        if ( type == "Texture.Sample2D" ) {
            return ExportTexture( node, pin );
        }

        // Geometry, in world space: Mikoto's shading inputs are world-space.
        const auto geometry{ [&]( core::cstr category, core::cstr result ) {
            const auto created{ Add( category, result ) };
            created->addInput( "space", "string" )->setValueString( "world" );
            return Source{ .mNode = created, .mType = result };
        } };

        if ( type == "Input.WorldPosition" ) {
            return geometry( "position", "vector3" );
        }

        if ( type == "Input.WorldNormal" ) {
            return geometry( "normal", "vector3" );
        }

        if ( type == "Input.Tangent" ) {
            return geometry( "tangent", "vector3" );
        }

        if ( type == "Input.UV" ) {
            const auto created{ Add( "texcoord", "vector2" ) };

            if ( node.mSettings.mOption != 0 ) {
                created->addInput( "index", "integer" )->setValue( static_cast<core::i32>( node.mSettings.mOption ) );
            }

            return { .mNode = created, .mType = "vector2" };
        }

        if ( type == "Input.VertexColor" ) {
            return { .mNode = Add( "geomcolor", "color4" ), .mType = "color4" };
        }

        if ( type == "Input.Time" ) {
            return { .mNode = Add( "time", "float" ), .mType = "float" };
        }

        // Step( edge, value ) is 1 when value >= edge.
        if ( type == "Math.Step" ) {
            const auto created{ Add( "ifgreatereq", "float" ) };
            Bind( created, "value1", "float", Read( node, "Value" ) );
            Bind( created, "value2", "float", Read( node, "Edge" ) );
            created->addInput( "in1", "float" )->setValue( 1.0f );
            created->addInput( "in2", "float" )->setValue( 0.0f );
            return { .mNode = created, .mType = "float" };
        }

        if ( type == "Math.Select" ) {
            const auto whenTrue{ Read( node, "True" ) };
            const auto whenFalse{ Read( node, "False" ) };
            const auto width{ eastl::max( { 1u, GetWidth( whenTrue.mType ), GetWidth( whenFalse.mType ) } ) };
            const auto result{ MakeType( width, IsColor( whenTrue.mType ) || IsColor( whenFalse.mType ) ) };

            const auto created{ Add( "ifgreater", result ) };
            Bind( created, "value1", "float", Read( node, "Condition" ) );
            created->addInput( "value2", "float" )->setValue( kSelectThreshold );
            Bind( created, "in1", result, whenTrue );
            Bind( created, "in2", result, whenFalse );
            return { .mNode = created, .mType = result };
        }

        // Split: separateN of the vector, X to W.
        if ( type == "Vector.Split" ) {
            static constexpr eastl::array<eastl::pair<core::cstr, core::cstr>, kMaxComponents> kOutputs{ {
                { "X", "outx" }, { "Y", "outy" }, { "Z", "outz" }, { "W", "outw" },
            } };

            const auto key{ std::to_string( node.mID ) + ":separate" };
            auto found{ mExported.find( key ) };

            if ( found == mExported.end() ) {
                const auto vector{ Read( node, "Vector" ) };
                const auto width{ eastl::max( 2u, GetWidth( vector.mType ) ) };
                const auto created{ Add( "separate" + std::to_string( width ), "multioutput" ) };
                Bind( created, "in", MakeType( width, false ), vector );
                found = mExported.emplace( key, Source{ .mNode = created, .mType = "multioutput" } ).first;
            }

            for ( const auto &[name, output]: kOutputs ) {
                if ( pin == name ) {
                    return { .mNode = found->second.mNode, .mOutput = output, .mType = "float" };
                }
            }

            return {};
        }

        // Append( a, b ): combine a's components and b into one wider vector.
        if ( type == "Vector.Append" ) {
            const auto a{ Read( node, "A" ) };
            const auto b{ Read( node, "B" ) };
            const auto width{ eastl::max( 1u, GetWidth( a.mType ) ) };

            if ( width >= kMaxComponents || GetWidth( b.mType ) > 1 ) {
                Report( node, "only a scalar can be appended to a vector of up to three components" );
                return {};
            }

            const auto result{ MakeType( width + 1, false ) };
            const auto combine{ Add( "combine" + std::to_string( width + 1 ), result ) };

            if ( width == 1 ) {
                Bind( combine, "in1", "float", a );
            }
            else {
                static constexpr eastl::array<core::cstr, kMaxComponents> kComponents{ "outx", "outy", "outz", "outw" };

                const auto separate{ Add( "separate" + std::to_string( width ), "multioutput" ) };
                Bind( separate, "in", MakeType( width, false ), a );

                for ( core::u32 component{}; component < width; ++component ) {
                    Bind( combine, "in" + std::to_string( component + 1 ), "float", Source{ .mNode = separate, .mOutput = kComponents[component], .mType = "float" } );
                }
            }

            Bind( combine, "in" + std::to_string( width + 1 ), "float", b );
            return { .mNode = combine, .mType = result };
        }

        // MaterialX's noise library, which these nodes compute exactly.
        if ( type == "Procedural.PerlinNoise" || type == "Procedural.FractalNoise" || type == "Procedural.CellNoise" || type == "Procedural.WorleyNoise" ) {
            const auto option{ node.mSettings.mOption };
            const bool planar{ ( option & kNoisePlanarBit ) != 0 };
            const bool vector{ pin == "Vector" || pin == "Distances" };
            const std::string suffix{ planar ? "2d" : "3d" };

            if ( type == "Procedural.CellNoise" && vector ) {
                Report( node, "MaterialX's cell noise has no vector output" );
                return {};
            }

            const std::string category{ type == "Procedural.PerlinNoise" ? "noise" : type == "Procedural.FractalNoise" ? "fractal" :
                                        type == "Procedural.CellNoise"   ? "cellnoise" : "worleynoise" };
            const std::string result{ vector ? "vector3" : "float" };
            const auto created{ Add( category + suffix, result ) };

            // Mikoto's default position is the world position; MaterialX's is object space or UV0.
            auto position{ Read( node, "Position" ) };

            if ( position.mType.empty() ) {
                position = geometry( "position", "vector3" );
            }

            Bind( created, planar ? "texcoord" : "position", planar ? "vector2" : "vector3", position );

            if ( type == "Procedural.FractalNoise" ) {
                created->addInput( "octaves", "integer" )->setValue( static_cast<core::i32>( GetNoiseOctaves( option ) ) );
                Bind( created, "lacunarity", "float", Read( node, "Lacunarity" ) );
                Bind( created, "diminish", "float", Read( node, "Diminish" ) );
            }

            if ( type == "Procedural.WorleyNoise" ) {
                Bind( created, "jitter", "float", Read( node, "Jitter" ) );
                created->addInput( "style", "integer" )->setValue( ( option & kNoiseSolidCellsBit ) != 0 ? 1 : 0 );
            }

            return { .mNode = created, .mType = result };
        }

        // Mikoto's procedurals have their own patterns: MaterialX's nearest noise, scaled the same way.
        if ( type == "Procedural.Noise" || type == "Procedural.Voronoi" ) {
            const bool cellular{ type == "Procedural.Voronoi" };
            const auto scaled{ Add( "multiply", "vector3" ) };
            Bind( scaled, "in1", "vector3", Read( node, "Position" ) );
            Bind( scaled, "in2", "float", Read( node, "Scale" ) );

            if ( !scaled->getInput( "in1" ) ) {
                scaled->addInput( "in1", "vector3" )->setConnectedNode( geometry( "position", "vector3" ).mNode );
            }

            const auto created{ Add( cellular ? "worleynoise3d" : "noise3d", "float" ) };
            created->addInput( "position", "vector3" )->setConnectedNode( scaled );
            Report( node, cellular ? "exported as worleynoise3d; the pattern differs" : "exported as noise3d; the pattern differs" );
            return { .mNode = created, .mType = "float" };
        }

        Report( node, "has no MaterialX node; its consumer keeps MaterialX's default" );
        return {};
    }

    // =================================================
    // Export
    // =================================================

    // Connects shader input @p name to @p source: a constant directly, a graph result through a
    // node-graph output named after the input.
    static auto Shade( MaterialXExporter &exporter, const mx::NodeGraphPtr &graph, const mx::NodePtr &shader,
        const std::string &name, const std::string &type, const Source &source ) -> void {
        if ( source.mType.empty() ) {
            return;
        }

        if ( source.IsConstant() ) {
            exporter.Bind( shader, name, type, source );
            return;
        }

        const auto node{ exporter.AsNode( exporter.Convert( source, type ) ) };
        const auto output{ graph->addOutput( name + "_output", type ) };
        output->setConnectedNode( node.mNode );

        if ( !node.mOutput.empty() ) {
            output->setOutputString( node.mOutput );
        }

        shader->addInput( name, type )->setConnectedOutput( output );
    }

    static auto Constant( const mx::NodePtr &shader, const std::string &name, const core::f32 value ) -> void {
        shader->addInput( name, "float" )->setValue( value );
    }

    static auto Constant( const mx::NodePtr &shader, const std::string &name, const core::float3 &value ) -> void {
        shader->addInput( name, "color3" )->setValue( mx::Color3{ value.x, value.y, value.z } );
    }

    // The lobes Mikoto keeps as material properties: the inverse of MaterialXImport's Standard Surface mapping.
    static auto ExportProperties( const material::SurfaceMaterial &material, const mx::NodePtr &shader, eastl::vector<eastl::string> &messages ) -> void {
        switch ( material.GetShadingModel() ) {
            case material::ShadingModel::eDielectric: {
                const auto &dielectric{ material.GetDielectric() };
                Constant( shader, "transmission", dielectric.mTransmission );
                Constant( shader, "transmission_color", dielectric.mAttenuationColor );
                Constant( shader, "specular_IOR", dielectric.mIndexOfRefraction );
                break;
            }
            case material::ShadingModel::eSubsurfaceScattering: {
                const auto &subsurface{ material.GetSubsurface() };
                Constant( shader, "subsurface", subsurface.mStrength );
                Constant( shader, "subsurface_color", subsurface.mColor );
                break;
            }
            case material::ShadingModel::eClearCoat: {
                const auto &shading{ material.GetSurfaceShading() };
                Constant( shader, "coat", shading.mCoatWeight );
                Constant( shader, "coat_roughness", shading.mCoatRoughness );
                break;
            }
            case material::ShadingModel::eDefaultPbr:
            case material::ShadingModel::eConductor:
                break;
            default:
                messages.push_back( "The shading model is stylized; Standard Surface shades it as the default model." );
                break;
        }

        if ( const auto &sheen{ material.GetSheen() }; glm::any( glm::greaterThan( sheen.mColorFactor, core::float3{ 0.0f } ) ) ) {
            Constant( shader, "sheen", 1.0f );
            Constant( shader, "sheen_color", sheen.mColorFactor );
            Constant( shader, "sheen_roughness", sheen.mRoughnessFactor );
        }

        // Standard Surface has one thickness: the middle of Mikoto's range.
        if ( const auto &film{ material.GetIridescence() }; film.mFactor > 0.0f ) {
            Constant( shader, "thin_film_thickness", ( film.mThicknessMinimum + film.mThicknessMaximum ) * 0.5f );
            Constant( shader, "thin_film_IOR", film.mIOR );
        }

        if ( const auto &specular{ material.GetSpecular() }; specular.mEnabled ) {
            Constant( shader, "specular", specular.mFactor );
            Constant( shader, "specular_color", specular.mColorFactor );
        }

        if ( material.GetAlphaMask() == material::AlphaMode::eMask ) {
            messages.push_back( "Alpha masking has no Standard Surface input; opacity blends instead." );
        }
    }

    auto ExportMaterialX( const filesystem::Path &materialFile, const filesystem::Path &target ) -> MaterialXExportResult {
        MaterialXExportResult result{};
        const auto library{ LoadLibrary() };

        const auto source{ materialFile.ToAbsolute().GetPathTyped<std::filesystem::path>() };
        auto destination{ target.IsEmpty() ? source.parent_path() / ( source.stem().string() + ".mtlx" ) : target.ToAbsolute().GetPathTyped<std::filesystem::path>() };

        material::SurfaceMaterial material{};
        material.Deserialize( materialFile );

        const auto *state{ material.GetGraph() };

        if ( !state ) {
            MKT_THROW_RUNTIME_ERROR( "The material has no graph to export." );
        }

        const auto &graph{ state->GetDocument() };
        const auto name{ mx::createValidName( source.stem().string() ) };

        const auto document{ mx::createDocument() };
        const auto nodeGraph{ document->addNodeGraph( "NG_" + name ) };
        const auto shader{ document->addNode( "standard_surface", "SR_" + name, mx::SURFACE_SHADER_TYPE_STRING ) };
        document->addMaterialNode( "M_" + name, shader );

        ExportContext context{ .mLibrary = library };
        MaterialXExporter exporter{ graph, nodeGraph, destination.parent_path(), result.mMessages, context };

        const auto *output{ graph.FindOutputNode() };
        const auto *link{ output ? graph.FindLinkTo( output->mID, "Surface" ) : nullptr };
        const auto *principled{ link ? graph.FindNode( link->mFromNode ) : nullptr };

        if ( principled && principled->mType == "Shader.Principled" ) {
            Constant( shader, "base", kBaseWeight );
            Shade( exporter, nodeGraph, shader, "base_color", "color3", exporter.Read( *principled, "Base Color" ) );
            Shade( exporter, nodeGraph, shader, "metalness", "float", exporter.Read( *principled, "Metallic" ) );
            Shade( exporter, nodeGraph, shader, "specular_roughness", "float", exporter.Read( *principled, "Roughness" ) );
            Shade( exporter, nodeGraph, shader, "emission_color", "color3", exporter.Read( *principled, "Emission" ) );
            Shade( exporter, nodeGraph, shader, "emission", "float", exporter.Read( *principled, "Emission Strength" ) );
            Shade( exporter, nodeGraph, shader, "opacity", "color3", exporter.Read( *principled, "Opacity" ) );

            // An unlinked normal is the shading normal, Standard Surface's default.
            if ( graph.FindLinkTo( principled->mID, "Normal" ) ) {
                Shade( exporter, nodeGraph, shader, "normal", "vector3", exporter.Read( *principled, "Normal" ) );
            }
        }
        else {
            result.mMessages.push_back( "The surface is not fed by a Principled node: Standard Surface defaults are written." );
        }

        ExportProperties( material, shader, result.mMessages );

        if ( nodeGraph->getOutputs().empty() ) {
            document->removeNodeGraph( nodeGraph->getName() );
        }

        // Validate against the data library without writing the library into the document.
        const auto check{ mx::createDocument() };
        check->copyContentFrom( document );
        check->importLibrary( library );

        if ( std::string message{}; !check->validate( &message ) ) {
            result.mMessages.push_back( string::Format( "MaterialX validation: {}", message.c_str() ) );
        }

        std::filesystem::create_directories( destination.parent_path() );
        mx::writeToXmlFile( document, mx::FilePath{ destination.string() } );
        result.mFile = filesystem::Path{ destination };
        return result;
    }

    // =================================================
    // Validation set
    // =================================================

    auto ValidateMaterialXFolder( const filesystem::Path &folder, BackgroundTaskProgress *progress ) -> filesystem::Path {
        const auto root{ folder.ToAbsolute().GetPathTyped<std::filesystem::path>() };
        const auto exports{ root / kValidationFolder };
        std::string report{};
        core::usize materials{}, failures{}, clean{};

        // The documents first, so progress knows the total.
        std::vector<std::filesystem::path> documents{};

        for ( auto it{ std::filesystem::recursive_directory_iterator{ root } }; it != std::filesystem::recursive_directory_iterator{}; ++it ) {
            // The round-tripped documents are results, not inputs.
            if ( it->is_directory() && it->path() == exports ) {
                it.disable_recursion_pending();
                continue;
            }

            auto extension{ it->path().extension().string() };
            eastl::transform( extension.begin(), extension.end(), extension.begin(), []( char character ) {
                return static_cast<char>( character >= 'A' && character <= 'Z' ? character - 'A' + 'a' : character );
            } );

            if ( it->is_regular_file() && extension == ".mtlx" ) {
                documents.push_back( it->path() );
            }
        }

        if ( progress ) {
            progress->SetTotal( documents.size() );
        }

        for ( const auto &document: documents ) {
            const auto name{ document.lexically_relative( root ).generic_string() };
            report += "# " + name + "\n";

            if ( progress ) {
                progress->Begin( name.c_str() );
            }

            try {
                const auto imported{ ImportMaterialX( filesystem::Path{ document } ) };

                for ( const auto &message: imported.mMessages ) {
                    report += std::string{ "  import: " } + message.c_str() + "\n";
                }

                for ( const auto &material: imported.mMaterials ) {
                    ++materials;

                    const auto stem{ material.GetPathTyped<std::filesystem::path>().stem().string() };
                    const auto exported{ ExportMaterialX( material, filesystem::Path{ exports / ( stem + ".mtlx" ) } ) };
                    report += "  material: " + stem + " -> " + exported.mFile.GetPathTyped<std::filesystem::path>().lexically_relative( root ).generic_string() + "\n";

                    for ( const auto &message: exported.mMessages ) {
                        report += std::string{ "  export: " } + message.c_str() + "\n";
                    }

                    clean += imported.mMessages.empty() && exported.mMessages.empty() ? 1 : 0;
                }
            } catch ( const std::exception &error ) {
                ++failures;
                report += std::string{ "  failed: " } + error.what() + "\n";
            }

            if ( progress ) {
                progress->Advance();
            }
        }

        const auto summary{ string::Format( "MaterialX validation: {} documents, {} materials, {} without messages, {} failed.\n"
                                            "Render each material in raster and path tracing to compare the visual half.\n\n",
            documents.size(), materials, clean, failures ) };

        const auto path{ root / kValidationReport };
        std::ofstream file{ path, std::ios::binary | std::ios::trunc };
        file << summary.c_str() << report;

        if ( !file ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot write the MaterialX validation report." );
        }

        return filesystem::Path{ path };
    }

}// namespace mikoto::editor
