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
#include <fstream>
#include <filesystem>

#include <EASTL/array.h>
#include <EASTL/algorithm.h>

#include <Core/Exception.hh>
#include <Text/LocalizationService.hh>

#include <Filesystem/FileSystem.hh>

#include <Assets/AssetRegistryService.hh>

#include <ImGui/Utility.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/ImGuiService.hh>

#include <Application/EditorState.hh>
#include <Application/PropertyWidgets.hh>
#include <Scene/Component.hh>
#include <Scripting/Behaviour/ProjectScripts.hh>

#include "MikotoScriptAbi.g.hh"

#include <Panels/ScriptGraphPanel.hh>

namespace mikoto::editor {
    using namespace core;
    using namespace scripting;
    namespace ed = ax::NodeEditor;

    static auto Color( scripting::ScriptGraphValueType type ) -> ImVec4 {
        switch ( type ) {
            case scripting::ScriptGraphValueType::eFlow:
                return { 1, 1, 1, 1 };
            case scripting::ScriptGraphValueType::eFloat:
                return { .55f, .86f, .2f, 1 };
            case scripting::ScriptGraphValueType::eBool:
                return { .9f, .16f, .18f, 1 };
            case scripting::ScriptGraphValueType::eKeyCode:
                return { .3f, .7f, .8f, 1 };
            case scripting::ScriptGraphValueType::eVector3:
                return { .95f, .72f, .2f, 1 };
            case scripting::ScriptGraphValueType::eString:
                return { .85f, .3f, .75f, 1 };
        }

        return { 1, 1, 1, 1 };
    }

    static auto EditGraphText( const char* label, eastl::string& value ) -> bool {
        eastl::array<char, 2048> buffer{};
        std::memcpy( buffer.data(), value.data(), eastl::min( value.size(), buffer.size() - 1 ) );

        if ( ImGui::InputText( label, buffer.data(), buffer.size() ) ) {
            value = buffer.data();
            return true;
        }

        return false;
    }

    ScriptGraphPanel::ScriptGraphPanel( const ScriptGraphPanelCreateInfo& info )
        : Panel{ "Script Graph", "Script Graph", info.mGroup, info.mIsToggleable },
          mState{ info.mState } {
        mPanelIsVisible = false;
        mGraph.InitializeDefault();
        mGeneratedCode.SetLanguage( imgui::TextLanguage::eLua );
        mGeneratedCode.SetReadOnly( true );
        mGeneratedCode.SetShowWhitespaces( false );
    }

    auto ScriptGraphPanel::Open( const filesystem::Path& requested ) -> void {
        const auto path{ requested.IsEmpty() ? filesystem::OpenFileDialog( { { MKT_LOC( "script_graph_mikoto_script_graph" ).c_str(), "mkscriptgraph" } } ) : requested };

        if ( path.IsEmpty() ) {
            return;
        }

        try {
            std::ifstream file{ std::filesystem::u8path( path.GetC_Str() ) };

            if ( !file ) {
                MKT_THROW_RUNTIME_ERROR( "Could not open script graph." );
            }

            if ( mGraph.Deserialize( YAML::Load( file ), mMessage ) ) {
                mPath = path;
                mNodeSearch.Reset();
                mContext.Reset();
                mRestore = mFit = true;
                mDirty = false;
                mResult = {};
                mCodePreviewDirty = true;
            }
        } catch ( const std::exception& e ) {
            mMessage = e.what();
        }
    }

    auto ScriptGraphPanel::Save( bool saveAs ) -> void {
        const auto selected{ saveAs || mPath.IsEmpty() ?
            filesystem::SaveFileDialog( "Script.mkscriptgraph", { { MKT_LOC( "script_graph_mikoto_script_graph" ).c_str(), "mkscriptgraph" } } ) : mPath };

        if ( selected.IsEmpty() ) {
            return;
        }

        try {
            auto path{ std::filesystem::u8path( selected.GetC_Str() ) };

            if ( path.extension().empty() ) {
                path += ".mkscriptgraph";
            }

            const auto source{ YAML::Dump( mGraph.Serialize() ) };
            std::ofstream file{ path };
            file << source;
            file.flush();

            if ( !file ) {
                MKT_THROW_RUNTIME_ERROR( "Could not save script graph." );
            }

            mPath = filesystem::Path{ path };
            mDirty = false;
            mMessage = MKT_LOC( "script_graph_graph_saved" ).c_str();
        } catch ( const std::exception& e ) {
            mMessage = e.what();
        }
    }

    auto ScriptGraphPanel::Compile() -> void {
        mResult = mCompiler.Compile( mGraph, scripting::ScriptLanguage::eLua, "GraphScript" );
        mCodePreviewDirty = true;
        mMessage = mResult.mSuccess ? "Graph compiled successfully." : "Fix the graph errors before applying it.";
    }

    auto ScriptGraphPanel::ApplyToSelected() -> void {
        if ( !mState || !mState->mSelectedEntity || mState->mViewerMode ) {
            return;
        }
        Compile();
        if ( !mResult.mSuccess ) {
            return;
        }
        Save();
        if ( mPath.IsEmpty() || mDirty ) {
            return;
        }
        // A graph is a Lua behaviour: the slot names the graph file, which the Lua runtime compiles.
        try {
            auto& actor{ *mState->mSelectedEntity };
            auto& behaviours{ actor.HasComponent<scene::BehaviourComponent>() ? actor.GetComponent<scene::BehaviourComponent>() : actor.AddComponent<scene::BehaviourComponent>() };
            const filesystem::Path source{ scripting::ProjectScripts::MakeRelative( mPath ).c_str() };

            const bool assigned{ eastl::any_of( behaviours.GetSlots().begin(), behaviours.GetSlots().end(), [&]( const scene::BehaviourSlot& slot ) {
                return slot.mLanguage == scripting::ScriptLanguage::eLua && slot.mSource == source;
            } ) };

            if ( !assigned ) {
                ( void )behaviours.Add( { .mLanguage = scripting::ScriptLanguage::eLua, .mSource = source } );
            }

            mMessage = "Graph assigned. Press Play to run it on the selected actor.";
        }
        catch ( const std::exception& error ) {
            mMessage = error.what();
        }
    }

    auto ScriptGraphPanel::OnRender( core::f32 ) -> void {
        if ( auto requested{ mState ? mState->mOpen.mScriptGraph.Take() : eastl::nullopt } ) {
            mPanelIsVisible = true;
            mPendingPath = *requested;
            if ( mDirty ) {
                mConfirmOpen = true;
            }
            else {
                Open( mPendingPath );
                mPendingPath = {};
            }
        }
        if ( !mPanelIsVisible ) {
            return;
        }
        if ( imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible ) ) {
            mPanelIsHovered = ImGui::IsWindowHovered( ImGuiHoveredFlags_ChildWindows );
            mPanelIsFocused = ImGui::IsWindowFocused( ImGuiFocusedFlags_ChildWindows );

            const auto capture = [this]() -> eastl::optional<UndoState> { return CaptureUndoState(); };
            mUndoGesture.Begin( mState->mUndo, capture );
            if ( ImGui::Button( "New" ) ) {
                ImGui::OpenPopup( "New actor graph" );
            }
            if ( ImGui::BeginPopupModal( "New actor graph", nullptr, ImGuiWindowFlags_AlwaysAutoResize ) ) {
                ImGui::TextUnformatted( mDirty ? "Discard unsaved changes and start a new graph?" : "Start a new actor graph?" );
                if ( ImGui::Button( "Create" ) ) {
                    mGraph.InitializeDefault();
                    mPath = {};
                    mContext.Reset();
                    mNodeSearch.Reset();
                    mRestore = true;
                    mFit = true;
                    mDirty = true;
                    mMessage.clear();
                    mResult = {};
                    mCodePreviewDirty = true;
                    ImGui::CloseCurrentPopup();
                }
                ImGui::SameLine();
                if ( ImGui::Button( "Cancel" ) ) {
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
            ImGui::SameLine();
            if ( ImGui::Button( "Open..." ) ) {
                mPendingPath = {};
                if ( mDirty ) {
                    ImGui::OpenPopup( "Open another graph" );
                }
                else {
                    Open();
                }
            }
            if ( mConfirmOpen ) {
                ImGui::OpenPopup( "Open another graph" );
                mConfirmOpen = false;
            }
            if ( ImGui::BeginPopupModal( "Open another graph", nullptr, ImGuiWindowFlags_AlwaysAutoResize ) ) {
                ImGui::TextUnformatted( "Discard unsaved changes and open another graph?" );
                if ( ImGui::Button( "Open graph" ) ) {
                    ImGui::CloseCurrentPopup();
                    Open( mPendingPath );
                    mPendingPath = {};
                }
                ImGui::SameLine();
                if ( ImGui::Button( "Cancel" ) ) {
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
            ImGui::SameLine();
            if ( ImGui::Button( "Save" ) ) {
                Save();
            }
            ImGui::SameLine();
            if ( ImGui::Button( "Save as..." ) ) {
                Save( true );
            }
            ImGui::SameLine();
            if ( ImGui::Button( "Compile" ) ) {
                Compile();
            }
            ImGui::SameLine();
            ImGui::BeginDisabled( !mState || !mState->mSelectedEntity || mState->mViewerMode );
            if ( ImGui::Button( "Apply to selected" ) ) {
                ApplyToSelected();
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if ( ImGui::Button( "Add node" ) ) {
                imgui::NodeEditorScope scope{ mContext };
                mNodeSearch.Open( 0, ed::ScreenToCanvas( ImGui::GetMousePos() ) );
            }
            ImGui::SameLine();
            if ( ImGui::Button( "Frame all" ) ) {
                mFit = true;
            }
            ImGui::SameLine();
            DrawInlineSwitch( "Generated code", mShowCodePreview );
            ImGui::TextDisabled( "%s%s", mPath.IsEmpty() ? "Untitled actor graph" : mPath.GetC_Str(), mDirty ? " *" : "" );
            ImGui::TextDisabled( "Drag a pin into empty space to add a compatible node. Right-click for all nodes." );
            if ( !mMessage.empty() ) {
                ImGui::TextWrapped( "%s", mMessage.c_str() );
            }
            for ( const auto& diagnostic: mResult.mDiagnostics ) {
                ImGui::TextColored( { 1.0f, 0.4f, 0.35f, 1.0f }, "Node %llu: %s", diagnostic.mNode, diagnostic.mMessage.c_str() );
            }
            DrawWorkspace();

            mUndoGesture.End( mState->mUndo, capture, [this]( UndoState before, UndoState after ) {
                const UndoDocument document{ .mKind = UndoDocumentKind::eAsset, .mName = after.mPath.IsEmpty() ? eastl::string{ "Script graph" } : eastl::string{ after.mPath.GetPath() } };
                const auto memory{ before.mText.size() + after.mText.size() };

                mState->mUndo.Push( *mState, MKT_LOC( "undo_edit_script_graph" ),
                    eastl::make_unique<UndoSnapshotCommand<UndoState>>( document, eastl::move( before ), eastl::move( after ),
                        [this]( EditorState&, const UndoState& state ) { ApplyUndoState( state ); }, memory ) );
            } );
        }
        ImGui::End();
    }

    auto ScriptGraphPanel::CaptureUndoState() const -> UndoState {
        const auto text{ YAML::Dump( mGraph.Serialize() ) };
        return { .mPath = mPath, .mText = eastl::string{ text.data(), text.size() } };
    }

    auto ScriptGraphPanel::ApplyUndoState( const UndoState& state ) -> void {
        // The panel holds one graph: another file's unsaved changes are never discarded.
        if ( state.mPath.GetPath() != mPath.GetPath() && mDirty ) {
            MKT_THROW_RUNTIME_ERROR( "The Script Graph has unsaved changes to another file." );
        }

        if ( !mGraph.Deserialize( YAML::Load( state.mText.c_str() ), mMessage ) ) {
            MKT_THROW_RUNTIME_ERROR( mMessage.c_str() );
        }

        mPath = state.mPath;
        mNodeSearch.Reset();
        mRestore = true;
        mDirty = true;
        mResult = {};
        mCodePreviewDirty = true;
        mPanelIsVisible = true;
    }

    auto ScriptGraphPanel::DrawWorkspace() -> void {
        if ( !mShowCodePreview ) {
            DrawGraph();
            return;
        }
        if ( ImGui::BeginTable( "Script graph workspace", 2,
                 ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp ) ) {
            ImGui::TableSetupColumn( "Graph", ImGuiTableColumnFlags_WidthStretch, .65f );
            ImGui::TableSetupColumn( "Generated Lua", ImGuiTableColumnFlags_WidthStretch, .35f );
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex( 0 );
            if ( ImGui::BeginChild( "Graph workspace", {}, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar ) ) {
                DrawGraph();
            }
            ImGui::EndChild();
            ImGui::TableSetColumnIndex( 1 );
            if ( ImGui::BeginChild( "Generated code workspace", {}, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar ) ) {
                DrawCodePreview();
            }
            ImGui::EndChild();
            ImGui::EndTable();
        }
    }

    auto ScriptGraphPanel::DrawCodePreview() -> void {
        if ( mCodePreviewDirty ) {
            // Use the runtime's exact Lua lowering. Refresh only on source edits
            // or document replacement; dragging and panning do not regenerate it.
            mPreviewResult = mCompiler.Compile( mGraph, scripting::ScriptLanguage::eLua, "GraphScript" );
            mGeneratedCode.SetText( mPreviewResult.mSource );
            mCodePreviewDirty = false;
        }
        ImGui::TextDisabled( "Generated Lua (read only)" );
        ImGui::SameLine();
        ImGui::BeginDisabled( !mPreviewResult.mSuccess );
        if ( ImGui::SmallButton( "Copy" ) ) {
            ImGui::SetClipboardText( mPreviewResult.mSource.c_str() );
        }
        ImGui::EndDisabled();
        for ( const auto& diagnostic: mPreviewResult.mDiagnostics ) {
            ImGui::TextColored( { 1.0f, .4f, .35f, 1.0f }, "Node %llu: %s", diagnostic.mNode, diagnostic.mMessage.c_str() );
        }
        if ( mPreviewResult.mSuccess ) {
            mGeneratedCode.Draw( "##GeneratedLua", ImGui::GetContentRegionAvail() );
        }
        else {
            ImGui::TextWrapped( "Generated code will appear when the graph compiles successfully." );
        }
    }

    auto ScriptGraphPanel::DrawNodeSearch() -> bool {
        if ( !mNodeSearch.Begin( "Script nodes" ) ) {
            return false;
        }
        const auto originID{ mNodeSearch.GetOriginPin() };
        const auto* origin{ originID ? mGraph.FindPin( originID ) : nullptr };
        bool edited{};
        bool found{};
        for ( auto value{ static_cast<int>( scripting::ScriptNodeType::eBeginPlay ) };
              value <= static_cast<int>( scripting::ScriptNodeType::eVectorAdd ); ++value ) {
            const auto type{ static_cast<scripting::ScriptNodeType>( value ) };
            scripting::ScriptGraph prototype{};
            ( void )prototype.AddNode( type );
            const auto& node{ prototype.GetNodes().front() };
            core::usize socket{};
            if ( origin ) {
                const auto match{ eastl::find_if( node.mPins.begin(), node.mPins.end(), [&]( const auto& pin ) {
                    return pin.mInput != origin->mInput && pin.mType == origin->mType;
                } ) };
                if ( match == node.mPins.end() ) {
                    continue;
                }
                socket = core::as<core::usize>( match - node.mPins.begin() );
            }
            if ( ( type == scripting::ScriptNodeType::eBeginPlay || type == scripting::ScriptNodeType::eOnUpdate ) &&
                 eastl::any_of( mGraph.GetNodes().begin(), mGraph.GetNodes().end(), [type]( const auto& existing ) {
                     return existing.mType == type;
                 } ) ) {
                continue;
            }
            if ( !mNodeSearch.IsMatch( node.mName.c_str() ) ) {
                continue;
            }
            found = true;
            if ( ImGui::Selectable( node.mName.c_str() ) ) {
                const auto position{ mNodeSearch.GetPosition() };
                const auto id{ mGraph.AddNode( type, { position.x, position.y } ) };
                auto& added{ mGraph.GetNodes().back() };
                ed::SetNodePosition( id * 16, position );
                if ( const auto* pin{ mGraph.FindPin( originID ) } ) {
                    const auto target{ added.mPins[socket].mID };
                    ( void )mGraph.Connect( pin->mInput ? target : originID, pin->mInput ? originID : target );
                }
                edited = true;
                ImGui::CloseCurrentPopup();
                break;
            }
        }
        if ( !found ) {
            ImGui::TextDisabled( "No compatible nodes." );
        }
        mNodeSearch.End();
        return edited;
    }

    auto ScriptGraphPanel::DrawGraph() -> void {
        imgui::NodeEditorScope scope{ mContext };
        const auto previous{ ed::GetStyle() };
        imgui::ApplyBlueprintStyle();
        bool edited{};
        ed::Begin( "ScriptGraphCanvas", { 0, 0 } );

        for ( auto& node: mGraph.GetNodes() ) {
            const ed::NodeId id{ node.mID * 16 };

            if ( mRestore ) {
                ed::SetNodePosition( id, { node.mPosition.x, node.mPosition.y } );
            }

            const bool error{ eastl::any_of( mResult.mDiagnostics.begin(), mResult.mDiagnostics.end(), [&]( const auto& d ) {
                return d.mNode == node.mID;
            } ) };
            ed::BeginNode( id );
            ImGui::PushID( static_cast<int>( node.mID ) );
            const auto header{ ImGui::GetCursorScreenPos() };
            ImGui::TextUnformatted( node.mName.c_str() );

            if ( !node.mBinding.empty() && ImGui::IsItemHovered() ) {
                mikoto::imgui::widget::ItemTooltip( "%s", node.mBinding.c_str() );
            }

            ImGui::Dummy( { 240, 7 } );

            if ( node.mType == scripting::ScriptNodeType::eComment ) {
                ImGui::SetNextItemWidth( 260 );
                edited |= EditGraphText( "##Comment", node.mName );
                ed::Group( { 300, 160 } );
            }
            else {
                const float left{ ImGui::GetCursorPosX() };
                float inputWidth{};
                for ( const auto& pin: node.mPins ) {
                    if ( !pin.mInput ) {
                        continue;
                    }
                    const bool connected{ eastl::any_of( mGraph.GetLinks().begin(), mGraph.GetLinks().end(), [&]( const auto& link ) {
                        return link.mDestination == pin.mID;
                    } ) };
                    const float labelWidth{ ImGui::CalcTextSize( pin.mName.c_str() ).x + ImGui::GetTextLineHeight() + 16.0f };
                    const float valueWidth{ pin.mType == scripting::ScriptGraphValueType::eVector3 ? 210.0f : 200.0f };
                    const bool editable{ !connected && pin.mType != scripting::ScriptGraphValueType::eFlow };
                    inputWidth = glm::max( inputWidth, editable ? 110.0f + valueWidth : labelWidth );
                }
                const float outputColumn{ inputWidth > 0.0f ? inputWidth + 28.0f : 110.0f };
                ImGui::BeginGroup();

                for ( auto& pin: node.mPins ) {
                    const bool connected{ eastl::any_of( mGraph.GetLinks().begin(), mGraph.GetLinks().end(), [&]( const auto& l ) {
                        return l.mSource == pin.mID || l.mDestination == pin.mID;
                    } ) };
                    ed::BeginPin( pin.mID, pin.mInput ? ed::PinKind::Input : ed::PinKind::Output );

                    if ( !pin.mInput ) {
                        ImGui::SetCursorPosX( left + outputColumn );
                        ImGui::AlignTextToFramePadding();
                        ImGui::TextUnformatted( pin.mName.c_str() );
                        ImGui::SameLine();
                    }

                    imgui::DrawBlueprintPinIcon( pin.mType == scripting::ScriptGraphValueType::eFlow ? imgui::BlueprintPinShape::eFlow : imgui::BlueprintPinShape::eData, connected, Color( pin.mType ) );
                    const auto a{ ImGui::GetItemRectMin() };
                    const auto b{ ImGui::GetItemRectMax() };
                    const ImVec2 pivot{ ( a.x + b.x ) * .5f, ( a.y + b.y ) * .5f };
                    ed::PinPivotRect( pivot, pivot );

                    if ( pin.mInput ) {
                        ImGui::SameLine();
                        ImGui::AlignTextToFramePadding();
                        ImGui::TextUnformatted( pin.mName.c_str() );
                    }

                    ed::EndPin();

                    if ( ( pin.mInput && !connected && pin.mType != scripting::ScriptGraphValueType::eFlow ) ||
                         node.mType == scripting::ScriptNodeType::eFloat || node.mType == scripting::ScriptNodeType::eVector3 ) {
                        ImGui::PushID( static_cast<int>( pin.mID ) );

                        if ( node.mType != scripting::ScriptNodeType::eFloat && node.mType != scripting::ScriptNodeType::eVector3 ) {
                            // SameLine's explicit offset also adds the current
                            // group offset. 'left' already includes the node's X.
                            ImGui::SameLine();
                            ImGui::SetCursorPosX( left + 110.0f );
                        }

                        ImGui::PushItemWidth( pin.mType == scripting::ScriptGraphValueType::eVector3 ? 210.0f : 200.0f );

                        if ( pin.mType == scripting::ScriptGraphValueType::eFloat ) {
                            edited |= ImGui::DragFloat( "##Value", &pin.mNumber, .01f );
                        }

                        if ( pin.mType == scripting::ScriptGraphValueType::eVector3 ) {
                            edited |= ImGui::DragFloat3( "##Value", &pin.mVector.x, .01f );
                        }

                        // A key of the scripting API's Key enum, by its name.
                        if ( pin.mType == scripting::ScriptGraphValueType::eKeyCode ) {
                            int key{ static_cast<int>( pin.mNumber ) };

                            if ( ImGui::Combo( "##Key", &key, scripting::abi::kKeyNames, static_cast<int>( eastl::size( scripting::abi::kKeyNames ) ) ) ) {
                                pin.mNumber = static_cast<float>( key );
                                edited = true;
                            }
                        }

                        if ( pin.mType == scripting::ScriptGraphValueType::eBool ) {
                            edited |= imgui::widget::ToggleSwitch( "##Value", pin.mBoolean );
                        }

                        if ( pin.mType == scripting::ScriptGraphValueType::eString ) {
                            edited |= EditGraphText( "##Value", pin.mText );
                        }

                        ImGui::PopItemWidth();
                        ImGui::PopID();
                    }
                }

                ImGui::EndGroup();
            }

            ImGui::PopID();
            ed::EndNode();

            if ( node.mType != scripting::ScriptNodeType::eComment ) {
                imgui::DrawBlueprintHeader( id, header, imgui::GetColor( error                                                   ? imgui::ThemeColor::eGraphErrorHeader
                                                                      : node.mType == scripting::ScriptNodeType::eBeginPlay ? imgui::ThemeColor::eGraphEventHeader
                                                                                                                            : imgui::ThemeColor::eGraphHeader ) );
            }

            const auto position{ ed::GetNodePosition( id ) };

            if ( !mRestore && ( position.x != node.mPosition.x || position.y != node.mPosition.y ) ) {
                mDirty = true;
            }

            node.mPosition = { position.x, position.y };
        }

        for ( const auto& link: mGraph.GetLinks() ) {
            ed::Link( link.mID * 16 + 15, link.mSource, link.mDestination, Color( mGraph.FindPin( link.mSource )->mType ), 2 );
        }

        if ( ed::BeginCreate() ) {
            ed::PinId a{};
            ed::PinId b{};

            if ( ed::QueryNewLink( &a, &b ) && a && b ) {
                core::u64 source{ a.Get() };
                core::u64 destination{ b.Get() };

                if ( const auto* pin{ mGraph.FindPin( source ) }; pin && pin->mInput ) {
                    eastl::swap( source, destination );
                }

                if ( mGraph.CanConnect( source, destination ) ) {
                    if ( ed::AcceptNewItem() ) {
                        edited |= mGraph.Connect( source, destination );
                    }
                }
                else {
                    ed::RejectNewItem( { 1, .2f, .2f, 1 } );
                }
            }
            ed::PinId origin{};
            if ( ed::QueryNewNode( &origin ) && origin && ed::AcceptNewItem() ) {
                mNodeSearch.Open( origin.Get(), ImGui::GetMousePos() );
            }
        }

        ed::EndCreate();

        if ( ed::BeginDelete() ) {
            ed::LinkId link{};

            while ( ed::QueryDeletedLink( &link ) ) {
                if ( ed::AcceptDeletedItem() ) {
                    mGraph.Disconnect( link.Get() / 16 );
                    edited = true;
                }
            }

            ed::NodeId node{};

            while ( ed::QueryDeletedNode( &node ) ) {
                if ( ed::AcceptDeletedItem() ) {
                    mGraph.RemoveNode( node.Get() / 16 );
                    edited = true;
                }
            }
        }

        ed::EndDelete();
        if ( ed::ShowBackgroundContextMenu() ) {
            mNodeSearch.Open( 0, ImGui::GetMousePos() );
        }
        ed::End();
        edited |= DrawNodeSearch();

        if ( mFit ) {
            ed::NavigateToContent();
            mFit = false;
        }

        mRestore = false;
        ed::GetStyle() = previous;

        if ( edited ) {
            mCodePreviewDirty = true;
            mDirty = true;
            mResult = {};
            mMessage.clear();
        }
    }
}// namespace mikoto::editor
