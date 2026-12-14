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

#include <EASTL/unique_ptr.h>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <MediaPlayer/VideoService.hh>
#include <MediaPlayer/VideoWorldSystem.hh>

namespace mikoto::mediaplayer {

    static constexpr eastl::string_view kVideoSystemName{ "Video.Players" };

    auto VideoWorldSystem::GetPhase() const -> scene::WorldPhase {
        return scene::WorldPhase::eSimulation;
    }

    auto VideoWorldSystem::Register() -> void {
        scene::WorldSystemRegistry::Register( kVideoSystemName, [] { return eastl::make_unique<VideoWorldSystem>(); } );
    }

    auto VideoWorldSystem::Unregister() -> void {
        scene::WorldSystemRegistry::Unregister( kVideoSystemName );
    }

    auto VideoWorldSystem::Update( scene::WorldFrame &frame ) -> void {
        MKT_BEGIN_PROFILER();

        auto *videos{ VideoService::GetPtr() };

        if ( !videos || !videos->IsInitialized() ) {
            return;
        }

        videos->Update();

        auto &registry{ frame.mWorld.GetRegistry() };
        const bool paused{ frame.mState != scene::WorldState::ePlaying };

        for ( auto [entity, player, tag]: registry.view<scene::VideoComponent, scene::TagComponent>().each() ) {
            const auto *transform{ registry.try_get<scene::TransformComponent>( entity ) };
            const core::float3 position{ transform ? core::float3{ transform->GetWorldTransform()[3] } : core::float3{} };

            player.UpdatePlayback( frame.mTime.mDelta, paused, tag.IsActive(), position );
        }
    }

    auto VideoWorldSystem::OnStateChanged( scene::World &world, scene::WorldState previous, scene::WorldState next ) -> void {
        // A repeated Idle request comes from a workspace switch: silence the hidden world too.
        if ( next != scene::WorldState::eIdle && previous == next ) {
            return;
        }

        for ( auto [entity, player]: world.GetRegistry().view<scene::VideoComponent>().each() ) {
            player.ReleasePlayback();
        }
    }
}// namespace mikoto::mediaplayer
