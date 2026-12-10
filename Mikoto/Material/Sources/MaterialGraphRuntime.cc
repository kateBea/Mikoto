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

#include <cstring>

#include <EASTL/algorithm.h>
#include <EASTL/unordered_map.h>

#include <Core/Exception.hh>
#include <Material/MaterialGraph.hh>

namespace mikoto::material {
    using Op = MaterialGraphOperation;
    using Output = MaterialGraphOutput;
    using NodeType = MaterialNodeType;

    struct GraphExpression {
        bool mConstant{};
        core::float4 mValue{};
        core::u32 mStackSize{ 1 };
        eastl::vector<MaterialGraphInstruction> mCode{};
    };

    struct DepthScope {
        core::u32& mDepth;
        ~DepthScope();
    };

    DepthScope::~DepthScope() {
        --mDepth;
    }

    class GraphProgramBuilder final {
    public:
        explicit GraphProgramBuilder( const MaterialGraph& graph );
        auto Build() -> MaterialGraphProgram;

    private:
        auto GetInput( const MaterialPin& pin ) -> GraphExpression;
        auto GetNativeProperties( const MaterialNode& node ) -> void;
        auto GetValue( const MaterialNode& node ) -> GraphExpression;
        auto Store( const MaterialPin& pin, Output output ) -> void;
        auto Combine( Op operation, eastl::vector<GraphExpression> inputs ) -> GraphExpression;

        const MaterialGraph& mGraph;
        MaterialGraphProgram mProgram{};
        core::u32 mDepth{};
        NodeID mNativeSource{ kInvalidNodeID };
        eastl::unordered_map<PinID, PinID> mConnections{};
    };

    static auto Bit( Output output ) -> core::u32 {
        return 1u << core::as<core::u32>( output );
    }

    auto MaterialGraphProgram::GetValue( Output output, core::float4 fallback ) const -> core::float4 {
        return IsConstant( output ) ? mHeader.mValues[core::as<core::u32>( output )] : fallback;
    }

    auto MaterialGraphProgram::HasOutput( Output output ) const -> bool {
        return ( mHeader.mOptions.y & Bit( output ) ) != 0;
    }

    auto MaterialGraphProgram::IsConstant( Output output ) const -> bool {
        return ( mHeader.mOptions.z & Bit( output ) ) != 0;
    }

    auto MaterialGraphProgram::IsConnected( Output output ) const -> bool {
        return ( mHeader.mOptions.w & Bit( output ) ) != 0;
    }

    auto MaterialGraphProgram::operator==( const MaterialGraphProgram& other ) const -> bool {
        return mHeader.mOptions == other.mHeader.mOptions && mHeader.mValues == other.mHeader.mValues &&
            mProperties == other.mProperties && mTextures == other.mTextures && mInstructions.size() == other.mInstructions.size() &&
            ( mInstructions.empty() || std::memcmp( mInstructions.data(), other.mInstructions.data(),
                mInstructions.size() * sizeof( MaterialGraphInstruction ) ) == 0 );
    }

    auto MaterialGraphProgram::GetBinding() const -> MaterialGraphBinding {
        const auto color{ GetValue( Output::eColor, core::float4{ 1.0f } ) };
        const auto opacity{ GetValue( Output::eOpacity, core::float4{ 1.0f } ) };
        // Surface opacity is authored as RGB; scalar coverage uses its average.
        const float coverage{ ( opacity.x + opacity.y + opacity.z ) / 3.0f };
        return {
            .mConstantMask = mHeader.mOptions.z,
            .mConnectedMask = mHeader.mOptions.w,
            .mColorOpacity = core::float4{ core::float3{ color }, coverage },
            .mSurface = core::float4{ GetValue( Output::eMetallic, {} ).x,
                GetValue( Output::eRoughness, core::float4{ 1.0f } ).x,
                GetValue( Output::eEmissionStrength, {} ).x,
                GetValue( Output::eDensity, core::float4{ 1.0f } ).x },
            .mEmission = GetValue( Output::eEmissionColor, {} ),
            .mNormal = GetValue( Output::eNormal, {} ),
        };
    }

    GraphProgramBuilder::GraphProgramBuilder( const MaterialGraph& graph )
        : mGraph{ graph } {
        for ( const auto& link: graph.GetLinks() ) {
            mConnections.emplace( link.mDestination, link.mSource );
        }
    }

    static auto Literal( core::float4 value ) -> GraphExpression {
        return { .mConstant = true, .mValue = value };
    }

    static auto Semantic( Op operation ) -> GraphExpression {
        GraphExpression expression{};
        expression.mCode.push_back( { .mOperation = core::uint4{ core::as<core::u32>( operation ), 0, 0, 0 } } );
        return expression;
    }

    static auto Fold( Op operation, const eastl::vector<GraphExpression>& inputs ) -> core::float4 {
        const auto a{ inputs[0].mValue };
        const auto b{ inputs[1].mValue };
        switch ( operation ) {
            case Op::eAdd:
                return a + b;
            case Op::eSubtract:
                return a - b;
            case Op::eMultiply:
                return a * b;
            case Op::eDivide:
                return a / b;
            case Op::ePower:
                return glm::pow( a, b );
            case Op::eClamp:
                return glm::clamp( a, b, inputs[2].mValue );
            case Op::eLerp:
                return glm::mix( a, b, inputs[2].mValue.x );
            default:
                MKT_THROW_RUNTIME_ERROR( "Unsupported constant material operation." );
        }
    }

    auto GraphProgramBuilder::Combine( Op operation, eastl::vector<GraphExpression> inputs ) -> GraphExpression {
        if ( operation != Op::eNormalMap && eastl::all_of( inputs.begin(), inputs.end(), []( const auto& value ) {
            return value.mConstant;
        } ) ) {
            return Literal( Fold( operation, inputs ) );
        }
        GraphExpression expression{};
        core::u32 occupied{};
        for ( auto& input: inputs ) {
            expression.mStackSize = glm::max( expression.mStackSize, occupied + input.mStackSize );
            if ( input.mConstant ) {
                expression.mCode.push_back( {
                    .mOperation = core::uint4{ core::as<core::u32>( Op::eLiteral ), 0, 0, 0 },
                    .mValue = input.mValue,
                } );
            }
            else {
                if ( expression.mCode.size() + input.mCode.size() >= kMaterialGraphMaxInstructions ) {
                    MKT_THROW_RUNTIME_ERROR( "Material expression exceeds the runtime instruction limit." );
                }
                expression.mCode.insert( expression.mCode.end(), input.mCode.begin(), input.mCode.end() );
            }
            ++occupied;
        }
        expression.mCode.push_back( { .mOperation = core::uint4{ core::as<core::u32>( operation ), 0, 0, 0 } } );
        return expression;
    }

    auto GraphProgramBuilder::GetInput( const MaterialPin& pin ) -> GraphExpression {
        if ( const auto found{ mConnections.find( pin.mID ) }; found != mConnections.end() ) {
            const auto* source{ mGraph.FindPin( found->second ) };
            return GetValue( *mGraph.FindNode( source->mNodeID ) );
        }
        if ( ( pin.mName == "texcoord" ) ) {
            return Semantic( Op::eUV );
        }
        if ( pin.mName == "direction" || pin.mName == "normal" ) {
            return Semantic( Op::eWorldNormal );
        }
        return Literal( pin.mType == MaterialValueType::eFloat ? core::float4{ pin.mValue.x } : pin.mValue );
    }

    auto GraphProgramBuilder::GetValue( const MaterialNode& node ) -> GraphExpression {
        constexpr core::u32 maximumExpressionDepth{ 256 };
        if ( mDepth >= maximumExpressionDepth ) {
            MKT_THROW_RUNTIME_ERROR( "Material expression is too deeply nested." );
        }
        // The helper's lifetime covers recursion, including exception unwinding.
        ++mDepth;
        DepthScope depth{ mDepth };
        const auto input{ [&]( core::usize index ) {
            return GetInput( node.mInputs[index] );
        } };
        switch ( node.mType ) {
            case NodeType::eBuiltInMaterial:
                GetNativeProperties( node );
                return Semantic( Op::eInputColor );
            case NodeType::eReroute:
                return input( 0 );
            case NodeType::eBool:
                return Literal( core::float4{ node.mBooleanValue ? 1.0f : 0.0f } );
            case NodeType::eInt:
                return Literal( core::float4{ core::as<float>( node.mIntegerValue ) } );
            case NodeType::eFloat:
                return Literal( core::float4{ node.mValue.x } );
            case NodeType::eFloat2:
            case NodeType::eFloat3:
            case NodeType::eFloat4:
            case NodeType::eColor3:
            case NodeType::eColor4:
                return Literal( node.mValue );
            case NodeType::eAdd:
                return Combine( Op::eAdd, { input( 0 ), input( 1 ) } );
            case NodeType::eSubtract:
                return Combine( Op::eSubtract, { input( 0 ), input( 1 ) } );
            case NodeType::eMultiply:
                return Combine( Op::eMultiply, { input( 0 ), input( 1 ) } );
            case NodeType::eDivide:
                return Combine( Op::eDivide, { input( 0 ), input( 1 ) } );
            case NodeType::ePower:
                return Combine( Op::ePower, { input( 0 ), input( 1 ) } );
            case NodeType::eClamp:
                return Combine( Op::eClamp, { input( 0 ), input( 1 ), input( 2 ) } );
            case NodeType::eLerp:
                return Combine( Op::eLerp, { input( 0 ), input( 1 ), input( 2 ) } );
            case NodeType::eNormalMap:
                return Combine( Op::eNormalMap, { input( 0 ), input( 1 ) } );
            case NodeType::eWorldPosition:
                return Semantic( Op::eWorldPosition );
            case NodeType::eWorldNormal:
            case NodeType::eSceneNormal:
                return Semantic( Op::eWorldNormal );
            case NodeType::eTangent:
                return Semantic( Op::eTangent );
            case NodeType::eVertexColor:
                return Semantic( Op::eVertexColor );
            case NodeType::eSceneColor:
            case NodeType::eParticleColor:
                return Semantic( Op::eInputColor );
            case NodeType::eSceneDepth:
                return Semantic( Op::eDepth );
            case NodeType::eParticleAge:
                return Semantic( Op::eParticleAge );
            case NodeType::eDensity:
                return Semantic( Op::eDensity );
            case NodeType::eHeight:
                return Semantic( Op::eHeight );
            case NodeType::eScreenUV:
                return Semantic( Op::eUV );
            case NodeType::eTexture2D:
            case NodeType::eTextureCube: {
                if ( node.mTexturePath.empty() ) {
                    MKT_THROW_RUNTIME_ERROR( string::Format( "Texture node '{}' needs an image path.", node.mName ) );
                }
                auto expression{ input( 0 ) };
                if ( expression.mConstant ) {
                    expression.mCode.push_back( {
                        .mOperation = core::uint4{ core::as<core::u32>( Op::eLiteral ), 0, 0, 0 },
                        .mValue = expression.mValue,
                    } );
                    expression.mConstant = false;
                }
                // Texture-driven coordinates need the producer texture's
                // footprint too. Ordinary color-only samples keep one fetch.
                for ( auto& instruction: expression.mCode ) {
                    if ( instruction.mOperation.x == core::as<core::u32>( Op::eTexture2D ) ||
                         instruction.mOperation.x == core::as<core::u32>( Op::eTextureCube ) ) {
                        instruction.mOperation.w |= kMaterialGraphTextureGradientBit;
                    }
                }
                const filesystem::Path path{ node.mTexturePath };
                auto found{ eastl::find( mProgram.mTextures.begin(), mProgram.mTextures.end(), path ) };
                if ( found == mProgram.mTextures.end() ) {
                    mProgram.mTextures.push_back( path );
                    found = mProgram.mTextures.end() - 1;
                }
                expression.mCode.push_back( { .mOperation = core::uint4{
                    core::as<core::u32>( node.mType == NodeType::eTexture2D ? Op::eTexture2D : Op::eTextureCube ),
                    0, core::as<core::u32>( found - mProgram.mTextures.begin() ),
                    node.mOutputs.front().mType == MaterialValueType::eColor3 || node.mOutputs.front().mType == MaterialValueType::eColor4 ? kMaterialGraphColorTextureBit : 0u } } );
                return expression;
            }
            default:
                MKT_THROW_RUNTIME_ERROR( string::Format( "Node '{}' cannot produce a runtime value.", node.mName ) );
        }
    }

    auto GraphProgramBuilder::Store( const MaterialPin& pin, Output output ) -> void {
        const bool connected{ mConnections.contains( pin.mID ) };
        if ( output == Output::eNormal && !connected ) {
            return;
        }
        auto expression{ GetInput( pin ) };
        // The default color graph is an identity over the existing material.
        // It needs neither a GPU allocation nor an interpreter invocation.
        if ( output == Output::eColor && expression.mCode.size() == 1 &&
            expression.mCode.front().mOperation.x == core::as<core::u32>( Op::eInputColor ) ) {
            return;
        }
        // A connected literal normal is still a world-space shading override;
        // surface property blocks have no corresponding scalar texture factor.
        if ( output == Output::eNormal && expression.mConstant ) {
            expression.mCode.push_back( {
                .mOperation = core::uint4{ core::as<core::u32>( Op::eLiteral ), 0, 0, 0 },
                .mValue = expression.mValue,
            } );
            expression.mConstant = false;
        }
        const auto index{ core::as<core::u32>( output ) };
        mProgram.mHeader.mOptions.y |= Bit( output );
        if ( connected ) {
            mProgram.mHeader.mOptions.w |= Bit( output );
        }
        if ( expression.mConstant ) {
            mProgram.mHeader.mOptions.z |= Bit( output );
            mProgram.mHeader.mValues[index] = expression.mValue;
            return;
        }
        if ( expression.mStackSize > kMaterialGraphStackSize ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Expression for '{}' needs more than {} stack values. Split the expression into simpler material inputs.", pin.mName, kMaterialGraphStackSize ) );
        }
        for ( auto& instruction: expression.mCode ) {
            instruction.mOperation.y = index;
            mProgram.mInstructions.push_back( instruction );
        }
        mProgram.mInstructions.push_back( { .mOperation = core::uint4{ core::as<core::u32>( Op::eStore ), index, 0, 0 } } );
    }

    auto GraphProgramBuilder::GetNativeProperties( const MaterialNode& node ) -> void {
        if ( mNativeSource == node.mID ) {
            return;
        }
        if ( mNativeSource != kInvalidNodeID ) {
            MKT_THROW_RUNTIME_ERROR( "Only one built-in material may contribute native settings." );
        }
        mNativeSource = node.mID;
        auto properties{ YAML::Load( node.mProperties.c_str() ) };
        if ( !properties.IsMap() || properties["Graph"] || properties["Name"] ) {
            MKT_THROW_RUNTIME_ERROR( "Built-in material settings must be a map." );
        }
        eastl::vector<const MaterialNode*> features{};
        const MaterialNode* current{ &node };
        for ( ;; ) {
            const auto connection{ mConnections.find( current->mInputs.front().mID ) };
            if ( connection == mConnections.end() ) {
                break;
            }
            current = mGraph.FindNode( mGraph.FindPin( connection->second )->mNodeID );
            if ( current->mType == NodeType::eReroute ) {
                continue;
            }
            if ( current->mType != NodeType::eMaterialFeature ) {
                MKT_THROW_RUNTIME_ERROR( "Native settings require material feature nodes." );
            }
            features.push_back( current );
        }
        // Later overrides win. These are native feature parameters, not a second GPU material interpreter.
        for ( auto feature{ features.rbegin() }; feature != features.rend(); ++feature ) {
            if ( !( *feature )->mBooleanValue ) {
                continue;
            }
            const auto values{ YAML::Load( ( *feature )->mProperties.c_str() ) };
            if ( !values.IsMap() ) {
                MKT_THROW_RUNTIME_ERROR( "Material feature settings must be a map." );
            }
            for ( const auto& property: values ) {
                const auto key{ property.first.as<std::string>() };
                if ( key == "Graph" || key == "Name" ) {
                    MKT_THROW_RUNTIME_ERROR( "Feature nodes cannot replace the graph or material identity." );
                }
                const core::cstr identity{ key == "Textures" ? "Map" : key == "TextureTransforms" ? "Type" : key == "Images" ? "Face" : nullptr };
                if ( identity && property.second.IsSequence() ) {
                    for ( const auto& record: property.second ) {
                        bool replaced{};
                        for ( YAML::Node existing: properties[key] ) {
                            if ( existing[identity].as<core::i32>() == record[identity].as<core::i32>() ) {
                                existing = YAML::Clone( record );
                                replaced = true;
                                break;
                            }
                        }
                        if ( !replaced ) {
                            properties[key].push_back( YAML::Clone( record ) );
                        }
                    }
                }
                else {
                    properties[key] = YAML::Clone( property.second );
                }
            }
        }
        mProgram.mProperties = YAML::Dump( properties ).c_str();
    }

    auto GraphProgramBuilder::Build() -> MaterialGraphProgram {
        const auto output{ eastl::find_if( mGraph.GetNodes().begin(), mGraph.GetNodes().end(), [&]( const auto& node ) {
            return node.mType == mGraph.GetRules().mRequiredOutputNode;
        } ) };
        if ( output->mType == NodeType::eSurfaceOutput ) {
            const auto source{ mConnections.at( output->mInputs.front().mID ) };
            const auto* surface{ mGraph.FindNode( mGraph.FindPin( source )->mNodeID ) };
            while ( surface->mType == NodeType::eReroute ) {
                const auto producer{ mConnections.at( surface->mInputs.front().mID ) };
                surface = mGraph.FindNode( mGraph.FindPin( producer )->mNodeID );
            }
            if ( surface->mType == NodeType::eBuiltInMaterial ) {
                GetNativeProperties( *surface );
                return eastl::move( mProgram );
            }
            constexpr Output outputs[]{ Output::eColor, Output::eMetallic, Output::eRoughness,
                Output::eEmissionStrength, Output::eEmissionColor, Output::eOpacity, Output::eNormal };
            for ( core::usize index{}; index < std::size( outputs ); ++index ) {
                Store( surface->mInputs[index], outputs[index] );
            }
        }
        else {
            const auto colorConnection{ mConnections.find( output->mInputs[0].mID ) };
            if ( colorConnection != mConnections.end() ) {
                const auto* source{ mGraph.FindNode( mGraph.FindPin( colorConnection->second )->mNodeID ) };
                while ( source->mType == NodeType::eReroute ) {
                    source = mGraph.FindNode( mGraph.FindPin( mConnections.at( source->mInputs.front().mID ) )->mNodeID );
                }
                if ( source->mType == NodeType::eBuiltInMaterial && mConnections.find( output->mInputs[1].mID ) == mConnections.end() &&
                    output->mInputs[1].mValue.x == 1.0f && ( output->mInputs.size() < 3 ||
                        ( mConnections.find( output->mInputs[2].mID ) == mConnections.end() && output->mInputs[2].mValue.x == 1.0f ) ) ) {
                    GetNativeProperties( *source );
                    return eastl::move( mProgram );
                }
            }
            Store( output->mInputs[0], Output::eColor );
            Store( output->mInputs[1], Output::eOpacity );
            if ( output->mInputs.size() > 2 ) {
                Store( output->mInputs[2], Output::eDensity );
            }
        }
        if ( mProgram.mInstructions.size() > kMaterialGraphMaxInstructions ) {
            MKT_THROW_RUNTIME_ERROR( "Material expression exceeds the runtime instruction limit." );
        }
        mProgram.mHeader.mOptions.x = core::as<core::u32>( mProgram.mInstructions.size() );
        return eastl::move( mProgram );
    }

    auto MaterialGraphCompiler::Compile( const MaterialGraph& graph ) const -> CompileResult {
        CompileResult result{};
        for ( const auto& error: graph.Validate() ) {
            result.mDiagnostics.push_back( { error } );
        }
        if ( !result.mDiagnostics.empty() ) {
            return result;
        }
        try {
            result.mProgram = GraphProgramBuilder{ graph }.Build();
            result.mSuccess = true;
        }
        catch ( const std::exception& error ) {
            result.mDiagnostics.push_back( { error.what() } );
        }
        return result;
    }

    auto MaterialGraph::Apply( eastl::vector<eastl::string>& diagnostics,
        const eastl::function<void( const YAML::Node& )>& publishProperties ) -> bool {
        diagnostics.clear();
        auto compiled{ MaterialGraphCompiler{}.Compile( *this ) };
        for ( const auto& error: compiled.mDiagnostics ) {
            diagnostics.push_back( error.mMessage );
        }
        if ( !compiled.mSuccess ) {
            return false;
        }
        if ( publishProperties && !compiled.mProgram.mProperties.empty() ) {
            try {
                publishProperties( YAML::Load( compiled.mProgram.mProperties.c_str() ) );
            }
            catch ( const std::exception& error ) {
                diagnostics.push_back( error.what() );
                return false;
            }
        }
        if ( !( mProgram == compiled.mProgram ) ) {
            mProgram = eastl::move( compiled.mProgram );
            BumpRevision();
        }
        return true;
    }

    auto MaterialGraph::GetProgram() const -> const MaterialGraphProgram& {
        return mProgram;
    }
}
