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

#include <glm/glm.hpp>

#include <Renderer/Core/MeshRenderData.hh>

#include <Scene/Component.hh>
#include <Scene/Components/VideoScreen.hh>
#include <Scene/World.hh>

#include <MediaPlayer/Video/VideoWorldSystem.hh>

namespace mikoto::mediaplayer {

    static constexpr eastl::string_view kVideoSystemName{ "Video.Players" };

    // Where the active listener listens from, when a scene has one.
    static auto FindListener( entt::registry &registry, const core::double3 &origin ) -> eastl::optional<core::float3> {
        for ( auto [entity, listener, transform]: registry.view<scene::AudioListenerComponent, scene::TransformComponent>().each() ) {
            if ( listener.IsEnabled() ) {
                return listener.GetListeningPose( transform.GetWorldTransform(), origin ).mPosition;
            }
        }

        return {};
    }

    // The point of the screen's mesh bounds nearest the listener: the listener's position taken into
    // the mesh's space, clamped to its box and taken back out. Outside the mesh, the centre.
    static auto GetSoundPosition( entt::registry &registry, entt::entity entity, const core::float4x4 &world, const eastl::optional<core::float3> &listener ) -> core::float3 {
        const auto *mesh{ registry.try_get<scene::MeshComponent>( entity ) };
        const auto *node{ mesh ? mesh->GetMesh() : nullptr };
        const auto data{ node ? node->GetRenderData() : core::RefConst<renderer::MeshRenderData>{} };

        if ( !listener || !data ) {
            return core::float3{ world[3] };
        }

        const auto center{ data->GetSortCenter() };
        const auto extent{ data->GetBoundsExtent() };
        const auto local{ core::float3{ glm::inverse( world ) * core::float4{ *listener, 1.0f } } };
        const core::float3 nearest{ glm::clamp( local, center - extent, center + extent ) };
        return core::float3{ world * core::float4{ nearest, 1.0f } };
    }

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

        auto &registry{ frame.mWorld.GetRegistry() };
        const bool paused{ frame.mState != scene::WorldState::ePlaying };
        const auto listener{ FindListener( registry, frame.mWorld.GetOrigin() ) };

        for ( auto [entity, video, tag]: registry.view<scene::VideoComponent, scene::TagComponent>().each() ) {
            const auto *transform{ registry.try_get<scene::TransformComponent>( entity ) };
            const bool wide{ video.GetPlaybackSettings().mScreenSizedSound };
            const core::float3 position{ !transform ? core::float3{} :
                                         wide       ? GetSoundPosition( registry, entity, transform->GetWorldTransform(), listener )
                                                    : core::float3{ transform->GetWorldTransform()[3] } };

            registry.get_or_emplace<scene::VideoScreen>( entity ).Update( video, frame.mTime.mDelta, paused, tag.IsActive(), position );
        }
    }

    auto VideoWorldSystem::OnStateChanged( scene::World &world, scene::WorldState previous, scene::WorldState next ) -> void {
        // A repeated Idle request comes from a workspace switch: silence the hidden world too.
        if ( next != scene::WorldState::eIdle && previous == next ) {
            return;
        }

        for ( auto [entity, screen]: world.GetRegistry().view<scene::VideoScreen>().each() ) {
            screen.ReleasePlayback();
        }
    }
}// namespace mikoto::mediaplayer
