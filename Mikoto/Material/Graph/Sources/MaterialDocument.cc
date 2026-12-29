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
#include <EASTL/algorithm.h>

#include <Material/Graph/MaterialDocument.hh>

namespace mikoto::material::graph {
    static constexpr core::float2 kDefaultOutputPosition{ 400.0f, 0.0f };
    static constexpr core::float2 kDefaultInputPosition{ -400.0f, 0.0f };
    static constexpr eastl::string_view kDefaultFunctionInput{ "Value" };
    static constexpr eastl::string_view kDefaultFunctionOutput{ "Result" };

    MKT_NODISCARD static auto ToStd( eastl::string_view text ) -> std::string {
        return std::string{ text.data(), text.size() };
    }

    MKT_NODISCARD static auto ToEastl( const yaml::Node &node ) -> eastl::string {
        return eastl::string{ node.as<std::string>( "" ).c_str() };
    }

    MKT_NODISCARD static auto WriteTypedValue( const Value &value ) -> yaml::Node {
        yaml::Node node{};
        node["Type"] = ToStd( GetTypeName( value.mType ) );

        if ( value.mType != ValueType::eNone ) {
            node["Data"] = WriteValue( value );
        }

        return node;
    }

    MKT_NODISCARD static auto ReadTypedValue( const yaml::Node &node ) -> Value {
        if ( !node || !node["Type"] ) {
            return {};
        }

        const auto type{ ParseType( ToEastl( node["Type"] ) ) };
        return node["Data"] ? ReadValue( node["Data"], type ).value_or( Value{} ) : Value{ .mType = type };
    }

    MKT_NODISCARD static auto WriteFloat2( core::float2 value ) -> yaml::Node {
        yaml::Node node{};
        node.push_back( value.x );
        node.push_back( value.y );
        node.SetStyle( yaml::NodeStyle::eFlow );
        return node;
    }

    MKT_NODISCARD static auto ReadFloat2( const yaml::Node &node, core::float2 fallback = {} ) -> core::float2 {
        return node && node.IsSequence() && node.size() == 2 ? core::float2{ node[0].as<core::f32>(), node[1].as<core::f32>() } : fallback;
    }

    MKT_NODISCARD static auto WritePins( const eastl::vector<InterfacePin> &pins ) -> yaml::Node {
        yaml::Node node{ yaml::NodeType::eSequence };

        for ( const auto &pin: pins ) {
            yaml::Node entry{};
            entry["Name"] = ToStd( pin.mName );
            entry["Type"] = ToStd( GetTypeName( pin.mType ) );
            entry["Default"] = WriteTypedValue( pin.mDefault );
            node.push_back( entry );
        }

        return node;
    }

    MKT_NODISCARD static auto ReadPins( const yaml::Node &node ) -> eastl::vector<InterfacePin> {
        eastl::vector<InterfacePin> pins{};

        for ( const auto &entry: node ) {
            pins.push_back( {
                .mName = ToEastl( entry["Name"] ),
                .mType = ParseType( ToEastl( entry["Type"] ) ),
                .mDefault = ReadTypedValue( entry["Default"] ),
            } );
        }

        return pins;
    }

    MKT_NODISCARD static auto WriteInterface( const MaterialInterface &pins ) -> yaml::Node {
        yaml::Node node{};
        node["Inputs"] = WritePins( pins.mInputs );
        node["Outputs"] = WritePins( pins.mOutputs );
        return node;
    }

    MKT_NODISCARD static auto ReadInterface( const yaml::Node &node ) -> MaterialInterface {
        return node ? MaterialInterface{ ReadPins( node["Inputs"] ), ReadPins( node["Outputs"] ) } : MaterialInterface{};
    }

    MKT_NODISCARD static auto ToPinInfo( const InterfacePin &pin ) -> PinInfo {
        return PinInfo{ .mName = pin.mName, .mType = pin.mType, .mDefault = pin.mDefault };
    }

    MKT_NODISCARD static auto ToPinInfo( const PinDescriptor &pin ) -> PinInfo {
        return PinInfo{ .mName = pin.mName, .mType = pin.mType, .mDefault = pin.mDefault, .mDefaultInput = pin.mDefaultInput };
    }

    // eNone pins take any number.
    MKT_NODISCARD static auto CanLink( ValueType from, ValueType to ) -> bool {
        if ( from == ValueType::eNone || to == ValueType::eNone ) {
            return IsNumeric( from == ValueType::eNone ? to : from ) || ( from == ValueType::eNone && to == ValueType::eNone );
        }

        return CanConvert( from, to );
    }

    MaterialDocument::MaterialDocument( MaterialDomain domain )
        : mDomain{ domain } {
    }

    auto MaterialDocument::CreateDefault( MaterialDomain domain ) -> MaterialDocument {
        MaterialDocument document{ domain };
        ( void )document.AddNode( NodeLibrary::GetOutputNode( domain ), kDefaultOutputPosition );
        return document;
    }

    auto MaterialDocument::CreateFunction( MaterialDomain domain ) -> MaterialDocument {
        MaterialDocument document{ domain };
        document.mFunction = true;
        document.mInterface = {
            .mInputs = { { .mName = eastl::string{ kDefaultFunctionInput }, .mType = ValueType::eFloat, .mDefault = Value::Float( 0.0f ) } },
            .mOutputs = { { .mName = eastl::string{ kDefaultFunctionOutput }, .mType = ValueType::eFloat, .mDefault = Value::Float( 0.0f ) } },
        };

        const auto input{ document.AddNode( kGroupInputNode, kDefaultInputPosition ) };
        const auto output{ document.AddNode( kGroupOutputNode, kDefaultOutputPosition ) };
        ( void )document.Connect( input, kDefaultFunctionInput, output, kDefaultFunctionOutput );
        return document;
    }

    auto MaterialDocument::SetInterface( MaterialInterface pins ) -> void {
        mInterface = eastl::move( pins );

        // Links to pins the interface no longer has would dangle.
        eastl::erase_if( mLinks, [this]( const GraphLink &link ) {
            const auto *from{ FindNode( link.mFromNode ) };
            const auto *to{ FindNode( link.mToNode ) };
            return !from || !to || !FindPin( GetOutputs( *from ), link.mFromPin ) || !FindPin( GetInputs( *to ), link.mToPin );
        } );
    }

    auto MaterialDocument::FindNode( NodeID id ) const -> const GraphNode * {
        const auto found{ eastl::find_if( mNodes.begin(), mNodes.end(), [id]( const GraphNode &node ) {
            return node.mID == id;
        } ) };

        return found != mNodes.end() ? &*found : nullptr;
    }

    auto MaterialDocument::FindNode( NodeID id ) -> GraphNode * {
        return const_cast<GraphNode *>( std::as_const( *this ).FindNode( id ) );
    }

    auto MaterialDocument::FindOutputNode() const -> const GraphNode * {
        const auto type{ mFunction ? kGroupOutputNode : NodeLibrary::GetOutputNode( mDomain ) };
        const auto found{ eastl::find_if( mNodes.begin(), mNodes.end(), [type]( const GraphNode &node ) {
            return node.mType == type;
        } ) };

        return found != mNodes.end() ? &*found : nullptr;
    }

    auto MaterialDocument::GetInputs( const GraphNode &node ) const -> eastl::vector<PinInfo> {
        eastl::vector<PinInfo> pins{};

        if ( node.mType == kFunctionCallNode ) {
            eastl::transform( node.mInterface.mInputs.begin(), node.mInterface.mInputs.end(), eastl::back_inserter( pins ), []( const auto &pin ) { return ToPinInfo( pin ); } );
        }
        else if ( node.mType == kGroupOutputNode ) {
            eastl::transform( mInterface.mOutputs.begin(), mInterface.mOutputs.end(), eastl::back_inserter( pins ), []( const auto &pin ) { return ToPinInfo( pin ); } );
        }
        else if ( const auto *descriptor{ NodeLibrary::Get().Find( node.mType ) } ) {
            eastl::transform( descriptor->mInputs.begin(), descriptor->mInputs.end(), eastl::back_inserter( pins ), []( const auto &pin ) { return ToPinInfo( pin ); } );
        }

        return pins;
    }

    auto MaterialDocument::GetOutputs( const GraphNode &node ) const -> eastl::vector<PinInfo> {
        eastl::vector<PinInfo> pins{};

        if ( node.mType == kFunctionCallNode ) {
            eastl::transform( node.mInterface.mOutputs.begin(), node.mInterface.mOutputs.end(), eastl::back_inserter( pins ), []( const auto &pin ) { return ToPinInfo( pin ); } );
        }
        else if ( node.mType == kGroupInputNode ) {
            eastl::transform( mInterface.mInputs.begin(), mInterface.mInputs.end(), eastl::back_inserter( pins ), []( const auto &pin ) { return ToPinInfo( pin ); } );
        }
        else if ( const auto *descriptor{ NodeLibrary::Get().Find( node.mType ) } ) {
            eastl::transform( descriptor->mOutputs.begin(), descriptor->mOutputs.end(), eastl::back_inserter( pins ), []( const auto &pin ) { return ToPinInfo( pin ); } );
        }

        return pins;
    }

    auto MaterialDocument::FindPin( const eastl::vector<PinInfo> &pins, eastl::string_view name ) const -> const PinInfo * {
        const auto found{ eastl::find_if( pins.begin(), pins.end(), [name]( const PinInfo &pin ) {
            return pin.mName == name;
        } ) };

        return found != pins.end() ? &*found : nullptr;
    }

    auto MaterialDocument::GetInputValue( const GraphNode &node, const PinInfo &pin ) const -> Value {
        const auto found{ eastl::find_if( node.mDefaults.begin(), node.mDefaults.end(), [&pin]( const auto &entry ) {
            return entry.first == pin.mName;
        } ) };

        return found != node.mDefaults.end() ? found->second : pin.mDefault;
    }

    auto MaterialDocument::FindLinkTo( NodeID node, eastl::string_view pin ) const -> const GraphLink * {
        const auto found{ eastl::find_if( mLinks.begin(), mLinks.end(), [node, pin]( const GraphLink &link ) {
            return link.mToNode == node && link.mToPin == pin;
        } ) };

        return found != mLinks.end() ? &*found : nullptr;
    }

    auto MaterialDocument::AddNode( eastl::string_view type, core::float2 position ) -> NodeID {
        const auto *descriptor{ NodeLibrary::Get().Find( type ) };

        if ( !descriptor ) {
            return kInvalidNodeID;
        }

        const bool groupNode{ type == kGroupInputNode || type == kGroupOutputNode };

        if ( groupNode != mFunction && groupNode ) {
            return kInvalidNodeID;// Group nodes only exist inside functions.
        }

        if ( !mFunction && !( descriptor->mDomains & DomainBit( mDomain ) ) ) {
            return kInvalidNodeID;
        }

        const bool unique{ descriptor->mCategory == NodeCategory::eOutput || groupNode };
        const bool exists{ eastl::any_of( mNodes.begin(), mNodes.end(), [type]( const GraphNode &node ) {
            return node.mType == type;
        } ) };

        if ( unique && exists ) {
            return kInvalidNodeID;
        }

        const auto id{ mNextID++ };
        mNodes.push_back( GraphNode{ .mID = id, .mType = eastl::string{ type }, .mPosition = position } );
        return id;
    }

    auto MaterialDocument::RemoveNode( NodeID id ) -> void {
        eastl::erase_if( mNodes, [id]( const GraphNode &node ) {
            return node.mID == id;
        } );
        eastl::erase_if( mLinks, [id]( const GraphLink &link ) {
            return link.mFromNode == id || link.mToNode == id;
        } );
    }

    auto MaterialDocument::SetInputValue( NodeID id, eastl::string_view pinName, const Value &value ) -> bool {
        auto *node{ FindNode( id ) };
        const auto inputs{ node ? GetInputs( *node ) : eastl::vector<PinInfo>{} };
        const auto *pin{ FindPin( inputs, pinName ) };

        if ( !pin || ( pin->mType != ValueType::eNone && value.mType != pin->mType ) ) {
            return false;
        }

        auto &defaults{ node->mDefaults };
        eastl::erase_if( defaults, [pinName]( const auto &entry ) {
            return entry.first == pinName;
        } );

        if ( !( value == pin->mDefault ) ) {
            defaults.emplace_back( eastl::string{ pinName }, value );
        }

        return true;
    }

    auto MaterialDocument::SetCall( NodeID id, eastl::string_view path, const MaterialInterface &callee ) -> bool {
        auto *node{ FindNode( id ) };

        if ( !node || node->mType != kFunctionCallNode ) {
            return false;
        }

        node->mSettings.mName = path;
        node->mInterface = callee;

        const auto inputs{ GetInputs( *node ) };
        const auto outputs{ GetOutputs( *node ) };

        eastl::erase_if( mLinks, [&]( const GraphLink &link ) {
            return ( link.mToNode == id && !FindPin( inputs, link.mToPin ) ) || ( link.mFromNode == id && !FindPin( outputs, link.mFromPin ) );
        } );
        eastl::erase_if( node->mDefaults, [&]( const auto &entry ) {
            return !FindPin( inputs, entry.first );
        } );

        return true;
    }

    auto MaterialDocument::Reaches( NodeID from, NodeID to ) const -> bool {
        // Follows links downstream from @p from.
        eastl::vector<NodeID> pending{ from };
        eastl::vector<NodeID> visited{};

        while ( !pending.empty() ) {
            const auto node{ pending.back() };
            pending.pop_back();

            if ( node == to ) {
                return true;
            }

            if ( eastl::find( visited.begin(), visited.end(), node ) != visited.end() ) {
                continue;
            }

            visited.push_back( node );

            for ( const auto &link: mLinks ) {
                if ( link.mFromNode == node ) {
                    pending.push_back( link.mToNode );
                }
            }
        }

        return false;
    }

    auto MaterialDocument::Connect( NodeID fromNode, eastl::string_view fromPin, NodeID toNode, eastl::string_view toPin ) -> bool {
        const auto *from{ FindNode( fromNode ) };
        const auto *to{ FindNode( toNode ) };

        if ( !from || !to || fromNode == toNode || Reaches( toNode, fromNode ) ) {
            return false;
        }

        const auto outputs{ GetOutputs( *from ) };
        const auto inputs{ GetInputs( *to ) };
        const auto *source{ FindPin( outputs, fromPin ) };
        const auto *destination{ FindPin( inputs, toPin ) };

        if ( !source || !destination || !CanLink( source->mType, destination->mType ) ) {
            return false;
        }

        Disconnect( toNode, toPin );
        mLinks.push_back( { fromNode, eastl::string{ fromPin }, toNode, eastl::string{ toPin } } );
        return true;
    }

    auto MaterialDocument::Disconnect( NodeID toNode, eastl::string_view toPin ) -> void {
        eastl::erase_if( mLinks, [toNode, toPin]( const GraphLink &link ) {
            return link.mToNode == toNode && link.mToPin == toPin;
        } );
    }

    auto MaterialDocument::AddFrame( eastl::string_view name, core::float2 position ) -> NodeID {
        const auto id{ mNextID++ };
        mFrames.push_back( { .mID = id, .mName = eastl::string{ name }, .mPosition = position } );
        return id;
    }

    auto MaterialDocument::RemoveFrame( NodeID id ) -> void {
        eastl::erase_if( mFrames, [id]( const GraphFrame &frame ) {
            return frame.mID == id;
        } );
    }

    auto MaterialDocument::Write() const -> yaml::Node {
        yaml::Node data{};
        data["Version"] = kFormatVersion;
        data["Domain"] = ToStd( GetDomainName( mDomain ) );
        data["Function"] = mFunction;

        if ( mCompiled ) {
            data["Compiled"] = true;
        }

        if ( mFunction ) {
            data["Interface"] = WriteInterface( mInterface );
        }

        data["Nodes"] = yaml::Node{ yaml::NodeType::eSequence };

        for ( const auto &node: mNodes ) {
            yaml::Node entry{};
            entry["ID"] = node.mID;
            entry["Type"] = ToStd( node.mType );
            entry["Position"] = WriteFloat2( node.mPosition );

            if ( !node.mLabel.empty() ) {
                entry["Label"] = ToStd( node.mLabel );
            }

            const auto &settings{ node.mSettings };

            if ( !( settings == NodeSettings{} ) ) {
                yaml::Node written{};

                if ( settings.mValue.mType != ValueType::eNone ) {
                    written["Value"] = WriteTypedValue( settings.mValue );
                }

                if ( !settings.mName.empty() ) {
                    written["Name"] = ToStd( settings.mName );
                }

                if ( !settings.mGroup.empty() ) {
                    written["Group"] = ToStd( settings.mGroup );
                }

                if ( settings.mOption ) {
                    written["Option"] = settings.mOption;
                }

                if ( !settings.mEntry.empty() ) {
                    written["Entry"] = ToStd( settings.mEntry );
                }

                for ( const auto &stop: settings.mRamp ) {
                    yaml::Node entry{};
                    entry.push_back( stop.mPosition );

                    for ( core::i32 i{}; i < static_cast<core::i32>( kMaxComponents ); ++i ) {
                        entry.push_back( stop.mColor[i] );
                    }

                    entry.SetStyle( yaml::NodeStyle::eFlow );
                    written["Ramp"].push_back( entry );
                }

                entry["Settings"] = written;
            }

            for ( const auto &[pin, value]: node.mDefaults ) {
                entry["Defaults"][ToStd( pin )] = WriteTypedValue( value );
            }

            if ( node.mType == kFunctionCallNode ) {
                entry["Interface"] = WriteInterface( node.mInterface );
            }

            data["Nodes"].push_back( entry );
        }

        for ( const auto &link: mLinks ) {
            yaml::Node entry{};
            entry["From"].push_back( link.mFromNode );
            entry["From"].push_back( ToStd( link.mFromPin ) );
            entry["To"].push_back( link.mToNode );
            entry["To"].push_back( ToStd( link.mToPin ) );
            entry["From"].SetStyle( yaml::NodeStyle::eFlow );
            entry["To"].SetStyle( yaml::NodeStyle::eFlow );
            data["Links"].push_back( entry );
        }

        for ( const auto &frame: mFrames ) {
            yaml::Node entry{};
            entry["ID"] = frame.mID;
            entry["Name"] = ToStd( frame.mName );
            entry["Position"] = WriteFloat2( frame.mPosition );
            entry["Size"] = WriteFloat2( frame.mSize );
            data["Frames"].push_back( entry );
        }

        return data;
    }

    auto MaterialDocument::Read( const yaml::Node &data ) -> eastl::optional<MaterialDocument> {
        try {
            if ( !data || data["Version"].as<core::u32>( 0 ) != kFormatVersion ) {
                return eastl::nullopt;
            }

            const auto domain{ ParseDomain( ToEastl( data["Domain"] ) ) };

            if ( !domain ) {
                return eastl::nullopt;
            }

            MaterialDocument document{ *domain };
            document.mFunction = data["Function"].as<bool>( false );
            document.mCompiled = data["Compiled"].as<bool>( false );
            document.mInterface = ReadInterface( data["Interface"] );

            for ( const auto &entry: data["Nodes"] ) {
                GraphNode node{
                    .mID = entry["ID"].as<NodeID>(),
                    .mType = ToEastl( entry["Type"] ),
                    .mLabel = ToEastl( entry["Label"] ),
                    .mPosition = ReadFloat2( entry["Position"] ),
                    .mInterface = ReadInterface( entry["Interface"] ),
                };

                if ( const auto settings{ entry["Settings"] } ) {
                    node.mSettings = NodeSettings{
                        .mValue = ReadTypedValue( settings["Value"] ),
                        .mName = ToEastl( settings["Name"] ),
                        .mGroup = ToEastl( settings["Group"] ),
                        .mOption = settings["Option"].as<core::u32>( 0 ),
                        .mEntry = ToEastl( settings["Entry"] ),
                    };

                    for ( const auto &stop: settings["Ramp"] ) {
                        if ( stop.IsSequence() && stop.size() == 1 + kMaxComponents ) {
                            node.mSettings.mRamp.push_back( { stop[0].as<core::f32>(),
                                { stop[1].as<core::f32>(), stop[2].as<core::f32>(), stop[3].as<core::f32>(), stop[4].as<core::f32>() } } );
                        }
                    }
                }

                for ( const auto &value: entry["Defaults"] ) {
                    node.mDefaults.emplace_back( value.first.as<eastl::string>(), ReadTypedValue( value.second ) );
                }

                document.mNextID = eastl::max( document.mNextID, node.mID + 1 );
                document.mNodes.push_back( eastl::move( node ) );
            }

            for ( const auto &entry: data["Links"] ) {
                document.mLinks.push_back( {
                    .mFromNode = entry["From"][0].as<NodeID>(),
                    .mFromPin = ToEastl( entry["From"][1] ),
                    .mToNode = entry["To"][0].as<NodeID>(),
                    .mToPin = ToEastl( entry["To"][1] ),
                } );
            }

            for ( const auto &entry: data["Frames"] ) {
                GraphFrame frame{
                    .mID = entry["ID"].as<NodeID>(),
                    .mName = ToEastl( entry["Name"] ),
                    .mPosition = ReadFloat2( entry["Position"] ),
                    .mSize = ReadFloat2( entry["Size"], GraphFrame{}.mSize ),
                };

                document.mNextID = eastl::max( document.mNextID, frame.mID + 1 );
                document.mFrames.push_back( eastl::move( frame ) );
            }

            return document;
        } catch ( const yaml::Exception & ) {
            return eastl::nullopt;
        }
    }
}// namespace mikoto::material::graph
