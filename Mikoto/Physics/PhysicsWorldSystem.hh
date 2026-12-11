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

#ifndef MIKOTO_PHYSICS_PHYSICS_WORLD_SYSTEM_HH
#define MIKOTO_PHYSICS_PHYSICS_WORLD_SYSTEM_HH

#include <EASTL/unique_ptr.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Scene/WorldSystem.hh>

namespace mikoto::physics {

    class PhysicsWorld;

    /** Steps one world update may take to catch up; time beyond them is dropped. The step
     * itself comes from PhysicSystem::GetFixedStep, a project setting.
     */
    inline constexpr core::u32 kMaxStepsPerUpdate{ 4 };

    /** The physics of one world. Each world simulates itself: the system owns its
     * PhysicsWorld, synchronizes it once per world update, and while playing or
     * simulating advances it in fixed steps from an accumulator.
     */
    class PhysicsWorldSystem final : public scene::WorldSystem {
    public:
        PhysicsWorldSystem();
        ~PhysicsWorldSystem() override;

        MKT_NODISCARD auto GetPhase() const -> scene::WorldPhase override;

        auto Attach( scene::World &world ) -> void override;
        auto Detach( scene::World &world ) -> void override;

        auto Update( scene::WorldFrame &frame ) -> void override;
        auto OnStateChanged( scene::World &world, scene::WorldState previous, scene::WorldState next ) -> void override;

        /** Registers the system for every world created from now on. */
        static auto Register() -> void;
        static auto Unregister() -> void;

    private:
        eastl::unique_ptr<PhysicsWorld> mPhysics{};
        core::f64 mAccumulator{};
    };
}// namespace mikoto::physics

#endif// MIKOTO_PHYSICS_PHYSICS_WORLD_SYSTEM_HH
