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

#include <Animation/AnimationWorld.hh>

#include <Application/EditorState.hh>
#include <Application/PropertyWidgets.hh>

#include <Core/Exception.hh>
#include <Core/String.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Panels/AnimationGraphPanel.hh>

#include <Scene/Component.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    using namespace mikoto::core;
    using namespace mikoto::animation;

    static constexpr f32 kNarrowestColumn{ 180.0f };
    static constexpr f32 kPreviewShare{ 0.55f };
    static constexpr f32 kDetailsShare{ 0.58f };
    static constexpr f32 kBlendSpaceHeight{ 220.0f };
    static constexpr f32 kPointRadius{ 5.0f };
    // The plane shows this much around its points.
    static constexpr f32 kPlaneMargin{ 0.15f };
    static constexpr float2 kWeightBounds{ 0.0f, 1.0f };
    static constexpr float2 kSmoothingBounds{ 0.0f, 1.0f };
    static constexpr float2 kSpeedBounds{ 0.0f, 3.0f };
    static constexpr float2 kBlendBounds{ 0.0f, 2.0f };
    static constexpr float2 kExitBounds{ 0.0f, 3.0f };

    static constexpr eastl::array<cstr, static_cast<usize>( ConditionOperator::eCount )> kComparisons{ "==", "!=", ">", "<", ">=", "<=" };
    static constexpr eastl::array<cstr, static_cast<usize>( GraphParameterType::eCount )> kParameterTypeKeys{
        "anim_type_float", "anim_type_integer", "anim_type_bool", "anim_type_trigger",
    };

    static auto GetExtension() -> cstr {
        // Without its dot, as file dialogs want it.
        return AnimationGraph::kExtension + 1;
    }

    static auto Label( const cstr key ) -> eastl::string {
        return imgui::widget::LocalizedLabel( key );
    }

    static auto EditName( const cstr id, eastl::string &name ) -> bool {
        ImGui::SetNextItemWidth( -1.0f );
        return EditText( id, name );
    }

    AnimationGraphPanel::AnimationGraphPanel( const AnimationGraphPanelCreateInfo &info )
        : Panel{ "Animation Graph", "Animation Graph", info.mGroup, info.mIsToggleable },
          mState{ info.mState } {
        mPanelIsVisible = false;
        mPanelHeaderName = imgui::widget::MakeIconTitle( imgui::GetStringFromUnicode( 58896 ).c_str(), mPanelName );
    }

    // ---------------------------------------------------------------- The document

    auto AnimationGraphPanel::Changed() -> void {
        mUnsaved = true;
        AnimationGraph::Preview( mPath, mGraph );
    }

    auto AnimationGraphPanel::Open( const filesystem::Path &path ) -> void {
        const auto graph{ AnimationGraph::Load( path ) };

        if ( !graph ) {
            mMessage = string::Format( fmt::runtime( MKT_LOC( "anim_cannot_open" ).c_str() ), path.GetC_Str() );
            return;
        }

        mGraph = *graph;
        mPath = path;
        mUnsaved = false;
        mMessage.clear();
        mPoint = 0;
        mCanvas.Reset();
    }

    auto AnimationGraphPanel::RequestOpen( const filesystem::Path &path ) -> void {
        if ( mUnsaved && !( path == mPath ) ) {
            mPendingPath = path;
            mAsksToDiscard = true;
        }
        else if ( !( path == mPath ) ) {
            Open( path );
        }
    }

    auto AnimationGraphPanel::New() -> void {
        const auto name{ string::Format( "Character{}", AnimationGraph::kExtension ) };
        const auto path{ filesystem::SaveFileDialog( name.c_str(), { { MKT_LOC( "anim_graph_asset" ).c_str(), GetExtension() } } ) };

        if ( path.IsEmpty() ) {
            return;
        }

        if ( !AnimationGraph::Create().Save( path ) ) {
            mMessage = string::Format( fmt::runtime( MKT_LOC( "anim_cannot_save" ).c_str() ), path.GetC_Str() );
            return;
        }

        RequestOpen( path );
    }

    auto AnimationGraphPanel::Save() -> void {
        if ( mGraph.Save( mPath ) ) {
            mUnsaved = false;
            mMessage.clear();
        }
        else {
            mMessage = string::Format( fmt::runtime( MKT_LOC( "anim_cannot_save" ).c_str() ), mPath.GetC_Str() );
        }
    }

    auto AnimationGraphPanel::ApplyUndoState( const UndoState &state ) -> void {
        // The panel holds one graph: another file's unsaved changes are never dropped.
        if ( !( state.mPath == mPath ) && mUnsaved ) {
            MKT_THROW_RUNTIME_ERROR( "The Animation Graph has unsaved changes to another file." );
        }

        if ( !( state.mPath == mPath ) ) {
            mCanvas.Reset();
        }

        mGraph = state.mGraph;
        mPath = state.mPath;
        mPanelIsVisible = true;
        mCanvas.Refresh();
        Changed();
    }

    auto AnimationGraphPanel::DrawDiscardPrompt() -> void {
        const auto title{ Label( "anim_discard_title" ) };

        if ( eastl::exchange( mAsksToDiscard, false ) ) {
            ImGui::OpenPopup( title.c_str() );
        }

        if ( !imgui::widget::BeginDialog( title.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize ) ) {
            return;
        }

        ImGui::TextUnformatted( MKT_LOC( "anim_discard_text" ).c_str() );

        const auto open{ [this] {
            ImGui::CloseCurrentPopup();
            Open( eastl::exchange( mPendingPath, {} ) );
        } };

        if ( ImGui::Button( Label( "anim_save_and_open" ).c_str() ) ) {
            Save();
            open();
        }

        ImGui::SameLine();

        if ( ImGui::Button( Label( "anim_discard" ).c_str() ) ) {
            // Characters show the file again.
            AnimationGraph::Reload( mPath );
            open();
        }

        ImGui::SameLine();

        if ( ImGui::Button( Label( "anim_cancel" ).c_str() ) ) {
            ImGui::CloseCurrentPopup();
        }

        imgui::widget::EndDialog();
    }

    // ---------------------------------------------------------------- The window

    auto AnimationGraphPanel::OnRender( const f32 timeStep ) -> void {
        if ( const auto requested{ mState->mOpen.mAnimationGraph.Take() } ) {
            mPanelIsVisible = true;
            RequestOpen( *requested );
        }

        if ( !mPanelIsVisible ) {
            return;
        }

        if ( !imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible ) ) {
            ImGui::End();
            return;
        }

        mPanelIsHovered = ImGui::IsWindowHovered( ImGuiHoveredFlags_ChildWindows );
        mPanelIsFocused = ImGui::IsWindowFocused( ImGuiFocusedFlags_ChildWindows );

        DrawDiscardPrompt();

        if ( mPath.IsEmpty() ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "anim_graph_help" ).c_str() );
            DrawToolbar();
            ImGui::End();
            return;
        }

        const auto capture = [this]() -> eastl::optional<UndoState> { return UndoState{ .mPath = mPath, .mGraph = mGraph }; };
        mUndoGesture.Begin( mState->mUndo, capture );
        DrawToolbar();

        auto *live{ FindLive() };
        const auto size{ ImGui::GetContentRegionAvail() };

        // Character and clips, graph, details; the lines between them can be dragged.
        if ( ImGui::BeginTable( "Layout", 3, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV, size ) ) {
            ImGui::TableSetupColumn( "Character", ImGuiTableColumnFlags_WidthFixed, mSideWidth );
            ImGui::TableSetupColumn( "Graph", ImGuiTableColumnFlags_WidthStretch );
            ImGui::TableSetupColumn( "Details", ImGuiTableColumnFlags_WidthFixed, mDetailsWidth );
            ImGui::TableNextRow( 0, size.y );

            ImGui::TableNextColumn();
            DrawPreview( size.y * kPreviewShare, timeStep );
            DrawClips();

            ImGui::TableNextColumn();
            mCanvas.DrawPath( mGraph );

            if ( ImGui::BeginChild( "Canvas" ) && mCanvas.Draw( mGraph, live ? live->GetGraph() : nullptr ) ) {
                Changed();
            }

            ImGui::EndChild();

            ImGui::TableNextColumn();

            if ( ImGui::BeginChild( "Selection", { 0.0f, size.y * kDetailsShare } ) ) {
                DrawDetails();
            }

            ImGui::EndChild();

            if ( ImGui::BeginChild( "Parameters" ) ) {
                DrawParameters( live );
            }

            ImGui::EndChild();
            ImGui::EndTable();
        }

        mUndoGesture.End( mState->mUndo, capture, [this]( UndoState before, UndoState after ) {
            const UndoDocument document{ .mKind = UndoDocumentKind::eAsset, .mName = eastl::string{ after.mPath.GetPath() } };
            const auto memory{ ( before.mGraph.GetIDCount() + after.mGraph.GetIDCount() ) * sizeof( PoseNode ) };
            mState->mUndo.Push( *mState, MKT_LOC( "undo_edit_animation_graph" ),
                eastl::make_unique<UndoSnapshotCommand<UndoState>>( document, eastl::move( before ), eastl::move( after ),
                    [this]( EditorState &, const UndoState &state ) { ApplyUndoState( state ); }, memory ) );
        } );

        ImGui::End();
    }

    auto AnimationGraphPanel::FindLive() -> Animator * {
        const auto *actor{ mState->mRuntimeActive ? mState->mSelectedEntity : nullptr };

        if ( actor && actor->IsValid() && actor->HasComponent<scene::AnimatorComponent>() && mState->mActiveScene ) {
            auto *animator{ mState->mActiveScene->GetAnimation().Find( actor->GetComponent<scene::AnimatorComponent>().GetAnimatorID() ) };

            if ( animator && animator->GetGraph() && animator->GetGraphPath() == mPath ) {
                return animator;
            }
        }

        auto *animator{ mPreview.GetAnimator() };
        return animator && animator->GetGraph() ? animator : nullptr;
    }

    auto AnimationGraphPanel::DrawToolbar() -> void {
        const ImVec2 size{ 0.0f, ImGui::GetFrameHeight() };

        if ( imgui::widget::IconLabelButton( "##New", ICON_MD_NOTE_ADD, MKT_LOC( "anim_new" ), false, size ) ) {
            New();
        }

        ImGui::SameLine();

        if ( imgui::widget::IconLabelButton( "##Open", ICON_MD_FOLDER_OPEN, MKT_LOC( "anim_open" ), false, size ) ) {
            if ( const auto path{ filesystem::OpenFileDialog( { { MKT_LOC( "anim_graph_asset" ).c_str(), GetExtension() } } ) }; !path.IsEmpty() ) {
                RequestOpen( path );
            }
        }

        if ( !mPath.IsEmpty() ) {
            ImGui::SameLine();
            ImGui::BeginDisabled( !mUnsaved );

            if ( imgui::widget::IconLabelButton( "##Save", ICON_MD_SAVE, MKT_LOC( "anim_save" ), false, size ) ) {
                Save();
            }

            ImGui::EndDisabled();
            ImGui::SameLine();

            if ( imgui::widget::IconLabelButton( "##Fit", ICON_MD_FIT_SCREEN, MKT_LOC( "anim_fit" ), false, size ) ) {
                mCanvas.Fit();
            }

            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled( "%s%s", eastl::string{ mPath.GetFilename() }.c_str(), mUnsaved ? " *" : "" );
        }

        if ( !mMessage.empty() ) {
            ImGui::TextColored( imgui::GetColor( imgui::ThemeColor::eError ), "%s", mMessage.c_str() );
        }

        ImGui::Separator();
    }

    // ---------------------------------------------------------------- The character

    auto AnimationGraphPanel::DrawPreview( const f32 height, const f32 seconds ) -> void {
        const auto name{ mGraph.mModel.IsEmpty() ? MKT_LOC( "anim_choose_character" ) : eastl::string{ mGraph.mModel.GetFilename() } };

        if ( ImGui::Button( ( name + "###Character" ).c_str(), { -1.0f, 0.0f } ) ) {
            if ( const auto path{ filesystem::OpenFileDialog( { { MKT_LOC( "anim_character_model" ).c_str(), "glb,gltf,fbx" } } ) }; !path.IsEmpty() ) {
                mGraph.mModel = path;
                Changed();
            }
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "anim_character_help" ).c_str() );
        mPreview.SetModel( mGraph.mModel );

        if ( auto *animator{ mPreview.GetAnimator() }; animator && !( animator->GetGraphPath() == mPath ) ) {
            animator->SetGraph( mPath );
            ( void )animator->PlayGraph( 0.0f );
        }

        mPreview.Draw( { ImGui::GetContentRegionAvail().x, height - ImGui::GetFrameHeightWithSpacing() * 2.0f }, mPreviewPlays ? seconds * mPreviewSpeed : 0.0f );

        if ( ImGui::Button( mPreviewPlays ? Label( "anim_pause" ).c_str() : Label( "anim_play" ).c_str() ) ) {
            mPreviewPlays = !mPreviewPlays;
        }

        ImGui::SameLine();

        if ( ImGui::Button( Label( "anim_restart" ).c_str() ) ) {
            if ( auto *animator{ mPreview.GetAnimator() } ) {
                animator->PlayCurrentAnimation();
            }
        }

        ImGui::SameLine();
        ImGui::SetNextItemWidth( -1.0f );
        ImGui::SliderFloat( "##Speed", &mPreviewSpeed, 0.0f, 2.0f, "%.2fx" );
    }

    auto AnimationGraphPanel::DrawClips() -> void {
        ImGui::SeparatorText( MKT_LOC( "anim_clips" ).c_str() );
        const auto *animator{ mPreview.GetAnimator() };

        if ( !animator ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "anim_clips_empty" ).c_str() );
            return;
        }

        imgui::widget::SearchFilter( "##ClipFilter", mClipFilter, MKT_LOC( "anim_search" ) );

        if ( ImGui::BeginChild( "Clips" ) ) {
            for ( const auto &[name, clip]: animator->GetAnimationList() ) {
                if ( !mClipFilter.PassFilter( name.c_str() ) ) {
                    continue;
                }

                if ( ImGui::Selectable( name.c_str(), false, ImGuiSelectableFlags_AllowDoubleClick ) && ImGui::IsMouseDoubleClicked( ImGuiMouseButton_Left ) ) {
                    mState->mOpen.mClipSettings.Request( { .mModel = mGraph.mModel, .mClip = name } );
                }

                if ( ImGui::BeginDragDropSource() ) {
                    ImGui::SetDragDropPayload( kAnimationClipPayload, name.c_str(), name.size() + 1 );
                    ImGui::TextUnformatted( name.c_str() );
                    ImGui::EndDragDropSource();
                }

                imgui::widget::ItemTooltip( "%s", MKT_LOC( "anim_clip_help" ).c_str() );
                ImGui::SameLine( ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize( "00.00 s" ).x );
                ImGui::TextDisabled( "%.2f s", clip->GetDuration() );
            }
        }

        ImGui::EndChild();
    }

    // ---------------------------------------------------------------- Parameters

    auto AnimationGraphPanel::DrawParameters( Animator *live ) -> void {
        ImGui::SeparatorText( MKT_LOC( "anim_parameters" ).c_str() );

        if ( ImGui::Button( Label( "anim_add_parameter" ).c_str(), { -1.0f, 0.0f } ) ) {
            ImGui::OpenPopup( "New parameter" );
        }

        if ( ImGui::BeginPopup( "New parameter" ) ) {
            for ( usize type{}; type < kParameterTypeKeys.size(); ++type ) {
                const auto label{ MKT_LOC( kParameterTypeKeys[type] ) };

                if ( ImGui::Selectable( label.c_str() ) ) {
                    ( void )mGraph.AddParameter( label, static_cast<GraphParameterType>( type ) );
                    Changed();
                }
            }

            ImGui::EndPopup();
        }

        auto *running{ live ? live->GetGraph() : nullptr };
        GraphID removed{};

        if ( !ImGui::BeginTable( "Parameters", 3, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg | ImGuiTableFlags_PadOuterX ) ) {
            return;
        }

        ImGui::TableSetupColumn( "Name", ImGuiTableColumnFlags_WidthStretch, 1.0f );
        ImGui::TableSetupColumn( "Value", ImGuiTableColumnFlags_WidthStretch, 1.0f );
        ImGui::TableSetupColumn( "More", ImGuiTableColumnFlags_WidthFixed );

        for ( auto &parameter: mGraph.mParameters ) {
            ImGui::PushID( static_cast<i32>( parameter.mID ) );
            ImGui::TableNextColumn();

            if ( EditName( "##Name", parameter.mName ) ) {
                Changed();
            }

            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth( -1.0f );

            // The running value: moving it steers the character, and leaves the file alone.
            auto value{ running ? running->GetParameter( parameter.mID, parameter.mDefault ) : parameter.mDefault };
            auto edited{ false };

            switch ( parameter.mType ) {
                case GraphParameterType::eInteger: {
                    auto whole{ static_cast<i32>( glm::round( value ) ) };
                    edited = ImGui::InputInt( "##Value", &whole );
                    value = static_cast<f32>( whole );
                    break;
                }
                case GraphParameterType::eBool: {
                    auto on{ value > 0.0f };
                    edited = imgui::widget::ToggleSwitch( "##Value", on );
                    value = on ? 1.0f : 0.0f;
                    break;
                }
                case GraphParameterType::eTrigger:
                    edited = ImGui::Button( Label( "anim_fire" ).c_str(), { -1.0f, 0.0f } );
                    value = 1.0f;
                    break;
                default:
                    edited = ImGui::DragFloat( "##Value", &value, 0.02f );
                    break;
            }

            if ( edited && running ) {
                running->SetParameter( parameter.mID, value );
            }

            ImGui::TableNextColumn();

            if ( imgui::widget::IconButton( "##More", ICON_MD_MORE_VERT, { ImGui::GetFrameHeight(), ImGui::GetFrameHeight() } ) ) {
                ImGui::OpenPopup( "More" );
            }

            if ( ImGui::BeginPopup( "More" ) ) {
                const auto starts{ string::Format( fmt::runtime( MKT_LOC( "anim_start_with" ).c_str() ), value ) };

                if ( parameter.mType != GraphParameterType::eTrigger && ImGui::Selectable( starts.c_str() ) ) {
                    parameter.mDefault = value;
                    Changed();
                }

                if ( ImGui::Selectable( Label( "anim_remove" ).c_str() ) ) {
                    removed = parameter.mID;
                }

                ImGui::EndPopup();
            }

            ImGui::PopID();
        }

        ImGui::EndTable();

        if ( removed != kInvalidGraphID ) {
            mGraph.RemoveParameter( removed );
            Changed();
        }

        // What the running machines are doing, in words.
        for ( const auto &status: running ? running->GetMachines() : eastl::span<const MachineStatus>{} ) {
            const auto *machine{ mGraph.FindMachine( status.mMachine ) };
            const auto *state{ machine ? machine->FindState( status.mState ) : nullptr };

            if ( state ) {
                ImGui::TextDisabled( "%s: %s, %.1f s", machine->mName.c_str(), state->mName.c_str(), status.mSeconds );
            }
        }
    }

    // ---------------------------------------------------------------- Details

    auto AnimationGraphPanel::EditClip( const cstr label, eastl::string &clip, const cstr help ) -> bool {
        auto changed{ false };
        const auto *animator{ mPreview.GetAnimator() };
        NextProperty( MKT_LOC( label ), help ? eastl::string_view{ MKT_LOC( help ) } : eastl::string_view{} );
        ImGui::PushID( label );

        if ( ImGui::BeginCombo( "##Clip", clip.empty() ? "-" : clip.c_str(), ImGuiComboFlags_HeightLarge ) ) {
            if ( ImGui::Selectable( "-", clip.empty() ) ) {
                clip.clear();
                changed = true;
            }

            if ( animator ) {
                for ( const auto &[name, data]: animator->GetAnimationList() ) {
                    if ( ImGui::Selectable( name.c_str(), name == clip ) ) {
                        clip = name;
                        changed = true;
                    }
                }
            }

            ImGui::EndCombo();
        }

        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( kAnimationClipPayload ) } ) {
                clip = static_cast<const char *>( payload->Data );
                changed = true;
            }

            ImGui::EndDragDropTarget();
        }

        ImGui::PopID();
        return changed;
    }

    auto AnimationGraphPanel::EditParameter( const cstr label, GraphID &parameter ) -> bool {
        const auto *current{ mGraph.FindParameter( parameter ) };
        auto changed{ false };

        // One with a hidden label stands beside others in a row; the rest are a row of a property table.
        if ( label[0] != '#' ) {
            NextProperty( MKT_LOC( label ) );
        }

        ImGui::PushID( label );

        if ( ImGui::BeginCombo( "##Parameter", current ? current->mName.c_str() : "-" ) ) {
            if ( ImGui::Selectable( "-", current == nullptr ) ) {
                parameter = kInvalidGraphID;
                changed = true;
            }

            for ( const auto &candidate: mGraph.mParameters ) {
                ImGui::PushID( static_cast<i32>( candidate.mID ) );

                if ( ImGui::Selectable( candidate.mName.c_str(), candidate.mID == parameter ) ) {
                    parameter = candidate.mID;
                    changed = true;
                }

                ImGui::PopID();
            }

            ImGui::EndCombo();
        }

        ImGui::PopID();
        return changed;
    }

    auto AnimationGraphPanel::DrawDetails() -> void {
        const auto &item{ mCanvas.GetSelection() };
        ImGui::SeparatorText( MKT_LOC( "anim_details" ).c_str() );

        if ( item.mKind == AnimationGraphCanvas::ItemKind::eNode ) {
            auto *owner{ mGraph.FindGraph( item.mOwner ) };

            if ( auto *node{ owner ? owner->FindNode( item.mID ) : nullptr } ) {
                DrawNodeDetails( *node );
            }
        }
        else if ( auto *machine{ mGraph.FindMachine( item.mOwner ) } ) {
            if ( auto *state{ machine->FindState( item.mID ) } ) {
                DrawStateDetails( *machine, *state );
            }
            else if ( auto *transition{ machine->FindTransition( item.mID ) } ) {
                DrawTransitionDetails( *machine, *transition );
            }
        }
        else {
            ImGui::TextWrapped( "%s", MKT_LOC( "anim_canvas_help" ).c_str() );
        }
    }

    auto AnimationGraphPanel::DrawNodeDetails( PoseNode &node ) -> void {
        auto changed{ false };
        ImGui::TextDisabled( "%s", GetPoseNodeLabel( node.mType ).c_str() );

        if ( node.mType == PoseNodeType::eOutput ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "anim_output_help" ).c_str() );
            return;
        }

        const auto plays{ node.mType == PoseNodeType::eClip || node.mType == PoseNodeType::eBlendSpace };
        const auto mixes{ node.mType == PoseNodeType::eBlend || node.mType == PoseNodeType::eAdditive || node.mType == PoseNodeType::eLayer || node.mType == PoseNodeType::eRig };
        auto *machine{ node.mType == PoseNodeType::eStateMachine ? mGraph.FindMachine( node.mMachine ) : nullptr };

        if ( BeginPropertyTable( "Node" ) ) {
            changed |= DrawTextRow( "rig_name", node.mName );

            if ( node.mType == PoseNodeType::eClip ) {
                changed |= EditClip( "anim_clip", node.mClip );
            }

            if ( node.mType == PoseNodeType::eAdditive ) {
                changed |= EditClip( "anim_reference", node.mReference, "anim_reference_help" );
            }

            if ( node.mType == PoseNodeType::eLayer ) {
                changed |= EditMask( node.mMask );
                changed |= DrawSwitchRow( "anim_keeps_direction", node.mKeepsDirection, "anim_keeps_direction_help" );
            }

            if ( machine ) {
                changed |= DrawTextRow( "anim_node_state_machine", machine->mName );
            }

            if ( plays ) {
                changed |= DrawFloatRow( "anim_speed", node.mSpeed, kSpeedBounds );
                changed |= EditParameter( "anim_speed_parameter", node.mSpeedParameter );
                changed |= DrawSwitchRow( "anim_loop", node.mLoop );
            }

            if ( mixes ) {
                changed |= DrawFloatRow( "anim_weight", node.mWeight, kWeightBounds, "%.2f", true );
                changed |= EditParameter( "anim_weight_parameter", node.mWeightParameter );
            }

            if ( mixes || node.mType == PoseNodeType::eBlendSpace ) {
                changed |= DrawFloatRow( "anim_smoothing", node.mSmoothing, kSmoothingBounds, "%.2f s", false, "anim_smoothing_help" );
            }

            ImGui::EndTable();
        }

        if ( node.mType == PoseNodeType::eBlendSpace ) {
            DrawBlendSpace( node );
        }

        if ( machine && ImGui::Button( Label( "anim_enter" ).c_str(), { -1.0f, 0.0f } ) ) {
            mCanvas.Enter( mGraph, mCanvas.GetSelection() );
        }

        if ( changed ) {
            Changed();
        }
    }

    // One of the masks of the character's rig.
    auto AnimationGraphPanel::EditMask( eastl::string &mask ) -> bool {
        const auto *animator{ mPreview.GetAnimator() };
        const auto *rig{ animator ? animator->GetRig() : nullptr };
        auto changed{ false };
        NextProperty( MKT_LOC( "anim_mask" ), MKT_LOC( "anim_mask_help" ) );

        if ( ImGui::BeginCombo( "##Mask", mask.empty() ? "-" : mask.c_str() ) ) {
            for ( const auto &candidate: rig ? rig->GetRig()->mMasks : eastl::vector<RigMask>{} ) {
                if ( ImGui::Selectable( candidate.mName.c_str(), candidate.mName == mask ) ) {
                    mask = candidate.mName;
                    changed = true;
                }
            }

            ImGui::EndCombo();
        }

        return changed;
    }

    auto AnimationGraphPanel::DrawBlendSpace( PoseNode &node ) -> void {
        auto changed{ false };
        ImGui::SeparatorText( MKT_LOC( "anim_clips" ).c_str() );

        if ( BeginPropertyTable( "Axes" ) ) {
            changed |= EditParameter( "anim_across", node.mParameterX );
            changed |= EditParameter( "anim_up", node.mParameterY );
            ImGui::EndTable();
        }

        const auto flat{ node.mParameterY == kInvalidGraphID };

        // The plane, a little larger than what is on it.
        float2 low{ 0.0f };
        float2 high{ 1.0f };

        for ( const auto &point: node.mPoints ) {
            low = glm::min( low, point.mPosition );
            high = glm::max( high, point.mPosition );
        }

        const auto margin{ ( high - low ) * kPlaneMargin };
        low -= margin;
        high += margin;

        const auto origin{ ImGui::GetCursorScreenPos() };
        const ImVec2 size{ ImGui::GetContentRegionAvail().x, flat ? kBlendSpaceHeight * 0.3f : kBlendSpaceHeight };
        auto *draw{ ImGui::GetWindowDrawList() };
        const ImVec2 corner{ origin.x + size.x, origin.y + size.y };
        draw->AddRectFilled( origin, corner, imgui::GetColorU32( imgui::ThemeColor::eTimelineBackground ) );

        const auto toScreen{ [&]( const float2 &place ) {
            const auto share{ ( place - low ) / ( high - low ) };
            return ImVec2{ origin.x + share.x * size.x, flat ? origin.y + size.y * 0.5f : origin.y + ( 1.0f - share.y ) * size.y };
        } };
        const auto fromScreen{ [&]( const ImVec2 &place ) {
            const float2 share{ ( place.x - origin.x ) / size.x, 1.0f - ( place.y - origin.y ) / size.y };
            const auto point{ low + share * ( high - low ) };
            return flat ? float2{ point.x, 0.0f } : point;
        } };

        const auto line{ imgui::GetColorU32( imgui::ThemeColor::eTimelineLine ) };
        const auto zero{ toScreen( float2{ 0.0f } ) };
        draw->AddLine( { origin.x, zero.y }, { corner.x, zero.y }, line );
        draw->AddLine( { zero.x, origin.y }, { zero.x, corner.y }, line );

        ImGui::SetNextItemAllowOverlap();
        ImGui::InvisibleButton( "Plane", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight );
        auto *live{ FindLive() };
        auto *running{ live ? live->GetGraph() : nullptr };

        // Dragging on the plane steers the character there.
        if ( running && ImGui::IsItemActive() && ImGui::IsMouseDown( ImGuiMouseButton_Left ) ) {
            const auto place{ fromScreen( ImGui::GetMousePos() ) };
            running->SetParameter( node.mParameterX, place.x );
            running->SetParameter( node.mParameterY, place.y );
        }

        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( kAnimationClipPayload ) } ) {
                node.mPoints.push_back( { .mClip = static_cast<const char *>( payload->Data ), .mPosition = fromScreen( ImGui::GetMousePos() ) } );
                mPoint = node.mPoints.size() - 1;
                changed = true;
            }

            ImGui::EndDragDropTarget();
        }

        for ( usize index{}; index < node.mPoints.size(); ++index ) {
            auto &point{ node.mPoints[index] };
            const auto place{ toScreen( point.mPosition ) };
            ImGui::PushID( static_cast<i32>( index ) );
            imgui::widget::PlacedButton( "Point", { place.x - kPointRadius, place.y - kPointRadius }, { place.x + kPointRadius, place.y + kPointRadius } );

            if ( ImGui::IsItemActivated() ) {
                mPoint = index;
            }

            if ( ImGui::IsItemActive() && ImGui::IsMouseDragging( ImGuiMouseButton_Left ) ) {
                point.mPosition = fromScreen( ImGui::GetMousePos() );
                changed = true;
            }

            imgui::widget::ItemTooltip( "%s", point.mClip.c_str() );
            draw->AddCircleFilled( place, kPointRadius, imgui::GetColorU32( index == mPoint ? imgui::ThemeColor::eTimelineSelectedKey : imgui::ThemeColor::eTimelineKey ) );
            draw->AddText( { place.x + kPointRadius * 1.5f, place.y - ImGui::GetTextLineHeight() }, imgui::GetColorU32( imgui::ThemeColor::eTimelineText ), point.mClip.c_str() );
            ImGui::PopID();
        }

        if ( running ) {
            const auto now{ toScreen( { running->GetParameter( node.mParameterX, 0.0f ), running->GetParameter( node.mParameterY, 0.0f ) } ) };
            draw->AddCircle( now, kPointRadius * 1.6f, imgui::GetColorU32( imgui::ThemeColor::eGizmoActive ), 0, 2.0f );
        }

        ImGui::PushStyleColor( ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );
        ImGui::TextWrapped( "%s", MKT_LOC( "anim_plane_help" ).c_str() );
        ImGui::PopStyleColor();

        if ( ImGui::Button( Label( "anim_add_clip" ).c_str() ) ) {
            node.mPoints.push_back( {} );
            mPoint = node.mPoints.size() - 1;
            changed = true;
        }

        if ( mPoint < node.mPoints.size() ) {
            auto &point{ node.mPoints[mPoint] };
            ImGui::SameLine();

            if ( ImGui::Button( Label( "anim_remove" ).c_str() ) ) {
                node.mPoints.erase( node.mPoints.begin() + mPoint );
                Changed();
                return;
            }

            if ( BeginPropertyTable( "Point" ) ) {
                changed |= EditClip( "anim_clip", point.mClip );
                NextProperty( MKT_LOC( "anim_place" ) );
                changed |= ImGui::DragFloat2( "##Place", &point.mPosition.x, 0.02f );
                changed |= DrawFloatRow( "anim_speed", point.mSpeed, kSpeedBounds );
                ImGui::EndTable();
            }
        }

        if ( changed ) {
            Changed();
        }
    }

    auto AnimationGraphPanel::DrawStateDetails( StateMachine &machine, MachineState &state ) -> void {
        ImGui::TextDisabled( "%s", MKT_LOC( "anim_state" ).c_str() );
        auto *poses{ mGraph.FindGraph( state.mGraph ) };
        const auto *output{ poses ? poses->GetOutput() : nullptr };
        auto *node{ output ? poses->FindNode( output->mInputs.front() ) : nullptr };
        auto changed{ false };

        if ( BeginPropertyTable( "State" ) ) {
            changed |= DrawTextRow( "rig_name", state.mName );

            // A state that only plays a clip is edited right here.
            if ( node && node->mType == PoseNodeType::eClip ) {
                changed |= EditClip( "anim_clip", node->mClip );
                changed |= DrawFloatRow( "anim_speed", node->mSpeed, kSpeedBounds );
                changed |= DrawSwitchRow( "anim_loop", node->mLoop );
            }

            ImGui::EndTable();
        }

        if ( output && output->mInputs.front() == kInvalidGraphID ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "anim_state_empty" ).c_str() );
        }

        if ( ImGui::Button( Label( "anim_enter" ).c_str(), { -1.0f, 0.0f } ) ) {
            mCanvas.Enter( mGraph, mCanvas.GetSelection() );
        }

        ImGui::BeginDisabled( machine.mEntry == state.mID );

        if ( ImGui::Button( Label( "anim_make_entry" ).c_str(), { -1.0f, 0.0f } ) ) {
            machine.mEntry = state.mID;
            changed = true;
        }

        ImGui::EndDisabled();

        if ( changed ) {
            Changed();
        }
    }

    auto AnimationGraphPanel::DrawTransitionDetails( StateMachine &machine, MachineTransition &transition ) -> void {
        const auto *from{ machine.FindState( transition.mFrom ) };
        const auto *to{ machine.FindState( transition.mTo ) };
        ImGui::Text( "%s > %s", from ? from->mName.c_str() : MKT_LOC( "anim_any_state" ).c_str(), to ? to->mName.c_str() : "-" );

        auto changed{ false };

        if ( BeginPropertyTable( "Transition" ) ) {
            changed |= DrawSwitchRow( "anim_enabled", transition.mEnabled );
            changed |= DrawFloatRow( "anim_blend_seconds", transition.mBlendDuration, kBlendBounds, "%.2f s" );
            changed |= DrawSwitchRow( "anim_has_exit_time", transition.mHasExitTime, "anim_exit_time_help" );

            if ( transition.mHasExitTime ) {
                changed |= DrawFloatRow( "anim_exit_time", transition.mExitTime, kExitBounds, "%.2f" );
            }

            ImGui::EndTable();
        }

        ImGui::SeparatorText( MKT_LOC( "anim_conditions" ).c_str() );
        auto removed{ transition.mConditions.size() };

        for ( usize index{}; index < transition.mConditions.size(); ++index ) {
            auto &condition{ transition.mConditions[index] };
            const auto *parameter{ mGraph.FindParameter( condition.mParameter ) };
            ImGui::PushID( static_cast<i32>( index ) );
            ImGui::SetNextItemWidth( ImGui::GetContentRegionAvail().x * 0.4f );

            if ( EditParameter( "##Parameter", condition.mParameter ) ) {
                condition.mThreshold = 0.0f;
                changed = true;
            }

            if ( parameter && parameter->mType == GraphParameterType::eBool ) {
                auto on{ ( condition.mThreshold > 0.0f ) == ( condition.mComparison == ConditionOperator::eEqual ) };
                ImGui::SameLine();

                if ( imgui::widget::ToggleSwitch( "##On", on ) ) {
                    condition.mComparison = ConditionOperator::eEqual;
                    condition.mThreshold = on ? 1.0f : 0.0f;
                    changed = true;
                }
            }
            else if ( parameter && parameter->mType != GraphParameterType::eTrigger ) {
                auto comparison{ static_cast<i32>( condition.mComparison ) };
                ImGui::SameLine();
                ImGui::SetNextItemWidth( ImGui::GetFrameHeight() * 2.2f );

                if ( ImGui::Combo( "##Is", &comparison, kComparisons.data(), static_cast<i32>( kComparisons.size() ) ) ) {
                    condition.mComparison = static_cast<ConditionOperator>( comparison );
                    changed = true;
                }

                ImGui::SameLine();
                ImGui::SetNextItemWidth( -ImGui::GetFrameHeightWithSpacing() );
                changed |= ImGui::DragFloat( "##Threshold", &condition.mThreshold, 0.02f );
            }

            ImGui::SameLine();

            if ( ImGui::SmallButton( "x" ) ) {
                removed = index;
            }

            ImGui::PopID();
        }

        if ( removed < transition.mConditions.size() ) {
            transition.mConditions.erase( transition.mConditions.begin() + removed );
            changed = true;
        }

        ImGui::BeginDisabled( mGraph.mParameters.empty() );

        if ( ImGui::Button( Label( "anim_add_condition" ).c_str() ) ) {
            transition.mConditions.push_back( { .mParameter = mGraph.mParameters.front().mID, .mThreshold = 1.0f } );
            changed = true;
        }

        ImGui::EndDisabled();

        // The order of a machine's transitions decides which goes first when two could.
        auto &all{ machine.mTransitions };
        const auto place{ static_cast<usize>( &transition - all.begin() ) };
        ImGui::BeginDisabled( place == 0 );

        if ( ImGui::Button( Label( "anim_goes_first" ).c_str() ) ) {
            eastl::rotate( all.begin(), all.begin() + place, all.begin() + place + 1 );
            changed = true;
        }

        ImGui::EndDisabled();
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "anim_goes_first_help" ).c_str() );

        if ( changed ) {
            Changed();
        }
    }
}// namespace mikoto::editor
