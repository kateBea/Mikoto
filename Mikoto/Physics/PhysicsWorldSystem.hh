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

#include <Physics/PhysicsWorldDescription.hh>

#include <Scene/WorldSystem.hh>

namespace mikoto::physics {

    class PhysicsSceneBridge;
    inline constexpr core::u32 kMaxStepsPerUpdate{ 2 };

    /** The physics of one world. It asks the service for the engine the scene's physics
     * settings resolve to, owns the bridge to that engine's world, synchronizes it once per
     * world update and, while playing or simulating, advances it in fixed steps from an
     * accumulator.
     *
     * The last step of an update is left running on the backend's jobs: Update
     * starts it, the world's simulation phase runs alongside, and Complete joins it and presents
     * the poses. Every other entry point joins first, so no caller ever sees bodies mid-step.
     */
    class PhysicsWorldSystem final : public scene::WorldSystem {
    public:
        PhysicsWorldSystem();

        auto Attach( scene::World &world ) -> void override;
        auto Detach( scene::World &world ) -> void override;
        auto OnClear( scene::World &world ) -> void override;
        auto Update( scene::WorldFrame &frame ) -> void override;
        auto Complete( scene::WorldFrame &frame ) -> void override;
        auto OnStateChanged( scene::World &world, scene::WorldState previous, scene::WorldState next ) -> void override;

        MKT_NODISCARD auto GetPhase() const -> scene::WorldPhase override;

        /** Registers the system for every world created from now on. */
        static auto Register() -> void;
        static auto Unregister() -> void;

        ~PhysicsWorldSystem() override;

    private:
        // [Internal usage]

        /** Creates the engine's world and the bridge from the scene's physics settings. */
        auto Build( scene::World &world ) -> void;
        auto Release( scene::World &world ) -> void;

        /** Whether an automatic world has too little room for the scene, and may still be built anew. */
        MKT_NODISCARD auto NeedsMoreRoom( const scene::WorldFrame &frame ) const -> bool;

        /** Waits for the step in flight, then reads it back. */
        auto Join() -> void;

    private:
        eastl::unique_ptr<PhysicsSceneBridge> mPhysics{};
        PhysicsSceneSettings mSettings{};// what mPhysics was built from
        core::u32 mMostBodies{};// what it has room for
        bool mIsEmpty{ true };  // no bodies since the scene was opened or cleared
        core::f64 mAccumulator{};
        core::f32 mPresentAlpha{};
        bool mPresentPending{};
    };
}// namespace mikoto::physics

#endif// MIKOTO_PHYSICS_PHYSICS_WORLD_SYSTEM_HH
