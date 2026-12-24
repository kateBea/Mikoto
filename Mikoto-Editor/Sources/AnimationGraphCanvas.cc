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
#include <EASTL/array.h>

#include <glm/glm.hpp>

#include <Application/AnimationGraphCanvas.hh>

#include <Core/String.hh>

#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    using namespace mikoto::core;
    using namespace mikoto::animation;
    namespace ed = ax::NodeEditor;

    // Canvas ids: the document's id times the stride, plus what of it. A machine's own id names its two
    // fixed ends.
    static constexpr u64 kIdStride{ 8 };
    static constexpr u64 kNodeTag{ 1 };
    static constexpr u64 kOutputTag{ 2 };
    static constexpr u64 kFirstInputTag{ 3 };
    static constexpr u64 kFirstLinkTag{ 5 };
    static constexpr u64 kAnyTag{ 6 };
    static constexpr u64 kAnyOutputTag{ 7 };

    static constexpr f32 kNodeWidth{ 190.0f };
    static constexpr f32 kHeaderGap{ 6.0f };
    static constexpr f32 kLinkThickness{ 2.0f };
    static constexpr f32 kPlaceTolerance{ 0.5f };
    static constexpr f32 kPasteOffset{ 40.0f };
    static constexpr i32 kFramesToFit{ 2 };
    // Below this a node doesn't count.
    static constexpr f32 kVisibleWeight{ 0.01f };

    static constexpr ImVec4 kNodeBackground{ 0.20f, 0.20f, 0.21f, 1.0f };
    static constexpr ImVec4 kOutputColor{ 0.36f, 0.26f, 0.55f, 1.0f };
    static constexpr ImVec4 kClipColor{ 0.16f, 0.42f, 0.36f, 1.0f };
    static constexpr ImVec4 kMixColor{ 0.20f, 0.36f, 0.55f, 1.0f };
    static constexpr ImVec4 kMachineColor{ 0.52f, 0.35f, 0.16f, 1.0f };
    static constexpr ImVec4 kRigColor{ 0.50f, 0.22f, 0.32f, 1.0f };
    static constexpr ImVec4 kEndColor{ 0.30f, 0.42f, 0.30f, 1.0f };
    static constexpr ImVec4 kPinColor{ 0.90f, 0.90f, 0.92f, 1.0f };

    // By type.
    static constexpr eastl::array<cstr, static_cast<usize>( PoseNodeType::eCount )> kNodeKeys{
        "anim_node_output", "anim_node_clip", "anim_node_blend", "anim_node_blend_space", "anim_node_additive",
        "anim_node_layer", "anim_node_state_machine", "anim_node_rig", "anim_node_rest_pose",
    };

    // The names of the inputs of the nodes with two.
    static constexpr eastl::array<cstr, kPoseNodeInputs> kBlendInputs{ "anim_input_from", "anim_input_to" };
    static constexpr eastl::array<cstr, kPoseNodeInputs> kLayerInputs{ "anim_input_base", "anim_input_over" };

    static auto GetColor( const PoseNodeType type ) -> ImVec4 {
        switch ( type ) {
            case PoseNodeType::eOutput:
                return kOutputColor;
            case PoseNodeType::eStateMachine:
                return kMachineColor;
            case PoseNodeType::eRig:
                return kRigColor;
            case PoseNodeType::eBlend:
            case PoseNodeType::eAdditive:
            case PoseNodeType::eLayer:
                return kMixColor;
            default:
                return kClipColor;
        }
    }

    static auto GetNodeId( const GraphID id ) -> ed::NodeId {
        return id * kIdStride + kNodeTag;
    }

    static auto GetOutputPin( const GraphID id ) -> ed::PinId {
        return id * kIdStride + kOutputTag;
    }

    static auto GetInputPin( const GraphID id, const usize input ) -> ed::PinId {
        return id * kIdStride + kFirstInputTag + input;
    }

    static auto GetItem( const u64 id ) -> GraphID {
        return static_cast<GraphID>( id / kIdStride );
    }

    static auto GetTag( const u64 id ) -> u64 {
        return id % kIdStride;
    }

    static auto IsOutput( const u64 pin ) -> bool {
        return GetTag( pin ) == kOutputTag || GetTag( pin ) == kAnyOutputTag;
    }

    static auto ToImVec2( const float2 &value ) -> ImVec2 {
        return { value.x, value.y };
    }

    static auto ToFloat2( const ImVec2 &value ) -> float2 {
        return { value.x, value.y };
    }

    auto GetPoseNodeLabel( const PoseNodeType type ) -> eastl::string {
        return MKT_LOC( kNodeKeys[static_cast<usize>( type )] );
    }

    static auto GetBorder( const f32 weight ) -> ImVec4 {
        const auto idle{ imgui::GetColor( imgui::ThemeColor::eGraphNodeBorder ) };
        const auto active{ imgui::GetColor( imgui::ThemeColor::eGraphNodeActive ) };
        const auto share{ glm::clamp( weight, 0.0f, 1.0f ) };
        return { glm::mix( idle.x, active.x, share ), glm::mix( idle.y, active.y, share ), glm::mix( idle.z, active.z, share ), 1.0f };
    }

    static auto DrawPin( const ed::PinId pin, const ed::PinKind kind, const bool connected ) -> void {
        ed::BeginPin( pin, kind );
        imgui::DrawBlueprintPinIcon( imgui::BlueprintPinShape::eFlow, connected, kPinColor );
        ed::EndPin();
    }

    static auto BeginNode( const ed::NodeId id, const f32 weight ) -> ImVec2 {
        ed::PushStyleColor( ed::StyleColor_NodeBg, kNodeBackground );
        ed::PushStyleColor( ed::StyleColor_NodeBorder, GetBorder( weight ) );
        ed::PushStyleVar( ed::StyleVar_NodeRounding, 10.0f );
        ed::PushStyleVar( ed::StyleVar_NodePadding, ImVec4{ 12.0f, 8.0f, 12.0f, 10.0f } );
        ed::PushStyleVar( ed::StyleVar_NodeBorderWidth, weight > kVisibleWeight ? 2.0f : 1.0f );
        ed::BeginNode( id );
        return ImGui::GetCursorScreenPos();
    }

    static auto EndNode( const ed::NodeId id, const ImVec2 header, const ImVec4 &color ) -> void {
        ed::EndNode();
        ed::PopStyleVar( 3 );
        ed::PopStyleColor( 2 );
        imgui::DrawBlueprintHeader( id, header, color );
    }

    static auto DrawTitle( const eastl::string &title ) -> void {
        ImGui::TextUnformatted( title.c_str() );
        ImGui::Dummy( { kNodeWidth, kHeaderGap } );
    }

    // ---------------------------------------------------------------- Levels

    auto AnimationGraphCanvas::Reset() -> void {
        mPath.clear();
        mSelection = {};
        mSearch.Reset();
        mPlace = true;
        mFramesToFit = kFramesToFit;
    }

    auto AnimationGraphCanvas::Fit() -> void {
        mFramesToFit = kFramesToFit;
    }

    auto AnimationGraphCanvas::Refresh() -> void {
        mPlace = true;
    }

    auto AnimationGraphCanvas::GetSelection() const -> const Item & {
        return mSelection;
    }

    auto AnimationGraphCanvas::GetLevel() const -> const Level & {
        return mPath.back();
    }

    // Undo may have taken away what the path goes through.
    auto AnimationGraphCanvas::CheckPath( const AnimationGraph &graph ) -> void {
        const auto lost{ eastl::find_if( mPath.begin(), mPath.end(), [&graph]( const Level &level ) {
            return level.mIsMachine ? graph.FindMachine( level.mID ) == nullptr : graph.FindGraph( level.mID ) == nullptr;
        } ) };

        if ( lost != mPath.end() ) {
            mPath.erase( lost, mPath.end() );
            mPlace = true;
            mFramesToFit = kFramesToFit;
        }

        if ( mPath.empty() ) {
            mPath.push_back( { .mID = graph.mRoot } );
        }
    }

    auto AnimationGraphCanvas::Enter( const AnimationGraph &graph, const Item &item ) -> void {
        Level next{};

        if ( item.mKind == ItemKind::eNode ) {
            const auto *owner{ graph.FindGraph( item.mOwner ) };
            const auto *node{ owner ? owner->FindNode( item.mID ) : nullptr };
            next = { .mIsMachine = true, .mID = node ? node->mMachine : kInvalidGraphID };
        }
        else if ( item.mKind == ItemKind::eState ) {
            const auto *owner{ graph.FindMachine( item.mOwner ) };
            const auto *state{ owner ? owner->FindState( item.mID ) : nullptr };
            next = { .mID = state ? state->mGraph : kInvalidGraphID };
        }

        if ( next.mID != kInvalidGraphID ) {
            mPath.push_back( next );
            mSelection = {};
            mPlace = true;
            mFramesToFit = kFramesToFit;
        }
    }

    auto AnimationGraphCanvas::DrawPath( const AnimationGraph &graph ) -> void {
        CheckPath( graph );

        for ( usize index{}; index < mPath.size(); ++index ) {
            const auto &level{ mPath[index] };
            const auto *machine{ level.mIsMachine ? graph.FindMachine( level.mID ) : nullptr };
            const auto *poses{ level.mIsMachine ? nullptr : graph.FindGraph( level.mID ) };

            // A state's graph goes by the state's name, which may have been changed since.
            eastl::string name{ machine ? machine->mName : poses->mName };

            if ( index > 0 && poses ) {
                for ( const auto &state: graph.FindMachine( mPath[index - 1].mID )->mStates ) {
                    name = state.mGraph == level.mID ? state.mName : name;
                }
            }

            if ( index > 0 ) {
                ImGui::SameLine();
                ImGui::TextDisabled( ">" );
                ImGui::SameLine();
            }

            ImGui::PushID( static_cast<i32>( index ) );
            const auto last{ index + 1 == mPath.size() };

            if ( ImGui::SmallButton( name.empty() ? "-" : name.c_str() ) && !last ) {
                mPath.resize( index + 1 );
                mSelection = {};
                mPlace = true;
                mFramesToFit = kFramesToFit;
            }

            ImGui::PopID();
        }
    }

    // ---------------------------------------------------------------- Nodes

    auto AnimationGraphCanvas::DrawNode( const AnimationGraph &graph, const PoseNode &node, const f32 weight ) -> void {
        const auto id{ GetNodeId( node.mID ) };
        const auto header{ BeginNode( id, weight ) };
        const auto type{ GetPoseNodeLabel( node.mType ) };
        DrawTitle( node.mName.empty() ? type : node.mName );

        // What it plays or how much it mixes, in a line.
        const auto nameOf{ [&graph]( const GraphID parameter ) {
            const auto *found{ graph.FindParameter( parameter ) };
            return found ? found->mName : eastl::string{};
        } };
        eastl::string about{ node.mName.empty() ? eastl::string{} : type };

        if ( node.mType == PoseNodeType::eClip ) {
            about = node.mClip.empty() ? MKT_LOC( "anim_no_clip" ) : node.mClip;
        }
        else if ( node.mType == PoseNodeType::eBlendSpace ) {
            about = string::Format( "{} x {}{}", node.mPoints.size(), nameOf( node.mParameterX ), node.mParameterY == kInvalidGraphID ? "" : ", " + nameOf( node.mParameterY ) );
        }
        else if ( node.mType == PoseNodeType::eLayer ) {
            about = node.mMask.empty() ? MKT_LOC( "anim_no_mask" ) : node.mMask;
        }
        else if ( node.mType == PoseNodeType::eStateMachine ) {
            const auto *machine{ graph.FindMachine( node.mMachine ) };
            about = machine ? machine->mName : about;
        }

        if ( !about.empty() ) {
            ImGui::TextDisabled( "%s", about.c_str() );
        }

        const auto inputs{ PoseNode::GetInputCount( node.mType ) };
        const auto start{ ImGui::GetCursorScreenPos() };

        for ( usize input{}; input < inputs; ++input ) {
            DrawPin( GetInputPin( node.mID, input ), ed::PinKind::Input, node.mInputs[input] != kInvalidGraphID );

            if ( inputs > 1 ) {
                const auto &names{ node.mType == PoseNodeType::eBlend ? kBlendInputs : kLayerInputs };
                ImGui::SameLine();
                ImGui::TextUnformatted( MKT_LOC( names[input] ).c_str() );
            }
        }

        const auto end{ ImGui::GetCursorScreenPos() };

        if ( node.mType != PoseNodeType::eOutput ) {
            ImGui::SetCursorScreenPos( { start.x + kNodeWidth - ImGui::GetTextLineHeight(), start.y } );
            DrawPin( GetOutputPin( node.mID ), ed::PinKind::Output, true );
        }

        if ( inputs > 1 ) {
            ImGui::SetCursorScreenPos( end );
            ImGui::Dummy( { 1.0f, 1.0f } );
        }

        EndNode( id, header, GetColor( node.mType ) );
    }

    auto AnimationGraphCanvas::DrawState( const StateMachine &machine, const MachineState &state, const MachineStatus *status ) -> void {
        const auto id{ GetNodeId( state.mID ) };
        const auto current{ status && status->mState == state.mID };
        const auto leaving{ status && status->mPrevious == state.mID };
        const auto weight{ current ? status->mWeight : leaving ? 1.0f - status->mWeight : 0.0f };
        const auto header{ BeginNode( id, weight ) };
        DrawTitle( state.mName );

        const auto start{ ImGui::GetCursorScreenPos() };
        DrawPin( GetInputPin( state.mID, 0 ), ed::PinKind::Input, true );

        if ( current ) {
            ImGui::SameLine();
            ImGui::TextDisabled( "%.1f s", status->mSeconds );
        }
        else if ( machine.mEntry == state.mID ) {
            ImGui::SameLine();
            ImGui::TextDisabled( "%s", MKT_LOC( "anim_entry" ).c_str() );
        }

        ImGui::SetCursorScreenPos( { start.x + kNodeWidth - ImGui::GetTextLineHeight(), start.y } );
        DrawPin( GetOutputPin( state.mID ), ed::PinKind::Output, true );
        EndNode( id, header, kMachineColor );
    }

    // Where the machine starts, and the place transitions from any state leave from.
    auto AnimationGraphCanvas::DrawMachineEnds( const StateMachine &machine ) -> void {
        const auto draw{ [&]( const u64 tag, const u64 pin, const cstr label ) {
            const ed::NodeId id{ machine.mID * kIdStride + tag };
            const auto header{ BeginNode( id, 0.0f ) };
            ImGui::TextUnformatted( MKT_LOC( label ).c_str() );
            ImGui::SameLine();
            DrawPin( machine.mID * kIdStride + pin, ed::PinKind::Output, true );
            EndNode( id, header, kEndColor );
        } };

        draw( kNodeTag, kOutputTag, "anim_entry" );
        draw( kAnyTag, kAnyOutputTag, "anim_any_state" );
    }

    auto AnimationGraphCanvas::DrawTransitions( const StateMachine &machine, const MachineStatus *status ) -> void {
        const auto usual{ imgui::GetColor( imgui::ThemeColor::eGraphLink ) };
        const auto off{ imgui::GetColor( imgui::ThemeColor::eGraphLinkDisabled ) };
        const auto active{ imgui::GetColor( imgui::ThemeColor::eGraphNodeActive ) };

        if ( machine.mEntry != kInvalidGraphID ) {
            ed::Link( machine.mID * kIdStride + kFirstLinkTag, machine.mID * kIdStride + kOutputTag, GetInputPin( machine.mEntry, 0 ), usual, kLinkThickness );
        }

        for ( const auto &transition: machine.mTransitions ) {
            const auto from{ transition.mFrom == kInvalidGraphID ? ed::PinId{ machine.mID * kIdStride + kAnyOutputTag } : GetOutputPin( transition.mFrom ) };
            const auto taken{ status && status->mTransition == transition.mID };
            const ed::LinkId link{ transition.mID * kIdStride + kFirstLinkTag };
            ed::Link( link, from, GetInputPin( transition.mTo, 0 ), taken ? active : transition.mEnabled ? usual : off, kLinkThickness );

            if ( taken ) {
                ed::Flow( link );
            }
        }
    }

    // ---------------------------------------------------------------- Editing

    auto AnimationGraphCanvas::EditLinks( AnimationGraph &graph ) -> bool {
        const auto level{ GetLevel() };
        auto changed{ false };

        if ( ed::BeginCreate() ) {
            ed::PinId from{};
            ed::PinId to{};

            if ( ed::QueryNewLink( &from, &to ) && from && to ) {
                if ( IsOutput( to.Get() ) ) {
                    eastl::swap( from, to );
                }

                const auto valid{ IsOutput( from.Get() ) && !IsOutput( to.Get() ) };

                if ( !valid ) {
                    ed::RejectNewItem( imgui::GetColor( imgui::ThemeColor::eError ) );
                }
                else if ( ed::AcceptNewItem() ) {
                    const auto source{ GetItem( from.Get() ) };
                    const auto target{ GetItem( to.Get() ) };

                    if ( !level.mIsMachine ) {
                        changed = graph.Connect( level.mID, source, target, GetTag( to.Get() ) - kFirstInputTag );
                    }
                    else if ( GetTag( from.Get() ) == kOutputTag && source == level.mID ) {
                        graph.FindMachine( level.mID )->mEntry = target;
                        changed = true;
                    }
                    else {
                        const auto any{ GetTag( from.Get() ) == kAnyOutputTag };
                        auto &transition{ graph.AddTransition( level.mID, any ? kInvalidGraphID : source, target ) };
                        // Without a rule yet it waits for the end of the state.
                        transition.mHasExitTime = !any;
                        changed = true;
                    }
                }
            }

            ed::PinId origin{};

            if ( !changed && ed::QueryNewNode( &origin ) && origin && ed::AcceptNewItem() ) {
                mSearch.Open( origin.Get(), ImGui::GetMousePos() );
            }
        }

        ed::EndCreate();
        return changed || DeleteItems( graph );
    }

    auto AnimationGraphCanvas::DeleteItems( AnimationGraph &graph ) -> bool {
        const auto level{ GetLevel() };
        auto changed{ false };

        if ( ed::BeginDelete() ) {
            ed::LinkId link{};

            while ( ed::QueryDeletedLink( &link ) ) {
                const auto item{ GetItem( link.Get() ) };

                if ( level.mIsMachine && item == level.mID ) {
                    // A machine starts somewhere; connect the entry elsewhere to change it.
                    ed::RejectDeletedItem();
                }
                else if ( ed::AcceptDeletedItem() ) {
                    if ( level.mIsMachine ) {
                        graph.RemoveTransition( level.mID, item );
                    }
                    else {
                        graph.Disconnect( level.mID, item, GetTag( link.Get() ) - kFirstLinkTag );
                    }

                    changed = true;
                }
            }

            ed::NodeId node{};

            while ( ed::QueryDeletedNode( &node ) ) {
                const auto item{ GetItem( node.Get() ) };
                const auto *poses{ level.mIsMachine ? nullptr : graph.FindGraph( level.mID ) };
                const auto *found{ poses ? poses->FindNode( item ) : nullptr };
                const auto fixed{ level.mIsMachine ? item == level.mID : !found || found->mType == PoseNodeType::eOutput };

                if ( fixed || !ed::AcceptDeletedItem() ) {
                    ed::RejectDeletedItem();
                    continue;
                }

                if ( level.mIsMachine ) {
                    graph.RemoveState( level.mID, item );
                }
                else {
                    graph.RemoveNode( level.mID, item );
                }

                changed = true;
            }
        }

        ed::EndDelete();
        return changed;
    }

    auto AnimationGraphCanvas::DrawSearch( AnimationGraph &graph ) -> bool {
        const auto level{ GetLevel() };

        if ( !mSearch.Begin( "Animation nodes" ) ) {
            return false;
        }

        auto changed{ false };
        const auto place{ ToFloat2( mSearch.GetPosition() ) };
        const auto origin{ mSearch.GetOriginPin() };

        const auto connect{ [&]( const GraphID made ) {
            if ( origin == 0 ) {
                return;
            }

            const auto item{ GetItem( origin ) };

            if ( !IsOutput( origin ) ) {
                ( void )graph.Connect( level.mID, made, item, GetTag( origin ) - kFirstInputTag );
            }
            else if ( PoseNode::GetInputCount( graph.FindGraph( level.mID )->FindNode( made )->mType ) > 0 ) {
                ( void )graph.Connect( level.mID, item, made, 0 );
            }
        } };

        if ( level.mIsMachine ) {
            const auto label{ MKT_LOC( "anim_new_state" ) };

            if ( mSearch.IsMatch( label.c_str() ) && ImGui::Selectable( label.c_str() ) ) {
                const auto made{ graph.AddState( level.mID, label, {}, place ).mID };

                if ( origin != 0 && IsOutput( origin ) ) {
                    const auto any{ GetTag( origin ) == kAnyOutputTag };
                    const auto entry{ !any && GetItem( origin ) == level.mID };

                    if ( entry ) {
                        graph.FindMachine( level.mID )->mEntry = made;
                    }
                    else {
                        graph.AddTransition( level.mID, any ? kInvalidGraphID : GetItem( origin ), made ).mHasExitTime = !any;
                    }
                }

                mSelect = made;
                changed = true;
                ImGui::CloseCurrentPopup();
            }
        }
        else {
            for ( usize index{}; index < static_cast<usize>( PoseNodeType::eCount ); ++index ) {
                const auto type{ static_cast<PoseNodeType>( index ) };
                const auto label{ GetPoseNodeLabel( type ) };

                if ( type == PoseNodeType::eOutput || !mSearch.IsMatch( label.c_str() ) || !ImGui::Selectable( label.c_str() ) ) {
                    continue;
                }

                const auto made{ graph.AddNode( level.mID, type, place ).mID };
                connect( made );
                mSelect = made;
                changed = true;
                ImGui::CloseCurrentPopup();
                break;
            }
        }

        mSearch.End();
        return changed;
    }

    // A clip from the list becomes a node, or a state of its own.
    auto AnimationGraphCanvas::DropClip( AnimationGraph &graph, const ImRect &canvas ) -> bool {
        const auto level{ GetLevel() };
        auto changed{ false };

        if ( !ImGui::BeginDragDropTargetCustom( canvas, ImGui::GetID( "Canvas clips" ) ) ) {
            return changed;
        }

        if ( const auto *payload{ ImGui::AcceptDragDropPayload( kAnimationClipPayload ) } ) {
            const eastl::string clip{ static_cast<const char *>( payload->Data ) };
            const auto place{ ToFloat2( ed::ScreenToCanvas( ImGui::GetMousePos() ) ) };

            if ( level.mIsMachine ) {
                mSelect = graph.AddState( level.mID, clip, clip, place ).mID;
            }
            else {
                auto &node{ graph.AddNode( level.mID, PoseNodeType::eClip, place ) };
                node.mClip = clip;
                mSelect = node.mID;
            }

            changed = true;
        }

        ImGui::EndDragDropTarget();
        return changed;
    }

    auto AnimationGraphCanvas::GetSelectedIDs() const -> eastl::vector<GraphID> {
        eastl::vector<ed::NodeId> selected( static_cast<usize>( ed::GetSelectedObjectCount() ) );
        selected.resize( static_cast<usize>( ed::GetSelectedNodes( selected.data(), static_cast<i32>( selected.size() ) ) ) );

        eastl::vector<GraphID> ids{};

        for ( const auto &node: selected ) {
            ids.push_back( GetItem( node.Get() ) );
        }

        return ids;
    }

    auto AnimationGraphCanvas::CopyAndPaste( AnimationGraph &graph ) -> bool {
        const auto &level{ GetLevel() };

        if ( ImGui::GetIO().WantTextInput || !ImGui::IsWindowFocused( ImGuiFocusedFlags_ChildWindows ) ) {
            return false;
        }

        if ( ImGui::IsKeyChordPressed( ImGuiMod_Ctrl | ImGuiKey_C ) ) {
            mCopied = GetSelectedIDs();
            mCopiedFrom = level;
            return false;
        }

        if ( !ImGui::IsKeyChordPressed( ImGuiMod_Ctrl | ImGuiKey_V ) || mCopiedFrom.mIsMachine != level.mIsMachine ) {
            return false;
        }

        auto changed{ false };
        const float2 offset{ kPasteOffset };

        for ( const auto id: mCopied ) {
            GraphID made{};

            if ( level.mIsMachine ) {
                const auto *source{ graph.FindMachine( mCopiedFrom.mID ) };
                const auto *state{ source ? source->FindState( id ) : nullptr };
                made = state ? graph.CopyState( mCopiedFrom.mID, id, level.mID, state->mPlace + offset ) : kInvalidGraphID;
            }
            else {
                const auto *source{ graph.FindGraph( mCopiedFrom.mID ) };
                const auto *node{ source ? source->FindNode( id ) : nullptr };
                made = node ? graph.CopyNode( mCopiedFrom.mID, id, level.mID, node->mPlace + offset ) : kInvalidGraphID;
            }

            mSelect = made != kInvalidGraphID ? made : mSelect;
            changed |= made != kInvalidGraphID;
        }

        return changed;
    }

    // What was dragged stays there: once the mouse is released, places go to the document.
    auto AnimationGraphCanvas::CommitPlaces( AnimationGraph &graph ) -> bool {
        if ( ImGui::IsMouseDown( ImGuiMouseButton_Left ) ) {
            return false;
        }

        auto changed{ false };
        const auto commit{ [&changed]( const ed::NodeId node, float2 &place ) {
            const auto now{ ToFloat2( ed::GetNodePosition( node ) ) };

            if ( glm::any( glm::greaterThan( glm::abs( now - place ), float2{ kPlaceTolerance } ) ) ) {
                place = now;
                changed = true;
            }
        } };

        const auto &level{ GetLevel() };

        if ( level.mIsMachine ) {
            auto &machine{ *graph.FindMachine( level.mID ) };
            commit( machine.mID * kIdStride + kNodeTag, machine.mEntryPlace );
            commit( machine.mID * kIdStride + kAnyTag, machine.mAnyPlace );

            for ( auto &state: machine.mStates ) {
                commit( GetNodeId( state.mID ), state.mPlace );
            }
        }
        else {
            for ( auto &node: graph.FindGraph( level.mID )->mNodes ) {
                commit( GetNodeId( node.mID ), node.mPlace );
            }
        }

        return changed;
    }

    auto AnimationGraphCanvas::UpdateSelection( const AnimationGraph &graph ) -> void {
        const auto &level{ GetLevel() };
        mSelection = {};

        if ( ed::GetSelectedObjectCount() != 1 ) {
            return;
        }

        const auto nodes{ GetSelectedIDs() };
        ed::LinkId link{};

        if ( !nodes.empty() ) {
            const auto known{ level.mIsMachine ? graph.FindMachine( level.mID )->FindState( nodes.front() ) != nullptr : graph.FindGraph( level.mID )->FindNode( nodes.front() ) != nullptr };

            if ( known ) {
                mSelection = { .mKind = level.mIsMachine ? ItemKind::eState : ItemKind::eNode, .mOwner = level.mID, .mID = nodes.front() };
            }
        }
        else if ( level.mIsMachine && ed::GetSelectedLinks( &link, 1 ) == 1 && GetItem( link.Get() ) != level.mID ) {
            mSelection = { .mKind = ItemKind::eTransition, .mOwner = level.mID, .mID = GetItem( link.Get() ) };
        }
    }

    // ---------------------------------------------------------------- Every frame

    auto AnimationGraphCanvas::Draw( AnimationGraph &graph, const AnimationGraphInstance *live ) -> bool {
        CheckPath( graph );

        imgui::NodeEditorScope scope{ mContext };
        const auto previousStyle{ ed::GetStyle() };
        imgui::ApplyBlueprintStyle();

        const auto level{ GetLevel() };
        const auto place{ eastl::exchange( mPlace, false ) };
        const auto put{ [place]( const ed::NodeId node, const float2 &position ) {
            if ( place ) {
                ed::SetNodePosition( node, ToImVec2( position ) );
            }
        } };

        const auto corner{ ImGui::GetCursorScreenPos() };
        const auto size{ ImGui::GetContentRegionAvail() };
        ed::Begin( "Animation graph" );

        if ( level.mIsMachine ) {
            const auto &machine{ *graph.FindMachine( level.mID ) };
            const MachineStatus *status{};

            for ( const auto &candidate: live ? live->GetMachines() : eastl::span<const MachineStatus>{} ) {
                status = candidate.mMachine == level.mID ? &candidate : status;
            }

            put( machine.mID * kIdStride + kNodeTag, machine.mEntryPlace );
            put( machine.mID * kIdStride + kAnyTag, machine.mAnyPlace );
            DrawMachineEnds( machine );

            for ( const auto &state: machine.mStates ) {
                put( GetNodeId( state.mID ), state.mPlace );
                DrawState( machine, state, status );
            }

            DrawTransitions( machine, status );
        }
        else {
            const auto &poses{ *graph.FindGraph( level.mID ) };

            for ( const auto &node: poses.mNodes ) {
                put( GetNodeId( node.mID ), node.mPlace );
                DrawNode( graph, node, live ? live->GetNodeWeight( node.mID ) : 0.0f );
            }

            for ( const auto &node: poses.mNodes ) {
                for ( usize input{}; input < node.mInputs.size(); ++input ) {
                    if ( poses.FindNode( node.mInputs[input] ) ) {
                        const auto weight{ live ? live->GetNodeWeight( node.mInputs[input] ) : 0.0f };
                        const auto color{ imgui::GetColor( weight > kVisibleWeight ? imgui::ThemeColor::eGraphNodeActive : imgui::ThemeColor::eGraphLink ) };
                        ed::Link( node.mID * kIdStride + kFirstLinkTag + input, GetOutputPin( node.mInputs[input] ), GetInputPin( node.mID, input ), color, kLinkThickness );
                    }
                }
            }
        }

        auto changed{ EditLinks( graph ) };
        const auto entered{ ed::GetDoubleClickedNode() };

        if ( ed::ShowBackgroundContextMenu() ) {
            mSearch.Open( 0, ImGui::GetMousePos() );
        }

        if ( !changed && !place ) {
            changed |= CommitPlaces( graph );
        }

        ed::End();

        // One structural edit a frame: what was drawn is the graph before it.
        if ( !changed ) {
            changed = DropClip( graph, { corner, { corner.x + size.x, corner.y + size.y } } ) || DrawSearch( graph ) || CopyAndPaste( graph );
        }

        if ( mSelect != kInvalidGraphID ) {
            // A new node shows where the document has it, and is the one to edit next.
            const auto id{ GetNodeId( mSelect ) };
            const auto *state{ level.mIsMachine ? graph.FindMachine( level.mID )->FindState( mSelect ) : nullptr };
            const auto *node{ level.mIsMachine ? nullptr : graph.FindGraph( level.mID )->FindNode( mSelect ) };

            if ( state || node ) {
                ed::SetNodePosition( id, ToImVec2( state ? state->mPlace : node->mPlace ) );
                ed::SelectNode( id );
            }

            mSelect = kInvalidGraphID;
        }

        UpdateSelection( graph );

        if ( mFramesToFit > 0 && --mFramesToFit == 0 ) {
            ed::NavigateToContent( 0.0f );
        }

        ed::GetStyle() = previousStyle;

        if ( entered && !changed ) {
            Enter( graph, { .mKind = level.mIsMachine ? ItemKind::eState : ItemKind::eNode, .mOwner = level.mID, .mID = GetItem( entered.Get() ) } );
        }

        return changed;
    }
}// namespace mikoto::editor
