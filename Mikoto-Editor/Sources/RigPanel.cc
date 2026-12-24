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
#include <glm/gtx/quaternion.hpp>

#include <Application/EditorState.hh>
#include <Application/PropertyWidgets.hh>

#include <Assets/AssetRegistryService.hh>

#include <Core/Exception.hh>
#include <Core/String.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Panels/RigPanel.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    using namespace mikoto::core;
    using namespace mikoto::animation;

    static constexpr f32 kSkeletonShare{ 0.6f };
    static constexpr f32 kDetailsShare{ 0.5f };
    static constexpr float2 kShareBounds{ 0.0f, 1.0f };
    static constexpr float2 kAngleBounds{ 0.0f, 180.0f };
    static constexpr float2 kBendBounds{ -120.0f, 120.0f };
    static constexpr float2 kTiltBounds{ 0.0f, 80.0f };
    static constexpr float2 kFollowBounds{ 0.0f, 1.0f };
    static constexpr float2 kReachBounds{ 0.0f, 1.0f };
    static constexpr float2 kRadiusBounds{ 0.005f, 0.5f };
    static constexpr float2 kMassBounds{ 0.1f, 50.0f };

    // By type.
    static constexpr eastl::array<cstr, static_cast<usize>( RigSolverType::eCount )> kSolverKeys{
        "rig_solver_limb", "rig_solver_look_at", "rig_solver_feet", "rig_solver_body", "rig_solver_chain",
    };
    static constexpr eastl::array<cstr, static_cast<usize>( RigSolverType::eCount )> kSolverHelpKeys{
        "rig_solver_limb_help", "rig_solver_look_at_help", "rig_solver_feet_help", "rig_solver_body_help", "rig_solver_chain_help",
    };

    static auto GetExtension() -> cstr {
        // Without its dot, as file dialogs want it.
        return AnimationRig::kExtension + 1;
    }

    static auto Label( const cstr key ) -> eastl::string {
        return imgui::widget::LocalizedLabel( key );
    }

    static auto Is( const eastl::string_view joint, const eastl::string &name ) -> bool {
        return joint == eastl::string_view{ name };
    }

    RigPanel::RigPanel( const RigPanelCreateInfo &info )
        : Panel{ "Rig", "Rig", info.mGroup, info.mIsToggleable },
          mState{ info.mState } {
        mPanelIsVisible = false;
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MD_ACCESSIBILITY, mPanelName );
    }

    // ---------------------------------------------------------------- The document

    auto RigPanel::Changed() -> void {
        mUnsaved = true;
        AnimationRig::Preview( mPath, mRig );
    }

    auto RigPanel::Open( const filesystem::Path &path ) -> void {
        const auto rig{ AnimationRig::Load( path ) };

        if ( !rig ) {
            mMessage = string::Format( fmt::runtime( MKT_LOC( "anim_cannot_open" ).c_str() ), path.GetC_Str() );
            return;
        }

        mRig = *rig;
        mPath = path;
        mUnsaved = false;
        mSelection = {};
        mMessage.clear();
    }

    auto RigPanel::RequestOpen( const filesystem::Path &path ) -> void {
        if ( path == mPath ) {
            return;
        }

        if ( mUnsaved ) {
            mPendingPath = path;
            mAsksToDiscard = true;
        }
        else {
            Open( path );
        }
    }

    // A rig belongs to a skeleton: choosing the model comes first, and its file lies beside it.
    auto RigPanel::New() -> void {
        const auto model{ filesystem::OpenFileDialog( { { MKT_LOC( "anim_character_model" ).c_str(), "glb,gltf,fbx" } } ) };

        if ( model.IsEmpty() ) {
            return;
        }

        const auto loaded{ asset::AssetRegistryService::Get()->LoadNow<asset::Model>( model ).Get() };

        if ( loaded.IsEmpty() || !loaded->HasArmature() ) {
            mMessage = MKT_LOC( "rig_no_skeleton" );
            return;
        }

        const auto path{ AnimationRig::GetDefaultPath( model ) };

        if ( !AnimationRig::Load( path ) ) {
            auto rig{ AnimationRig::Create( *loaded->GetSkeleton() ) };
            rig.mModel = model;

            if ( !rig.Save( path ) ) {
                mMessage = string::Format( fmt::runtime( MKT_LOC( "anim_cannot_save" ).c_str() ), path.GetC_Str() );
                return;
            }
        }

        RequestOpen( path );
    }

    auto RigPanel::Save() -> void {
        if ( mRig.Save( mPath ) ) {
            mUnsaved = false;
            mMessage.clear();
        }
        else {
            mMessage = string::Format( fmt::runtime( MKT_LOC( "anim_cannot_save" ).c_str() ), mPath.GetC_Str() );
        }
    }

    auto RigPanel::ApplyUndoState( const UndoState &state ) -> void {
        // The panel holds one rig: another file's unsaved changes are never dropped.
        if ( !( state.mPath == mPath ) && mUnsaved ) {
            MKT_THROW_RUNTIME_ERROR( "The Rig has unsaved changes to another file." );
        }

        mRig = state.mRig;
        mPath = state.mPath;
        mSelection = {};
        mPanelIsVisible = true;
        Changed();
    }

    auto RigPanel::DrawDiscardPrompt() -> void {
        const auto title{ Label( "anim_discard_title" ) };

        if ( eastl::exchange( mAsksToDiscard, false ) ) {
            ImGui::OpenPopup( title.c_str() );
        }

        if ( !ImGui::BeginPopupModal( title.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize ) ) {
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
            AnimationRig::Reload( mPath );
            open();
        }

        ImGui::SameLine();

        if ( ImGui::Button( Label( "anim_cancel" ).c_str() ) ) {
            ImGui::CloseCurrentPopup();
        }

        ImGui::EndPopup();
    }

    // ---------------------------------------------------------------- The window

    auto RigPanel::OnRender( const f32 timeStep ) -> void {
        if ( const auto requested{ mState->mOpen.mAnimationRig.Take() } ) {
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
            ImGui::TextWrapped( "%s", MKT_LOC( "rig_help" ).c_str() );
            DrawToolbar();
            ImGui::End();
            return;
        }

        const auto capture = [this]() -> eastl::optional<UndoState> { return UndoState{ .mPath = mPath, .mRig = mRig }; };
        mUndoGesture.Begin( mState->mUndo, capture );
        DrawToolbar();
        const auto size{ ImGui::GetContentRegionAvail() };

        if ( ImGui::BeginTable( "Layout", 3, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV, size ) ) {
            ImGui::TableSetupColumn( "Skeleton", ImGuiTableColumnFlags_WidthFixed, mSideWidth );
            ImGui::TableSetupColumn( "Character", ImGuiTableColumnFlags_WidthStretch );
            ImGui::TableSetupColumn( "Details", ImGuiTableColumnFlags_WidthFixed, mDetailsWidth );
            ImGui::TableNextRow( 0, size.y );

            ImGui::TableNextColumn();

            if ( ImGui::BeginChild( "Skeleton", { 0.0f, size.y * kSkeletonShare } ) ) {
                DrawSkeleton();
            }

            ImGui::EndChild();

            if ( ImGui::BeginChild( "Solvers" ) ) {
                DrawSolvers();
            }

            ImGui::EndChild();

            ImGui::TableNextColumn();
            DrawPreview( { ImGui::GetContentRegionAvail().x, size.y }, timeStep );

            ImGui::TableNextColumn();

            if ( ImGui::BeginChild( "Selection", { 0.0f, size.y * kDetailsShare } ) ) {
                DrawDetails();
            }

            ImGui::EndChild();

            if ( ImGui::BeginChild( "Lists" ) ) {
                DrawLists();
            }

            ImGui::EndChild();
            ImGui::EndTable();
        }

        mUndoGesture.End( mState->mUndo, capture, [this]( UndoState before, UndoState after ) {
            const UndoDocument document{ .mKind = UndoDocumentKind::eAsset, .mName = eastl::string{ after.mPath.GetPath() } };
            const auto memory{ ( before.mRig.mBodies.size() + after.mRig.mBodies.size() ) * sizeof( RigBody ) + 2 * sizeof( AnimationRig ) };
            mState->mUndo.Push( *mState, MKT_LOC( "undo_edit_rig" ),
                eastl::make_unique<UndoSnapshotCommand<UndoState>>( document, eastl::move( before ), eastl::move( after ),
                    [this]( EditorState &, const UndoState &state ) { ApplyUndoState( state ); }, memory ) );
        } );

        ImGui::End();
    }

    auto RigPanel::DrawToolbar() -> void {
        const ImVec2 size{ 0.0f, ImGui::GetFrameHeight() };

        if ( imgui::widget::IconLabelButton( "##New", ICON_MD_ACCESSIBILITY, MKT_LOC( "rig_new" ), false, size ) ) {
            New();
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "rig_new_help" ).c_str() );
        ImGui::SameLine();

        if ( imgui::widget::IconLabelButton( "##Open", ICON_MD_FOLDER_OPEN, MKT_LOC( "anim_open" ), false, size ) ) {
            if ( const auto path{ filesystem::OpenFileDialog( { { MKT_LOC( "rig_asset" ).c_str(), GetExtension() } } ) }; !path.IsEmpty() ) {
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
            const auto *skeleton{ GetSkeleton() };
            ImGui::BeginDisabled( skeleton == nullptr );

            if ( ImGui::Button( Label( "rig_automatic" ).c_str() ) ) {
                const auto model{ mRig.mModel };
                mRig = AnimationRig::Create( *skeleton );
                mRig.mModel = model;
                mSelection = {};
                mMessage = mRig.mGoals.empty() ? MKT_LOC( "rig_not_a_person" ) : eastl::string{};
                Changed();
            }

            ImGui::EndDisabled();
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "rig_automatic_help" ).c_str() );
            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled( "%s%s", eastl::string{ mPath.GetFilename() }.c_str(), mUnsaved ? " *" : "" );
        }

        if ( !mMessage.empty() ) {
            ImGui::TextColored( imgui::GetColor( imgui::ThemeColor::eWarning ), "%s", mMessage.c_str() );
        }

        ImGui::Separator();
    }

    // ---------------------------------------------------------------- The character

    auto RigPanel::GetSkeleton() const -> const Skeleton * {
        const auto *animator{ mPreview.GetAnimator() };
        return animator ? animator->GetModel()->GetSkeleton() : nullptr;
    }

    auto RigPanel::DrawPreview( const ImVec2 size, const f32 seconds ) -> void {
        mPreview.SetModel( mRig.mModel );
        auto *animator{ mPreview.GetAnimator() };

        if ( animator && !( animator->GetRigPath() == mPath ) ) {
            animator->SetRig( mPath );
        }

        ImGui::SetNextItemWidth( size.x * 0.35f );

        if ( ImGui::BeginCombo( "##Clip", mClip.empty() ? MKT_LOC( "rig_rest_pose" ).c_str() : mClip.c_str() ) ) {
            if ( ImGui::Selectable( MKT_LOC( "rig_rest_pose" ).c_str(), mClip.empty() ) ) {
                // Loading the model again is the short way back to its rest pose.
                mClip.clear();
                mPreview.SetModel( {} );
            }

            if ( animator ) {
                for ( const auto &[name, clip]: animator->GetAnimationList() ) {
                    if ( ImGui::Selectable( name.c_str(), name == mClip ) ) {
                        mClip = name;
                        ( void )animator->CrossFadeAnimation( name, animator->GetTransitionDuration() );
                    }
                }
            }

            ImGui::EndCombo();
        }

        ImGui::SameLine();

        if ( ImGui::Button( mPlays ? Label( "anim_pause" ).c_str() : Label( "anim_play" ).c_str() ) ) {
            mPlays = !mPlays;
        }

        ImGui::SameLine();

        if ( ImGui::Button( Label( "rig_reset_goals" ).c_str() ) ) {
            for ( const auto &goal: mRig.mGoals ) {
                mPreview.ClearGoal( goal.mName );
            }
        }

        ImGui::SameLine();
        imgui::widget::ToggleSwitch( Label( "rig_bones" ).c_str(), mShowsBones );
        ImGui::SameLine();
        imgui::widget::ToggleSwitch( Label( "rig_bodies" ).c_str(), mShowsBodies );

        // A paused clip still lets goals pull: only its own time stands still.
        mPreview.Draw( { size.x, ImGui::GetContentRegionAvail().y }, seconds );

        if ( animator && !mPlays && !mClip.empty() && animator->IsPlaying() ) {
            animator->StopCurrentAnimation();
        }
        else if ( animator && mPlays && !mClip.empty() && !animator->IsPlaying() ) {
            animator->PlayCurrentAnimation();
        }

        if ( mShowsBones ) {
            mPreview.DrawBones( mSelection.mKind == ItemKind::eJoint ? static_cast<i32>( mSelection.mIndex ) : kInvalidJointID );
        }

        if ( mShowsBodies || mSelection.mKind == ItemKind::eBody ) {
            DrawBodies();
        }

        DrawGoalHandles();

        // A click on a joint selects it.
        if ( mShowsBones && mPreview.IsHovered() && ImGui::IsMouseReleased( ImGuiMouseButton_Left ) && !ImGui::IsMouseDragging( ImGuiMouseButton_Left ) ) {
            if ( const auto joint{ mPreview.FindBoneUnderPointer() }; joint != kInvalidJointID ) {
                mSelection = { .mKind = ItemKind::eJoint, .mIndex = static_cast<usize>( joint ) };
            }
        }
    }

    auto RigPanel::DrawGoalHandles() -> void {
        const auto *animator{ mPreview.GetAnimator() };
        const auto *skeleton{ GetSkeleton() };

        if ( !skeleton ) {
            return;
        }

        const auto &joints{ animator->GetJointModelMatrices() };

        for ( usize index{}; index < mRig.mGoals.size(); ++index ) {
            const auto &goal{ mRig.mGoals[index] };
            const auto joint{ skeleton->ResolveJoint( goal.mJoint ) };

            if ( joint == kInvalidJointID ) {
                continue;
            }

            const auto sent{ mPreview.GetGoal( goal.mName ) };
            auto place{ sent ? *sent : float3{ joints[joint][3] } };
            const auto selected{ mSelection.mKind == ItemKind::eGoal && mSelection.mIndex == index };
            const auto color{ imgui::GetColorU32( sent || selected ? imgui::ThemeColor::eGizmoActive : imgui::ThemeColor::eProbe ) };
            ImGui::PushID( static_cast<i32>( index ) );

            if ( mPreview.DragHandle( "Goal", place, color, goal.mName.c_str() ) ) {
                mPreview.SetGoal( goal.mName, place );
                mSelection = { .mKind = ItemKind::eGoal, .mIndex = index };
            }

            ImGui::PopID();
        }
    }

    auto RigPanel::DrawBodies() -> void {
        const auto *animator{ mPreview.GetAnimator() };
        const auto *skeleton{ GetSkeleton() };

        if ( !skeleton ) {
            return;
        }

        const auto &joints{ animator->GetJointModelMatrices() };

        for ( usize index{}; index < mRig.mBodies.size(); ++index ) {
            const auto &body{ mRig.mBodies[index] };

            if ( const auto joint{ skeleton->ResolveJoint( body.mJoint ) }; joint != kInvalidJointID ) {
                const auto selected{ mSelection.mKind == ItemKind::eBody && mSelection.mIndex == index };
                mPreview.DrawCapsule( float3{ joints[joint] * float4{ body.mStart, 1.0f } }, float3{ joints[joint] * float4{ body.mEnd, 1.0f } }, body.mRadius,
                    imgui::GetColorU32( selected ? imgui::ThemeColor::eGizmoActive : imgui::ThemeColor::eVolume ) );
            }
        }
    }

    // ---------------------------------------------------------------- Skeleton

    auto RigPanel::GetShownMask() -> RigMask * {
        return mSelection.mKind == ItemKind::eMask && mSelection.mIndex < mRig.mMasks.size() ? &mRig.mMasks[mSelection.mIndex] : nullptr;
    }

    auto RigPanel::DrawJointMenu( const Skeleton &skeleton, const i32 joint ) -> void {
        const eastl::string name{ skeleton.GetJointLabel( joint ) };

        if ( ImGui::Selectable( Label( "rig_new_goal" ).c_str() ) ) {
            if ( mRig.AddGoal( skeleton, joint ) ) {
                mSelection = { .mKind = ItemKind::eGoal, .mIndex = mRig.mGoals.size() - 1 };
                Changed();
            }
        }

        if ( ImGui::Selectable( Label( "rig_new_body" ).c_str() ) ) {
            mRig.AddBody( skeleton, joint );
            mSelection = { .mKind = ItemKind::eBody, .mIndex = mRig.mBodies.size() - 1 };
            Changed();
        }

        if ( ImGui::Selectable( Label( "rig_new_chain" ).c_str() ) ) {
            mRig.mChains.push_back( { .mName = name, .mRoot = name, .mTip = name } );
            mSelection = { .mKind = ItemKind::eChain, .mIndex = mRig.mChains.size() - 1 };
            Changed();
        }

        if ( ImGui::Selectable( Label( "rig_is_hips" ).c_str(), mRig.mHips == name ) ) {
            mRig.mHips = name;
            Changed();
        }
    }

    auto RigPanel::DrawJoint( const Skeleton &skeleton, const i32 joint ) -> void {
        const auto label{ skeleton.GetJointLabel( joint ) };
        const eastl::string name{ label };
        eastl::vector<i32> children{};

        for ( i32 child{ joint + 1 }; child < skeleton.GetJointCount(); ++child ) {
            if ( skeleton.FindJointByID( static_cast<u32>( child ) )->GetParentID() == joint ) {
                children.push_back( child );
            }
        }

        ImGui::PushID( joint );
        const auto selected{ mSelection.mKind == ItemKind::eJoint && mSelection.mIndex == static_cast<usize>( joint ) };
        const auto flags{ ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_DefaultOpen | ( children.empty() ? ImGuiTreeNodeFlags_Leaf : 0 ) |
                          ( selected ? ImGuiTreeNodeFlags_Selected : 0 ) };
        const auto open{ ImGui::TreeNodeEx( "##Joint", flags, "%s", name.c_str() ) };

        if ( ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen() && !GetShownMask() ) {
            mSelection = { .mKind = ItemKind::eJoint, .mIndex = static_cast<usize>( joint ) };
        }

        if ( ImGui::BeginPopupContextItem( "Joint menu" ) ) {
            DrawJointMenu( skeleton, joint );
            ImGui::EndPopup();
        }

        // What the rig does with it, in a word.
        for ( const auto &goal: mRig.mGoals ) {
            if ( Is( label, goal.mJoint ) ) {
                ImGui::SameLine();
                ImGui::TextColored( imgui::GetColor( imgui::ThemeColor::eProbe ), "%s", goal.mName.c_str() );
            }
        }

        if ( auto *mask{ GetShownMask() } ) {
            const auto weights{ RigInstance::GetMaskWeights( skeleton, *mask ) };
            const auto entry{ eastl::find_if( mask->mJoints.begin(), mask->mJoints.end(), [label]( const RigMaskJoint &part ) {
                return Is( label, part.mJoint );
            } ) };
            auto weight{ weights[joint] };
            ImGui::SameLine( ImGui::GetContentRegionMax().x - ImGui::GetFrameHeight() * 3.2f );
            ImGui::SetNextItemWidth( ImGui::GetFrameHeight() * 2.0f );

            if ( ImGui::DragFloat( "##Weight", &weight, 0.01f, 0.0f, 1.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp ) ) {
                if ( entry == mask->mJoints.end() ) {
                    mask->mJoints.push_back( { .mJoint = name, .mWeight = weight } );
                }
                else {
                    entry->mWeight = weight;
                }

                Changed();
            }
            else if ( entry != mask->mJoints.end() ) {
                ImGui::SameLine();

                if ( ImGui::SmallButton( "x" ) ) {
                    mask->mJoints.erase( entry );
                    Changed();
                }

                imgui::widget::ItemTooltip( "%s", MKT_LOC( "rig_mask_inherit" ).c_str() );
            }
        }

        if ( open ) {
            for ( const auto child: children ) {
                DrawJoint( skeleton, child );
            }

            ImGui::TreePop();
        }

        ImGui::PopID();
    }

    auto RigPanel::DrawSkeleton() -> void {
        ImGui::SeparatorText( MKT_LOC( "rig_skeleton" ).c_str() );
        const auto *skeleton{ GetSkeleton() };

        if ( !skeleton ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "rig_loading" ).c_str() );
            return;
        }

        for ( i32 joint{}; joint < skeleton->GetJointCount(); ++joint ) {
            if ( skeleton->FindJointByID( static_cast<u32>( joint ) )->GetParentID() == kInvalidJointID ) {
                DrawJoint( *skeleton, joint );
            }
        }
    }

    auto RigPanel::DrawSolvers() -> void {
        ImGui::SeparatorText( MKT_LOC( "rig_solvers" ).c_str() );
        auto moved{ mRig.mSolvers.size() };
        auto down{ false };
        auto removed{ mRig.mSolvers.size() };

        constexpr ImGuiTableFlags kFlags{ ImGuiTableFlags_RowBg | ImGuiTableFlags_PadOuterX | ImGuiTableFlags_NoSavedSettings };

        // They run from top to bottom, so each shows its place.
        if ( ImGui::BeginTable( "Solvers", 3, kFlags ) ) {
            ImGui::TableSetupColumn( "On", ImGuiTableColumnFlags_WidthFixed, imgui::widget::GetToggleSwitchWidth() );
            ImGui::TableSetupColumn( "Name", ImGuiTableColumnFlags_WidthStretch );
            ImGui::TableSetupColumn( "More", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFrameHeight() );

            for ( usize index{}; index < mRig.mSolvers.size(); ++index ) {
                auto &solver{ mRig.mSolvers[index] };
                ImGui::PushID( static_cast<i32>( index ) );
                ImGui::TableNextRow();
                ImGui::TableNextColumn();

                if ( imgui::widget::ToggleSwitch( "##On", solver.mEnabled ) ) {
                    Changed();
                }

                ImGui::TableNextColumn();
                ImGui::AlignTextToFramePadding();
                const auto selected{ mSelection.mKind == ItemKind::eSolver && mSelection.mIndex == index };
                const auto label{ string::Format( "{}  {}", index + 1, solver.mName ) };

                if ( ImGui::Selectable( label.c_str(), selected ) ) {
                    mSelection = { .mKind = ItemKind::eSolver, .mIndex = index };
                }

                const auto asks{ ImGui::IsItemClicked( ImGuiMouseButton_Right ) };
                ImGui::TableNextColumn();

                if ( imgui::widget::IconButton( "##More", ICON_MD_MORE_VERT, { ImGui::GetFrameHeight(), ImGui::GetFrameHeight() } ) || asks ) {
                    ImGui::OpenPopup( "Solver menu" );
                }

                if ( ImGui::BeginPopup( "Solver menu" ) ) {
                    if ( ImGui::Selectable( Label( "rig_move_up" ).c_str(), false, index == 0 ? ImGuiSelectableFlags_Disabled : 0 ) ) {
                        moved = index;
                    }

                    if ( ImGui::Selectable( Label( "rig_move_down" ).c_str(), false, index + 1 == mRig.mSolvers.size() ? ImGuiSelectableFlags_Disabled : 0 ) ) {
                        moved = index;
                        down = true;
                    }

                    if ( ImGui::Selectable( Label( "anim_remove" ).c_str() ) ) {
                        removed = index;
                    }

                    ImGui::EndPopup();
                }

                ImGui::PopID();
            }

            ImGui::EndTable();
        }

        if ( moved < mRig.mSolvers.size() ) {
            const auto other{ down ? moved + 1 : moved - 1 };
            eastl::swap( mRig.mSolvers[moved], mRig.mSolvers[other] );
            mSelection = { .mKind = ItemKind::eSolver, .mIndex = other };
            Changed();
        }

        if ( removed < mRig.mSolvers.size() ) {
            mRig.mSolvers.erase( mRig.mSolvers.begin() + removed );
            mSelection = {};
            Changed();
        }

        if ( ImGui::Button( Label( "rig_add_solver" ).c_str(), { -1.0f, 0.0f } ) ) {
            ImGui::OpenPopup( "New solver" );
        }

        if ( ImGui::BeginPopup( "New solver" ) ) {
            for ( usize type{}; type < kSolverKeys.size(); ++type ) {
                const auto label{ MKT_LOC( kSolverKeys[type] ) };

                if ( ImGui::Selectable( label.c_str() ) ) {
                    mRig.mSolvers.push_back( { .mName = label, .mType = static_cast<RigSolverType>( type ) } );
                    mSelection = { .mKind = ItemKind::eSolver, .mIndex = mRig.mSolvers.size() - 1 };
                    Changed();
                }

                imgui::widget::ItemTooltip( "%s", MKT_LOC( kSolverHelpKeys[type] ).c_str() );
            }

            ImGui::EndPopup();
        }
    }

    // ---------------------------------------------------------------- Lists

    auto RigPanel::DrawLists() -> void {
        const auto draw{ [this]( const cstr title, const ItemKind kind, auto &items, const auto &getName ) {
            const auto label{ string::Format( "{} ({})###{}", MKT_LOC( title ), items.size(), title ) };

            if ( !ImGui::CollapsingHeader( label.c_str() ) ) {
                return;
            }

            if ( !ImGui::BeginTable( title, 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_PadOuterX | ImGuiTableFlags_NoSavedSettings ) ) {
                return;
            }

            ImGui::TableSetupColumn( "Name", ImGuiTableColumnFlags_WidthStretch );
            ImGui::TableSetupColumn( "Remove", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFrameHeight() );
            auto removed{ items.size() };

            for ( usize index{}; index < items.size(); ++index ) {
                ImGui::PushID( static_cast<i32>( index ) );
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::AlignTextToFramePadding();
                const auto selected{ mSelection.mKind == kind && mSelection.mIndex == index };

                if ( ImGui::Selectable( getName( items[index] ).c_str(), selected ) ) {
                    mSelection = { .mKind = kind, .mIndex = index };
                }

                ImGui::TableNextColumn();

                if ( imgui::widget::IconButton( "##Remove", ICON_MD_CLOSE, { ImGui::GetFrameHeight(), ImGui::GetFrameHeight() } ) ) {
                    removed = index;
                }

                ImGui::PopID();
            }

            ImGui::EndTable();

            if ( removed < items.size() ) {
                if ( kind == ItemKind::eGoal ) {
                    // The solvers that move it go along.
                    const auto name{ mRig.mGoals[removed].mName };
                    mPreview.ClearGoal( name );
                    mRig.RemoveGoal( name );
                }
                else {
                    items.erase( items.begin() + removed );
                }

                mSelection = {};
                Changed();
            }
        } };

        const auto named{ []( const auto &item ) { return item.mName; } };
        draw( "rig_goals", ItemKind::eGoal, mRig.mGoals, named );
        draw( "rig_masks", ItemKind::eMask, mRig.mMasks, named );
        draw( "rig_chains", ItemKind::eChain, mRig.mChains, named );
        draw( "rig_ragdoll", ItemKind::eBody, mRig.mBodies, []( const RigBody &body ) { return body.mJoint; } );

        // Everything else starts from a joint of the skeleton.
        if ( ImGui::Button( Label( "rig_new_mask" ).c_str(), { -1.0f, 0.0f } ) ) {
            mRig.mMasks.push_back( { .mName = MKT_LOC( "anim_mask" ) } );
            mSelection = { .mKind = ItemKind::eMask, .mIndex = mRig.mMasks.size() - 1 };
            Changed();
        }

        ImGui::TextWrapped( "%s", MKT_LOC( "rig_lists_help" ).c_str() );
    }

    // ---------------------------------------------------------------- Details

    auto RigPanel::EditJoint( const cstr label, eastl::string &joint ) -> bool {
        const auto *skeleton{ GetSkeleton() };
        auto changed{ false };
        NextProperty( MKT_LOC( label ) );
        ImGui::PushID( label );

        if ( ImGui::BeginCombo( "##Joint", joint.empty() ? "-" : joint.c_str(), ImGuiComboFlags_HeightLarge ) ) {
            for ( i32 candidate{}; skeleton && candidate < skeleton->GetJointCount(); ++candidate ) {
                const eastl::string name{ skeleton->GetJointLabel( candidate ) };
                ImGui::PushID( candidate );

                if ( ImGui::Selectable( name.c_str(), name == joint ) ) {
                    joint = name;
                    changed = true;
                }

                ImGui::PopID();
            }

            ImGui::EndCombo();
        }

        ImGui::PopID();
        return changed;
    }

    auto RigPanel::DrawDetails() -> void {
        ImGui::SeparatorText( MKT_LOC( "anim_details" ).c_str() );
        const auto index{ mSelection.mIndex };

        if ( mSelection.mKind == ItemKind::eGoal && index < mRig.mGoals.size() ) {
            DrawGoal( mRig.mGoals[index] );
        }
        else if ( mSelection.mKind == ItemKind::eSolver && index < mRig.mSolvers.size() ) {
            DrawSolver( mRig.mSolvers[index] );
        }
        else if ( mSelection.mKind == ItemKind::eChain && index < mRig.mChains.size() ) {
            DrawChain( mRig.mChains[index] );
        }
        else if ( mSelection.mKind == ItemKind::eMask && index < mRig.mMasks.size() ) {
            DrawMask( mRig.mMasks[index] );
        }
        else if ( mSelection.mKind == ItemKind::eBody && index < mRig.mBodies.size() ) {
            DrawBody( mRig.mBodies[index] );
        }
        else if ( const auto *skeleton{ GetSkeleton() }; mSelection.mKind == ItemKind::eJoint && skeleton && index < static_cast<usize>( skeleton->GetJointCount() ) ) {
            ImGui::TextUnformatted( eastl::string{ skeleton->GetJointLabel( static_cast<i32>( index ) ) }.c_str() );
            DrawJointMenu( *skeleton, static_cast<i32>( index ) );
        }
        else {
            ImGui::TextWrapped( "%s", MKT_LOC( "rig_select_help" ).c_str() );
        }
    }

    // One of the rig's items by its name; none is a choice only while nothing is chosen.
    static auto EditChoice( const cstr nameKey, const auto &items, const eastl::string &chosen, const auto &choose ) -> bool {
        auto changed{ false };
        NextProperty( MKT_LOC( nameKey ) );
        ImGui::PushID( nameKey );

        if ( ImGui::BeginCombo( "##Choice", chosen.empty() ? "-" : chosen.c_str() ) ) {
            for ( const auto &item: items ) {
                if ( ImGui::Selectable( item.mName.c_str(), item.mName == chosen ) ) {
                    choose( item.mName );
                    changed = true;
                }
            }

            ImGui::EndCombo();
        }

        ImGui::PopID();
        return changed;
    }

    auto RigPanel::DrawGoal( RigGoal &goal ) -> void {
        ImGui::TextDisabled( "%s", MKT_LOC( "rig_goal" ).c_str() );
        const auto before{ goal.mName };
        auto changed{ false };

        if ( !BeginPropertyTable( "Goal" ) ) {
            return;
        }

        if ( DrawTextRow( "rig_name", goal.mName ) ) {
            // The solvers follow the new name.
            for ( auto &solver: mRig.mSolvers ) {
                eastl::replace( solver.mGoals.begin(), solver.mGoals.end(), before, goal.mName );
            }

            mPreview.ClearGoal( before );
            changed = true;
        }

        changed |= EditJoint( "rig_joint", goal.mJoint );
        changed |= DrawFloatRow( "rig_position", goal.mPosition, kShareBounds, "%.2f", true );
        changed |= DrawFloatRow( "rig_rotation", goal.mRotation, kShareBounds, "%.2f", true, "rig_rotation_help" );
        ImGui::EndTable();

        if ( changed ) {
            Changed();
        }
    }

    auto RigPanel::DrawSolver( RigSolver &solver ) -> void {
        ImGui::TextDisabled( "%s", MKT_LOC( kSolverKeys[static_cast<usize>( solver.mType )] ).c_str() );
        ImGui::TextWrapped( "%s", MKT_LOC( kSolverHelpKeys[static_cast<usize>( solver.mType )] ).c_str() );
        const auto several{ solver.mType == RigSolverType::eFeet || solver.mType == RigSolverType::eBody };
        auto changed{ false };

        if ( BeginPropertyTable( "Solver" ) ) {
            changed |= DrawTextRow( "rig_name", solver.mName );
            changed |= DrawFloatRow( "anim_weight", solver.mWeight, kShareBounds, "%.2f", true );
            changed |= DrawTextRow( "rig_weight_name", solver.mWeightName, "rig_weight_name_help" );

            if ( !several ) {
                const auto goal{ solver.mGoals.empty() ? eastl::string{} : solver.mGoals.front() };
                changed |= EditChoice( "rig_goal", mRig.mGoals, goal, [&solver]( const eastl::string &name ) { solver.mGoals = { name }; } );
            }

            if ( solver.mType == RigSolverType::eLookAt || solver.mType == RigSolverType::eChain ) {
                changed |= EditChoice( "rig_chain", mRig.mChains, solver.mChain, [&solver]( const eastl::string &name ) { solver.mChain = name; } );
            }

            if ( solver.mType == RigSolverType::eLookAt ) {
                changed |= DrawFloatRow( "rig_limit", solver.mLimit, kAngleBounds, "%.0f°", true );
            }

            if ( solver.mType == RigSolverType::eFeet ) {
                changed |= DrawFloatRow( "rig_reach", solver.mReach, kReachBounds, "%.2f m", true );
                changed |= DrawFloatRow( "rig_tilt", solver.mTilt, kTiltBounds, "%.0f°", true );
            }

            if ( solver.mType == RigSolverType::eLookAt || solver.mType == RigSolverType::eFeet ) {
                changed |= DrawFloatRow( "rig_follow", solver.mFollow, kFollowBounds, "%.2f s", true );
            }

            ImGui::EndTable();
        }

        if ( several ) {
            ImGui::SeparatorText( MKT_LOC( "rig_goals" ).c_str() );
            changed |= DrawSolverGoals( solver );
        }

        if ( changed ) {
            Changed();
        }
    }

    // A switch for every goal the rig has.
    auto RigPanel::DrawSolverGoals( RigSolver &solver ) const -> bool {
        auto changed{ false };

        if ( !BeginPropertyTable( "Solver goals" ) ) {
            return changed;
        }

        for ( const auto &goal: mRig.mGoals ) {
            const auto found{ eastl::find( solver.mGoals.begin(), solver.mGoals.end(), goal.mName ) };
            auto used{ found != solver.mGoals.end() };
            NextProperty( goal.mName );
            ImGui::PushID( goal.mName.c_str() );

            if ( imgui::widget::ToggleSwitch( "##Used", used ) ) {
                if ( used ) {
                    solver.mGoals.push_back( goal.mName );
                }
                else {
                    solver.mGoals.erase( found );
                }

                changed = true;
            }

            ImGui::PopID();
        }

        ImGui::EndTable();
        return changed;
    }

    auto RigPanel::DrawChain( RigChain &chain ) -> void {
        ImGui::TextDisabled( "%s", MKT_LOC( "rig_chain" ).c_str() );
        ImGui::TextWrapped( "%s", MKT_LOC( "rig_chain_help" ).c_str() );
        const auto before{ chain.mName };
        auto changed{ false };

        if ( !BeginPropertyTable( "Chain" ) ) {
            return;
        }

        if ( DrawTextRow( "rig_name", chain.mName ) ) {
            for ( auto &solver: mRig.mSolvers ) {
                solver.mChain = solver.mChain == before ? chain.mName : solver.mChain;
            }

            changed = true;
        }

        changed |= EditJoint( "rig_chain_root", chain.mRoot );
        changed |= EditJoint( "rig_chain_tip", chain.mTip );
        ImGui::EndTable();

        if ( changed ) {
            Changed();
        }
    }

    auto RigPanel::DrawMask( RigMask &mask ) -> void {
        ImGui::TextDisabled( "%s", MKT_LOC( "anim_mask" ).c_str() );

        if ( BeginPropertyTable( "Mask" ) ) {
            if ( DrawTextRow( "rig_name", mask.mName ) ) {
                Changed();
            }

            ImGui::EndTable();
        }

        ImGui::TextWrapped( "%s", MKT_LOC( "rig_mask_help" ).c_str() );
    }

    auto RigPanel::DrawBody( RigBody &body ) -> void {
        ImGui::TextDisabled( "%s", MKT_LOC( "rig_body" ).c_str() );
        auto changed{ false };

        if ( BeginPropertyTable( "Body" ) ) {
            changed |= EditJoint( "rig_joint", body.mJoint );
            NextProperty( MKT_LOC( "rig_body_start" ) );
            changed |= ImGui::DragFloat3( "##Start", &body.mStart.x, 0.005f );
            NextProperty( MKT_LOC( "rig_body_end" ) );
            changed |= ImGui::DragFloat3( "##End", &body.mEnd.x, 0.005f );
            changed |= DrawFloatRow( "rig_body_radius", body.mRadius, kRadiusBounds, "%.3f m" );
            changed |= DrawFloatRow( "rig_body_mass", body.mMass, kMassBounds, "%.1f kg" );
            ImGui::EndTable();
        }

        ImGui::SeparatorText( MKT_LOC( "rig_body_limits" ).c_str() );

        if ( BeginPropertyTable( "Limits" ) ) {
            changed |= DrawFloatRow( "rig_body_swing", body.mSwing, kAngleBounds, "%.0f°", true );
            changed |= DrawFloatRow( "rig_body_side", body.mSide, kAngleBounds, "%.0f°", true );
            changed |= DrawFloatRow( "rig_body_twist", body.mTwist, kAngleBounds, "%.0f°", true );
            changed |= DrawFloatRow( "rig_body_bend", body.mBend, kBendBounds, "%.0f°", true, "rig_body_bend_help" );
            ImGui::EndTable();
        }

        if ( changed ) {
            Changed();
        }
    }
}// namespace mikoto::editor
