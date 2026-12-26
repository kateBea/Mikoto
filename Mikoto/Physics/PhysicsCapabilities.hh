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

#ifndef MIKOTO_PHYSICS_PHYSICS_CAPABILITIES_HH
#define MIKOTO_PHYSICS_PHYSICS_CAPABILITIES_HH

#include <EASTL/array.h>

#include <Core/Core.hh>
#include <Core/Flag.hh>
#include <Core/Types.hh>

namespace mikoto::physics {

    /** The integer behind PhysicsCapabilityFlags. */
    struct PhysicsCapabilityProperties {
        using Data = core::u64;
    };

    /** What a physics backend can simulate. Queried like rhi::GpuFeatureSupportFlags: a world
     * reports the capabilities it enabled, and callers check one before using it.
     */
    using PhysicsCapabilityFlags = core::Flags<PhysicsCapabilityProperties>;

    /** What a physics engine can do. Components that need something missing are grayed out. */
    struct PhysicsCapabilityFlagsBits {
        static constexpr PhysicsCapabilityFlags None{ 0 };

        static constexpr PhysicsCapabilityFlags Simulation3D{ BIT_SET(0) };
        static constexpr PhysicsCapabilityFlags Simulation2D{ BIT_SET(1) };

        /** Absolute positions in double precision. */
        static constexpr PhysicsCapabilityFlags DoublePrecision{ BIT_SET(2) };

        /** Sensor bodies that report overlaps without a contact response. */
        static constexpr PhysicsCapabilityFlags Triggers{ BIT_SET(3) };

        /** Convex hulls and static triangle meshes cooked from mesh geometry. */
        static constexpr PhysicsCapabilityFlags MeshColliders{ BIT_SET(4) };
        static constexpr PhysicsCapabilityFlags HeightFields{ BIT_SET(5) };

        /** Fixed, point, hinge, slider and distance joints, plus segment chains ( bridges ). */
        static constexpr PhysicsCapabilityFlags Joints{ BIT_SET(6) };

        /** Six-DOF, path, gear, rack-and-pinion and pulley joints. */
        static constexpr PhysicsCapabilityFlags AdvancedJoints{ BIT_SET(7) };

        static constexpr PhysicsCapabilityFlags CharacterControllers{ BIT_SET(8) };
        static constexpr PhysicsCapabilityFlags Vehicles{ BIT_SET(9) };
        static constexpr PhysicsCapabilityFlags Ragdolls{ BIT_SET(10) };
        static constexpr PhysicsCapabilityFlags SoftBodies{ BIT_SET(11) };
        static constexpr PhysicsCapabilityFlags Cloth{ BIT_SET(12) };
        static constexpr PhysicsCapabilityFlags Buoyancy{ BIT_SET(13) };

        /**
         * Actors created and prepared on any thread, then inserted in one atomic commit
         * ( Jolt: AddBodiesPrepare / AddBodiesFinalize ).
         */
        static constexpr PhysicsCapabilityFlags BackgroundBatchInsert{ BIT_SET(14) };

        static constexpr PhysicsCapabilityFlags GpuSimulation{ BIT_SET(15) };
        static constexpr PhysicsCapabilityFlags DebugDraw{ BIT_SET(16) };

        /** Things that break into pieces ( PhysicsDestruction ). */
        static constexpr PhysicsCapabilityFlags Destruction{ BIT_SET(17) };

        /** Cone and swing-twist joints. */
        static constexpr PhysicsCapabilityFlags SwingJoints{ BIT_SET(18) };

        /** A session can be recorded and played back exactly ( PhysicsRecording ). */
        static constexpr PhysicsCapabilityFlags Recording{ BIT_SET(19) };

        /** The same scene comes out the same way on every computer. */
        static constexpr PhysicsCapabilityFlags Deterministic{ BIT_SET(20) };
    };

    /** Capabilities a world of each dimension cannot run without. */
    inline constexpr PhysicsCapabilityFlags kDefaultRequired3D{ PhysicsCapabilityFlagsBits::Simulation3D };
    inline constexpr PhysicsCapabilityFlags kDefaultRequired2D{ PhysicsCapabilityFlagsBits::Simulation2D };

    /** Capabilities enabled where the backend has them when a scene asks for nothing else:
     * everything except the dimension and GPU simulation.
     */
    inline constexpr PhysicsCapabilityFlags kDefaultPreferred{
        PhysicsCapabilityFlagsBits::DoublePrecision |
        PhysicsCapabilityFlagsBits::Triggers |
        PhysicsCapabilityFlagsBits::MeshColliders |
        PhysicsCapabilityFlagsBits::HeightFields |
        PhysicsCapabilityFlagsBits::Joints |
        PhysicsCapabilityFlagsBits::AdvancedJoints |
        PhysicsCapabilityFlagsBits::CharacterControllers |
        PhysicsCapabilityFlagsBits::Vehicles |
        PhysicsCapabilityFlagsBits::Ragdolls |
        PhysicsCapabilityFlagsBits::SoftBodies |
        PhysicsCapabilityFlagsBits::Cloth |
        PhysicsCapabilityFlagsBits::Buoyancy |
        PhysicsCapabilityFlagsBits::BackgroundBatchInsert |
        PhysicsCapabilityFlagsBits::DebugDraw |
        PhysicsCapabilityFlagsBits::Destruction |
        PhysicsCapabilityFlagsBits::SwingJoints |
        PhysicsCapabilityFlagsBits::Recording |
        PhysicsCapabilityFlagsBits::Deterministic };

    /** Whether @p available holds every capability in @p wanted. */
    MKT_NODISCARD constexpr auto HasCapabilities( const PhysicsCapabilityFlags available, const PhysicsCapabilityFlags wanted ) -> bool {
        return ( available & wanted ) == wanted;
    }

    /** A capability and its name in the interface. */
    struct PhysicsCapabilityName {
        PhysicsCapabilityFlags mCapability{};
        const char *mName{};
    };

    /** Readable names, for logs and the editor. */
    inline constexpr eastl::array<PhysicsCapabilityName, 21> kPhysicsCapabilityNames{ {
        { PhysicsCapabilityFlagsBits::Simulation3D, "3D simulation" },
        { PhysicsCapabilityFlagsBits::Simulation2D, "2D simulation" },
        { PhysicsCapabilityFlagsBits::DoublePrecision, "double precision" },
        { PhysicsCapabilityFlagsBits::Triggers, "triggers" },
        { PhysicsCapabilityFlagsBits::MeshColliders, "mesh colliders" },
        { PhysicsCapabilityFlagsBits::HeightFields, "height fields" },
        { PhysicsCapabilityFlagsBits::Joints, "joints" },
        { PhysicsCapabilityFlagsBits::AdvancedJoints, "advanced joints" },
        { PhysicsCapabilityFlagsBits::CharacterControllers, "character controllers" },
        { PhysicsCapabilityFlagsBits::Vehicles, "vehicles" },
        { PhysicsCapabilityFlagsBits::Ragdolls, "ragdolls" },
        { PhysicsCapabilityFlagsBits::SoftBodies, "soft bodies" },
        { PhysicsCapabilityFlagsBits::Cloth, "cloth" },
        { PhysicsCapabilityFlagsBits::Buoyancy, "buoyancy" },
        { PhysicsCapabilityFlagsBits::BackgroundBatchInsert, "background batch insert" },
        { PhysicsCapabilityFlagsBits::GpuSimulation, "GPU simulation" },
        { PhysicsCapabilityFlagsBits::DebugDraw, "debug drawing" },
        { PhysicsCapabilityFlagsBits::Destruction, "destruction" },
        { PhysicsCapabilityFlagsBits::SwingJoints, "cone and swing-twist joints" },
        { PhysicsCapabilityFlagsBits::Recording, "recording" },
        { PhysicsCapabilityFlagsBits::Deterministic, "the same on every computer" },
    } };

    /** The name of a single capability, or "unknown". */
    MKT_NODISCARD constexpr auto GetPhysicsCapabilityName( const PhysicsCapabilityFlags capability ) -> const char * {
        for ( const auto &entry: kPhysicsCapabilityNames ) {
            if ( entry.mCapability == capability ) {
                return entry.mName;
            }
        }

        return "unknown";
    }
}// namespace mikoto::physics

#endif// MIKOTO_PHYSICS_PHYSICS_CAPABILITIES_HH
