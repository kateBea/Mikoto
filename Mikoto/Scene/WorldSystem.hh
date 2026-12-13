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

// =================================================
// The frame of a world. World::Update runs, in order:
//
//   1. entity commands                         (world)
//   2. WorldPhase::eScripts                    (systems)
//   3. WorldPhase::eAnimation                  (systems)
//   4. transforms, residency                   (world)
//   5. WorldPhase::ePhysics                    (systems: synchronize, fixed steps, write-back)
//   6. WorldPhase::eSimulation                 (systems: video, particles, audio, water)
//   7. revision bump                           (world)
//   8. WorldPhase::ePublish                    (systems: captures)
//
// Within a phase, and for state changes, systems run in registration order.
//
// Systems belong to the module that owns their components. The owning service
// registers a factory at Initialize; every world created afterwards installs one
// instance of each, so World.cc never includes the systems themselves.
// =================================================

#ifndef MIKOTO_SCENE_WORLD_SYSTEM_HH
#define MIKOTO_SCENE_WORLD_SYSTEM_HH

#include <EASTL/functional.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scene {

    class World;

    enum class WorldState {
        eIdle,
        ePlaying,
        eSimulating
    };

    enum class WorldPhase : core::u8 {
        eScripts,
        eAnimation,
        ePhysics,
        eSimulation,
        ePublish,
        eCount
    };

    /** The one clock of a world. Renderer passes read it; only World::Update advances it. */
    struct WorldTime {
        /** Seconds advanced while playing or simulating: wind, clouds, lightning. */
        core::f64 mSimulationTime{};

        /** Seconds advanced by every update, idle included: water and contact previews. */
        core::f64 mPreviewTime{};

        /** This update's step, never negative. */
        core::f32 mDelta{};

        core::u64 mFrame{};
    };

    struct WorldFrame {
        World &mWorld;
        const WorldTime &mTime;
        WorldState mState{ WorldState::eIdle };
    };

    class WorldSystem {
    public:
        virtual ~WorldSystem() = default;

        MKT_NODISCARD virtual auto GetPhase() const -> WorldPhase = 0;

        /** Connects registry observers; called once when the world installs the system. */
        virtual auto Attach( World &world ) -> void {
            ( void )world;
        }

        /** Disconnects what Attach connected; called before the world is destroyed. */
        virtual auto Detach( World &world ) -> void {
            ( void )world;
        }

        virtual auto Update( WorldFrame &frame ) -> void = 0;

        /** Joins work Update left running ( physics steps on Jolt's job system ). Called for
         * every system after the simulation phase, before the world publishes its revision.
         */
        virtual auto Complete( WorldFrame &frame ) -> void {
            ( void )frame;
        }

        /** Called before the world destroys every entity (Clear, reload, destruction). */
        virtual auto OnClear( World &world ) -> void {
            ( void )world;
        }

        /** Called on every SetState, a repeated request for Idle included: a workspace
         * switch requests Idle again to restore previews and silence the hidden world.
         */
        virtual auto OnStateChanged( World &world, WorldState previous, WorldState next ) -> void {
            ( void )world;
            ( void )previous;
            ( void )next;
        }
    };

    using WorldSystemFactory = eastl::function<eastl::unique_ptr<WorldSystem>()>;

    /** Process-wide list of the systems new worlds install, in registration order.
     * Thread-safe: services may register while initializing in parallel.
     */
    class WorldSystemRegistry final {
    public:
        static auto Register( eastl::string_view name, WorldSystemFactory factory ) -> void;
        static auto Unregister( eastl::string_view name ) -> void;

        MKT_NODISCARD static auto CreateSystems() -> eastl::vector<eastl::unique_ptr<WorldSystem>>;
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_WORLD_SYSTEM_HH
