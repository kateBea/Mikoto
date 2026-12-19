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
#include <mutex>

#include <EASTL/algorithm.h>

#include <Material/Graph/MaterialCodegen.hh>
#include <Material/Graph/MaterialEncoder.hh>
#include <Material/Graph/MaterialGraphState.hh>
#include <Material/Graph/MaterialParameterCollection.hh>

namespace mikoto::material::graph {
    using Output = MaterialGraphOutput;

    static FunctionResolver sFunctionResolver{};
    static ParentResolver sParentResolver{};

    MKT_NODISCARD static constexpr auto Bit( Output output ) -> core::u32 {
        return 1u << static_cast<core::u32>( output );
    }

    MaterialGraphState::MaterialGraphState( MaterialDomain domain )
        : mDocument{ MaterialDocument::CreateDefault( domain ) } {
    }

    auto MaterialGraphState::SetParentResolver( ParentResolver resolver ) -> void {
        sParentResolver = eastl::move( resolver );
    }

    auto MaterialGraphState::PullParent() -> bool {
        auto document{ sParentResolver ? sParentResolver( mParent ) : eastl::nullopt };

        if ( !document || document->IsFunction() || document->GetDomain() != GetDomain() ) {
            return false;
        }

        mDocument = eastl::move( *document );
        return true;
    }

    auto MaterialGraphState::SetParent( eastl::string_view path ) -> bool {
        auto previous{ eastl::move( mParent ) };
        mParent = path;

        if ( !PullParent() ) {
            mParent = eastl::move( previous );
            return false;
        }

        return true;
    }

    auto MaterialGraphState::DetachFromParent() -> void {
        mParent.clear();
    }

    auto MaterialGraphState::SetFunctionResolver( FunctionResolver resolver ) -> void {
        sFunctionResolver = eastl::move( resolver );
    }

    auto MaterialGraphState::ResolveFunction( eastl::string_view path ) -> const MaterialDocument * {
        return sFunctionResolver ? sFunctionResolver( path ) : nullptr;
    }

    auto MaterialGraphState::SetDocument( MaterialDocument document ) -> void {
        mDocument = eastl::move( document );
    }

    auto MaterialGraphState::HasGraph() const -> bool {
        const auto *output{ mDocument.FindOutputNode() };

        return output && eastl::any_of( mDocument.GetLinks().begin(), mDocument.GetLinks().end(), [output]( const GraphLink &link ) {
            return link.mToNode == output->mID;
        } );
    }

    auto MaterialGraphState::GetConnectedOutputs() const -> core::u32 {
        // The outputs a link decides: the rest fall back to the material's own settings.
        const auto *output{ mDocument.FindOutputNode() };

        if ( !output ) {
            return 0;
        }

        const auto linked{ [this]( NodeID node, eastl::string_view pin ) {
            return mDocument.FindLinkTo( node, pin ) != nullptr;
        } };

        if ( output->mType == "Output.Color" ) {
            return ( linked( output->mID, "Color" ) ? Bit( Output::eColor ) : 0u ) | ( linked( output->mID, "Opacity" ) ? Bit( Output::eOpacity ) : 0u );
        }

        if ( output->mType == NodeLibrary::GetOutputNode( MaterialDomain::eVideo ) ) {
            return ( linked( output->mID, kVideoTintOutput ) ? Bit( Output::eColor ) : 0u ) |
                   ( linked( output->mID, kVideoLuminanceOutput ) ? Bit( Output::eEmissionStrength ) : 0u );
        }

        // Surface and volume: the shader node feeding the output, through reroutes.
        const auto *link{ mDocument.FindLinkTo( output->mID, output->mType == "Output.Volume" ? "Volume" : "Surface" ) };
        const auto *shader{ link ? mDocument.FindNode( link->mFromNode ) : nullptr };

        while ( shader && shader->mType == kRerouteNode ) {
            const auto *through{ mDocument.FindLinkTo( shader->mID, "In" ) };
            shader = through ? mDocument.FindNode( through->mFromNode ) : nullptr;
        }

        if ( !shader ) {
            return 0;
        }

        if ( shader->mType == "Shader.Principled" ) {
            constexpr eastl::array<eastl::pair<eastl::string_view, Output>, 11> kPins{ {
                { "Base Color", Output::eColor },
                { "Metallic", Output::eMetallic },
                { "Roughness", Output::eRoughness },
                { "Normal", Output::eNormal },
                { "Emission", Output::eEmissionColor },
                { "Emission Strength", Output::eEmissionStrength },
                { "Opacity", Output::eOpacity },
                { "Coat Weight", Output::eCoatWeight },
                { "Sheen Weight", Output::eSheenWeight },
                { "Transmission", Output::eTransmission },
                { "Thin Film Weight", Output::eThinFilmWeight },
            } };
            core::u32 mask{};

            for ( const auto &[pin, field]: kPins ) {
                mask |= linked( shader->mID, pin ) ? Bit( field ) : 0u;
            }

            return mask;
        }

        if ( shader->mType == "Shader.Volume" ) {
            return ( linked( shader->mID, "Color" ) ? Bit( Output::eColor ) : 0u ) | ( linked( shader->mID, "Density" ) ? Bit( Output::eDensity ) : 0u );
        }

        // Mixes and adds decide every field.
        return ~core::u32{};
    }

    auto MaterialGraphState::GetProgram() const -> const MaterialGraphProgram & {
        if ( mUsesCollections ) {
            // Several render tasks may read one material; the first re-encodes.
            static std::mutex refresh{};
            const std::lock_guard lock{ refresh };
            const auto revision{ GetCollectionRevision() };

            if ( mCollectionRevision != revision ) {
                ( void )const_cast<MaterialGraphState *>( this )->Encode();
            }
        }

        return mProgram;
    }

    auto MaterialGraphState::FindMaterialParameter( eastl::string_view name ) const -> const IRParameter * {
        const auto found{ eastl::find_if( mParameters.begin(), mParameters.end(), [name]( const IRParameter &entry ) {
            return entry.mName == name && entry.mCollection.empty();
        } ) };

        return found != mParameters.end() ? &*found : nullptr;
    }

    auto MaterialGraphState::Encode() -> bool {
        eastl::vector<Value> values{};
        mCollectionRevision = GetCollectionRevision();

        for ( const auto &parameter: mParameters ) {
            const auto found{ eastl::find_if( mParameterValues.begin(), mParameterValues.end(), [&]( const auto &entry ) {
                return entry.first == parameter.mName;
            } ) };

            values.push_back( found != mParameterValues.end() ? found->second : parameter.mDefault );
        }

        auto encoded{ EncodeProgram( mIR, GetDomain(), { .mConnectedOutputs = GetConnectedOutputs(), .mParameters = values } ) };

        if ( !encoded.Succeeded() ) {
            mDiagnostics = eastl::move( encoded.mDiagnostics );
            return false;
        }

        if ( mDocument.IsCompiled() ) {
            RegisterCompiledShape( encoded.mProgram );
        }

        if ( !( encoded.mProgram == mProgram ) ) {
            mProgram = eastl::move( encoded.mProgram );
            BumpRevision();
        }

        return true;
    }

    auto MaterialGraphState::Apply() -> bool {
        mDiagnostics.clear();

        if ( IsInstance() && !PullParent() ) {
            mDiagnostics.push_back( { .mMessage = eastl::string{ "Cannot load the parent material '" } + mParent + "'." } );
            return false;
        }

        // A function has no program: compiling only checks its body.
        if ( mDocument.IsFunction() ) {
            mDiagnostics = Compile( mDocument, { .mFunctions = sFunctionResolver, .mStaticSwitches = mStaticSwitches } ).mDiagnostics;
            return mDiagnostics.empty();
        }

        if ( !HasGraph() ) {
            mIR = {};
            mParameters.clear();
            mUsesCollections = false;

            if ( !( mProgram == MaterialGraphProgram{} ) ) {
                mProgram = {};
                BumpRevision();
            }

            return true;
        }

        auto compiled{ Compile( mDocument, { .mFunctions = sFunctionResolver, .mStaticSwitches = mStaticSwitches } ) };

        if ( !compiled.Succeeded() ) {
            mDiagnostics = eastl::move( compiled.mDiagnostics );
            return false;
        }

        const auto previousIR{ eastl::move( mIR ) };
        const auto previousParameters{ eastl::move( mParameters ) };
        mIR = eastl::move( compiled.mIR );
        mParameters = mIR.mParameters;

        const auto readsCollections{ [this] {
            return eastl::any_of( mParameters.begin(), mParameters.end(), []( const IRParameter &parameter ) {
                return !parameter.mCollection.empty();
            } );
        } };

        if ( !Encode() ) {
            mIR = previousIR;
            mParameters = previousParameters;
            mUsesCollections = readsCollections();
            return false;
        }

        mUsesCollections = readsCollections();

        return true;
    }

    auto MaterialGraphState::GetParameterValue( eastl::string_view name ) const -> eastl::optional<Value> {
        for ( const auto &[key, value]: mParameterValues ) {
            if ( key == name ) {
                return value;
            }
        }

        const auto *parameter{ FindMaterialParameter( name ) };
        return parameter ? eastl::optional<Value>{ parameter->mDefault } : eastl::nullopt;
    }

    auto MaterialGraphState::SetParameterValue( eastl::string_view name, const Value &value ) -> bool {
        const auto *parameter{ FindMaterialParameter( name ) };

        if ( !parameter || parameter->mDefault.mType != value.mType ) {
            return false;
        }

        EraseParameterValue( name );
        mParameterValues.emplace_back( eastl::string{ name }, value );
        return mIR.mInstructions.empty() || Encode();
    }

    auto MaterialGraphState::ClearParameterValue( eastl::string_view name ) -> bool {
        if ( !EraseParameterValue( name ) ) {
            return true;
        }

        return mIR.mInstructions.empty() || Encode();
    }

    auto MaterialGraphState::EraseParameterValue( eastl::string_view name ) -> bool {
        const auto count{ mParameterValues.size() };

        eastl::erase_if( mParameterValues, [name]( const auto &entry ) {
            return entry.first == name;
        } );

        return mParameterValues.size() != count;
    }

    auto MaterialGraphState::SetStaticSwitch( eastl::string_view name, bool value ) -> void {
        mStaticSwitches[eastl::string{ name }] = value;
    }

    auto MaterialGraphState::ClearStaticSwitch( eastl::string_view name ) -> void {
        mStaticSwitches.erase( eastl::string{ name } );
    }

    auto MaterialGraphState::GetStaticSwitch( eastl::string_view name ) const -> eastl::optional<bool> {
        if ( const auto found{ mStaticSwitches.find( eastl::string{ name } ) }; found != mStaticSwitches.end() ) {
            return found->second;
        }

        return eastl::nullopt;
    }

    auto MaterialGraphState::IsAuthored() const -> bool {
        return IsInstance() || HasGraph() || mDocument.GetNodes().size() > 1 || !mDocument.GetFrames().empty() || !mParameterValues.empty();
    }

    auto MaterialGraphState::Serialize() const -> YAML::Node {
        if ( !IsAuthored() ) {
            return {};
        }

        // An instance saves only its parent and its own values.
        YAML::Node data{};

        if ( IsInstance() ) {
            data["Parent"] = std::string{ mParent.c_str() };
        }
        else {
            data = mDocument.Write();
        }

        WriteOverrides( data );
        return data;
    }

    auto MaterialGraphState::WriteOverrides( YAML::Node &data ) const -> void {
        for ( const auto &[name, value]: mParameterValues ) {
            YAML::Node entry{};
            entry["Name"] = std::string{ name.c_str() };
            entry["Type"] = std::string{ GetTypeName( value.mType ).data(), GetTypeName( value.mType ).size() };
            entry["Value"] = WriteValue( value );
            data["ParameterValues"].push_back( entry );
        }

        for ( const auto &[name, value]: mStaticSwitches ) {
            data["StaticSwitches"][std::string{ name.c_str() }] = value;
        }
    }

    auto MaterialGraphState::ReadOverrides( const YAML::Node &data ) -> void {
        for ( const auto &entry: data["ParameterValues"] ) {
            const auto type{ ParseType( entry["Type"].as<std::string>( "" ).c_str() ) };

            if ( const auto value{ ReadValue( entry["Value"], type ) } ) {
                mParameterValues.emplace_back( entry["Name"].as<std::string>( "" ).c_str(), *value );
            }
        }

        for ( const auto &entry: data["StaticSwitches"] ) {
            mStaticSwitches[entry.first.as<std::string>().c_str()] = entry.second.as<bool>( false );
        }
    }

    auto MaterialGraphState::Deserialize( const YAML::Node &data ) -> void {
        const auto domain{ GetDomain() };
        mParameterValues.clear();
        mStaticSwitches.clear();
        mParent.clear();

        if ( !data ) {
            mDocument = MaterialDocument::CreateDefault( domain );
        }
        else if ( data["Parent"] ) {
            // A parent that cannot load leaves an empty graph; Apply reports it.
            mParent = data["Parent"].as<std::string>( "" ).c_str();

            if ( !PullParent() ) {
                mDocument = MaterialDocument::CreateDefault( domain );
            }

            ReadOverrides( data );
        }
        else if ( IsLegacyGraph( data ) ) {
            auto conversion{ ConvertLegacyGraph( data ) };
            mDocument = conversion.mNativeMaterial || conversion.mDocument.GetDomain() != domain ? MaterialDocument::CreateDefault( domain ) :
                                                                                                   eastl::move( conversion.mDocument );
        }
        else if ( auto document{ MaterialDocument::Read( data ) }; document && document->GetDomain() == domain ) {
            mDocument = eastl::move( *document );
            ReadOverrides( data );
        }
        else {
            mDocument = MaterialDocument::CreateDefault( domain );
        }

        BumpRevision();

        // A loaded material renders its graph at once ( browser thumbnails, scenes, the
        // runtime ). A graph that does not compile keeps its diagnostics for the editor.
        ( void )Apply();
    }

    auto FormatDiagnostics( const MaterialGraphState &graph ) -> eastl::string {
        eastl::string message{ "Material graph:" };

        for ( const auto &diagnostic: graph.GetDiagnostics() ) {
            message += '\n';
            message += diagnostic.mMessage;
        }

        return message;
    }
}// namespace mikoto::material::graph
