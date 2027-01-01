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

#ifndef MIKOTO_PHYSICS_PHYSICS_SCENE_BRIDGE_INTERNAL_HH
#define MIKOTO_PHYSICS_PHYSICS_SCENE_BRIDGE_INTERNAL_HH

// Shared by the bridge's sources only.

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/compatibility.hpp>
#include <glm/gtx/matrix_decompose.hpp>
#include <glm/gtx/norm.hpp>

#include <Animation/AnimationWorld.hh>
#include <Animation/Animator.hh>

#include <Assets/AssetRegistryService.hh>
#include <Assets/ImageProcessing.hh>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Logging/Logger.hh>

#include <Physics/Features/PhysicsBuoyancy.hh>
#include <Physics/Features/PhysicsCharacterSimulation.hh>
#include <Physics/Features/PhysicsDebugDraw.hh>
#include <Physics/Features/PhysicsDestruction.hh>
#include <Physics/Features/PhysicsJointSimulation.hh>
#include <Physics/Features/PhysicsRagdollSimulation.hh>
#include <Physics/Features/PhysicsSoftBodySimulation.hh>
#include <Physics/Features/PhysicsVehicleSimulation.hh>
#include <Physics/PhysicsSceneBridge.hh>
#include <Physics/VehicleDebugDraw.hh>

#include <Graphics/Core/MeshRenderData.hh>
#include <Graphics/Modules/Landscape/TerrainMaps.hh>

#include <Scene/Component.hh>
#include <Scene/Utility.hh>
#include <Scene/World.hh>

namespace mikoto::physics {

    /** A scene pose closer than 0.1 mm to the body's is not an edit ( squared metres ). */
    inline constexpr core::f64 kPoseEpsilonSquared{ 1e-8 };

    /** Rotations closer than this ( |dot| of unit quaternions ) are the same rotation. */
    inline constexpr core::f32 kRotationEpsilonDot{ 0.999999f };

    /**
     * A synchronization that creates this many bodies or more cooks, creates and prepares
     * them on a loader job and commits them at a later synchronization. Smaller sets,
     * such as gameplay spawns, are inserted in the same frame.
     */
    inline constexpr core::usize kBackgroundBatchThreshold{ 64 };

    /**
     * Friction of a collider without a rigid body: the value Jolt gave such colliders before
     * 31i ( its BodyCreationSettings default ).
     */
    inline constexpr core::f32 kColliderOnlyFriction{ 0.2f };

    MKT_NODISCARD inline auto GetMotionType( const scene::RigidBodyComponent *rigidBody ) -> PhysicsMotionType {
        if ( !rigidBody ) {
            return PhysicsMotionType::eStatic;
        }

        switch ( rigidBody->GetBodyType() ) {
            case scene::RigidBodyComponent::BodyType::eStatic:
                return PhysicsMotionType::eStatic;
            case scene::RigidBodyComponent::BodyType::eKinematic:
                return PhysicsMotionType::eKinematic;
            default:
                return PhysicsMotionType::eDynamic;
        }
    }

    MKT_NODISCARD inline auto GetActivation( const PhysicsMotionType motion ) -> PhysicsActivation {
        return motion == PhysicsMotionType::eStatic ? PhysicsActivation::eLeaveAsleep : PhysicsActivation::eActivate;
    }
}// namespace mikoto::physics

#endif// MIKOTO_PHYSICS_PHYSICS_SCENE_BRIDGE_INTERNAL_HH
