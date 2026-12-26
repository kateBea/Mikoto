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

#ifndef MIKOTO_PHYSICS_BOX3D_CHARACTERS_HH
#define MIKOTO_PHYSICS_BOX3D_CHARACTERS_HH

#if defined( MIKOTO_ENABLE_BOX3D )

#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <box3d/box3d.h>

#include <Physics/Features/PhysicsCharacterSimulation.hh>

namespace mikoto::physics {

    class Box3DPhysicsWorld;

    /** Capsule characters on Box3D. A virtual one has no body: it asks the world what is around it and
     * finds its own way along, up steps and down slopes, with Box3D's mover. A rigid one is a body that
     * can't fall over.
     * https://box2d.org/documentation3d/md_character.html
     */
    class Box3DCharacterSimulation final : public PhysicsCharacterSimulation {
    public:
        explicit Box3DCharacterSimulation( Box3DPhysicsWorld &world );

        auto DestroyCharacter( PhysicsCharacterID character ) -> void override;
        auto SetCharacterPose( PhysicsCharacterID character, const PhysicsPose &pose ) -> void override;
        auto SetCharacterRotation( PhysicsCharacterID character, const core::quat &rotation ) -> void override;
        auto SetCharacterState( PhysicsCharacterID character, const PhysicsCharacterState &state ) -> void override;
        auto MoveCharacter( PhysicsCharacterID character, const scene::CharacterControllerComponent &settings, const PhysicsCharacterMove &move, core::f32 step ) -> void override;

        /** Finds what the rigid characters stand on now. */
        auto FinishStep() -> void;

        MKT_NODISCARD auto CreateCharacter( const PhysicsCharacterDescription &description, eastl::string &error ) -> PhysicsCharacterID override;
        MKT_NODISCARD auto ReadCharacter( PhysicsCharacterID character ) const -> PhysicsCharacterState override;

    private:
        // [Internal types]

        /** What is under a character's feet. */
        struct Ground {
            b3BodyId mBody{};
            core::float3 mNormal{ 0.0f, 1.0f, 0.0f };
            core::f32 mDistance{};
            bool mIsHit{};
            bool mIsWalkable{};
        };

        struct Character {
            b3Capsule mCapsule{}; /**< from its feet */
            core::u64 mUserData{};
            core::u32 mLayer{};

            // Virtual ones.
            PhysicsPose mPose{};
            core::float3 mVelocity{};
            eastl::vector<ContactEvent> mContacts{};

            // Rigid ones.
            b3BodyId mBody{};
            b3ShapeId mShape{};

            core::f32 mWalkableUp{}; /**< a surface's normal points up this far where one can stand */
            Ground mGround{};
        };

        /** What the capsule touches, as planes it may not cross. */
        struct Surroundings {
            eastl::vector<b3CollisionPlane> mPlanes{};
            eastl::vector<b3ShapeId> mShapes{};
            eastl::vector<core::float3> mPoints{}; /**< from the character's feet */
            eastl::vector<core::f32> mGaps{};      /**< metres to each, negative inside */
        };

    private:
        // [Internal usage]
        auto MoveRigid( Character &character, const PhysicsCharacterMove &move ) -> void;
        auto MoveVirtual( Character &character, const scene::CharacterControllerComponent &settings, const PhysicsCharacterMove &move, core::f32 step ) -> void;

        /** Slides along what is in the way. Returns the planes it ended at. */
        auto Slide( Character &character, const core::float3 &way ) const -> Surroundings;

        /** Up a step that stopped it, if there is one: @p from is where the move began. */
        auto ClimbStep( Character &character, const core::double3 &from, const core::float3 &way, core::f32 height ) const -> void;

        auto Push( const Character &character, const core::float3 &velocity, core::f32 strength, const core::float3 &gravity, core::f32 step ) const -> void;
        auto UpdateContacts( Character &character, const core::float3 &velocity ) -> void;

        MKT_NODISCARD auto Look( const Character &character, core::f32 reach ) const -> Surroundings;
        MKT_NODISCARD auto FindGround( const Character &character, core::f32 reach ) const -> Ground;
        MKT_NODISCARD auto GetGroundVelocity( const Character &character, const Ground &ground ) const -> core::float3;
        MKT_NODISCARD auto CastCapsule( const Character &character, const core::float3 &way ) const -> core::f32;
        MKT_NODISCARD auto MakeFilter( const Character &character ) const -> b3QueryFilter;

    private:
        Box3DPhysicsWorld &mWorld;

        core::u64 mNextID{};
        ankerl::unordered_dense::map<core::u64, Character> mCharacters{};
    };
}// namespace mikoto::physics

#endif// MIKOTO_ENABLE_BOX3D

#endif// MIKOTO_PHYSICS_BOX3D_CHARACTERS_HH
