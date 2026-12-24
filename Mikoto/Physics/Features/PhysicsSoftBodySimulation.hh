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

#ifndef MIKOTO_PHYSICS_FEATURES_PHYSICS_SOFT_BODY_SIMULATION_HH
#define MIKOTO_PHYSICS_FEATURES_PHYSICS_SOFT_BODY_SIMULATION_HH

#include <EASTL/numeric_limits.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Physics/PhysicsWorld.hh>

#include <Scene/Components/PhysicsComponents.hh>
#include <Scene/Wind.hh>

namespace mikoto::physics {

    /** A soft body or cloth built from a welded triangle mesh. */
    struct PhysicsSoftBodyDescription {
        eastl::vector<core::float3> mParticles{}; /**< scaled, in the body's frame */
        eastl::vector<core::f32> mInverseMasses{}; /**< zero pins a particle */
        eastl::vector<core::u32> mTriangles{}; /**< three particle indices per face */

        PhysicsPose mPose{};
        core::u64 mUserData{};
        core::u32 mLayer{};

        // Stiffness.
        core::f32 mEdgeCompliance{};
        core::f32 mBendCompliance{ eastl::numeric_limits<core::f32>::max() }; /**< unbounded: no bending stiffness */

        core::f32 mPressure{};

        core::f32 mGravityFactor{ 1.0f };
        core::f32 mLinearDamping{};

        core::u32 mSolverIterations{ scene::kDefaultSoftBodySolverIterations }; /**< constraint passes per collision step */

        bool mCloth{};
        bool mUpdatePosition{ true }; /**< false keeps pinned bodies at their authored pose */
    };

    /** The air a cloth feels besides the world's wind field. */
    struct PhysicsClothWind {
        core::float3 mVelocity{};
        core::f32 mDrag{};
        core::f32 mLift{};
        core::f32 mGust{};
        bool mEnabled{};
    };

    /** Where a soft body's particles are. */
    struct PhysicsSoftBodyState {
        PhysicsPose mPose{};
        PhysicsPose mCenterOfMass{};
        eastl::vector<core::float3> mParticles{}; /**< relative to the centre of mass */
        eastl::vector<core::f32> mInverseMasses{};
    };

    /** What a ray hit on a soft body. */
    struct PhysicsSoftBodyHit {
        PhysicsActorID mActor{};
        core::u64 mUserData{};
        core::u32 mParticle{};
        core::double3 mPosition{};
        bool mHit{};
    };

    /** Soft bodies and cloth ( Jolt: SoftBodyCreationSettings, SoftBodyMotionProperties ). */
    class PhysicsSoftBodySimulation : public PhysicsFeature {
    public:
        static constexpr PhysicsCapabilityFlags kCapability{ PhysicsCapabilityFlagsBits::SoftBodies };

        virtual auto DestroySoftBody( PhysicsActorID body ) -> void = 0;
        virtual auto SetSoftBodyPose( PhysicsActorID body, const PhysicsPose &pose ) -> void = 0;

        /** Before a step. Cloth wind is applied inside the solver's sub-steps. */
        virtual auto SetClothWind( PhysicsActorID body, const PhysicsClothWind &wind ) -> void = 0;

        /** Copied before a step: cloth sub-steps advance their own clock. The field is sampled
         * relative to the world's @p origin, like the scene's matrices.
         */
        virtual auto SetWindField( const scene::WindField &field, const core::double3 &origin ) -> void = 0;

        virtual auto EndGrab() -> void = 0;
        virtual auto BeginGrab( const PhysicsSoftBodyHit &hit ) -> bool = 0;
        virtual auto SetGrabTarget( const core::double3 &target ) -> void = 0;

        /** Creates the body and adds it to the simulation, active. */
        MKT_NODISCARD virtual auto CreateSoftBody( const PhysicsSoftBodyDescription &description, eastl::string &error ) -> PhysicsActorID = 0;
        MKT_NODISCARD virtual auto ReadSoftBody( PhysicsActorID body, PhysicsSoftBodyState &state ) const -> bool = 0;

        MKT_NODISCARD virtual auto IsGrabActive() const -> bool = 0;
        MKT_NODISCARD virtual auto Pick( const PhysicsRay &ray ) const -> PhysicsSoftBodyHit = 0;
    };
}// namespace mikoto::physics

#endif// MIKOTO_PHYSICS_FEATURES_PHYSICS_SOFT_BODY_SIMULATION_HH
