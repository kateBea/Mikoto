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

#ifndef MIKOTO_PHYSICS_FEATURES_PHYSICS_CHARACTER_SIMULATION_HH
#define MIKOTO_PHYSICS_FEATURES_PHYSICS_CHARACTER_SIMULATION_HH

#include <EASTL/string.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Physics/PhysicsWorld.hh>

#include <Scene/Components/PhysicsComponents.hh>

namespace mikoto::physics {

    /** How a character starts. */
    struct PhysicsCharacterDescription {
        const scene::CharacterControllerComponent *mSettings{};
        PhysicsPose mPose{}; /**< the capsule's feet */
        core::u64 mUserData{};
        core::u32 mLayer{};
    };

    /** How a character wants to move in the next step. */
    struct PhysicsCharacterMove {
        core::float3 mVelocity{}; /**< desired horizontal velocity */
        core::f32 mJump{};       /**< upward speed, applied when grounded */
        core::u32 mLayer{};      /**< the actor's layer now */
    };

    /** Where a character got to. */
    struct PhysicsCharacterState {
        PhysicsPose mPose{};
        core::float3 mVelocity{}; /**< what it goes on with: falling, or what carries it */
        bool mGrounded{};
    };

    /** Capsule characters, virtual ( swept ) or rigid ( Jolt: CharacterVirtual / Character ). */
    class PhysicsCharacterSimulation : public PhysicsFeature {
    public:
        static constexpr PhysicsCapabilityFlags kCapability{ PhysicsCapabilityFlagsBits::CharacterControllers };

        virtual auto DestroyCharacter( PhysicsCharacterID character ) -> void = 0;

        /** A teleport: the character restarts at @p pose. */
        virtual auto SetCharacterPose( PhysicsCharacterID character, const PhysicsPose &pose ) -> void = 0;
        virtual auto SetCharacterRotation( PhysicsCharacterID character, const core::quat &rotation ) -> void = 0;

        /** Back to a state ReadCharacter gave, here or on another machine, as if nothing had happened since. */
        virtual auto SetCharacterState( PhysicsCharacterID character, const PhysicsCharacterState &state ) -> void = 0;

        /** Before a step: the move the step applies. Virtual characters move here. */
        virtual auto MoveCharacter( PhysicsCharacterID character, const scene::CharacterControllerComponent &settings,
            const PhysicsCharacterMove &move, core::f32 step ) -> void = 0;

        MKT_NODISCARD virtual auto CreateCharacter( const PhysicsCharacterDescription &description, eastl::string &error ) -> PhysicsCharacterID = 0;

        /** After a step. */
        MKT_NODISCARD virtual auto ReadCharacter( PhysicsCharacterID character ) const -> PhysicsCharacterState = 0;
    };
}// namespace mikoto::physics

#endif// MIKOTO_PHYSICS_FEATURES_PHYSICS_CHARACTER_SIMULATION_HH
