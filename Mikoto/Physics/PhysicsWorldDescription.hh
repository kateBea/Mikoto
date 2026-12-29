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

#ifndef MIKOTO_PHYSICS_PHYSICS_WORLD_DESCRIPTION_HH
#define MIKOTO_PHYSICS_PHYSICS_WORLD_DESCRIPTION_HH

#include <EASTL/array.h>
#include <EASTL/optional.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Physics/PhysicsCapabilities.hh>
#include <Physics/Shape.hh>

namespace mikoto::physics {

    /** Whether a world is simulated in space or in a plane. */
    enum class PhysicsDimension : core::u8 {
        e3D,
        e2D
    };

    /** The engines the physics service can create, in table order. */
    enum class PhysicsBackend : core::u8 {
        eJolt,
        ePhysX,
        eBox3D,
        eBox2D,
        eCount
    };

    inline constexpr core::usize kPhysicsBackendCount{ static_cast<core::usize>( PhysicsBackend::eCount ) };

    inline constexpr eastl::array<const char *, kPhysicsBackendCount> kPhysicsBackendNames{ "Jolt", "PhysX", "Box3D", "Box2D" };

    /** Order tried when a scene leaves the backend automatic, per dimension. */
    inline constexpr eastl::array kAutomaticOrder3D{ PhysicsBackend::eJolt, PhysicsBackend::eBox3D, PhysicsBackend::ePhysX };
    inline constexpr eastl::array kAutomaticOrder2D{ PhysicsBackend::eBox2D };

    MKT_NODISCARD constexpr auto GetPhysicsBackendName( const PhysicsBackend backend ) -> const char * {
        const auto index{ static_cast<core::usize>( backend ) };
        return index < kPhysicsBackendCount ? kPhysicsBackendNames[index] : "unknown";
    }

    /** Solver sizes ( Jolt: PhysicsSystem::Init and the step's scratch allocator ). */
    struct PhysicsWorldLimits {
        static constexpr core::u32 kDefaultMaxActors{ 4096 };

        // What a scene may choose. The scratch memory alone is 8 KB per body.
        static constexpr core::u32 kLeastMaxActors{ 1024 };
        static constexpr core::u32 kMostMaxActors{ 65536 };

        core::u32 mMaxActors{ kDefaultMaxActors };

        /**
         * A pile has several contacts per body, and even more nearby candidate pairs.
         * Exhausting either cache makes the solver discard collisions during the step.
         */
        core::u32 mMaxActorPairs{ 16 * kDefaultMaxActors };
        core::u32 mMaxContactConstraints{ 4 * kDefaultMaxActors };

        /** Scratch memory reserved once per world; every step reuses it. Jolt takes about a kilobyte per contact constraint. */
        core::usize mStepScratchBytes{ 32 * 1024 * 1024 };

        /** The limits of a world for @p maxActors bodies: the others grow along. */
        MKT_NODISCARD static auto For( core::u32 maxActors ) -> PhysicsWorldLimits;
    };

    /** https://en.wikipedia.org/wiki/List_of_gravitationally_rounded_objects_of_the_Solar_System */
    MKT_NODISCARD auto GetGravityFor( GravityBody body ) -> core::float3;

    /** What a scene asks of its physics world. Defaults: 3D, Jolt, every capability Jolt has.
     *
     * @code
     * const auto description{ physics::PhysicsWorldDescription{}
     *     .SetDimension( physics::PhysicsDimension::e2D )
     *     .Require( physics::PhysicsCapabilityFlagsBits::Joints ) };
     * @endcode
     */
    class PhysicsWorldDescription {
    public:
        /** Also resets the required capabilities to the dimension's default. */
        auto SetDimension( PhysicsDimension dimension ) -> PhysicsWorldDescription &;

        /** An explicit backend; left unset, the service picks one ( kAutomaticOrder3D / 2D ). */
        auto SetBackend( eastl::optional<PhysicsBackend> backend ) -> PhysicsWorldDescription &;

        /** Capabilities the world cannot run without: no engine lacking one is chosen. */
        auto Require( PhysicsCapabilityFlags capabilities ) -> PhysicsWorldDescription &;

        /** Adds capabilities enabled where the engine has them. */
        auto Prefer( PhysicsCapabilityFlags capabilities ) -> PhysicsWorldDescription &;

        /** Replaces the preferred set ( kDefaultPreferred by default ). */
        auto SetPreferred( PhysicsCapabilityFlags capabilities ) -> PhysicsWorldDescription &;

        auto SetGravity( const core::float3 &gravity ) -> PhysicsWorldDescription &;
        auto SetLimits( const PhysicsWorldLimits &limits ) -> PhysicsWorldDescription &;

        MKT_NODISCARD auto GetDimension() const -> PhysicsDimension;
        MKT_NODISCARD auto GetGravity() const -> const core::float3 &;
        MKT_NODISCARD auto GetRequired() const -> PhysicsCapabilityFlags;
        MKT_NODISCARD auto GetPreferred() const -> PhysicsCapabilityFlags;
        MKT_NODISCARD auto GetLimits() const -> const PhysicsWorldLimits &;
        MKT_NODISCARD auto GetBackend() const -> const eastl::optional<PhysicsBackend> &;

        /** The capabilities a world gets from an engine offering @p available. */
        MKT_NODISCARD auto Resolve( PhysicsCapabilityFlags available ) const -> PhysicsCapabilityFlags;

    private:
        PhysicsDimension mDimension{ PhysicsDimension::e3D };
        eastl::optional<PhysicsBackend> mBackend{};
        PhysicsCapabilityFlags mRequired{ kDefaultRequired3D };
        PhysicsCapabilityFlags mPreferred{ kDefaultPreferred };
        core::float3 mGravity{ 0.0f, -9.80665f, 0.0f };
        PhysicsWorldLimits mLimits{};
    };

    /** A scene's physics choice, saved with the scene. */
    struct PhysicsSceneSettings {
        PhysicsDimension mDimension{ PhysicsDimension::e3D };
        eastl::optional<PhysicsBackend> mBackend{}; /**< unset: automatic */
        PhysicsCapabilityFlags mRequired{ PhysicsCapabilityFlagsBits::None }; /**< beyond the dimension's default */
        PhysicsCapabilityFlags mPreferred{ kDefaultPreferred };
        GravityBody mGravityBody{ GravityBody::eEarth };
        core::u32 mMostDebris{ 512 }; /**< loose pieces of broken things; the oldest go first */
        eastl::optional<core::u32> mMostBodies{}; /**< unset: from the bodies the scene has when its physics world is built */

        MKT_NODISCARD auto operator==( const PhysicsSceneSettings & ) const -> bool = default;

        MKT_NODISCARD auto ToDescription() const -> PhysicsWorldDescription;
    };
}// namespace mikoto::physics

#endif// MIKOTO_PHYSICS_PHYSICS_WORLD_DESCRIPTION_HH
