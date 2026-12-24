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

#include <yaml-cpp/yaml.h>

#include <Core/String.hh>

#include <Animation/AnimationDocument.hh>
#include <Animation/AnimationGraph.hh>

namespace mikoto::animation {

    using namespace mikoto::core;

    static constexpr cstr kGraphKey{ "AnimationGraph" };
    static constexpr i32 kGraphVersion{ 1 };

    static constexpr eastl::array<cstr, static_cast<usize>( GraphParameterType::eCount )> kParameterTypeNames{ "Float", "Integer", "Bool", "Trigger" };
    static constexpr eastl::array<cstr, static_cast<usize>( ConditionOperator::eCount )> kComparisonNames{ "==", "!=", ">", "<", ">=", "<=" };
    static constexpr eastl::array<cstr, static_cast<usize>( PoseNodeType::eCount )> kNodeTypeNames{
        "Output", "Clip", "Blend", "BlendSpace", "Additive", "Layer", "StateMachine", "Rig", "RestPose"
    };

    // Where new things land in the editor.
    static constexpr float2 kClipPlace{ 80.0f, 120.0f };
    static constexpr float2 kOutputPlace{ 460.0f, 120.0f };
    static constexpr float2 kEntryPlace{ 40.0f, 40.0f };
    static constexpr float2 kAnyPlace{ 40.0f, 160.0f };

    static auto GetCache() -> DocumentCache<AnimationGraph> & {
        static DocumentCache<AnimationGraph> cache{};
        return cache;
    }

    template<typename Items>
    static auto FindItem( Items &items, const GraphID id ) -> decltype( items.data() ) {
        for ( auto &item: items ) {
            if ( item.mID == id ) {
                return &item;
            }
        }

        return nullptr;
    }

    template<typename Items>
    static auto RemoveItem( Items &items, const GraphID id ) -> void {
        eastl::erase_if( items, [id]( const auto &item ) {
            return item.mID == id;
        } );
    }

    // ---------------------------------------------------------------- The file

    static auto ToNode( const PoseNode &node ) -> YAML::Node {
        const PoseNode plain{};
        YAML::Node result{};
        result["ID"] = node.mID;
        result["Type"] = kNodeTypeNames[static_cast<usize>( node.mType )];
        result["Place"] = ToNode( node.mPlace );

        const auto text{ [&result]( const cstr key, const eastl::string &value ) {
            if ( !value.empty() ) {
                result[key] = value.c_str();
            }
        } };
        const auto value{ [&result]( const cstr key, const auto &given, const auto &usual ) {
            if ( given != usual ) {
                result[key] = given;
            }
        } };

        text( "Name", node.mName );
        text( "Clip", node.mClip );
        text( "Reference", node.mReference );
        text( "Mask", node.mMask );
        value( "Speed", node.mSpeed, plain.mSpeed );
        value( "SpeedParameter", node.mSpeedParameter, kInvalidGraphID );
        value( "Loop", node.mLoop, plain.mLoop );
        value( "Weight", node.mWeight, plain.mWeight );
        value( "WeightParameter", node.mWeightParameter, kInvalidGraphID );
        value( "X", node.mParameterX, kInvalidGraphID );
        value( "Y", node.mParameterY, kInvalidGraphID );
        value( "Smoothing", node.mSmoothing, plain.mSmoothing );
        value( "KeepsDirection", node.mKeepsDirection, plain.mKeepsDirection );
        value( "Machine", node.mMachine, kInvalidGraphID );

        const auto inputs{ PoseNode::GetInputCount( node.mType ) };

        for ( usize input{}; input < inputs; ++input ) {
            result["Inputs"].push_back( node.mInputs[input] );
        }

        for ( const auto &point: node.mPoints ) {
            YAML::Node entry{};
            entry["At"] = ToNode( point.mPosition );
            entry["Clip"] = point.mClip.c_str();
            entry["Speed"] = point.mSpeed;
            entry.SetStyle( YAML::EmitterStyle::Flow );
            result["Points"].push_back( entry );
        }

        return result;
    }

    static auto ToPoseNode( const YAML::Node &source ) -> PoseNode {
        PoseNode node{};
        node.mID = source["ID"].as<GraphID>( kInvalidGraphID );
        node.mType = ToEnum<PoseNodeType>( source["Type"], kNodeTypeNames );
        node.mName = ToText( source["Name"] );
        node.mPlace = ToFloat2( source["Place"] );
        node.mClip = ToText( source["Clip"] );
        node.mReference = ToText( source["Reference"] );
        node.mMask = ToText( source["Mask"] );
        node.mSpeed = source["Speed"].as<f32>( node.mSpeed );
        node.mSpeedParameter = source["SpeedParameter"].as<GraphID>( kInvalidGraphID );
        node.mLoop = source["Loop"].as<bool>( node.mLoop );
        node.mWeight = source["Weight"].as<f32>( node.mWeight );
        node.mWeightParameter = source["WeightParameter"].as<GraphID>( kInvalidGraphID );
        node.mParameterX = source["X"].as<GraphID>( kInvalidGraphID );
        node.mParameterY = source["Y"].as<GraphID>( kInvalidGraphID );
        node.mSmoothing = source["Smoothing"].as<f32>( node.mSmoothing );
        node.mKeepsDirection = source["KeepsDirection"].as<bool>( node.mKeepsDirection );
        node.mMachine = source["Machine"].as<GraphID>( kInvalidGraphID );

        for ( usize input{}; const auto &id: source["Inputs"] ) {
            if ( input < node.mInputs.size() ) {
                node.mInputs[input++] = id.as<GraphID>( kInvalidGraphID );
            }
        }

        for ( const auto &point: source["Points"] ) {
            node.mPoints.push_back( {
                .mClip = ToText( point["Clip"] ),
                .mPosition = ToFloat2( point["At"] ),
                .mSpeed = point["Speed"].as<f32>( 1.0f ),
            } );
        }

        return node;
    }

    static auto ToNode( const StateMachine &machine ) -> YAML::Node {
        YAML::Node result{};
        result["ID"] = machine.mID;
        result["Name"] = machine.mName.c_str();
        result["Entry"] = machine.mEntry;
        result["EntryPlace"] = ToNode( machine.mEntryPlace );
        result["AnyPlace"] = ToNode( machine.mAnyPlace );

        for ( const auto &state: machine.mStates ) {
            YAML::Node entry{};
            entry["ID"] = state.mID;
            entry["Name"] = state.mName.c_str();
            entry["Graph"] = state.mGraph;
            entry["Place"] = ToNode( state.mPlace );
            result["States"].push_back( entry );
        }

        for ( const auto &transition: machine.mTransitions ) {
            YAML::Node entry{};
            entry["ID"] = transition.mID;
            entry["From"] = transition.mFrom;
            entry["To"] = transition.mTo;
            entry["Blend"] = transition.mBlendDuration;

            if ( !transition.mEnabled ) {
                entry["Enabled"] = false;
            }

            if ( transition.mHasExitTime ) {
                entry["ExitTime"] = transition.mExitTime;
            }

            for ( const auto &condition: transition.mConditions ) {
                YAML::Node rule{};
                rule["Parameter"] = condition.mParameter;
                rule["Is"] = kComparisonNames[static_cast<usize>( condition.mComparison )];
                rule["Value"] = condition.mThreshold;
                rule.SetStyle( YAML::EmitterStyle::Flow );
                entry["Conditions"].push_back( rule );
            }

            result["Transitions"].push_back( entry );
        }

        return result;
    }

    static auto ToMachine( const YAML::Node &source ) -> StateMachine {
        StateMachine machine{
            .mID = source["ID"].as<GraphID>( kInvalidGraphID ),
            .mName = ToText( source["Name"] ),
            .mEntry = source["Entry"].as<GraphID>( kInvalidGraphID ),
            .mEntryPlace = ToFloat2( source["EntryPlace"], kEntryPlace ),
            .mAnyPlace = ToFloat2( source["AnyPlace"], kAnyPlace ),
        };

        for ( const auto &entry: source["States"] ) {
            machine.mStates.push_back( {
                .mID = entry["ID"].as<GraphID>( kInvalidGraphID ),
                .mName = ToText( entry["Name"] ),
                .mGraph = entry["Graph"].as<GraphID>( kInvalidGraphID ),
                .mPlace = ToFloat2( entry["Place"] ),
            } );
        }

        for ( const auto &entry: source["Transitions"] ) {
            MachineTransition transition{};
            transition.mID = entry["ID"].as<GraphID>( kInvalidGraphID );
            transition.mFrom = entry["From"].as<GraphID>( kInvalidGraphID );
            transition.mTo = entry["To"].as<GraphID>( kInvalidGraphID );
            transition.mEnabled = entry["Enabled"].as<bool>( transition.mEnabled );
            transition.mHasExitTime = entry["ExitTime"].IsDefined();
            transition.mExitTime = entry["ExitTime"].as<f32>( transition.mExitTime );
            transition.mBlendDuration = entry["Blend"].as<f32>( transition.mBlendDuration );

            for ( const auto &rule: entry["Conditions"] ) {
                transition.mConditions.push_back( {
                    .mParameter = rule["Parameter"].as<GraphID>( kInvalidGraphID ),
                    .mComparison = ToEnum<ConditionOperator>( rule["Is"], kComparisonNames ),
                    .mThreshold = rule["Value"].as<f32>( 0.0f ),
                } );
            }

            machine.mTransitions.push_back( eastl::move( transition ) );
        }

        return machine;
    }

    auto AnimationGraph::Read( const filesystem::Path &path ) -> eastl::shared_ptr<const AnimationGraph> {
        const auto document{ ReadDocument( path, kGraphKey, kGraphVersion ) };

        if ( !document.IsDefined() ) {
            return nullptr;
        }

        auto graph{ eastl::make_shared<AnimationGraph>() };
        graph->mNextID = document["NextID"].as<GraphID>( kInvalidGraphID + 1 );
        graph->mRoot = document["Root"].as<GraphID>( kInvalidGraphID );
        graph->mModel = FromDocumentPath( path, document["Model"].as<std::string>( "" ) );

        for ( const auto &source: document["Parameters"] ) {
            graph->mParameters.push_back( {
                .mID = source["ID"].as<GraphID>( kInvalidGraphID ),
                .mName = ToText( source["Name"] ),
                .mType = ToEnum<GraphParameterType>( source["Type"], kParameterTypeNames ),
                .mDefault = source["Default"].as<f32>( 0.0f ),
            } );
        }

        for ( const auto &source: document["Graphs"] ) {
            auto &pose{ graph->mGraphs.push_back() };
            pose.mID = source["ID"].as<GraphID>( kInvalidGraphID );
            pose.mName = ToText( source["Name"] );

            for ( const auto &node: source["Nodes"] ) {
                pose.mNodes.push_back( ToPoseNode( node ) );
            }
        }

        for ( const auto &source: document["Machines"] ) {
            graph->mMachines.push_back( ToMachine( source ) );
        }

        return graph;
    }

    auto AnimationGraph::Save( const filesystem::Path &path ) const -> bool {
        YAML::Node document{};
        document[kGraphKey] = kGraphVersion;
        document["NextID"] = mNextID;
        document["Root"] = mRoot;
        document["Model"] = ToDocumentPath( path, mModel );

        for ( const auto &parameter: mParameters ) {
            YAML::Node entry{};
            entry["ID"] = parameter.mID;
            entry["Name"] = parameter.mName.c_str();
            entry["Type"] = kParameterTypeNames[static_cast<usize>( parameter.mType )];
            entry["Default"] = parameter.mDefault;
            entry.SetStyle( YAML::EmitterStyle::Flow );
            document["Parameters"].push_back( entry );
        }

        for ( const auto &graph: mGraphs ) {
            YAML::Node entry{};
            entry["ID"] = graph.mID;
            entry["Name"] = graph.mName.c_str();

            for ( const auto &node: graph.mNodes ) {
                entry["Nodes"].push_back( ToNode( node ) );
            }

            document["Graphs"].push_back( entry );
        }

        for ( const auto &machine: mMachines ) {
            document["Machines"].push_back( ToNode( machine ) );
        }

        const auto saved{ WriteDocument( path, document ) };
        Preview( path, *this );
        return saved;
    }

    auto AnimationGraph::Load( const filesystem::Path &path ) -> eastl::shared_ptr<const AnimationGraph> {
        return GetCache().Find( path, &AnimationGraph::Read );
    }

    auto AnimationGraph::Preview( const filesystem::Path &path, const AnimationGraph &graph ) -> void {
        GetCache().Replace( path, eastl::make_shared<AnimationGraph>( graph ) );
    }

    auto AnimationGraph::Reload( const filesystem::Path &path ) -> void {
        GetCache().Forget( path );
    }

    auto AnimationGraph::GetRevision() -> u64 {
        return GetCache().GetRevision();
    }

    // ---------------------------------------------------------------- Finding

    auto PoseNode::GetInputCount( const PoseNodeType type ) -> usize {
        switch ( type ) {
            case PoseNodeType::eOutput:
            case PoseNodeType::eRig:
                return 1;
            case PoseNodeType::eBlend:
            case PoseNodeType::eAdditive:
            case PoseNodeType::eLayer:
                return kPoseNodeInputs;
            default:
                return 0;
        }
    }

    auto PoseGraph::FindNode( const GraphID node ) -> PoseNode * {
        return FindItem( mNodes, node );
    }

    auto PoseGraph::FindNode( const GraphID node ) const -> const PoseNode * {
        return FindItem( mNodes, node );
    }

    auto PoseGraph::GetOutput() const -> const PoseNode * {
        const auto found{ eastl::find_if( mNodes.begin(), mNodes.end(), []( const PoseNode &node ) {
            return node.mType == PoseNodeType::eOutput;
        } ) };

        return found == mNodes.end() ? nullptr : found;
    }

    auto StateMachine::FindState( const GraphID state ) -> MachineState * {
        return FindItem( mStates, state );
    }

    auto StateMachine::FindState( const GraphID state ) const -> const MachineState * {
        return FindItem( mStates, state );
    }

    auto StateMachine::FindTransition( const GraphID transition ) -> MachineTransition * {
        return FindItem( mTransitions, transition );
    }

    auto AnimationGraph::FindParameter( const GraphID parameter ) const -> const GraphParameter * {
        return FindItem( mParameters, parameter );
    }

    auto AnimationGraph::FindParameter( const eastl::string_view name ) const -> const GraphParameter * {
        const auto found{ eastl::find_if( mParameters.begin(), mParameters.end(), [name]( const GraphParameter &parameter ) {
            return name == parameter.mName.c_str();
        } ) };

        return found == mParameters.end() ? nullptr : found;
    }

    auto AnimationGraph::FindGraph( const GraphID graph ) -> PoseGraph * {
        return FindItem( mGraphs, graph );
    }

    auto AnimationGraph::FindGraph( const GraphID graph ) const -> const PoseGraph * {
        return FindItem( mGraphs, graph );
    }

    auto AnimationGraph::FindMachine( const GraphID machine ) -> StateMachine * {
        return FindItem( mMachines, machine );
    }

    auto AnimationGraph::FindMachine( const GraphID machine ) const -> const StateMachine * {
        return FindItem( mMachines, machine );
    }

    auto AnimationGraph::GetMainMachine() const -> GraphID {
        const auto *graph{ FindGraph( mRoot ) };
        const auto *node{ graph ? graph->GetOutput() : nullptr };

        while ( node && node->mType != PoseNodeType::eStateMachine ) {
            node = graph->FindNode( node->mInputs.front() );
        }

        return node ? node->mMachine : kInvalidGraphID;
    }

    auto AnimationGraph::GetIDCount() const -> usize {
        return mNextID;
    }

    auto AnimationGraph::Feeds( const PoseGraph &graph, const GraphID node, const GraphID into ) -> bool {
        if ( node == into ) {
            return true;
        }

        const auto *target{ graph.FindNode( into ) };

        return target && eastl::any_of( target->mInputs.begin(), target->mInputs.end(), [&]( const GraphID input ) {
            return input != kInvalidGraphID && Feeds( graph, node, input );
        } );
    }

    // ---------------------------------------------------------------- Editing

    auto AnimationGraph::Create() -> AnimationGraph {
        AnimationGraph graph{};
        graph.mRoot = graph.AddGraph( "Character" );
        return graph;
    }

    auto AnimationGraph::GetNewID() -> GraphID {
        return mNextID++;
    }

    auto AnimationGraph::AddGraph( const eastl::string_view name ) -> GraphID {
        PoseGraph graph{ .mID = GetNewID(), .mName = eastl::string{ name } };
        graph.mNodes.push_back( { .mID = GetNewID(), .mType = PoseNodeType::eOutput, .mPlace = kOutputPlace } );
        mGraphs.push_back( eastl::move( graph ) );
        return mGraphs.back().mID;
    }

    auto AnimationGraph::AddMachine( const eastl::string_view name ) -> GraphID {
        mMachines.push_back( {
            .mID = GetNewID(),
            .mName = eastl::string{ name },
            .mEntryPlace = kEntryPlace,
            .mAnyPlace = kAnyPlace,
        } );
        return mMachines.back().mID;
    }

    auto AnimationGraph::AddParameter( const eastl::string_view name, const GraphParameterType type ) -> GraphParameter & {
        eastl::string free{ name };

        for ( u32 number{ 2 }; FindParameter( eastl::string_view{ free } ); ++number ) {
            free = string::Format( "{} {}", name, number );
        }

        mParameters.push_back( { .mID = GetNewID(), .mName = free, .mType = type } );
        return mParameters.back();
    }

    auto AnimationGraph::AddNode( const GraphID graph, const PoseNodeType type, const float2 &place ) -> PoseNode & {
        PoseNode node{ .mID = GetNewID(), .mType = type, .mPlace = place };

        if ( type == PoseNodeType::eStateMachine ) {
            node.mMachine = AddMachine( "State machine" );
        }

        auto &nodes{ FindGraph( graph )->mNodes };
        nodes.push_back( eastl::move( node ) );
        return nodes.back();
    }

    auto AnimationGraph::AddState( const GraphID machine, const eastl::string_view name, const eastl::string_view clip, const float2 &place ) -> MachineState & {
        const auto graph{ AddGraph( name ) };
        auto &player{ AddNode( graph, PoseNodeType::eClip, kClipPlace ) };
        player.mClip = eastl::string{ clip };
        const auto from{ player.mID };
        ( void )Connect( graph, from, FindGraph( graph )->GetOutput()->mID, 0 );

        auto &owner{ *FindMachine( machine ) };
        owner.mStates.push_back( { .mID = GetNewID(), .mName = eastl::string{ name }, .mGraph = graph, .mPlace = place } );

        if ( owner.mEntry == kInvalidGraphID ) {
            owner.mEntry = owner.mStates.back().mID;
        }

        return owner.mStates.back();
    }

    auto AnimationGraph::AddTransition( const GraphID machine, const GraphID from, const GraphID to ) -> MachineTransition & {
        auto &transitions{ FindMachine( machine )->mTransitions };
        transitions.push_back( { .mID = GetNewID(), .mFrom = from, .mTo = to } );
        return transitions.back();
    }

    auto AnimationGraph::CopyGraph( const GraphID graph ) -> GraphID {
        auto copy{ *FindGraph( graph ) };
        const auto original{ copy };
        copy.mID = GetNewID();

        for ( auto &node: copy.mNodes ) {
            node.mID = GetNewID();

            if ( node.mMachine != kInvalidGraphID ) {
                node.mMachine = CopyMachine( node.mMachine );
            }
        }

        // The copies feed each other where the originals did.
        for ( auto &node: copy.mNodes ) {
            for ( auto &input: node.mInputs ) {
                if ( const auto *source{ original.FindNode( input ) } ) {
                    input = copy.mNodes[static_cast<usize>( source - original.mNodes.begin() )].mID;
                }
            }
        }

        mGraphs.push_back( eastl::move( copy ) );
        return mGraphs.back().mID;
    }

    auto AnimationGraph::CopyMachine( const GraphID machine ) -> GraphID {
        auto copy{ *FindMachine( machine ) };
        const auto original{ copy };
        copy.mID = GetNewID();

        for ( auto &state: copy.mStates ) {
            state.mID = GetNewID();
            state.mGraph = CopyGraph( state.mGraph );
        }

        const auto translate{ [&]( GraphID &state ) {
            if ( const auto *source{ original.FindState( state ) } ) {
                state = copy.mStates[static_cast<usize>( source - original.mStates.begin() )].mID;
            }
        } };

        translate( copy.mEntry );

        for ( auto &transition: copy.mTransitions ) {
            transition.mID = GetNewID();
            translate( transition.mFrom );
            translate( transition.mTo );
        }

        mMachines.push_back( eastl::move( copy ) );
        return mMachines.back().mID;
    }

    auto AnimationGraph::CopyNode( const GraphID graph, const GraphID node, const GraphID into, const float2 &place ) -> GraphID {
        const auto *source{ FindGraph( graph )->FindNode( node ) };

        if ( !source || source->mType == PoseNodeType::eOutput ) {
            return kInvalidGraphID;
        }

        auto copy{ *source };
        copy.mID = GetNewID();
        copy.mPlace = place;
        copy.mInputs = {};

        if ( copy.mMachine != kInvalidGraphID ) {
            copy.mMachine = CopyMachine( copy.mMachine );
        }

        const auto id{ copy.mID };
        FindGraph( into )->mNodes.push_back( eastl::move( copy ) );
        return id;
    }

    auto AnimationGraph::CopyState( const GraphID machine, const GraphID state, const GraphID into, const float2 &place ) -> GraphID {
        const auto *source{ FindMachine( machine )->FindState( state ) };

        if ( !source ) {
            return kInvalidGraphID;
        }

        auto copy{ *source };
        copy.mID = GetNewID();
        copy.mPlace = place;
        copy.mGraph = CopyGraph( copy.mGraph );

        const auto id{ copy.mID };
        FindMachine( into )->mStates.push_back( eastl::move( copy ) );
        return id;
    }

    auto AnimationGraph::RemoveParameter( const GraphID parameter ) -> void {
        RemoveItem( mParameters, parameter );

        for ( auto &graph: mGraphs ) {
            for ( auto &node: graph.mNodes ) {
                for ( auto *used: { &node.mSpeedParameter, &node.mWeightParameter, &node.mParameterX, &node.mParameterY } ) {
                    if ( *used == parameter ) {
                        *used = kInvalidGraphID;
                    }
                }
            }
        }

        for ( auto &machine: mMachines ) {
            for ( auto &transition: machine.mTransitions ) {
                eastl::erase_if( transition.mConditions, [parameter]( const TransitionCondition &condition ) {
                    return condition.mParameter == parameter;
                } );
            }
        }
    }

    auto AnimationGraph::RemoveGraph( const GraphID graph ) -> void {
        const auto *found{ FindGraph( graph ) };

        if ( !found ) {
            return;
        }

        const auto nodes{ found->mNodes };

        for ( const auto &node: nodes ) {
            RemoveNode( graph, node.mID );
        }

        RemoveItem( mGraphs, graph );
    }

    auto AnimationGraph::RemoveNode( const GraphID graph, const GraphID node ) -> void {
        const auto *found{ FindGraph( graph )->FindNode( node ) };

        if ( !found || found->mType == PoseNodeType::eOutput ) {
            return;
        }

        if ( const auto *machine{ FindMachine( found->mMachine ) } ) {
            const auto states{ machine->mStates };
            const auto id{ machine->mID };

            for ( const auto &state: states ) {
                RemoveGraph( state.mGraph );
            }

            RemoveItem( mMachines, id );
        }

        auto &nodes{ FindGraph( graph )->mNodes };
        RemoveItem( nodes, node );

        for ( auto &other: nodes ) {
            for ( auto &input: other.mInputs ) {
                input = input == node ? kInvalidGraphID : input;
            }
        }
    }

    auto AnimationGraph::RemoveState( const GraphID machine, const GraphID state ) -> void {
        const auto *found{ FindMachine( machine )->FindState( state ) };

        if ( !found ) {
            return;
        }

        RemoveGraph( found->mGraph );

        auto &owner{ *FindMachine( machine ) };
        RemoveItem( owner.mStates, state );
        eastl::erase_if( owner.mTransitions, [state]( const MachineTransition &transition ) {
            return transition.mFrom == state || transition.mTo == state;
        } );

        if ( owner.mEntry == state ) {
            owner.mEntry = owner.mStates.empty() ? kInvalidGraphID : owner.mStates.front().mID;
        }
    }

    auto AnimationGraph::RemoveTransition( const GraphID machine, const GraphID transition ) -> void {
        RemoveItem( FindMachine( machine )->mTransitions, transition );
    }

    auto AnimationGraph::Connect( const GraphID graph, const GraphID from, const GraphID to, const usize input ) -> bool {
        auto &owner{ *FindGraph( graph ) };
        auto *target{ owner.FindNode( to ) };

        if ( !target || input >= PoseNode::GetInputCount( target->mType ) || Feeds( owner, to, from ) ) {
            return false;
        }

        target->mInputs[input] = from;
        return true;
    }

    auto AnimationGraph::Disconnect( const GraphID graph, const GraphID to, const usize input ) -> void {
        if ( auto *target{ FindGraph( graph )->FindNode( to ) } ) {
            target->mInputs[input] = kInvalidGraphID;
        }
    }
}// namespace mikoto::animation
