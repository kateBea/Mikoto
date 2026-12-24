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
#include <EASTL/sort.h>

#include <Text/LocalizationService.hh>
#include <Core/String.hh>

#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>

#include <Application/ParticleGraphEditor.hh>

namespace mikoto::editor {
    using namespace core;
    using namespace renderer;
    using namespace particles;
    namespace ed = ax::NodeEditor;

    using Kind = ParticleItem::Kind;

    // Canvas ids: key * 8 + tag. The fixed nodes use the description's graph indices as keys,
    // modules come after them, one block per stage. A link is named by the node it enters.
    static constexpr u64 kIdStride{ 8 };
    static constexpr u64 kNodeTag{ 1 };
    static constexpr u64 kInputTag{ 2 };
    static constexpr u64 kOutputTag{ 3 };
    static constexpr u64 kLinkTag{ 4 };
    static constexpr u64 kModuleKeyBase{ ParticleEmitterDescription::kGraphFixedNodes };
    static constexpr u64 kModuleKeysPerStage{ 1u << 16 };

    // Auto layout: one column per stage between the emitter and the renderer, modules below
    // their stage's head in execution order.
    static constexpr f32 kColumnWidth{ 300.0f };
    static constexpr f32 kRowHeight{ 90.0f };
    static constexpr f32 kNodeWidth{ 200.0f };
    static constexpr f32 kHeaderGap{ 6.0f };
    static constexpr f32 kLinkThickness{ 2.0f };
    static constexpr f32 kPositionTolerance{ 0.5f };
    static constexpr f32 kDisabledAlpha{ 0.45f };
    static constexpr f32 kModuleShade{ 0.65f };// Module headers: their stage's colour, darker.
    static constexpr f32 kLinkTint{ 0.35f };   // Links: their stage's colour, towards white.
    static constexpr i32 kFitFrames{ 2 };      // Nodes have a size only after they were drawn once.

    static constexpr ImVec4 kNodeBackground{ .20f, .20f, .21f, 1 };
    static constexpr ImVec4 kNodeBorder{ .30f, .32f, .35f, 1 };
    static constexpr ImVec4 kRejectColor{ 1, .2f, .2f, 1 };
    static constexpr ImVec4 kEmitterColor{ .55f, .33f, .16f, 1 };
    static constexpr ImVec4 kEmitterStageColor{ .62f, .45f, .14f, 1 };
    static constexpr ImVec4 kParticleStageColor{ .16f, .45f, .33f, 1 };
    static constexpr ImVec4 kRendererColor{ .36f, .26f, .55f, 1 };

    // =================================================
    // Items, keys and positions
    // =================================================

    static auto ModuleKey( ParticleStage stage, u32 index ) -> u64 {
        return kModuleKeyBase + static_cast<u64>( stage ) * kModuleKeysPerStage + index;
    }

    static auto FixedIndex( const ParticleItem &item ) -> u32 {
        switch ( item.mKind ) {
            case Kind::eEmitter:
                return ParticleEmitterDescription::kGraphEmitterNode;
            case Kind::eRenderer:
                return ParticleEmitterDescription::kGraphRendererNode;
            default:
                return ParticleEmitterDescription::kGraphFirstStageNode + static_cast<u32>( item.mStage );
        }
    }

    static auto GetKey( const ParticleItem &item ) -> u64 {
        return item.mKind == Kind::eModule ? ModuleKey( item.mStage, item.mModule ) : FixedIndex( item );
    }

    static auto NodeId( u64 key ) -> ed::NodeId {
        return key * kIdStride + kNodeTag;
    }

    static auto InputPin( u64 key ) -> ed::PinId {
        return key * kIdStride + kInputTag;
    }

    static auto OutputPin( u64 key ) -> ed::PinId {
        return key * kIdStride + kOutputTag;
    }

    static auto AutoPosition( const ParticleItem &item ) -> ImVec2 {
        const auto column{ item.mKind == Kind::eEmitter ? 0u : item.mKind == Kind::eRenderer ? kParticleStageCount + 1 : static_cast<u32>( item.mStage ) + 1 };
        const auto row{ item.mKind == Kind::eModule ? item.mModule + 1 : 0u };

        return { kColumnWidth * static_cast<f32>( column ), kRowHeight * static_cast<f32>( row ) };
    }

    static auto GetGraphPosition( ParticleEmitterDescription &description, const ParticleItem &item ) -> ParticleGraphPosition & {
        if ( item.mKind == Kind::eModule ) {
            return description.GetStack( item.mStage )[item.mModule].mGraph;
        }

        return description.mGraph[FixedIndex( item )];
    }

    static auto GetPosition( ParticleEmitterDescription &description, const ParticleItem &item ) -> ImVec2 {
        const auto &graph{ GetGraphPosition( description, item ) };
        return graph.mPlaced ? ImVec2{ graph.mPosition.x, graph.mPosition.y } : AutoPosition( item );
    }

    static auto GetStageColor( ParticleStage stage ) -> ImVec4 {
        return stage < ParticleStage::eParticleSpawn ? kEmitterStageColor : kParticleStageColor;
    }

    static auto GetColor( const ParticleItem &item ) -> ImVec4 {
        switch ( item.mKind ) {
            case Kind::eEmitter:
                return kEmitterColor;
            case Kind::eRenderer:
                return kRendererColor;
            case Kind::eStage:
                return GetStageColor( item.mStage );
            case Kind::eModule: {
                const auto color{ GetStageColor( item.mStage ) };
                return { color.x * kModuleShade, color.y * kModuleShade, color.z * kModuleShade, 1 };
            }
        }

        return kNodeBorder;
    }

    static auto GetModuleLabel( const ParticleModuleDescriptor &descriptor ) -> eastl::string {
        return MKT_LOC( string::Format( "particle_module_{}", descriptor.mKey ) );
    }

    static auto GetStageLabel( ParticleStage stage ) -> eastl::string {
        return MKT_LOC( string::Format( "particle_stage_{}", GetParticleStageKey( stage ) ) );
    }

    static auto GetTitle( const ParticleEmitterDescription &description, const ParticleItem &item ) -> eastl::string {
        switch ( item.mKind ) {
            case Kind::eEmitter:
                return MKT_LOC( "particle_emitter_properties" );
            case Kind::eRenderer:
                return MKT_LOC( "particle_sprite_renderer" );
            case Kind::eStage:
                return GetStageLabel( item.mStage );
            case Kind::eModule:
                return GetModuleLabel( description.GetStack( item.mStage )[item.mModule].GetDescriptor() );
        }

        return {};
    }

    // Moves a module; returns its new index in the destination stack.
    static auto MoveModule( ParticleEmitterDescription &description, const ParticleItem &from, ParticleStage stage, u32 index ) -> u32 {
        auto &source{ description.GetStack( from.mStage ) };
        auto module{ eastl::move( source[from.mModule] ) };
        source.erase( source.begin() + from.mModule );

        // Removing it first shifts the modules after it in the same stack.
        if ( stage == from.mStage && from.mModule < index ) {
            --index;
        }

        auto &destination{ description.GetStack( stage ) };
        destination.insert( destination.begin() + index, eastl::move( module ) );

        return index;
    }

    // =================================================
    // Editor
    // =================================================

    auto ParticleGraphEditor::Reset() -> void {
        mRevision = nullptr;
        mSelected = kNoSelection;
        mSelection.reset();
        mReselect.reset();
        mSearch.Reset();
        mFit = true;
        mFitFrame = 0;
    }

    auto ParticleGraphEditor::TakeSelection() -> eastl::optional<ParticleItem> {
        auto selection{ mSelection };
        mSelection.reset();
        return selection;
    }

    auto ParticleGraphEditor::Collect( const ParticleEmitterDescription &description ) -> void {
        mNodes.clear();

        const auto push{ [this]( const ParticleItem &item ) {
            mNodes.push_back( { .mItem = item, .mKey = GetKey( item ) } );
        } };

        push( { .mKind = Kind::eEmitter } );

        for ( u32 index{}; index < kParticleStageCount; ++index ) {
            const auto stage{ static_cast<ParticleStage>( index ) };
            push( { .mKind = Kind::eStage, .mStage = stage } );

            for ( u32 module{}; module < description.GetStack( stage ).size(); ++module ) {
                push( { .mKind = Kind::eModule, .mStage = stage, .mModule = module } );
            }
        }

        push( { .mKind = Kind::eRenderer } );
    }

    auto ParticleGraphEditor::FindNode( u64 key ) const -> const Node * {
        const auto found{ eastl::find_if( mNodes.begin(), mNodes.end(), [key]( const Node &node ) {
            return node.mKey == key;
        } ) };

        return found != mNodes.end() ? found : nullptr;
    }

    auto ParticleGraphEditor::SlotAfter( const ParticleItem &item, const ParticleEmitterDescription & ) const -> eastl::optional<Slot> {
        switch ( item.mKind ) {
            case Kind::eEmitter:
                return Slot{ .mStage = ParticleStage::eEmitterSpawn, .mIndex = 0 };
            case Kind::eStage:
                return Slot{ .mStage = item.mStage, .mIndex = 0 };
            case Kind::eModule:
                return Slot{ .mStage = item.mStage, .mIndex = item.mModule + 1 };
            case Kind::eRenderer:
                return eastl::nullopt;
        }

        return eastl::nullopt;
    }

    auto ParticleGraphEditor::SlotBefore( const ParticleItem &item, const ParticleEmitterDescription &description ) const -> eastl::optional<Slot> {
        const auto lastOf{ [&description]( ParticleStage stage ) {
            return Slot{ .mStage = stage, .mIndex = static_cast<u32>( description.GetStack( stage ).size() ) };
        } };

        switch ( item.mKind ) {
            case Kind::eEmitter:
                return eastl::nullopt;
            case Kind::eStage:
                // Before a stage's head is the end of the stage before it.
                if ( item.mStage == ParticleStage::eEmitterSpawn ) {
                    return eastl::nullopt;
                }

                return lastOf( static_cast<ParticleStage>( static_cast<u32>( item.mStage ) - 1 ) );
            case Kind::eModule:
                return Slot{ .mStage = item.mStage, .mIndex = item.mModule };
            case Kind::eRenderer:
                return lastOf( ParticleStage::eParticleUpdate );
        }

        return eastl::nullopt;
    }

    auto ParticleGraphEditor::DrawToolbar( ParticleEmitterDescription &description ) -> bool {
        bool changed{};

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "particle_module_add", "Add module" ).c_str() ) ) {
            // Not at a canvas position: the new module joins its stage's column.
            mSearch.Open( 0, {} );
            mSearchPlaced = false;
        }

        ImGui::SameLine();

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "particle_graph_auto_layout", "Auto layout" ).c_str() ) ) {
            for ( auto &position: description.mGraph ) {
                position.mPlaced = false;
            }

            for ( auto &stack: description.mStacks ) {
                for ( auto &module: stack ) {
                    module.mGraph.mPlaced = false;
                }
            }

            // Lay the nodes out this frame, from the cleared positions, instead of keeping
            // the canvas positions as placed ones.
            mRevision = nullptr;
            mFit = true;
            changed = true;
        }

        ImGui::SameLine();

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "particle_graph_frame_all", "Frame all" ).c_str() ) ) {
            mFit = true;
        }

        ImGui::SameLine();
        ImGui::TextDisabled( "%s", MKT_LOC( "particle_graph_help" ).c_str() );

        return changed;
    }

    auto ParticleGraphEditor::DrawNode( ParticleEmitterDescription &description, const Node &node, usize order ) -> bool {
        const auto &item{ node.mItem };
        const auto id{ NodeId( node.mKey ) };
        auto *module{ item.mKind == Kind::eModule ? &description.GetStack( item.mStage )[item.mModule] : nullptr };
        bool changed{};

        ed::PushStyleColor( ed::StyleColor_NodeBg, kNodeBackground );
        ed::PushStyleColor( ed::StyleColor_NodeBorder, kNodeBorder );
        ed::PushStyleVar( ed::StyleVar_NodeRounding, 10.0f );
        ed::PushStyleVar( ed::StyleVar_NodePadding, ImVec4{ 12, 8, 12, 10 } );
        ed::BeginNode( id );
        ImGui::PushID( static_cast<i32>( node.mKey ) );

        const auto headerStart{ ImGui::GetCursorScreenPos() };

        if ( module ) {
            changed |= imgui::widget::ToggleSwitch( "##Enabled", module->mEnabled );
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "particle_module_enabled" ).c_str() );
            ImGui::SameLine();
        }

        // A disabled module stays in the chain, dimmed: it keeps its place and parameters.
        ImGui::PushStyleVar( ImGuiStyleVar_Alpha, module && !module->mEnabled ? kDisabledAlpha : 1.0f );
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( GetTitle( description, item ).c_str() );
        ImGui::PopStyleVar();

        ImGui::Dummy( { kNodeWidth, kHeaderGap } );

        // One row of flow pins: in on the left, out on the right.
        const auto color{ GetColor( item ) };
        const auto rowStart{ ImGui::GetCursorScreenPos() };
        const auto iconWidth{ ImGui::GetTextLineHeight() + 4.0f };

        if ( item.mKind != Kind::eEmitter ) {
            ed::BeginPin( InputPin( node.mKey ), ed::PinKind::Input );
            imgui::DrawBlueprintPinIcon( imgui::BlueprintPinShape::eFlow, true, color );
            ed::EndPin();
        }

        if ( item.mKind != Kind::eRenderer ) {
            ImGui::SetCursorScreenPos( { rowStart.x + kNodeWidth - iconWidth, rowStart.y } );
            ed::BeginPin( OutputPin( node.mKey ), ed::PinKind::Output );
            imgui::DrawBlueprintPinIcon( imgui::BlueprintPinShape::eFlow, order + 1 < mNodes.size(), color );
            ed::EndPin();
        }

        ImGui::PopID();
        ed::EndNode();
        ed::PopStyleVar( 2 );
        ed::PopStyleColor( 2 );
        imgui::DrawBlueprintHeader( id, headerStart, color );

        return changed;
    }

    auto ParticleGraphEditor::EditLinks( ParticleEmitterDescription &description ) -> bool {
        bool changed{};

        if ( ed::BeginCreate() ) {
            ed::PinId from{};
            ed::PinId to{};

            if ( ed::QueryNewLink( &from, &to ) && from && to ) {
                if ( from.Get() % kIdStride == kInputTag ) {
                    eastl::swap( from, to );
                }

                const auto *source{ FindNode( from.Get() / kIdStride ) };
                const auto *target{ FindNode( to.Get() / kIdStride ) };
                const bool pins{ from.Get() % kIdStride == kOutputTag && to.Get() % kIdStride == kInputTag };
                const auto slot{ pins && source && target ? SlotAfter( source->mItem, description ) : eastl::nullopt };

                // The module whose input is connected moves right after the source. Moving it
                // onto its own place, or into a stage it cannot run in, is refused.
                bool valid{ slot && target->mItem.mKind == Kind::eModule && source != target };

                if ( valid ) {
                    const auto &moved{ target->mItem };
                    const bool samePlace{ slot->mStage == moved.mStage && ( slot->mIndex == moved.mModule || slot->mIndex == moved.mModule + 1 ) };
                    const auto &descriptor{ description.GetStack( moved.mStage )[moved.mModule].GetDescriptor() };
                    valid = !samePlace && descriptor.AllowsStage( slot->mStage );
                }

                if ( valid ) {
                    if ( ed::AcceptNewItem() ) {
                        const auto index{ MoveModule( description, target->mItem, slot->mStage, slot->mIndex ) };
                        mReselect = ModuleKey( slot->mStage, index );
                        changed = true;
                    }
                }
                else {
                    ed::RejectNewItem( kRejectColor );
                }
            }

            ed::PinId origin{};

            if ( !changed && ed::QueryNewNode( &origin ) && origin && ed::AcceptNewItem() ) {
                mSearch.Open( origin.Get(), ImGui::GetMousePos() );
                mSearchPlaced = true;
            }
        }

        ed::EndCreate();

        if ( ed::BeginDelete() ) {
            // The chain is the execution order: links follow the modules, they are not edited.
            ed::LinkId link{};

            while ( ed::QueryDeletedLink( &link ) ) {
                ed::RejectDeletedItem();
            }

            eastl::vector<ParticleItem> removed{};
            ed::NodeId deleted{};

            while ( ed::QueryDeletedNode( &deleted ) ) {
                const auto *node{ FindNode( deleted.Get() / kIdStride ) };

                if ( node && node->mItem.mKind == Kind::eModule && !changed ) {
                    if ( ed::AcceptDeletedItem() ) {
                        removed.push_back( node->mItem );
                    }
                }
                else {
                    ed::RejectDeletedItem();
                }
            }

            // Last first, so the indices of the others still hold.
            eastl::sort( removed.begin(), removed.end(), []( const ParticleItem &a, const ParticleItem &b ) {
                return a.mModule > b.mModule;
            } );

            for ( const auto &item: removed ) {
                auto &stack{ description.GetStack( item.mStage ) };
                stack.erase( stack.begin() + item.mModule );
            }

            changed |= !removed.empty();
        }

        ed::EndDelete();

        return changed;
    }

    auto ParticleGraphEditor::DrawModuleSearch( ParticleEmitterDescription &description ) -> bool {
        if ( !mSearch.Begin( "Particle modules" ) ) {
            return false;
        }

        // From a pin: modules that fit right there. Otherwise: every module, at the end of its stage.
        const auto originId{ mSearch.GetOriginPin() };
        eastl::optional<Slot> fixed{};

        if ( originId ) {
            if ( const auto *node{ FindNode( originId / kIdStride ) } ) {
                fixed = originId % kIdStride == kOutputTag ? SlotAfter( node->mItem, description ) : SlotBefore( node->mItem, description );
            }
        }

        bool changed{};
        bool found{};

        for ( u32 index{}; index < kParticleStageCount && !changed; ++index ) {
            const auto stage{ static_cast<ParticleStage>( index ) };

            if ( originId && ( !fixed || fixed->mStage != stage ) ) {
                continue;
            }

            for ( const auto &descriptor: GetParticleModuleDescriptors() ) {
                if ( !descriptor.AllowsStage( stage ) ) {
                    continue;
                }

                const auto label{ fixed ? GetModuleLabel( descriptor ) : string::Format( "{} / {}", GetStageLabel( stage ).c_str(), GetModuleLabel( descriptor ).c_str() ) };

                if ( !mSearch.IsMatch( label.c_str() ) ) {
                    continue;
                }

                ImGui::PushID( static_cast<i32>( index ) );
                found = true;
                const bool chosen{ ImGui::Selectable( label.c_str() ) };
                ImGui::PopID();

                if ( !chosen ) {
                    continue;
                }

                auto &stack{ description.GetStack( stage ) };
                const auto slot{ fixed ? fixed->mIndex : static_cast<u32>( stack.size() ) };
                auto module{ ParticleModule::Create( descriptor.mType ) };

                if ( mSearchPlaced ) {
                    const auto position{ mSearch.GetPosition() };
                    module.mGraph = { .mPosition = { position.x, position.y }, .mPlaced = true };
                }

                stack.insert( stack.begin() + slot, eastl::move( module ) );
                mReselect = ModuleKey( stage, slot );
                changed = true;

                ImGui::CloseCurrentPopup();
                break;
            }
        }

        if ( !found ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "particle_graph_no_modules" ).c_str() );
        }

        mSearch.End();
        return changed;
    }

    // Nodes keep the place they were dragged to: once the mouse is released, every node's
    // position is written to the description.
    auto ParticleGraphEditor::CommitPositions( ParticleEmitterDescription &description ) -> bool {
        if ( ImGui::IsMouseDown( ImGuiMouseButton_Left ) ) {
            return false;
        }

        const auto moved{ eastl::any_of( mNodes.begin(), mNodes.end(), [&description]( const Node &node ) {
            const auto current{ ed::GetNodePosition( NodeId( node.mKey ) ) };
            const auto stored{ GetPosition( description, node.mItem ) };
            return std::abs( current.x - stored.x ) > kPositionTolerance || std::abs( current.y - stored.y ) > kPositionTolerance;
        } ) };

        if ( !moved ) {
            return false;
        }

        for ( const auto &node: mNodes ) {
            const auto current{ ed::GetNodePosition( NodeId( node.mKey ) ) };
            GetGraphPosition( description, node.mItem ) = { .mPosition = { current.x, current.y }, .mPlaced = true };
        }

        return true;
    }

    auto ParticleGraphEditor::Render( ParticleEmitterDescription &description, const void *revision ) -> bool {
        imgui::NodeEditorScope scope{ mContext };
        const auto previousStyle{ ed::GetStyle() };
        imgui::ApplyBlueprintStyle();

        Collect( description );

        // A replaced description may have reordered modules under the same keys: take every
        // position from it again.
        const bool restore{ revision != mRevision };
        mRevision = revision;

        bool changed{};
        ed::Begin( "Particle emitter graph" );

        for ( usize order{}; order < mNodes.size(); ++order ) {
            if ( restore ) {
                ed::SetNodePosition( NodeId( mNodes[order].mKey ), GetPosition( description, mNodes[order].mItem ) );
            }

            changed |= DrawNode( description, mNodes[order], order );
        }

        for ( usize order{ 1 }; order < mNodes.size(); ++order ) {
            const auto &node{ mNodes[order] };
            const auto stage{ GetColor( node.mItem ) };
            const ImVec4 color{ stage.x + ( 1 - stage.x ) * kLinkTint, stage.y + ( 1 - stage.y ) * kLinkTint, stage.z + ( 1 - stage.z ) * kLinkTint, 1 };

            ed::Link( node.mKey * kIdStride + kLinkTag, OutputPin( mNodes[order - 1].mKey ), InputPin( node.mKey ), color, kLinkThickness );
        }

        // One structural edit per frame: the nodes of this frame describe the stacks before it.
        if ( !changed ) {
            changed |= EditLinks( description );
        }

        if ( ed::ShowBackgroundContextMenu() ) {
            mSearch.Open( 0, ImGui::GetMousePos() );
            mSearchPlaced = true;
        }

        if ( !changed && !restore ) {
            changed |= CommitPositions( description );
        }

        ed::End();

        if ( !changed ) {
            changed |= DrawModuleSearch( description );
        }

        ed::GetStyle() = previousStyle;

        // A moved or new module stays selected once it is drawn at its new place.
        if ( restore && mReselect ) {
            ed::ClearSelection();
            ed::SelectNode( NodeId( *mReselect ) );
            mReselect.reset();
        }

        ed::NodeId selected[2]{};

        if ( ed::GetSelectedNodes( selected, 2 ) == 1 ) {
            const auto key{ selected[0].Get() / kIdStride };

            if ( key != mSelected ) {
                mSelected = key;

                if ( const auto *node{ FindNode( key ) } ) {
                    mSelection = node->mItem;
                }
            }
        }
        else {
            mSelected = kNoSelection;
        }

        if ( mFit ) {
            if ( ++mFitFrame >= kFitFrames ) {
                ed::NavigateToContent( 0.0f );
                mFit = false;
                mFitFrame = 0;
            }
        }

        return changed;
    }

}// namespace mikoto::editor
