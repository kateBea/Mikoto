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

#include <imgui.h>

#include <Animation/AnimationWorld.hh>
#include <Assets/AssetRegistryService.hh>
#include <Scene/Component.hh>

#include <Application/AnimationAssignment.hh>
#include <Application/EditorState.hh>
#include <Application/SceneUndo.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    static auto GetDirectAnimatorID( const scene::Actor &actor ) -> core::u64 {
        if ( actor.HasComponent<scene::AnimatorComponent>() ) {
            if ( const auto id{ actor.GetComponent<scene::AnimatorComponent>().GetAnimatorID() } ) {
                return id;
            }
        }
        if ( actor.HasComponent<scene::SkinnedMeshRenderer>() ) {
            return actor.GetComponent<scene::SkinnedMeshRenderer>().GetAnimatorID();
        }
        return 0;
    }

    auto GetActorAnimatorID( scene::World &world, core::u64 actorID ) -> core::u64 {
        const auto *actor{ world.FindByID( actorID ) };
        if ( !actor ) {
            return 0;
        }
        if ( const auto direct{ GetDirectAnimatorID( *actor ) } ) {
            return direct;
        }
        core::u64 animatorID{};
        bool ambiguous{};
        const auto visit{ [&]( auto &&self, const scene::Actor &item ) -> void {
            if ( const auto id{ GetDirectAnimatorID( item ) } ) {
                ambiguous = animatorID != 0 && animatorID != id;
                animatorID = id;
                return;
            }
            for ( const auto child: item.GetComponent<scene::RelationComponent>().GetChildren() ) {
                if ( const auto *node{ world.FindByID( child ) } ) {
                    self( self, *node );
                    if ( ambiguous ) {
                        return;
                    }
                }
            }
        } };
        visit( visit, *actor );
        return ambiguous ? 0 : animatorID;
    }

    auto GetActorAnimator( scene::World &world, core::u64 actorID ) -> animation::Animator * {
        return world.GetAnimation().Find( GetActorAnimatorID( world, actorID ) );
    }

    auto AnimationAssignments::SetMessage( eastl::string_view message ) -> void {
        mMessage.assign( message.data(), message.size() );
    }

    auto AnimationAssignments::GetMessage() const -> eastl::string_view {
        return mMessage;
    }

    auto AnimationAssignments::Queue( scene::World &world, core::u64 actorID, const filesystem::Path &path ) -> void {
        const auto animatorID{ GetActorAnimatorID( world, actorID ) };
        if ( !world.GetAnimation().Find( animatorID ) ) {
            SetMessage( "Drop onto a character with one animator, or select its animator actor." );
            return;
        }
        // A later drop onto the same animator supersedes its earlier load.
        eastl::erase_if( mPending, [&]( const auto &pending ) {
            return pending.mWorld.GetPtr() == &world && pending.mAnimatorID == animatorID;
        } );
        mPending.push_back( PendingAnimationAssignment{
            .mWorld = scene::WorldHandle{ &world },
            .mActorID = actorID,
            .mAnimatorID = animatorID,
            .mPath = path,
            .mRequest = asset::AssetRegistryService::Get()->Load<asset::Animation>( asset::AssetRef<asset::Animation>{ path } ),
        } );
        SetMessage( "Loading animation for the dropped actor..." );
    }

    auto AnimationAssignments::Update( EditorState &state, bool &dirty ) -> void {
        const auto *activeWorld{ state.mActiveScene };
        const bool runtimeActive{ state.mRuntimeActive };

        for ( auto entry{ mPending.begin() }; entry != mPending.end(); ) {
            // Never capture an Actor/Animator in a worker. World switches, actor
            // deletion and rebinding must not apply a delayed load to another rig.
            if ( runtimeActive || entry->mWorld.GetPtr() != activeWorld ||
                 GetActorAnimatorID( *entry->mWorld, entry->mActorID ) != entry->mAnimatorID ) {
                SetMessage( "Animation assignment cancelled: its target changed." );
                entry = mPending.erase( entry );
                continue;
            }
            auto *animator{ entry->mWorld->GetAnimation().Find( entry->mAnimatorID ) };
            if ( !animator ) {
                entry = mPending.erase( entry );
                continue;
            }
            const auto clip{ entry->mRequest.GetIfReady() };
            if ( clip ) {
                bool accepted{};
                {
                    // The drop is recorded here, when the queued clip is finally assigned.
                    const ScopedActorEdit edit{ state, MKT_LOC( "undo_assign_animation" ), eastl::span<const core::u64>{ &entry->mActorID, 1 } };
                    animator->SetAnimation( clip, asset::AssetRef<asset::Animation>{ entry->mPath } );
                    accepted = animator->GetAnimationAsset() == clip;
                }

                if ( accepted ) {
                    dirty = true;
                }
                SetMessage( accepted ? "Animation assigned and playing on the dropped actor." :
                    "Animation skeleton is incompatible with this character. Retarget it or import for the matching skeleton." );
                entry = mPending.erase( entry );
            }
            else if ( entry->mRequest.GetState() == asset::AssetState::eFailed ||
                      entry->mRequest.GetState() == asset::AssetState::eUnloaded ) {
                SetMessage( entry->mRequest.GetError() );
                entry = mPending.erase( entry );
            }
            else {
                ++entry;
            }
        }
    }

    auto ApplyActorAnimationDrop( EditorState &state, core::u64 actorID, const filesystem::Path &path ) -> void {
        if ( !state.mActiveScene || state.mRuntimeActive ) {
            return;
        }
        if ( path.GetNormalizedExtension() == "mktanim" ) {
            state.mAnimationAssignments.Queue( *state.mActiveScene, actorID, path );
        }
        else if ( state.mCommands.mImportAnimationForActor ) {
            state.mCommands.mImportAnimationForActor( path, actorID );
        }
    }

    auto AcceptActorAnimationDrop( EditorState &state, core::u64 actorID ) -> void {
        if ( const auto *payload{ ImGui::AcceptDragDropPayload( kAnimationDragPayload ) };
             payload && payload->Data && payload->DataSize > 1 &&
             static_cast<const char *>( payload->Data )[payload->DataSize - 1] == 0 ) {
            ApplyActorAnimationDrop( state, actorID, filesystem::Path{ static_cast<const char *>( payload->Data ) } );
        }
    }

    auto DrawActorAnimationSlot( EditorState &state, core::u64 actorID ) -> void {
        const auto *animator{ state.mActiveScene ? GetActorAnimator( *state.mActiveScene, actorID ) : nullptr };
        if ( !animator ) {
            return;
        }
        ImGui::PushID( "ActorAnimationAsset" );
        ImGui::BeginDisabled( state.mRuntimeActive );
        if ( ImGui::BeginTable( "##AnimationAssetProperty", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoPadOuterX ) ) {
            ImGui::TableSetupColumn( "Label", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 8.0f );
            ImGui::TableSetupColumn( "Value", ImGuiTableColumnFlags_WidthStretch );
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex( 0 );
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted( "Animation asset" );
            ImGui::TableSetColumnIndex( 1 );
            ImGui::SetNextItemWidth( -1.0f );
            eastl::string path{ animator->GetAnimationReference().GetPath().GetC_Str() };
            ImGui::InputTextWithHint( "##AnimationAsset", "Drop animation here", path.data(), path.size() + 1, ImGuiInputTextFlags_ReadOnly );
            if ( ImGui::BeginDragDropTarget() ) {
                AcceptActorAnimationDrop( state, actorID );
                ImGui::EndDragDropTarget();
            }
            if ( ImGui::IsItemHovered() ) {
                ImGui::SetTooltip( "%s", path.empty() ? "Drop a saved animation or animation source from a browser." : path.c_str() );
            }
            ImGui::EndTable();
        }
        ImGui::EndDisabled();
        const auto message{ state.mAnimationAssignments.GetMessage() };
        if ( !message.empty() ) {
            ImGui::TextWrapped( "%.*s", core::as<int>( message.size() ), message.data() );
        }
        ImGui::PopID();
    }
}
