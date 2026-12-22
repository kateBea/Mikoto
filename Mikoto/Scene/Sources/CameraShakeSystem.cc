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

#include <Core/Profiler.hh>

#include <Scene/Components/CameraShakeSourceComponent.hh>
#include <Scene/Components/CoreComponents.hh>
#include <Scene/Components/RenderingComponents.hh>
#include <Scene/Systems/CameraShakeSystem.hh>
#include <Scene/World.hh>

namespace mikoto::scene {

    // The active main camera's world position, or nothing in a world without one.
    static auto FindMainCamera( const World &world, core::double3 &position ) -> bool {
        for ( auto [entity, camera, transform, tag]: world.GetRegistry().view<CameraComponent, TransformComponent, TagComponent>().each() ) {
            if ( tag.IsActive() && camera.HasCamera() && camera.IsMainCamera() ) {
                position = transform.GetWorldPose().mPosition;
                return true;
            }
        }

        return false;
    }

    auto CameraShakeSystem::GetPhase() const -> WorldPhase {
        return WorldPhase::ePublish;
    }

    auto CameraShakeSystem::Update( WorldFrame & ) -> void {
    }

    auto CameraShakeSystem::OnStateChanged( World &world, WorldState, WorldState next ) -> void {
        if ( next == WorldState::eIdle ) {
            world.GetCameraShakes().Clear();
            mStarted = false;
        }
    }

    auto CameraShakeSystem::LateUpdate( WorldFrame &frame ) -> void {
        MKT_BEGIN_PROFILER();

        if ( frame.mState == WorldState::eIdle ) {
            return;
        }

        auto &world{ frame.mWorld };
        auto &shakes{ world.GetCameraShakes() };

        // Play starts the sources that shake from the first frame.
        if ( !mStarted ) {
            mStarted = true;

            for ( auto [entity, source, tag]: world.GetRegistry().view<CameraShakeSourceComponent, TagComponent>().each() ) {
                if ( source.mPlayOnStart && tag.IsActive() ) {
                    shakes.Play( source.mShake, source.mScale, tag.GetGuid() );
                }
            }
        }

        core::double3 camera{};
        const bool hasCamera{ FindMainCamera( world, camera ) };

        // A source's shake reaches the camera by their distance; a removed source's no longer shakes.
        shakes.Update( frame.mTime.mSimulationTime, [&world, &camera, hasCamera]( core::u64 id ) -> core::f32 {
            const auto *actor{ world.FindByID( id ) };

            if ( actor == nullptr || !actor->HasComponent<CameraShakeSourceComponent>() ) {
                return 0.0f;
            }

            const auto &source{ actor->GetComponent<CameraShakeSourceComponent>() };

            if ( !hasCamera || source.mOuterRadius <= 0.0f ) {
                return 1.0f;
            }

            const auto position{ actor->GetComponent<TransformComponent>().GetWorldPose().mPosition };
            return source.GetAttenuation( static_cast<core::f32>( glm::distance( position, camera ) ) );
        } );
    }
}// namespace mikoto::scene
