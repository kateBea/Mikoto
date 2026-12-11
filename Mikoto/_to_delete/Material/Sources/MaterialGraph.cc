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

#include <cmath>

#include <EASTL/algorithm.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/unordered_set.h>
#include <EASTL/unordered_map.h>

#include <glm/gtx/compatibility.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Exception.hh>

#include <Material/MaterialGraph.hh>

namespace mikoto::material {
    using namespace core;


    using N = MaterialNodeType;
    using V = MaterialValueType;

    static auto CommonNodes() -> eastl::vector<N> {
        return { N::eBool, N::eInt, N::eFloat, N::eFloat2, N::eFloat3, N::eFloat4,
            N::eColor3, N::eColor4, N::eAdd, N::eSubtract, N::eMultiply,
            N::eDivide, N::ePower, N::eClamp, N::eLerp, N::eTexture2D, N::eReroute, N::eBuiltInMaterial, N::eMaterialFeature };
    }

    static auto Rules( std::initializer_list<N> nodes, N output ) -> MaterialGraphRules {
        MaterialGraphRules result{ CommonNodes(), output, output == N::eSurfaceOutput ? N::eStandardSurface : N::eColor3 };
        result.mAllowedNodes.insert( result.mAllowedNodes.end(), nodes.begin(), nodes.end() );
        result.mAllowedNodes.push_back( output );
        return result;
    }

    static auto Components( V type ) -> core::i32 {
        switch ( type ) {
            case V::eFloat:
                return 1;
            case V::eFloat2:
                return 2;
            case V::eFloat3:
            case V::eColor3:
                return 3;
            case V::eFloat4:
            case V::eColor4:
                return 4;
            default:
                return 0;
        }
    }


    MaterialGraph::MaterialGraph( MaterialGraphDomain domain )
        : mDomain{ domain } {
    }

    SurfaceMaterialGraph::SurfaceMaterialGraph()
        : MaterialGraph{ MaterialGraphDomain::eSurface } {
    }

    PostprocessMaterialGraph::PostprocessMaterialGraph()
        : MaterialGraph{ MaterialGraphDomain::ePostProcess } {
    }

    ParticleMaterialGraph::ParticleMaterialGraph()
        : MaterialGraph{ MaterialGraphDomain::eParticle } {
    }

    auto SurfaceMaterialGraph::GetRules() const -> const MaterialGraphRules& {
        static const auto rules{ Rules(
            { N::eNormalMap, N::eWorldPosition, N::eWorldNormal,
                N::eTangent, N::eVertexColor, N::eScreenUV, N::eHeight, N::eStandardSurface },
            N::eSurfaceOutput ) };
        return rules;
    }

    auto PostprocessMaterialGraph::GetRules() const -> const MaterialGraphRules& {
        static const auto rules{ [] {
            auto rules{ Rules( { N::eSceneColor, N::eSceneDepth, N::eSceneNormal, N::eScreenUV }, N::ePostProcessOutput ) };
            rules.mDefaultSourceNode = N::eSceneColor;
            return rules;
        }() };
        return rules;
    }

    auto ParticleMaterialGraph::GetRules() const -> const MaterialGraphRules& {
        static const auto rules{ [] {
            auto rules{ Rules( { N::eParticleColor, N::eParticleAge, N::eScreenUV, N::eWorldPosition }, N::eParticleOutput ) };
            rules.mDefaultSourceNode = N::eParticleColor;
            return rules;
        }() };
        return rules;
    }

    AppearanceMaterialGraph::AppearanceMaterialGraph( MaterialGraphDomain domain )
        : MaterialGraph{ domain } {
    }

    auto AppearanceMaterialGraph::GetRules() const -> const MaterialGraphRules& {
        static const auto colorRules{ [] {
            auto rules{ Rules( { N::eSceneColor, N::eWorldPosition, N::eWorldNormal, N::eVertexColor,
                N::eScreenUV, N::eHeight }, N::eColorOutput ) };
            rules.mDefaultSourceNode = N::eSceneColor;
            return rules;
        }() };
        static const auto skyRules{ [] {
            auto rules{ Rules( { N::eSceneColor, N::eWorldPosition, N::eWorldNormal,
                N::eTextureCube, N::eScreenUV, N::eHeight }, N::eColorOutput ) };
            rules.mDefaultSourceNode = N::eSceneColor;
            return rules;
        }() };
        static const auto volumeRules{ [] {
            auto rules{ Rules( { N::eSceneColor, N::eWorldPosition, N::eWorldNormal,
                N::eDensity, N::eHeight, N::eScreenUV }, N::eColorOutput ) };
            rules.mDefaultSourceNode = N::eSceneColor;
            return rules;
        }() };
        static const auto terrainRules{ Rules( { N::eWorldPosition, N::eWorldNormal,
            N::eTangent, N::eVertexColor, N::eScreenUV, N::eHeight, N::eNormalMap, N::eSceneColor, N::eStandardSurface }, N::eSurfaceOutput ) };
        switch ( GetDomain() ) {
            case MaterialGraphDomain::eTerrain:
                return terrainRules;
            case MaterialGraphDomain::eSkybox:
                return skyRules;
            case MaterialGraphDomain::eVolume:
                return volumeRules;
            default:
                return colorRules;
        }
    }

    auto AppearanceMaterialGraph::CreateEmpty() const -> eastl::unique_ptr<MaterialGraph> {
        return eastl::make_unique<AppearanceMaterialGraph>( GetDomain() );
    }

    auto SurfaceMaterialGraph::CreateEmpty() const -> eastl::unique_ptr<MaterialGraph> {
        return eastl::make_unique<SurfaceMaterialGraph>();
    }

    auto PostprocessMaterialGraph::CreateEmpty() const -> eastl::unique_ptr<MaterialGraph> {
        return eastl::make_unique<PostprocessMaterialGraph>();
    }

    auto ParticleMaterialGraph::CreateEmpty() const -> eastl::unique_ptr<MaterialGraph> {
        return eastl::make_unique<ParticleMaterialGraph>();
    }

    auto MaterialGraph::GetDomain() const -> MaterialGraphDomain {
        return mDomain;
    }

    auto MaterialGraph::GetNodes() const -> const eastl::vector<MaterialNode>& {
        return mNodes;
    }

    auto MaterialGraph::GetNodes() -> eastl::vector<MaterialNode>& {
        return mNodes;
    }

    auto MaterialGraph::GetLinks() const -> const eastl::vector<MaterialLink>& {
        return mLinks;
    }

    auto MaterialGraph::GetLinks() -> eastl::vector<MaterialLink>& {
        return mLinks;
    }

    auto MaterialGraph::GetComments() -> eastl::vector<MaterialGraphComment>& {
        return mComments;
    }

    auto MaterialGraph::GetComments() const -> const eastl::vector<MaterialGraphComment>& {
        return mComments;
    }

    auto MaterialGraph::FindNode( NodeID id ) const -> const MaterialNode* {
        const auto found{ eastl::find_if( mNodes.begin(), mNodes.end(), [id]( const auto& node ) {
            return node.mID == id;
        } ) };
        return found == mNodes.end() ? nullptr : &*found;
    }

    auto MaterialGraph::FindNode( NodeID id ) -> MaterialNode* {
        return const_cast<MaterialNode*>( static_cast<const MaterialGraph*>( this )->FindNode( id ) );
    }

    auto MaterialGraph::FindPin( PinID id ) const -> const MaterialPin* {
        for ( const auto& node: mNodes ) {
            for ( const auto& pin: node.mInputs ) {
                if ( pin.mID == id ) {
                    return &pin;
                }
            }

            for ( const auto& pin: node.mOutputs ) {
                if ( pin.mID == id ) {
                    return &pin;
                }
            }
        }

        return nullptr;
    }

    auto MaterialGraph::FindPin( PinID id ) -> MaterialPin* {
        return const_cast<MaterialPin*>( static_cast<const MaterialGraph*>( this )->FindPin( id ) );
    }

    auto MaterialGraph::GetNodeName( N type ) -> cstr {
        switch ( type ) {
#define MKT_NODE_NAME( type, name ) \
    case N::type:                   \
        return name
            MKT_NODE_NAME( eBool, "Boolean" );
            MKT_NODE_NAME( eInt, "Integer" );
            MKT_NODE_NAME( eFloat, "Float" );
            MKT_NODE_NAME( eFloat2, "Float2" );
            MKT_NODE_NAME( eFloat3, "Float3" );
            MKT_NODE_NAME( eFloat4, "Float4" );
            MKT_NODE_NAME( eColor3, "Color3" );
            MKT_NODE_NAME( eColor4, "Color4" );
            MKT_NODE_NAME( eAdd, "Add" );
            MKT_NODE_NAME( eSubtract, "Subtract" );
            MKT_NODE_NAME( eMultiply, "Multiply" );
            MKT_NODE_NAME( eDivide, "Divide" );
            MKT_NODE_NAME( ePower, "Power" );
            MKT_NODE_NAME( eClamp, "Clamp" );
            MKT_NODE_NAME( eLerp, "Lerp" );
            MKT_NODE_NAME( eTexture2D, "Texture 2D" );
            MKT_NODE_NAME( eNormalMap, "Normal map" );
            MKT_NODE_NAME( eStandardSurface, "Standard surface" );
            MKT_NODE_NAME( eSurfaceOutput, "Surface output" );
            MKT_NODE_NAME( eSceneColor, "Scene color" );
            MKT_NODE_NAME( eSceneDepth, "Scene depth" );
            MKT_NODE_NAME( eSceneNormal, "Scene normal" );
            MKT_NODE_NAME( eScreenUV, "Screen UV" );
            MKT_NODE_NAME( ePostProcessOutput, "Post-process output" );
            MKT_NODE_NAME( eWorldPosition, "World position" );
            MKT_NODE_NAME( eWorldNormal, "World normal" );
            MKT_NODE_NAME( eTangent, "Tangent" );
            MKT_NODE_NAME( eVertexColor, "Vertex color" );
            MKT_NODE_NAME( eParticleColor, "Particle color" );
            MKT_NODE_NAME( eParticleAge, "Particle age" );
            MKT_NODE_NAME( eParticleOutput, "Particle output" );
            MKT_NODE_NAME( eColorOutput, "Material output" );
            MKT_NODE_NAME( eDensity, "Density" );
            MKT_NODE_NAME( eHeight, "Height" );
            MKT_NODE_NAME( eReroute, "Reroute" );
            MKT_NODE_NAME( eBuiltInMaterial, "Built-in material" );
            MKT_NODE_NAME( eMaterialFeature, "Material feature" );
#undef MKT_NODE_NAME
            default:
                return "Invalid";
        }
    }

    auto MaterialGraph::AddNode( N type, V valueType ) -> NodeID {
        const auto& rules{ GetRules() };
        const bool typed{ ( type >= N::eAdd && type <= N::eLerp ) || type == N::eTexture2D || type == N::eTextureCube || type == N::eReroute };

        if ( typed ) {
            if ( valueType == V::eUnknown ) {
                valueType = type == N::eTexture2D || type == N::eTextureCube ? V::eColor3 : V::eFloat3;
            }

            if ( Components( valueType ) == 0 && !( type == N::eReroute && ( valueType == V::eSurface || valueType == V::eSettings ) ) ) {
                return kInvalidNodeID;
            }
        }
        else if ( valueType != V::eUnknown ) {
            return kInvalidNodeID;
        }

        if ( eastl::find( rules.mAllowedNodes.begin(), rules.mAllowedNodes.end(), type ) == rules.mAllowedNodes.end() ) {
            return kInvalidNodeID;
        }

        if ( type == rules.mRequiredOutputNode && eastl::any_of( mNodes.begin(), mNodes.end(), [type]( const auto& n ) {
            return n.mType == type;
        } ) ) {
            return kInvalidNodeID;
        }

        const NodeID id{ mNextNodeID++ };
        mNodes.push_back( MaterialNode{ .mID = id, .mType = type, .mName = GetNodeName( type ) } );
        mNodes.back().mValueType = valueType;
        const auto input{ [&]( core::cstr name, V value, core::float4 initial = core::float4{}, bool required = false ) {
            const auto pin{ AddInputPin( id, name, value ) };
            auto* p{ FindPin( pin ) };
            p->mValue = initial;
            p->mRequired = required;
        } };
        const auto output{ [&]( V value ) {
            AddOutputPin( id, "out", value );
        } };

        switch ( type ) {
            case N::eBuiltInMaterial:
                input( "settings", V::eSettings );
                output( GetRules().mRequiredOutputNode == N::eSurfaceOutput ? V::eSurface : V::eColor3 );
                break;
            case N::eMaterialFeature:
                input( "settings", V::eSettings );
                FindNode( id )->mBooleanValue = true;
                output( V::eSettings );
                break;
            case N::eBool:
                output( V::eBool );
                break;
            case N::eInt:
                output( V::eInt );
                break;
            case N::eFloat:
                output( V::eFloat );
                break;
            case N::eFloat2:
                output( V::eFloat2 );
                break;
            case N::eFloat3:
                output( V::eFloat3 );
                break;
            case N::eFloat4:
                output( V::eFloat4 );
                break;
            case N::eColor3:
                output( V::eColor3 );
                break;
            case N::eColor4:
                output( V::eColor4 );
                break;
            case N::eReroute:
                input( "in", valueType, {}, true );
                output( valueType );
                break;
            case N::eTextureCube:
                input( "direction", V::eFloat3 );
                output( valueType );
                break;
            case N::eTexture2D:
                input( "texcoord", V::eFloat2 );
                output( valueType );
                break;
            case N::eWorldPosition:
            case N::eWorldNormal:
            case N::eTangent:
            case N::eSceneNormal:
                output( V::eFloat3 );
                break;
            case N::eVertexColor:
            case N::eParticleColor:
            case N::eSceneColor:
                output( V::eColor3 );
                break;
            case N::eDensity:
            case N::eHeight:
            case N::eParticleAge:
            case N::eSceneDepth:
                output( V::eFloat );
                break;
            case N::eScreenUV:
                output( V::eFloat2 );
                break;
            case N::eNormalMap:
                input( "in", V::eFloat3, core::float4{ .5f, .5f, 1, 0 } );
                input( "scale", V::eFloat, core::float4{ 1 } );
                output( V::eFloat3 );
                break;
            case N::eStandardSurface:
                input( "base_color", V::eColor3, core::float4{ .8f } );
                input( "metalness", V::eFloat );
                input( "specular_roughness", V::eFloat, core::float4{ .5f } );
                input( "emission", V::eFloat );
                input( "emission_color", V::eColor3, core::float4{ 1 } );
                input( "opacity", V::eColor3, core::float4{ 1 } );
                input( "normal", V::eFloat3 );
                output( V::eSurface );
                break;
            case N::eSurfaceOutput:
                input( "surfaceshader", V::eSurface, {}, true );
                break;
            case N::eColorOutput:
            case N::ePostProcessOutput:
            case N::eParticleOutput:
                input( "color", V::eColor3, {}, true );
                input( "opacity", V::eFloat, core::float4{ 1 } );
                if ( GetDomain() == MaterialGraphDomain::eVolume ) {
                    input( "density", V::eFloat, core::float4{ 1 } );
                }
                break;
            case N::eClamp:
                input( "in", valueType );
                input( "low", valueType );
                input( "high", valueType, core::float4{ 1 } );
                output( valueType );
                break;
            case N::eLerp:
                input( "bg", valueType );
                input( "fg", valueType, core::float4{ 1 } );
                input( "mix", V::eFloat, core::float4{ .5f } );
                output( valueType );
                break;
            default:
                input( "in1", valueType );
                input( "in2", valueType, core::float4{ 1 } );
                output( valueType );
                break;
        }

        return id;
    }

    auto MaterialGraph::AddInputPin( NodeID node, eastl::string_view name, V type ) -> PinID {
        auto* target{ FindNode( node ) };

        if ( !target ) {
            return kInvalidPinID;
        }

        const auto id{ mNextPinID++ };
        target->mInputs.push_back( { id, node, eastl::string{ name }, type, PinDirection::eInput } );
        return id;
    }

    auto MaterialGraph::AddOutputPin( NodeID node, eastl::string_view name, V type ) -> PinID {
        auto* target{ FindNode( node ) };

        if ( !target ) {
            return kInvalidPinID;
        }

        const auto id{ mNextPinID++ };
        target->mOutputs.push_back( { id, node, eastl::string{ name }, type, PinDirection::eOutput } );
        return id;
    }

    auto MaterialGraph::CanConnect( V source, V destination ) -> bool {
        if ( source == V::eUnknown || destination == V::eUnknown ) {
            return false;
        }

        return source == destination || ( Components( source ) && Components( destination ) &&
                                            ( Components( source ) == Components( destination ) || source == V::eFloat ) );
    }

    auto MaterialGraph::CanConnect( PinID source, PinID destination ) const -> bool {
        const auto* from{ FindPin( source ) };
        const auto* to{ FindPin( destination ) };

        if ( !from || !to || from->mDirection != PinDirection::eOutput || to->mDirection != PinDirection::eInput || !CanConnect( from->mType, to->mType ) ) {
            return false;
        }
        // Walk downstream from the destination: connecting back to the source would create a cycle.
        eastl::vector<NodeID> pending{ to->mNodeID };
        eastl::unordered_set<NodeID> visited{};

        while ( !pending.empty() ) {
            const auto node{ pending.back() };
            pending.pop_back();

            if ( node == from->mNodeID ) {
                return false;
            }

            if ( !visited.insert( node ).second ) {
                continue;
            }

            for ( const auto& link: mLinks ) {
                if ( link.mDestination == destination ) {
                    continue;
                }
                const auto* a{ FindPin( link.mSource ) };
                const auto* b{ FindPin( link.mDestination ) };

                if ( a && b && a->mNodeID == node ) {
                    pending.push_back( b->mNodeID );
                }
            }
        }

        return true;
    }

    auto MaterialGraph::Connect( PinID source, PinID destination ) -> LinkID {
        if ( !CanConnect( source, destination ) ) {
            return kInvalidLinkID;
        }

        for ( const auto& link: mLinks ) {
            if ( link.mSource == source && link.mDestination == destination ) {
                return link.mID;
            }
        }
        // One producer per input. Rewiring is atomic after validation.
        eastl::erase_if( mLinks, [destination]( const auto& link ) {
            return link.mDestination == destination;
        } );
        const auto id{ mNextLinkID++ };
        mLinks.push_back( { id, source, destination } );
        return id;
    }

    auto MaterialGraph::Disconnect( LinkID id ) -> void {
        eastl::erase_if( mLinks, [id]( const auto& link ) {
            return link.mID == id;
        } );
    }

    auto MaterialGraph::RemoveNode( NodeID id ) -> void {
        eastl::erase_if( mLinks, [&]( const auto& link ) {
            const auto* a{ FindPin( link.mSource ) };
            const auto* b{ FindPin( link.mDestination ) };
            return !a || !b || a->mNodeID == id || b->mNodeID == id;
        } );
        eastl::erase_if( mNodes, [id]( const auto& node ) {
            return node.mID == id;
        } );
    }

    auto MaterialGraph::Clear() -> void {
        mNodes.clear();
        mLinks.clear();
        mComments.clear();
    }

    auto MaterialGraph::InitializeDefault() -> void {
        if ( !mNodes.empty() ) {
            return;
        }

        const auto output{ AddNode( GetRules().mRequiredOutputNode ) };
        const auto source{ AddNode( GetRules().mDefaultSourceNode ) };
        FindNode( output )->mPosition = { GetRules().mRequiredOutputNode == N::eSurfaceOutput ? 820.0f : 440.0f, 60 };
        FindNode( source )->mPosition = { 30, 60 };
        FindNode( source )->mValue = core::float4{ 1 };
        Connect( FindNode( source )->mOutputs.front().mID, FindNode( output )->mInputs.front().mID );
        if ( GetDomain() == MaterialGraphDomain::eTerrain ) {
            const auto color{ AddNode( N::eSceneColor ) };
            FindNode( color )->mName = "Layer color";
            FindNode( color )->mPosition = { -250, 60 };
            Connect( FindNode( color )->mOutputs.front().mID, FindNode( source )->mInputs.front().mID );
        }
    }

    static auto FeatureName( const std::string& key ) -> eastl::string {
        eastl::string name{};
        for ( core::usize index{}; index < key.size(); ++index ) {
            const auto character{ key[index] };
            if ( index && character >= 'A' && character <= 'Z' && key[index - 1] >= 'a' && key[index - 1] <= 'z' ) {
                name += ' ';
            }
            name += character;
        }
        return name;
    }

    static auto SameMaterialProperty( const YAML::Node& value, const YAML::Node& fallback ) -> bool {
        if ( !value.IsDefined() || !fallback.IsDefined() ) {
            return value.IsDefined() == fallback.IsDefined();
        }
        if ( value.Type() != fallback.Type() || value.size() != fallback.size() ) {
            return false;
        }
        if ( value.IsScalar() ) {
            return value.Scalar() == fallback.Scalar();
        }
        if ( value.IsMap() ) {
            for ( const auto& property: value ) {
                if ( !SameMaterialProperty( property.second, fallback[property.first.as<std::string>()] ) ) {
                    return false;
                }
            }
        }
        else if ( value.IsSequence() ) {
            for ( core::usize index{}; index < value.size(); ++index ) {
                if ( !SameMaterialProperty( value[index], fallback[index] ) ) {
                    return false;
                }
            }
        }
        return true;
    }

    static auto ConfiguredMaterialProperties( const YAML::Node& properties, const YAML::Node& defaults, bool includeDefaults ) -> YAML::Node {
        YAML::Node configured{ YAML::NodeType::Map };
        for ( const auto& property: properties ) {
            const auto key{ property.first.as<std::string>() };
            if ( key == "Graph" || key == "Name" ||
                ( !includeDefaults && key == "TexturePath" && properties["Texture"] ) ) {
                continue;
            }
            const auto value{ property.second };
            const auto fallback{ defaults[key] };
            const core::cstr identity{ key == "Textures" ? "Map" : key == "TextureTransforms" ? "Type" : key == "Images" ? "Face" : nullptr };
            if ( identity && value.IsSequence() && !includeDefaults ) {
                for ( const auto& record: value ) {
                    if ( key != "TextureTransforms" && !record["Present"].as<bool>( true ) ) {
                        continue;
                    }
                    YAML::Node original{};
                    for ( const auto& candidate: fallback ) {
                        if ( candidate[identity].as<core::i32>() == record[identity].as<core::i32>() ) {
                            original.reset( candidate );
                            break;
                        }
                    }
                    if ( !SameMaterialProperty( record, original ) ) {
                        configured[key].push_back( YAML::Clone( record ) );
                    }
                }
            }
            else if ( includeDefaults || !SameMaterialProperty( value, fallback ) ) {
                // A configured feature retains its full controls. Only unused feature
                // blocks/slots disappear; authored inactive presets are still retained.
                configured[key] = YAML::Clone( value );
            }
        }
        return configured;
    }

    auto MaterialGraph::InitializeFromMaterial( const YAML::Node& properties, const YAML::Node& defaults, bool includeDefaults ) -> void {
        if ( !mNodes.empty() ) {
            return;
        }

        const auto source{ AddNode( N::eBuiltInMaterial ) };
        auto fallback{ YAML::Clone( defaults ) };
        fallback.remove( "Name" );
        fallback.remove( "Graph" );
        FindNode( source )->mProperties = YAML::Dump( fallback ).c_str();
        PinID previous{ kInvalidPinID };
        core::usize index{};
        const auto append{ [&]( eastl::string_view name, const YAML::Node& values ) {
            const auto feature{ AddNode( N::eMaterialFeature ) };
            auto* node{ FindNode( feature ) };
            node->mName = name;
            node->mProperties = YAML::Dump( values ).c_str();
            node->mPosition = { core::as<float>( index / 8 ) * 360.0f, core::as<float>( index % 8 ) * 180.0f };
            if ( previous != kInvalidPinID ) {
                Connect( previous, node->mInputs.front().mID );
            }
            previous = node->mOutputs.front().mID;
            ++index;
        } };
        YAML::Node factors{};
        constexpr core::cstr mapNames[]{ "Diffuse", "Base color", "Normal", "Metallic", "Roughness",
            "Metallic / roughness", "Ambient occlusion", "Emissive", "Specular / glossiness",
            "Clearcoat normal", "Height", "Sheen color", "Sheen roughness", "Specular strength",
            "Specular color", "Iridescence", "Iridescence thickness" };
        const auto configured{ ConfiguredMaterialProperties( properties, defaults, includeDefaults ) };
        for ( const auto& property: configured ) {
            const auto key{ property.first.as<std::string>() };
            if ( key == "Graph" || key == "Name" ) {
                continue;
            }
            if ( key == "Textures" ) {
                for ( const auto& image: property.second ) {
                    YAML::Node value{};
                    value[key].push_back( YAML::Clone( image ) );
                    const auto map{ image["Map"].as<core::usize>() };
                    const eastl::string name{ map < std::size( mapNames ) ? eastl::string{ mapNames[map] } + " texture" : "Texture" };
                    append( name, value );
                }
            }
            else if ( property.second.IsMap() || key == "TextureTransforms" || key == "Images" || key == "TexturePath" ) {
                YAML::Node value{};
                value[key] = YAML::Clone( property.second );
                append( FeatureName( key ), value );
            }
            else {
                factors[key] = YAML::Clone( property.second );
            }
        }
        if ( factors.size() ) {
            append( "Material factors", factors );
        }

        const float outputX{ core::as<float>( ( index + 7 ) / 8 ) * 360.0f };
        FindNode( source )->mPosition = { outputX, 60.0f };
        if ( previous != kInvalidPinID ) {
            Connect( previous, FindNode( source )->mInputs.front().mID );
        }
        const auto output{ AddNode( GetRules().mRequiredOutputNode ) };
        FindNode( output )->mPosition = { outputX + 360.0f, 60.0f };
        Connect( FindNode( source )->mOutputs.front().mID, FindNode( output )->mInputs.front().mID );
    }

    auto MaterialGraph::RemoveReconstructedDefaults() -> void {
        if ( mNodes.empty() || !mComments.empty() || mNodes.front().mType != N::eBuiltInMaterial ) {
            return;
        }
        const auto compiled{ MaterialGraphCompiler{}.Compile( *this ) };
        if ( !compiled.mSuccess || compiled.mProgram.mProperties.empty() ) {
            return;
        }
        const auto defaults{ YAML::Load( mNodes.front().mProperties.c_str() ) };
        const auto properties{ YAML::Load( compiled.mProgram.mProperties.c_str() ) };
        auto complete{ CreateEmpty() };
        complete->InitializeFromMaterial( properties, defaults, true );
        if ( mNodes.size() != complete->mNodes.size() || mLinks.size() != complete->mLinks.size() ) {
            return;
        }
        // Match the old reconstruction exactly except for layout. A hand-authored
        // expression, renamed/preserved node, or altered chain must not be rebuilt.
        for ( core::usize index{}; index < mNodes.size(); ++index ) {
            const auto& current{ mNodes[index] };
            const auto& expected{ complete->mNodes[index] };
            if ( current.mID != expected.mID || current.mType != expected.mType || current.mName != expected.mName ||
                current.mBooleanValue != expected.mBooleanValue || current.mValue != expected.mValue ||
                current.mTexturePath != expected.mTexturePath ||
                ( !current.mProperties.empty() && !SameMaterialProperty( YAML::Load( current.mProperties.c_str() ),
                    YAML::Load( expected.mProperties.c_str() ) ) ) ) {
                return;
            }
        }
        for ( core::usize index{}; index < mLinks.size(); ++index ) {
            if ( mLinks[index].mSource != complete->mLinks[index].mSource ||
                mLinks[index].mDestination != complete->mLinks[index].mDestination ) {
                return;
            }
        }
        auto sparse{ CreateEmpty() };
        sparse->InitializeFromMaterial( properties, defaults );
        bool reduced{ sparse->mNodes.size() != mNodes.size() };
        if ( !reduced ) {
            for ( core::usize index{}; index < mNodes.size(); ++index ) {
                if ( !mNodes[index].mProperties.empty() && !SameMaterialProperty( YAML::Load( mNodes[index].mProperties.c_str() ),
                    YAML::Load( sparse->mNodes[index].mProperties.c_str() ) ) ) {
                    reduced = true;
                    break;
                }
            }
        }
        if ( !reduced ) {
            return;
        }
        mNodes = eastl::move( sparse->mNodes );
        mLinks = eastl::move( sparse->mLinks );
        mNextNodeID = sparse->mNextNodeID;
        mNextPinID = sparse->mNextPinID;
        mNextLinkID = sparse->mNextLinkID;
        // Publication remains explicit: the owning material applies the reduced
        // document through the same transactional native-property path as edits.
    }

    auto MaterialGraph::UpdateMaterialProperties( const YAML::Node& properties ) -> void {
        for ( auto& node: mNodes ) {
            if ( node.mType != N::eMaterialFeature || !node.mBooleanValue || node.mProperties.empty() ) {
                continue;
            }
            auto values{ YAML::Load( node.mProperties.c_str() ) };
            for ( const auto& value: values ) {
                const auto key{ value.first.as<std::string>() };
                if ( const auto current{ properties[key] } ) {
                    const core::cstr identity{ key == "Textures" ? "Map" : key == "TextureTransforms" ? "Type" : key == "Images" ? "Face" : nullptr };
                    if ( identity && value.second.IsSequence() ) {
                        for ( YAML::Node record: value.second ) {
                            for ( const auto& candidate: current ) {
                                if ( record[identity].as<core::i32>() == candidate[identity].as<core::i32>() ) {
                                    record = YAML::Clone( candidate );
                                    break;
                                }
                            }
                        }
                    }
                    else {
                        values[key] = YAML::Clone( current );
                    }
                }
            }
            node.mProperties = YAML::Dump( values ).c_str();
        }

        const auto source{ eastl::find_if( mNodes.begin(), mNodes.end(), []( const auto& node ) {
            return node.mType == N::eBuiltInMaterial;
        } ) };
        if ( source == mNodes.end() ) {
            return;
        }
        const auto sourceID{ source->mID };
        const auto input{ source->mInputs.front().mID };
        const auto defaults{ YAML::Load( source->mProperties.c_str() ) };
        auto configured{ CreateEmpty() };
        configured->InitializeFromMaterial( properties, defaults );
        for ( const auto& candidate: configured->mNodes ) {
            if ( candidate.mType != N::eMaterialFeature ) {
                continue;
            }
            auto missing{ YAML::Load( candidate.mProperties.c_str() ) };
            for ( const auto& current: mNodes ) {
                if ( current.mType != N::eMaterialFeature ) {
                    continue;
                }
                const auto existing{ YAML::Load( current.mProperties.c_str() ) };
                for ( const auto& property: existing ) {
                    const auto key{ property.first.as<std::string>() };
                    if ( !missing[key] ) {
                        continue;
                    }
                    const core::cstr identity{ key == "Textures" ? "Map" : key == "TextureTransforms" ? "Type" : key == "Images" ? "Face" : nullptr };
                    if ( identity && missing[key].IsSequence() ) {
                        YAML::Node remaining{ YAML::NodeType::Sequence };
                        for ( const auto& record: missing[key] ) {
                            const bool found{ eastl::any_of( property.second.begin(), property.second.end(), [&]( const auto& original ) {
                                return original[identity].template as<core::i32>() == record[identity].as<core::i32>();
                            } ) };
                            if ( !found ) {
                                remaining.push_back( YAML::Clone( record ) );
                            }
                        }
                        if ( remaining.size() ) {
                            missing[key] = remaining;
                        }
                        else {
                            missing.remove( key );
                        }
                    }
                    else {
                        missing.remove( key );
                    }
                }
            }
            if ( !missing.size() ) {
                continue;
            }
            const auto group{ eastl::find_if( mNodes.begin(), mNodes.end(), [&]( const auto& node ) {
                return node.mType == N::eMaterialFeature && node.mBooleanValue && node.mName == candidate.mName;
            } ) };
            if ( group != mNodes.end() ) {
                auto values{ YAML::Load( group->mProperties.c_str() ) };
                for ( const auto& property: missing ) {
                    const auto key{ property.first.as<std::string>() };
                    if ( property.second.IsSequence() && values[key].IsSequence() ) {
                        for ( const auto& record: property.second ) {
                            values[key].push_back( YAML::Clone( record ) );
                        }
                    }
                    else {
                        values[key] = YAML::Clone( property.second );
                    }
                }
                group->mProperties = YAML::Dump( values ).c_str();
                continue;
            }
            PinID previous{ kInvalidPinID };
            for ( const auto& link: mLinks ) {
                if ( link.mDestination == input ) {
                    previous = link.mSource;
                    break;
                }
            }
            core::float2 position{ FindNode( sourceID )->mPosition - core::float2{ 520.0f, 0.0f } };
            for ( const auto& current: mNodes ) {
                if ( current.mType == N::eMaterialFeature ) {
                    position.y = glm::max( position.y, current.mPosition.y + 480.0f );
                }
            }
            const auto added{ AddNode( N::eMaterialFeature ) };
            auto* node{ FindNode( added ) };
            node->mName = candidate.mName;
            node->mPosition = position;
            node->mProperties = YAML::Dump( missing ).c_str();
            if ( previous != kInvalidPinID ) {
                Connect( previous, node->mInputs.front().mID );
            }
            Connect( node->mOutputs.front().mID, input );
        }
    }

    auto MaterialGraph::AddComment( eastl::string_view name, core::float2 position ) -> NodeID {
        const auto id{ mNextNodeID++ };
        mComments.push_back( { id, eastl::string{ name }, position } );
        return id;
    }

    auto MaterialGraph::RemoveComment( NodeID id ) -> void {
        eastl::erase_if( mComments, [id]( const auto& comment ) {
            return comment.mID == id;
        } );
    }

    auto MaterialGraph::Validate() const -> eastl::vector<eastl::string> {
        eastl::vector<eastl::string> errors{};
        const auto& rules{ GetRules() };
        core::usize outputs{};
        auto schema{ CreateEmpty() };
        eastl::unordered_set<NodeID> nodes{};
        eastl::unordered_set<PinID> pins{};
        eastl::unordered_set<PinID> inputs{};

        for ( const auto& node: mNodes ) {
            if ( !nodes.insert( node.mID ).second || node.mID == kInvalidNodeID ) {
                errors.push_back( "Duplicate or invalid node ID." );
            }

            if ( node.mType == rules.mRequiredOutputNode ) {
                ++outputs;
            }

            if ( eastl::find( rules.mAllowedNodes.begin(), rules.mAllowedNodes.end(), node.mType ) == rules.mAllowedNodes.end() ) {
                errors.push_back( "Node is not allowed in this domain." );
            }

            schema->Clear();
            const auto schemaID{ schema->AddNode( node.mType, node.mValueType ) };

            if ( const auto* expected{ schema->FindNode( schemaID ) } ) {
                const auto matches{ []( const auto& actual, const auto& definition ) {
                    if ( actual.size() != definition.size() ) {
                        return false;
                    }

                    for ( core::usize i{}; i < actual.size(); ++i ) {
                        if ( actual[i].mName != definition[i].mName || actual[i].mType != definition[i].mType || actual[i].mDirection != definition[i].mDirection || actual[i].mRequired != definition[i].mRequired ) {
                            return false;
                        }
                    }

                    return true;
                } };

                if ( !matches( node.mInputs, expected->mInputs ) || !matches( node.mOutputs, expected->mOutputs ) ) {
                    errors.push_back( "Node pin schema does not match its type." );
                }
            }
            else {
                errors.push_back( "Node value type is not supported." );
            }

            for ( const auto* list: { &node.mInputs, &node.mOutputs } ) {
                for ( const auto& pin: *list ) {
                    if ( !pins.insert( pin.mID ).second || pin.mNodeID != node.mID || pin.mID == kInvalidPinID ) {
                        errors.push_back( "Invalid pin identity." );
                    }

                    if ( pin.mRequired && eastl::none_of( mLinks.begin(), mLinks.end(), [&]( const auto& link ) {
                        return link.mDestination == pin.mID;
                    } ) ) {
                        errors.push_back( eastl::string{ "Required input is disconnected: " } + node.mName + "." + pin.mName );
                    }
                }
            }
        }

        if ( outputs != 1 ) {
            errors.push_back( "Graph requires exactly one domain output." );
        }

        for ( const auto& link: mLinks ) {
            if ( !CanConnect( link.mSource, link.mDestination ) ) {
                errors.push_back( "Invalid connection or cycle." );
            }

            if ( !inputs.insert( link.mDestination ).second ) {
                errors.push_back( "An input has multiple producers." );
            }
        }

        return errors;
    }

    auto MaterialGraph::Serialize() const -> YAML::Node {
        YAML::Node data{};
        data["Version"] = 1;
        data["Domain"] = static_cast<core::u32>( mDomain );

        for ( const auto& node: mNodes ) {
            YAML::Node n{};
            n["Inputs"] = YAML::Node{ YAML::NodeType::Sequence };
            n["ID"] = node.mID;
            n["Type"] = static_cast<core::u32>( node.mType );
            n["ValueType"] = static_cast<core::u32>( node.mValueType );
            n["Name"] = node.mName.c_str();
            n["Integer"] = node.mIntegerValue;
            n["Boolean"] = node.mBooleanValue;
            n["X"] = node.mPosition.x;
            n["Y"] = node.mPosition.y;

            if ( !node.mProperties.empty() ) {
                n["Properties"] = YAML::Load( node.mProperties.c_str() );
            }

            if ( !node.mTexturePath.empty() ) {
                n["TexturePath"] = node.mTexturePath.c_str();
            }

            for ( core::i32 i{}; i < 4; ++i ) {
                n["Value"].push_back( node.mValue[i] );
            }

            for ( const auto& pin: node.mInputs ) {
                YAML::Node p{};

                for ( core::i32 i{}; i < 4; ++i ) {
                    p.push_back( pin.mValue[i] );
                }

                n["Inputs"].push_back( p );
            }

            data["Nodes"].push_back( n );
        }

        for ( const auto& link: mLinks ) {
            const auto* a{ FindPin( link.mSource ) };
            const auto* b{ FindPin( link.mDestination ) };

            if ( !a || !b ) {
                continue;
            }

            YAML::Node l{};
            l["From"] = a->mNodeID;
            l["Output"] = a->mName.c_str();
            l["To"] = b->mNodeID;
            l["Input"] = b->mName.c_str();
            data["Links"].push_back( l );
        }

        for ( const auto& comment: mComments ) {
            YAML::Node c{};
            c["Name"] = comment.mName.c_str();
            c["X"] = comment.mPosition.x;
            c["Y"] = comment.mPosition.y;
            c["Width"] = comment.mSize.x;
            c["Height"] = comment.mSize.y;
            data["Comments"].push_back( c );
        }

        return data;
    }

    auto MaterialGraph::Deserialize( const YAML::Node& data ) -> void {
        if ( data["Version"].as<core::u32>( 0 ) != 1 || data["Domain"].as<core::u32>() != static_cast<core::u32>( mDomain ) ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid material graph version or domain." );
        }

        auto next{ CreateEmpty() };
        eastl::vector<eastl::pair<NodeID, NodeID>> remap{};
        const auto scalar{ []( const YAML::Node& value ) {
            const auto f{ value.as<core::f32>() };
            return f;
        } };

        for ( const auto& n: data["Nodes"] ) {
            const auto old{ n["ID"].as<NodeID>() };

            if ( eastl::any_of( remap.begin(), remap.end(), [old]( const auto& pair ) {
                return pair.first == old;
            } ) ) {
                MKT_THROW_RUNTIME_ERROR( "Duplicate graph node ID." );
            }

            const auto id{ next->AddNode( static_cast<N>( n["Type"].as<core::u16>() ), static_cast<V>( n["ValueType"].as<core::u8>( 0 ) ) ) };

            if ( id == kInvalidNodeID ) {
                MKT_THROW_RUNTIME_ERROR( "Illegal graph node." );
            }

            remap.push_back( { old, id } );

            auto* node{ next->FindNode( id ) };
            node->mName = n["Name"].as<std::string>().c_str();
            node->mIntegerValue = n["Integer"].as<core::i32>( 0 );
            node->mBooleanValue = n["Boolean"].as<bool>( false );
            node->mPosition = { scalar( n["X"] ), scalar( n["Y"] ) };
            node->mTexturePath = n["TexturePath"].as<std::string>( "" ).c_str();
            if ( n["Properties"] ) {
                node->mProperties = YAML::Dump( n["Properties"] ).c_str();
            }

            if ( n["Value"].size() != 4 || n["Inputs"].size() != node->mInputs.size() ) {
                MKT_THROW_RUNTIME_ERROR( "Invalid graph node values." );
            }

            for ( core::i32 i{}; i < 4; ++i ) {
                node->mValue[i] = scalar( n["Value"][i] );
            }

            for ( core::usize p{}; p < node->mInputs.size(); ++p ) {
                if ( n["Inputs"][p].size() != 4 ) {
                    MKT_THROW_RUNTIME_ERROR( "Invalid pin value." );
                }

                for ( core::i32 i{}; i < 4; ++i ) {
                    node->mInputs[p].mValue[i] = scalar( n["Inputs"][p][i] );
                }
            }
        }

        const auto pin{ [&]( const YAML::Node& id, const YAML::Node& name, bool output ) -> PinID {
            const auto old{ id.as<NodeID>() };

            for ( const auto& pair: remap ) {
                if ( pair.first == old ) {
                    const auto* node{ next->FindNode( pair.second ) };

                    for ( const auto& p: output ? node->mOutputs : node->mInputs ) {
                        if ( p.mName == name.as<std::string>().c_str() ) {
                            return p.mID;
                        }
                    }
                }
            }

            return kInvalidPinID;
        } };

        eastl::unordered_set<PinID> connected{};

        for ( const auto& l: data["Links"] ) {
            const auto a{ pin( l["From"], l["Output"], true ) };
            const auto b{ pin( l["To"], l["Input"], false ) };

            if ( !connected.insert( b ).second || next->Connect( a, b ) == kInvalidLinkID ) {
                MKT_THROW_RUNTIME_ERROR( "Invalid graph connection." );
            }
        }

        for ( const auto& c: data["Comments"] ) {
            next->AddComment( c["Name"].as<std::string>().c_str(), { scalar( c["X"] ), scalar( c["Y"] ) } );
            next->mComments.back().mSize = { scalar( c["Width"] ), scalar( c["Height"] ) };
        }

        mNodes = eastl::move( next->mNodes );
        mLinks = eastl::move( next->mLinks );
        mComments = eastl::move( next->mComments );
        mNextNodeID = next->mNextNodeID;
        mNextPinID = next->mNextPinID;
        mNextLinkID = next->mNextLinkID;
        // Loading an authored graph also publishes its runtime representation.
        // Incomplete documents remain editable; they keep the material fallback.
        eastl::vector<eastl::string> diagnostics{};
        ( void )Apply( diagnostics );
    }


}
