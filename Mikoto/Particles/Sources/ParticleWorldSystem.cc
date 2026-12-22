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

#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Particles/ParticleSimulatorComponent.hh>
#include <Particles/ParticleWorldSystem.hh>

namespace mikoto::particles {

    auto ParticleWorldSystem::GetPhase() const -> scene::WorldPhase {
        return scene::WorldPhase::eSimulation;
    }

    auto ParticleWorldSystem::Update( scene::WorldFrame &frame ) -> void {
        MKT_BEGIN_PROFILER();

        if ( frame.mState == scene::WorldState::eIdle ) {
            return;
        }

        // Script and animation transforms were published before this phase. Simulated bodies
        // still show last update's pose: their step is running alongside this phase.
        for ( auto [entity, simulator, transform, tag]:
            frame.mWorld.GetRegistry().view<ParticleSimulatorComponent, scene::TransformComponent, scene::TagComponent>().each() ) {
            if ( tag.IsActive() ) {
                simulator.Update( frame.mTime.mDelta, transform.GetWorldTransform(), tag.GetGuid() );
            }
        }
    }
}// namespace mikoto::particles
