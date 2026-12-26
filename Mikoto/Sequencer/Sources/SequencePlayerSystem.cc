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

#include <Core/Profiler.hh>
#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>
#include <Scripting/Behaviour/ProjectScripts.hh>
#include <Sequencer/SequencePlayerSystem.hh>

namespace mikoto::sequencer {

    using namespace mikoto::core;

    static constexpr eastl::string_view kSystemName{ "Sequencer.Players" };

    // ---------------------------------------------------------------- The players

    auto SequencePlayers::Get( scene::World &world ) -> SequencePlayers & {
        auto &context{ world.GetRegistry().ctx() };
        auto *players{ context.find<SequencePlayers>() };
        return players ? *players : context.emplace<SequencePlayers>();
    }

    auto SequencePlayers::Resolve( scene::World &world, const scene::Actor &actor ) -> SequenceInstance * {
        if ( !world.IsPlaying() || !actor.HasComponent<scene::SequencePlayerComponent>() ) {
            return nullptr;
        }

        const auto &component{ actor.GetComponent<scene::SequencePlayerComponent>() };
        auto &player{ mPlayers[static_cast<u64>( actor.GetComponent<scene::TagComponent>().GetGuid() )] };

        if ( !( player.mPath == component.mSequence ) ) {
            player.mInstance.reset();
            player.mPath = component.mSequence;
        }

        if ( !player.mInstance && !component.mSequence.IsEmpty() ) {
            player.mInstance = eastl::make_unique<SequenceInstance>( world, scripting::ProjectScripts::Resolve( component.mSequence.GetC_Str() ) );
            player.mInstance->SetRoles( component.mBindings );
            player.mInstance->SetSpeed( component.mSpeed );
            player.mInstance->SetLoops( component.mLoops );

            if ( component.mPlayOnStart ) {
                player.mInstance->Play();
            }
        }

        return player.mInstance.get();
    }

    // ---------------------------------------------------------------- The system

    auto SequencePlayerSystem::Register() -> void {
        scene::WorldSystemRegistry::Register( kSystemName, [] { return eastl::make_unique<SequencePlayerSystem>(); } );
    }

    auto SequencePlayerSystem::Unregister() -> void {
        scene::WorldSystemRegistry::Unregister( kSystemName );
    }

    auto SequencePlayerSystem::GetPhase() const -> scene::WorldPhase {
        return scene::WorldPhase::eAnimation;
    }

    auto SequencePlayerSystem::Update( scene::WorldFrame &frame ) -> void {
        MKT_BEGIN_PROFILER();

        if ( frame.mState != scene::WorldState::ePlaying ) {
            return;
        }

        auto &world{ frame.mWorld };
        auto &all{ SequencePlayers::Get( world ) };
        all.mTweens.Update( world, frame.mTime.mDelta );

        // The actors first: making a sequence ready can add others to the world.
        eastl::vector<u64> actors{};

        for ( const auto [handle, component, tag]: world.GetRegistry().view<scene::SequencePlayerComponent, scene::TagComponent>().each() ) {
            if ( tag.IsActive() ) {
                actors.push_back( static_cast<u64>( tag.GetGuid() ) );
            }
        }

        for ( auto player{ all.mPlayers.begin() }; player != all.mPlayers.end(); ) {
            const auto stays{ eastl::find( actors.begin(), actors.end(), player->first ) != actors.end() };
            player = stays ? player + 1 : all.mPlayers.erase( player );
        }

        SequenceScreen screen{};
        eastl::optional<scene::CameraCut> cut{};
        auto takesInput{ false };

        for ( const auto id: actors ) {
            const auto *actor{ world.FindByID( id ) };
            auto *instance{ actor ? all.Resolve( world, *actor ) : nullptr };

            if ( !instance || !instance->IsShown() ) {
                continue;
            }

            // Its last picture has been seen: now the game goes on.
            if ( instance->HasFinished() ) {
                instance->Stop( true );
                continue;
            }

            instance->Update( frame.mTime.mDelta );

            const auto &made{ instance->GetFrame() };
            takesInput |= actor->GetComponent<scene::SequencePlayerComponent>().mDisablesInput;
            cut = made.mCut ? made.mCut : cut;

            if ( made.mFade.a >= screen.mFade.a ) {
                screen.mFade = made.mFade;
            }

            if ( !made.mSubtitle.empty() ) {
                screen.mSubtitle = made.mSubtitle;
                screen.mSubtitleOpacity = made.mSubtitleOpacity;
            }
        }

        if ( cut || mCuts ) {
            world.GetCameraDirector().SetCut( cut );
        }

        if ( takesInput != mTookInput ) {
            world.SetInputEnabled( !takesInput );
            mTookInput = takesInput;
        }

        mCuts = cut.has_value();
        mOverlay.Show( world, screen );
    }

    auto SequencePlayerSystem::LateUpdate( scene::WorldFrame &frame ) -> void {
        if ( frame.mState != scene::WorldState::ePlaying ) {
            return;
        }

        for ( auto &[id, player]: SequencePlayers::Get( frame.mWorld ).mPlayers ) {
            if ( player.mInstance && player.mInstance->IsShown() ) {
                player.mInstance->UpdateAttached();
                frame.mTransformsChanged = true;
            }
        }
    }

    auto SequencePlayerSystem::StopAll( scene::World &world ) -> void {
        auto &all{ SequencePlayers::Get( world ) };
        all.mPlayers.clear();
        all.mTweens.Clear();
        mOverlay.Close();
        mCuts = false;
        mTookInput = false;
    }

    auto SequencePlayerSystem::OnClear( scene::World &world ) -> void {
        StopAll( world );
    }

    auto SequencePlayerSystem::OnStateChanged( scene::World &world, const scene::WorldState previous, const scene::WorldState next ) -> void {
        if ( previous != next ) {
            StopAll( world );
        }
    }

}// namespace mikoto::sequencer
