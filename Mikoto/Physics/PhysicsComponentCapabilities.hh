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

#ifndef MIKOTO_PHYSICS_PHYSICS_COMPONENT_CAPABILITIES_HH
#define MIKOTO_PHYSICS_PHYSICS_COMPONENT_CAPABILITIES_HH

#include <EASTL/type_traits.h>

#include <Core/Core.hh>

#include <Physics/PhysicsCapabilities.hh>

#include <Scene/Components/DestructibleComponent.hh>
#include <Scene/Components/Physics2DComponents.hh>
#include <Scene/Components/PhysicsComponents.hh>

namespace mikoto::physics {

    /** The capability a physics component needs from the scene's engine. A
     * component whose capability the world lacks stays on its actor with an Inspector
     * warning, and the simulation skips it. Components physics does not read return None.
     */
    template<typename T>
    MKT_NODISCARD constexpr auto GetComponentCapability() -> PhysicsCapabilityFlags {
        using Bits = PhysicsCapabilityFlagsBits;

        if constexpr ( eastl::is_same_v<T, scene::MeshColliderComponent> ) {
            return Bits::MeshColliders;
        }
        else if constexpr ( eastl::is_same_v<T, scene::HeightFieldColliderComponent> ) {
            return Bits::HeightFields;
        }
        // A rigid body moves in either dimension; the colliders say which.
        else if constexpr ( eastl::is_same_v<T, scene::BoxCollider2DComponent> || eastl::is_same_v<T, scene::CircleCollider2DComponent> ||
                            eastl::is_same_v<T, scene::CapsuleCollider2DComponent> || eastl::is_same_v<T, scene::PolygonCollider2DComponent> ||
                            eastl::is_same_v<T, scene::EdgeCollider2DComponent> || eastl::is_same_v<T, scene::TilemapCollider2DComponent> ) {
            return Bits::Simulation2D;
        }
        else if constexpr ( eastl::is_same_v<T, scene::BoxColliderComponent> ||
                            eastl::is_same_v<T, scene::SphereColliderComponent> || eastl::is_same_v<T, scene::CapsuleColliderComponent> ||
                            eastl::is_same_v<T, scene::CylinderColliderComponent> || eastl::is_same_v<T, scene::TaperedCapsuleColliderComponent> ||
                            eastl::is_same_v<T, scene::TaperedCylinderColliderComponent> || eastl::is_same_v<T, scene::PlaneColliderComponent> ||
                            eastl::is_same_v<T, scene::CompoundColliderComponent> ) {
            return Bits::Simulation3D;
        }
        else if constexpr ( eastl::is_same_v<T, scene::DistanceJointComponent> || eastl::is_same_v<T, scene::FixedJointComponent> ||
                            eastl::is_same_v<T, scene::PointJointComponent> || eastl::is_same_v<T, scene::HingeJointComponent> ||
                            eastl::is_same_v<T, scene::SliderJointComponent> || eastl::is_same_v<T, scene::BridgeSegmentComponent> ) {
            return Bits::Joints;
        }
        else if constexpr ( eastl::is_same_v<T, scene::ConeJointComponent> || eastl::is_same_v<T, scene::SwingTwistJointComponent> ) {
            return Bits::Joints | Bits::SwingJoints;
        }
        else if constexpr ( eastl::is_same_v<T, scene::SixDofJointComponent> || eastl::is_same_v<T, scene::PathJointComponent> ||
                            eastl::is_same_v<T, scene::GearJointComponent> || eastl::is_same_v<T, scene::RackAndPinionJointComponent> ||
                            eastl::is_same_v<T, scene::PulleyJointComponent> ) {
            return Bits::Joints | Bits::AdvancedJoints;
        }
        else if constexpr ( eastl::is_same_v<T, scene::CharacterControllerComponent> ) {
            return Bits::CharacterControllers;
        }
        else if constexpr ( eastl::is_same_v<T, scene::VehicleComponent> || eastl::is_same_v<T, scene::VehicleWheelComponent> ) {
            return Bits::Vehicles;
        }
        else if constexpr ( eastl::is_same_v<T, scene::RagdollComponent> ) {
            return Bits::Ragdolls;
        }
        else if constexpr ( eastl::is_same_v<T, scene::ClothComponent> ) {
            return Bits::SoftBodies | Bits::Cloth;
        }
        else if constexpr ( eastl::is_same_v<T, scene::SoftBodyComponent> ) {
            return Bits::SoftBodies;
        }
        else if constexpr ( eastl::is_same_v<T, scene::BuoyancyComponent> || eastl::is_same_v<T, scene::WaterVolumeComponent> ) {
            return Bits::Buoyancy;
        }
        else if constexpr ( eastl::is_same_v<T, scene::DestructibleComponent> ) {
            return Bits::Destruction;
        }
        else {
            return Bits::None;
        }
    }

    /** Whether a world with @p capabilities simulates components of type T. */
    template<typename T>
    MKT_NODISCARD constexpr auto IsComponentSupported( const PhysicsCapabilityFlags capabilities ) -> bool {
        return HasCapabilities( capabilities, GetComponentCapability<T>() );
    }
}// namespace mikoto::physics

#endif// MIKOTO_PHYSICS_PHYSICS_COMPONENT_CAPABILITIES_HH
