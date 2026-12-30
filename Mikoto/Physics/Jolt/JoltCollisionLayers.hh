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

#ifndef MIKOTO_PHYSICS_JOLT_JOLT_COLLISION_LAYERS_HH
#define MIKOTO_PHYSICS_JOLT_JOLT_COLLISION_LAYERS_HH

#include <EASTL/array.h>

// Jolt requires its top-level header before the rest of its headers.
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::physics::jolt {

    /** What a body is to the solver. The table below says which pairs collide. An object layer
     * holds this in its low bits and the actor's own layer above them.
     */
    enum class CollisionLayer : JPH::ObjectLayer {
        eStatic,// Bodies that never move; they only meet moving ones.
        eMoving,// Dynamic, kinematic and sensor bodies.
        eCharacter,// Character controllers, which walk through bodies that lie about.
        eRagdoll,// Parts of ragdolls.
        eCount
    };

    /** Each broad-phase group is its own bounding volume tree, so static bodies never
     * rebuild alongside moving ones.
     */
    enum class BroadPhaseGroup : JPH::BroadPhaseLayer::Type {
        eStatic,
        eMoving,
        eCount
    };

    struct CollisionLayerInfo {
        const char *mName{};
        BroadPhaseGroup mGroup{};
        core::u32 mCollidesWith{};// One bit per CollisionLayer.
    };

    MKT_NODISCARD constexpr auto LayerBit( CollisionLayer layer ) -> core::u32 {
        return 1u << static_cast<core::u32>( layer );
    }

    inline constexpr core::usize kCollisionLayerCount{ static_cast<core::usize>( CollisionLayer::eCount ) };
    inline constexpr core::usize kBroadPhaseGroupCount{ static_cast<core::usize>( BroadPhaseGroup::eCount ) };

    inline constexpr eastl::array<CollisionLayerInfo, kCollisionLayerCount> kCollisionLayers{ {
        {
            .mName = "Static",
            .mGroup = BroadPhaseGroup::eStatic,
            .mCollidesWith = LayerBit( CollisionLayer::eMoving ) | LayerBit( CollisionLayer::eCharacter ) | LayerBit( CollisionLayer::eRagdoll ),
        },
        {
            .mName = "Moving",
            .mGroup = BroadPhaseGroup::eMoving,
            .mCollidesWith = LayerBit( CollisionLayer::eStatic ) | LayerBit( CollisionLayer::eMoving ) | LayerBit( CollisionLayer::eCharacter ) | LayerBit( CollisionLayer::eRagdoll ),
        },
        {
            .mName = "Character",
            .mGroup = BroadPhaseGroup::eMoving,
            .mCollidesWith = LayerBit( CollisionLayer::eStatic ) | LayerBit( CollisionLayer::eMoving ) | LayerBit( CollisionLayer::eCharacter ),
        },
        {
            .mName = "Ragdoll",
            .mGroup = BroadPhaseGroup::eMoving,
            .mCollidesWith = LayerBit( CollisionLayer::eStatic ) | LayerBit( CollisionLayer::eMoving ) | LayerBit( CollisionLayer::eRagdoll ),
        },
    } };

    inline constexpr eastl::array<const char *, kBroadPhaseGroupCount> kBroadPhaseGroupNames{ "Static", "Moving" };

    // CollisionLayer's bits in an object layer; 32 actor layers above it still fit 16 bits.
    inline constexpr core::u32 kActorLayerShift{ 2 };
    inline constexpr core::usize kActorLayerCount{ 32 };
    static_assert( kCollisionLayerCount <= ( 1u << kActorLayerShift ) );

    MKT_NODISCARD constexpr auto ToObjectLayer( CollisionLayer layer, core::u32 actorLayer = 0 ) -> JPH::ObjectLayer {
        return static_cast<JPH::ObjectLayer>( static_cast<core::u32>( layer ) | actorLayer << kActorLayerShift );
    }

    MKT_NODISCARD constexpr auto GetCollisionLayer( JPH::ObjectLayer layer ) -> CollisionLayer {
        return static_cast<CollisionLayer>( layer & ( ( 1u << kActorLayerShift ) - 1u ) );
    }

    MKT_NODISCARD constexpr auto GetActorLayer( JPH::ObjectLayer layer ) -> core::u32 {
        return static_cast<core::u32>( layer ) >> kActorLayerShift;
    }

    MKT_NODISCARD constexpr auto ToBroadPhaseLayer( BroadPhaseGroup group ) -> JPH::BroadPhaseLayer {
        return JPH::BroadPhaseLayer{ static_cast<JPH::BroadPhaseLayer::Type>( group ) };
    }

}// namespace mikoto::physics::jolt

#endif// MIKOTO_PHYSICS_JOLT_JOLT_COLLISION_LAYERS_HH
