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

#ifndef MIKOTO_PHYSICS_PHYSIC_SYSTEM_HH
#define MIKOTO_PHYSICS_PHYSIC_SYSTEM_HH

#include <EASTL/array.h>
#include <EASTL/unique_ptr.h>

#include <Core/Core.hh>
#include <Core/Service.hh>
#include <Core/Singleton.hh>
#include <Core/Types.hh>

#include <Physics/PhysicsEngine.hh>
#include <Physics/PhysicsStep.hh>
#include <Physics/PhysicsWorldDescription.hh>

namespace mikoto::physics {

    /** Settings of the physics service. */
    struct PhysicServiceCreateInfo {
        core::u32 mMaxBodies{ PhysicsWorldLimits::kDefaultMaxActors };
    };

    /** The physics service holds one engine per backend, creates each on first
     * request, and picks the engine for a scene's world description. Each world's physics
     * system ( PhysicsWorldSystem, registered here ) owns that scene's world.
     */
    class PhysicSystem final : public core::ServiceBase, public core::Singleton<PhysicSystem> {
    public:
        explicit PhysicSystem( const PhysicServiceCreateInfo &options );

        auto Shutdown() -> void override;
        auto Initialize() -> void override;

        /** Sets the fixed step every world simulates with, clamped to the supported range. */
        auto SetFixedStepRate( core::u32 stepsPerSecond ) -> void;

        MKT_NODISCARD auto GetFixedStep() const -> core::f32;
        MKT_NODISCARD auto GetFixedStepRate() const -> core::u32;

        /** The engine for @p description: its backend if set and able, otherwise the first of
         * kAutomaticOrder3D / kAutomaticOrder2D with every required capability. Null when none
         * can; the reason is logged.
         */
        MKT_NODISCARD auto RequestEngine( const PhysicsWorldDescription &description ) -> IPhysicsEngine *;

        /** A backend's engine, initialized on first use; null when not built or it failed. */
        MKT_NODISCARD auto GetEngine( PhysicsBackend backend ) -> IPhysicsEngine *;

        ~PhysicSystem() override;

    private:
        // [Internal usage]
        auto ShutdownEngines() -> void;

    private:
        core::u32 mFixedStepRate{ kDefaultFixedStepRate };

        // Indexed by PhysicsBackend: the user's "map" of engines, with fixed keys.
        eastl::array<eastl::unique_ptr<IPhysicsEngine>, kPhysicsBackendCount> mEngines{};
        eastl::array<bool, kPhysicsBackendCount> mFailed{};
    };
}// namespace mikoto::physics

#endif// MIKOTO_PHYSICS_PHYSIC_SYSTEM_HH
