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

#include <glm/glm.hpp>

#include <Application/AnimationAssignment.hh>
#include <Application/AnimatorInspector.hh>
#include <Application/EditorState.hh>
#include <Application/PropertyWidgets.hh>

#include <Core/String.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>

#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    using namespace mikoto::core;
    using namespace mikoto::animation;

    static constexpr float2 kBlendBounds{ 0.0f, 5.0f };
    static constexpr float2 kWeightBounds{ 0.0f, 1.0f };

    static auto Label( const cstr key ) -> eastl::string {
        return imgui::widget::LocalizedLabel( key );
    }

    /** What was done to an asset's row. */
    enum class AssetAction {
        eNone,
        eReplaced,
        eOpened,
    };

    /** The words and the kind of file of an asset's row, as localization keys. */
    struct AssetRow {
        cstr mName{};
        cstr mHelp{};
        cstr mNone{};
        cstr mExtension{};
        cstr mPayload{};
    };

    // An asset by its file: dropped, chosen, opened in its editor or taken away.
    static auto DrawAssetRow( const AssetRow &row, const bool opens, filesystem::Path &path ) -> AssetAction {
        auto action{ AssetAction::eNone };
        const auto name{ path.IsEmpty() ? MKT_LOC( row.mNone ) : eastl::string{ path.GetFilename() } };
        const auto edit{ MKT_LOC( "animator_edit" ) };
        const auto gap{ ImGui::GetStyle().ItemInnerSpacing.x };
        const auto square{ ImGui::GetFrameHeight() };
        const auto editWidth{ opens ? imgui::widget::IconLabelButtonWidth( ICON_MD_EDIT, edit ) : 0.0f };

        NextProperty( MKT_LOC( row.mName ), MKT_LOC( row.mHelp ) );
        ImGui::PushID( row.mName );

        // The file takes what the buttons after it leave.
        const auto width{ ImGui::GetContentRegionAvail().x - ( opens ? editWidth + gap : 0.0f ) - ( path.IsEmpty() ? 0.0f : square + gap ) };

        if ( ImGui::Button( ( name + "###Asset" ).c_str(), { glm::max( width, square ), 0.0f } ) ) {
            // Without its dot, as file dialogs want it.
            if ( const auto chosen{ filesystem::OpenFileDialog( { { MKT_LOC( row.mName ).c_str(), row.mExtension + 1 } } ) }; !chosen.IsEmpty() ) {
                path = chosen;
                action = AssetAction::eReplaced;
            }
        }

        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto *dropped{ ImGui::AcceptDragDropPayload( row.mPayload ) } ) {
                path = filesystem::Path{ static_cast<const char *>( dropped->Data ) };
                action = AssetAction::eReplaced;
            }

            ImGui::EndDragDropTarget();
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( row.mHelp ).c_str() );

        if ( opens ) {
            ImGui::SameLine( 0.0f, gap );

            if ( imgui::widget::IconLabelButton( "##Edit", ICON_MD_EDIT, edit, false, { editWidth, square } ) ) {
                action = AssetAction::eOpened;
            }
        }

        if ( !path.IsEmpty() && action != AssetAction::eReplaced ) {
            ImGui::SameLine( 0.0f, gap );

            if ( imgui::widget::IconButton( "##Clear", ICON_MD_CLOSE, { square, square } ) ) {
                path = {};
                action = AssetAction::eReplaced;
            }

            imgui::widget::ItemTooltip( "%s", MKT_LOC( "animator_clear_help" ).c_str() );
        }

        ImGui::PopID();
        return action;
    }

    // Triggers have no value to show: they stand together as buttons, as many in a line as fit.
    static auto DrawTriggers( AnimationGraphInstance &graph ) -> void {
        const auto &style{ ImGui::GetStyle() };
        auto first{ true };

        for ( const auto &parameter: graph.GetGraph()->mParameters ) {
            if ( parameter.mType != GraphParameterType::eTrigger ) {
                continue;
            }

            if ( first ) {
                NextProperty( MKT_LOC( "animator_triggers" ), MKT_LOC( "animator_triggers_help" ) );
                first = false;
            }
            else {
                const auto width{ ImGui::CalcTextSize( parameter.mName.c_str() ).x + style.FramePadding.x * 2.0f };
                ImGui::SameLine( 0.0f, style.ItemInnerSpacing.x );

                if ( ImGui::GetContentRegionAvail().x < width ) {
                    ImGui::NewLine();
                }
            }

            ImGui::PushID( static_cast<i32>( parameter.mID ) );

            if ( ImGui::Button( parameter.mName.c_str() ) ) {
                graph.SetParameter( parameter.mID, 1.0f );
            }

            ImGui::PopID();
        }
    }

    static auto DrawParameters( AnimationGraphInstance &graph ) -> void {
        if ( graph.GetGraph()->mParameters.empty() ) {
            return;
        }

        ImGui::SeparatorText( MKT_LOC( "anim_parameters" ).c_str() );

        if ( !BeginPropertyTable( "Parameters" ) ) {
            return;
        }

        for ( const auto &parameter: graph.GetGraph()->mParameters ) {
            if ( parameter.mType == GraphParameterType::eTrigger ) {
                continue;
            }

            auto value{ graph.GetParameter( parameter.mID, parameter.mDefault ) };
            auto edited{ false };
            NextProperty( parameter.mName );
            ImGui::PushID( static_cast<i32>( parameter.mID ) );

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
                default:
                    edited = ImGui::DragFloat( "##Value", &value, 0.02f );
                    break;
            }

            ImGui::PopID();

            if ( edited ) {
                graph.SetParameter( parameter.mID, value );
            }
        }

        DrawTriggers( graph );
        ImGui::EndTable();
    }

    static auto DrawClip( Animator &animator ) -> void {
        const auto *current{ animator.GetCurrentAnimation() };
        const auto asset{ animator.GetAnimationAsset() };
        const auto &clips{ animator.GetAnimationList() };

        if ( clips.empty() && !asset ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "animator_inspector_this_model_has_a_skeleton_but_no_animation_clips_its" ).c_str() );
            return;
        }

        if ( !BeginPropertyTable( "Clip" ) ) {
            return;
        }

        NextProperty( MKT_LOC( "animator_inspector_animation" ) );

        if ( ImGui::BeginCombo( "##Animation", current ? current->GetName().c_str() : MKT_LOC( "animator_inspector_choose_clip" ).c_str() ) ) {
            // An assigned .mktanim is this actor's own, not one of the model's.
            if ( asset ) {
                const auto *clip{ asset->GetResource() };

                if ( ImGui::Selectable( clip->GetName().c_str(), current == clip ) ) {
                    animator.SetAnimation( asset, animator.GetAnimationReference() );
                }

                ImGui::Separator();
            }

            for ( const auto &[name, clip]: clips ) {
                if ( ImGui::Selectable( name.c_str(), current == clip.get() ) ) {
                    if ( animator.IsPlaying() ) {
                        animator.PlayAnimation( name );
                    }
                    else {
                        animator.SetCurrentAnimation( name );
                    }
                }
            }

            ImGui::EndCombo();
        }

        auto duration{ animator.GetTransitionDuration() };

        if ( DrawFloatRow( "animator_inspector_default_blend", duration, kBlendBounds, "%.2f s", true, "animator_inspector_crossfade_time_when_changing_clips" ) ) {
            animator.SetTransitionDuration( duration );
        }

        ImGui::EndTable();
    }

    static auto EditActor( const cstr id, scene::World &world, u64 &actor ) -> bool {
        auto changed{ false };
        const auto *selected{ world.FindByID( actor ) };

        if ( ImGui::BeginCombo( id, selected ? selected->GetComponent<scene::TagComponent>().GetTag().c_str() : MKT_LOC( "animator_goal_free" ).c_str() ) ) {
            if ( ImGui::Selectable( MKT_LOC( "animator_goal_free" ).c_str(), actor == 0 ) ) {
                actor = 0;
                changed = true;
            }

            for ( auto &&[entity, tag]: world.GetRegistry().view<scene::TagComponent>( entt::exclude<scene::RenderPartComponent> ).each() ) {
                ImGui::PushID( static_cast<i32>( entity ) );

                if ( ImGui::Selectable( tag.GetTag().c_str(), tag.GetGuid() == actor ) ) {
                    actor = tag.GetGuid();
                    changed = true;
                }

                ImGui::PopID();
            }

            ImGui::EndCombo();
        }

        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( "MIKOTO_ENTITY" ) }; payload && payload->DataSize == sizeof( u64 ) ) {
                actor = *static_cast<const u64 *>( payload->Data );
                changed = true;
            }

            ImGui::EndDragDropTarget();
        }

        return changed;
    }

    // The actor each goal of the rig follows.
    static auto DrawGoals( scene::World &world, scene::AnimatorComponent &component, const AnimationRig &rig ) -> void {
        if ( rig.mGoals.empty() ) {
            return;
        }

        const auto open{ ImGui::CollapsingHeader( Label( "rig_goals" ).c_str() ) };
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "animator_goals_help" ).c_str() );

        if ( !open || !BeginPropertyTable( "Goals" ) ) {
            return;
        }

        for ( const auto &goal: rig.mGoals ) {
            const auto found{ eastl::find_if( component.GetGoals().begin(), component.GetGoals().end(), [&goal]( const scene::AnimatorGoal &set ) {
                return set.mName == goal.mName;
            } ) };
            auto set{ found == component.GetGoals().end() ? scene::AnimatorGoal{ .mName = goal.mName } : *found };
            NextProperty( goal.mName );
            ImGui::PushID( goal.mName.c_str() );

            if ( EditActor( "##Actor", world, set.mActor ) ) {
                if ( set.mActor != 0 ) {
                    component.SetGoal( set );
                }
                else {
                    component.RemoveGoal( goal.mName );
                }
            }
            else if ( set.mActor != 0 && DrawFloatRow( "anim_weight", set.mWeight, kWeightBounds, "%.2f", true ) ) {
                component.SetGoal( set );
            }

            ImGui::PopID();
        }

        ImGui::EndTable();
    }

    // The file behind a character's rig. An automatic rig has none until someone wants to edit it.
    static auto FindRigFile( const Animator &animator, const AnimationRig &rig ) -> filesystem::Path {
        if ( !animator.GetRigPath().IsEmpty() ) {
            return animator.GetRigPath();
        }

        const auto &model{ animator.GetModel()->GetPath() };
        const auto path{ AnimationRig::GetDefaultPath( model ) };

        if ( !AnimationRig::Load( path ) ) {
            auto made{ rig };
            made.mModel = model;
            ( void )made.Save( path );
        }

        return path;
    }

    // What decides the pose: a graph, or else one clip.
    static auto DrawSource( EditorState &state, scene::Actor &actor, Animator &animator ) -> void {
        static constexpr AssetRow kGraphRow{
            .mName = "anim_graph_asset",
            .mHelp = "animator_graph_help",
            .mNone = "animator_no_graph",
            .mExtension = AnimationGraph::kExtension,
            .mPayload = kAnimationGraphDragPayload,
        };

        if ( BeginPropertyTable( "Source" ) ) {
            auto graph{ animator.GetGraphPath() };

            switch ( DrawAssetRow( kGraphRow, !graph.IsEmpty(), graph ) ) {
                case AssetAction::eReplaced:
                    animator.SetGraph( graph );

                    if ( !graph.IsEmpty() ) {
                        ( void )animator.PlayGraph( 0.0f );
                    }

                    break;
                case AssetAction::eOpened:
                    state.mOpen.mAnimationGraph.Request( graph );
                    break;
                default:
                    break;
            }

            auto playing{ animator.IsPlaying() };

            if ( DrawSwitchRow( "animator_plays", playing ) ) {
                if ( playing ) {
                    animator.PlayCurrentAnimation();
                }
                else {
                    animator.StopCurrentAnimation();
                }
            }

            auto &component{ actor.GetComponent<scene::AnimatorComponent>() };
            auto moves{ component.HasRootMotion() };

            if ( DrawSwitchRow( "clip_root_motion", moves, "animator_root_motion_help" ) ) {
                component.SetRootMotion( moves );
            }

            ImGui::EndTable();
        }

        if ( auto *running{ animator.GetGraph() } ) {
            DrawParameters( *running );
        }
        else {
            DrawActorAnimationSlot( state, actor.GetComponent<scene::TagComponent>().GetGuid() );
            DrawClip( animator );
        }
    }

    // What changes the pose afterwards.
    static auto DrawRig( EditorState &state, scene::Actor &actor, Animator &animator ) -> void {
        static constexpr AssetRow kRigRow{
            .mName = "rig_asset",
            .mHelp = "animator_rig_help",
            .mNone = "animator_own_rig",
            .mExtension = AnimationRig::kExtension,
            .mPayload = kAnimationRigDragPayload,
        };

        const auto *solved{ animator.GetRig() };

        if ( BeginPropertyTable( "Rig" ) ) {
            auto rig{ animator.GetRigPath() };

            switch ( DrawAssetRow( kRigRow, solved != nullptr, rig ) ) {
                case AssetAction::eReplaced:
                    animator.SetRig( rig );
                    solved = animator.GetRig();
                    break;
                case AssetAction::eOpened:
                    state.mOpen.mAnimationRig.Request( FindRigFile( animator, *solved->GetRig() ) );
                    break;
                default:
                    break;
            }

            ImGui::EndTable();
        }

        if ( solved ) {
            DrawGoals( *state.mActiveScene, actor.GetComponent<scene::AnimatorComponent>(), *solved->GetRig() );
        }
    }

    auto DrawAnimatorInspector( EditorState &state, scene::Actor &actor, Animator &animator ) -> void {
        ImGui::PushID( "Animator" );
        DrawSource( state, actor, animator );

        ImGui::SeparatorText( MKT_LOC( "rig_asset" ).c_str() );
        DrawRig( state, actor, animator );

        ImGui::SeparatorText( MKT_LOC( "anim_clips" ).c_str() );

        if ( ImGui::Button( Label( "animator_edit_clips" ).c_str(), { -FLT_MIN, 0.0f } ) ) {
            const auto *current{ animator.GetCurrentAnimation() };
            state.mOpen.mClipSettings.Request( { .mModel = animator.GetModel()->GetPath(), .mClip = current ? current->GetName() : eastl::string{} } );
        }

        ImGui::PopID();
    }
}// namespace mikoto::editor
