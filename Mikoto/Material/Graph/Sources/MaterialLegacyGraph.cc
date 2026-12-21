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
#include <EASTL/array.h>
#include <EASTL/fixed_vector.h>

#include <ankerl/unordered_dense.h>

#include <Material/Graph/MaterialDocument.hh>

// Converts version 1 material graphs ( Material/MaterialGraph.cc ) to documents.
namespace mikoto::material::graph {
    // The old enums, by value.
    enum class LegacyNode : core::u32 {
        eInvalid, eBool, eInt, eFloat, eFloat2, eFloat3, eFloat4, eColor3, eColor4,
        eAdd, eSubtract, eMultiply, eDivide, ePower, eClamp, eLerp,
        eTexture2D, eTextureCube, eNormalMap, eStandardSurface, eSurfaceOutput,
        eSceneColor, eSceneDepth, eSceneNormal, eScreenUV, ePostProcessOutput,
        eWorldPosition, eWorldNormal, eTangent, eVertexColor, eParticleColor, eParticleAge,
        eParticleOutput, eColorOutput, eDensity, eHeight, eReroute, eBuiltInMaterial, eMaterialFeature,
    };

    enum class LegacyValue : core::u32 {
        eUnknown, eBool, eInt, eFloat, eFloat2, eFloat3, eFloat4, eColor3, eColor4,
    };

    // Old domains by value: unknown, surface, settings, text, skybox, particle, post process, terrain, volume.
    static constexpr eastl::array kLegacyDomains{
        MaterialDomain::eSurface, MaterialDomain::eSurface, MaterialDomain::eSurface, MaterialDomain::eText, MaterialDomain::eSkybox,
        MaterialDomain::eParticle, MaterialDomain::ePostProcess, MaterialDomain::eTerrain, MaterialDomain::eVolume,
    };

    static constexpr core::u32 kLegacyVersion{ 1 };
    static constexpr core::float2 kVolumeShaderOffset{ -220.0f, 0.0f };

    using PinMap = eastl::fixed_vector<eastl::pair<eastl::string_view, eastl::string_view>, 8, false>;

    /** Where an old node goes: its new type, its inputs in old order, and its "out" pin. */
    struct LegacyMapping {
        eastl::string_view mType{};
        PinMap mInputs{};// Old name, new name; an empty new name drops the input.
        eastl::string_view mOutput{};
    };

    MKT_NODISCARD static auto GetMapping( LegacyNode node, LegacyValue value ) -> eastl::optional<LegacyMapping> {
        using N = LegacyNode;
        const bool wide{ value == LegacyValue::eFloat4 || value == LegacyValue::eColor4 };

        switch ( node ) {
            case N::eBool: return LegacyMapping{ "Constant.Bool", {}, "Value" };
            case N::eInt: return LegacyMapping{ "Constant.Int", {}, "Value" };
            case N::eFloat: return LegacyMapping{ "Constant.Float", {}, "Value" };
            case N::eFloat2: return LegacyMapping{ "Constant.Float2", {}, "Value" };
            case N::eFloat3: return LegacyMapping{ "Constant.Float3", {}, "Value" };
            case N::eFloat4: return LegacyMapping{ "Constant.Float4", {}, "Value" };
            case N::eColor3:
            case N::eColor4: return LegacyMapping{ "Constant.Color", {}, "Color" };
            case N::eAdd: return LegacyMapping{ "Math.Add", { { "in1", "A" }, { "in2", "B" } }, "Result" };
            case N::eSubtract: return LegacyMapping{ "Math.Subtract", { { "in1", "A" }, { "in2", "B" } }, "Result" };
            case N::eMultiply: return LegacyMapping{ "Math.Multiply", { { "in1", "A" }, { "in2", "B" } }, "Result" };
            case N::eDivide: return LegacyMapping{ "Math.Divide", { { "in1", "A" }, { "in2", "B" } }, "Result" };
            case N::ePower: return LegacyMapping{ "Math.Power", { { "in1", "A" }, { "in2", "B" } }, "Result" };
            case N::eClamp: return LegacyMapping{ "Math.Clamp", { { "in", "Value" }, { "low", "Minimum" }, { "high", "Maximum" } }, "Result" };
            case N::eLerp: return LegacyMapping{ "Math.Lerp", { { "bg", "A" }, { "fg", "B" }, { "mix", "Alpha" } }, "Result" };
            case N::eTexture2D: return LegacyMapping{ "Texture.Sample2D", { { "texcoord", "UV" } }, wide ? "Color" : "RGB" };
            case N::eTextureCube: return LegacyMapping{ "Texture.SampleCube", { { "direction", "Direction" } }, wide ? "Color" : "RGB" };
            case N::eNormalMap: return LegacyMapping{ "Vector.NormalMap", { { "in", "Color" }, { "scale", "Strength" } }, "Normal" };
            case N::eStandardSurface:
                // The old emission weight has no unit to carry over to the luminance pin, so it is
                // dropped: a linked emission colour keeps the material's own luminance.
                return LegacyMapping{ kOpenPbrSurfaceNode,
                    { { "base_color", kOpenPbrBaseColorPin }, { "metalness", kOpenPbrBaseMetalnessPin }, { "specular_roughness", kOpenPbrSpecularRoughnessPin },
                        { "emission", "" }, { "emission_color", kOpenPbrEmissionColorPin }, { "opacity", kOpenPbrGeometryOpacityPin }, { "normal", "" } },
                    kOpenPbrSurfaceOutput };
            case N::eSurfaceOutput: return LegacyMapping{ "Output.Surface", { { "surfaceshader", "Surface" } }, "" };
            case N::ePostProcessOutput:
            case N::eParticleOutput:
            case N::eColorOutput: return LegacyMapping{ "Output.Color", { { "color", "Color" }, { "opacity", "Opacity" }, { "density", "" } }, "" };
            case N::eSceneColor: return LegacyMapping{ "Input.SceneColor", {}, "Scene Color" };
            case N::eSceneDepth: return LegacyMapping{ "Input.SceneDepth", {}, "Scene Depth" };
            case N::eSceneNormal: return LegacyMapping{ "Input.SceneNormal", {}, "Scene Normal" };
            case N::eScreenUV: return LegacyMapping{ "Input.ScreenPosition", {}, "Screen Position" };
            case N::eWorldPosition: return LegacyMapping{ "Input.WorldPosition", {}, "World Position" };
            case N::eWorldNormal: return LegacyMapping{ "Input.WorldNormal", {}, "World Normal" };
            case N::eTangent: return LegacyMapping{ "Input.Tangent", {}, "Tangent" };
            case N::eVertexColor: return LegacyMapping{ "Input.VertexColor", {}, "Vertex Color" };
            case N::eParticleColor: return LegacyMapping{ "Input.ParticleColor", {}, "Particle Color" };
            case N::eParticleAge: return LegacyMapping{ "Input.ParticleAge", {}, "Particle Age" };
            case N::eDensity: return LegacyMapping{ "Input.Density", {}, "Density" };
            case N::eHeight: return LegacyMapping{ "Input.Height", {}, "Height" };
            case N::eReroute: return LegacyMapping{ "Utility.Reroute", { { "in", "In" } }, "Out" };
            default: return eastl::nullopt;
        }
    }

    // The value of an old constant or pin, in the old node's value type.
    MKT_NODISCARD static auto LegacyNumber( LegacyValue type, const core::float4 &value ) -> Value {
        switch ( type ) {
            case LegacyValue::eBool: return Value::Bool( value.x != 0.0f );
            case LegacyValue::eInt: return Value::Int( core::as<core::i32>( value.x ) );
            case LegacyValue::eFloat: return Value::Float( value.x );
            case LegacyValue::eFloat2: return Value::Vector( 2, value );
            case LegacyValue::eFloat3: return Value::Vector( 3, value );
            // Old colors became Color constants, so their values are colors too.
            case LegacyValue::eColor3: return Value::Color( { value.x, value.y, value.z, 1.0f } );
            case LegacyValue::eColor4: return Value::Color( value );
            default: return Value::Vector( 4, value );
        }
    }

    MKT_NODISCARD static auto ReadFloat4( const YAML::Node &node ) -> core::float4 {
        core::float4 value{};

        for ( core::usize i{}; node && node.IsSequence() && i < node.size() && i < kMaxComponents; ++i ) {
            value[core::as<core::i32>( i )] = node[i].as<core::f32>();
        }

        return value;
    }

    MKT_NODISCARD static auto FindMapped( const PinMap &pins, eastl::string_view old ) -> eastl::optional<eastl::string_view> {
        for ( const auto &[from, to]: pins ) {
            if ( from == old ) {
                return to;
            }
        }

        return eastl::nullopt;
    }

    auto IsLegacyGraph( const YAML::Node &data ) -> bool {
        return data && data["Version"] && data["Version"].as<core::u32>( 0 ) == kLegacyVersion;
    }

    auto ConvertLegacyGraph( const YAML::Node &data ) -> LegacyConversion {
        LegacyConversion result{};
        const auto domainIndex{ data["Domain"].as<core::u32>( 1 ) };
        const auto domain{ domainIndex < kLegacyDomains.size() ? kLegacyDomains[domainIndex] : MaterialDomain::eSurface };
        auto &document{ result.mDocument };
        document = MaterialDocument{ domain };

        struct Converted {
            NodeID mID{ kInvalidNodeID };
            LegacyMapping mMapping{};
            bool mBuiltIn{};// A native material: it becomes a default OpenPBR surface.
            NodeID mVolumeShader{ kInvalidNodeID };// Volume outputs go through a Volume shader.
        };

        ankerl::unordered_dense::map<NodeID, Converted> nodes{};

        for ( const auto &entry: data["Nodes"] ) {
            const auto oldID{ entry["ID"].as<NodeID>() };
            const auto type{ static_cast<LegacyNode>( entry["Type"].as<core::u32>( 0 ) ) };
            const auto valueType{ static_cast<LegacyValue>( entry["ValueType"].as<core::u32>( 0 ) ) };
            const core::float2 position{ entry["X"].as<core::f32>( 0.0f ), entry["Y"].as<core::f32>( 0.0f ) };

            if ( type == LegacyNode::eBuiltInMaterial || type == LegacyNode::eMaterialFeature ) {
                if ( entry["Properties"] ) {
                    result.mProperties.push_back( entry["Properties"] );
                }

                if ( type == LegacyNode::eBuiltInMaterial && ( domain == MaterialDomain::eSurface || domain == MaterialDomain::eTerrain ) ) {
                    Converted converted{ .mID = document.AddNode( kOpenPbrSurfaceNode, position ), .mMapping = { kOpenPbrSurfaceNode, {}, kOpenPbrSurfaceOutput }, .mBuiltIn = true };
                    nodes.emplace( oldID, converted );
                    result.mWarnings.push_back( "A built-in material node became an OpenPBR Surface; its settings moved to the material's properties." );
                }

                continue;
            }

            auto mapping{ GetMapping( type, valueType ) };
            const bool volumeOutput{ domain == MaterialDomain::eVolume && mapping && mapping->mType == "Output.Color" };

            if ( volumeOutput ) {
                mapping = LegacyMapping{ "Output.Volume", { { "color", "" }, { "opacity", "" }, { "density", "" } }, "" };
            }

            const auto id{ mapping ? document.AddNode( mapping->mType, position ) : kInvalidNodeID };

            if ( id == kInvalidNodeID ) {
                result.mWarnings.push_back( eastl::string{ "Dropped an unsupported node: " } + entry["Name"].as<std::string>( "" ).c_str() );
                continue;
            }

            Converted converted{ .mID = id, .mMapping = *mapping };
            auto *node{ document.FindNode( id ) };
            const auto name{ entry["Name"].as<std::string>( "" ) };
            const auto value{ ReadFloat4( entry["Value"] ) };

            if ( !name.empty() ) {
                node->mLabel = name.c_str();
            }

            switch ( type ) {
                case LegacyNode::eBool:
                    node->mSettings.mValue = Value::Bool( entry["Boolean"].as<bool>( false ) );
                    break;
                case LegacyNode::eInt:
                    node->mSettings.mValue = Value::Int( entry["Integer"].as<core::i32>( 0 ) );
                    break;
                case LegacyNode::eColor3:
                    node->mSettings.mValue = Value::Color( { value.x, value.y, value.z, 1.0f } );
                    break;
                case LegacyNode::eColor4:
                    node->mSettings.mValue = Value::Color( value );
                    break;
                case LegacyNode::eFloat:
                case LegacyNode::eFloat2:
                case LegacyNode::eFloat3:
                case LegacyNode::eFloat4:
                    node->mSettings.mValue = LegacyNumber( static_cast<LegacyValue>( type ), value );
                    break;
                case LegacyNode::eTexture2D:
                    ( void )document.SetInputValue( id, "Texture", Value::Texture( ValueType::eTexture2D, filesystem::Path{ entry["TexturePath"].as<std::string>( "" ).c_str() } ) );
                    break;
                case LegacyNode::eTextureCube:
                    ( void )document.SetInputValue( id, "Texture", Value::Texture( ValueType::eTextureCube, filesystem::Path{ entry["TexturePath"].as<std::string>( "" ).c_str() } ) );
                    break;
                default:
                    break;
            }

            // Old unlinked pin values become input values; links override them later.
            const auto &oldInputs{ converted.mMapping.mInputs };
            const auto inputs{ document.GetInputs( *node ) };
            core::usize index{};

            for ( const auto &pinValue: entry["Inputs"] ) {
                if ( index >= oldInputs.size() ) {
                    break;
                }

                const auto target{ oldInputs[index++].second };
                const auto pin{ eastl::find_if( inputs.begin(), inputs.end(), [target]( const PinInfo &info ) { return info.mName == target; } ) };

                if ( target.empty() || pin == inputs.end() ) {
                    continue;
                }

                // Generic pins keep the old node's value type; typed pins take their own.
                const auto raw{ ReadFloat4( pinValue ) };
                Value input{};

                if ( pin->mType == ValueType::eNone ) {
                    input = LegacyNumber( valueType == LegacyValue::eUnknown ? LegacyValue::eFloat4 : valueType, raw );
                }
                else if ( pin->mType == ValueType::eColor ) {
                    input = Value::Color( { raw.x, raw.y, raw.z, 1.0f } );
                }
                else if ( IsNumeric( pin->mType ) ) {
                    input = Value::Vector( GetComponentCount( pin->mType ), raw );
                }
                else {
                    continue;
                }

                ( void )document.SetInputValue( id, target, input );
            }

            if ( volumeOutput ) {
                converted.mVolumeShader = document.AddNode( "Shader.Volume", position + kVolumeShaderOffset );
                ( void )document.Connect( converted.mVolumeShader, "Volume", id, "Volume" );
                result.mWarnings.push_back( "The volume output now goes through a Volume shader; its opacity input was dropped." );
            }

            nodes.emplace( oldID, converted );
        }

        for ( const auto &entry: data["Links"] ) {
            const auto from{ nodes.find( entry["From"].as<NodeID>() ) };
            const auto to{ nodes.find( entry["To"].as<NodeID>() ) };

            if ( from == nodes.end() || to == nodes.end() ) {
                continue;
            }

            const auto oldInput{ entry["Input"].as<std::string>( "" ) };
            const auto &toType{ to->second.mMapping.mType };

            if ( from->second.mBuiltIn && ( toType == "Output.Surface" || toType == "Output.Color" || toType == "Output.Volume" ) ) {
                result.mNativeMaterial = true;
            }
            NodeID target{ to->second.mID };
            eastl::optional<eastl::string_view> input{};

            if ( to->second.mVolumeShader != kInvalidNodeID ) {
                // The old color and density now feed the Volume shader.
                target = to->second.mVolumeShader;
                input = oldInput == "color" ? eastl::optional<eastl::string_view>{ "Color" } :
                        oldInput == "density" ? eastl::optional<eastl::string_view>{ "Density" } : eastl::nullopt;
            }
            else {
                input = FindMapped( to->second.mMapping.mInputs, oldInput.c_str() );

                // The old normal input is the new Normal when linked.
                if ( input && input->empty() && oldInput == "normal" ) {
                    input = "Normal";
                }
            }

            if ( !input || input->empty() || !document.Connect( from->second.mID, from->second.mMapping.mOutput, target, *input ) ) {
                result.mWarnings.push_back( eastl::string{ "Dropped a link into '" } + oldInput.c_str() + "'." );
            }
        }

        for ( const auto &entry: data["Comments"] ) {
            const auto id{ document.AddFrame( entry["Name"].as<std::string>( "Frame" ).c_str(), { entry["X"].as<core::f32>( 0.0f ), entry["Y"].as<core::f32>( 0.0f ) } ) };
            auto &frame{ document.GetFrames().back() };

            ( void )id;
            frame.mSize = { entry["Width"].as<core::f32>( frame.mSize.x ), entry["Height"].as<core::f32>( frame.mSize.y ) };
        }

        if ( !document.FindOutputNode() ) {
            ( void )document.AddNode( NodeLibrary::GetOutputNode( domain ), {} );
        }

        return result;
    }
}// namespace mikoto::material::graph
