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

#ifndef MIKOTO_SCRIPTING_API_SCRIPT_CONTEXT_HH
#define MIKOTO_SCRIPTING_API_SCRIPT_CONTEXT_HH

#include <stdexcept>
#include <string>
#include <string_view>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scene {
    class Actor;
    class World;
}// namespace mikoto::scene

namespace mikoto::scripting {

    /** A refused script call: an actor without the component, an argument out of range. It is a
     * plain exception, without the engine's stack trace, because a script can make the same
     * mistake every frame; the bridge reports each message once ( ReportFailure ).
     */
    class ScriptError final : public std::runtime_error {
    public:
        using std::runtime_error::runtime_error;
    };

    [[noreturn]] inline auto ThrowScriptError( std::string_view message ) -> void {
        throw ScriptError{ std::string{ message } };
    }

    /** Gameplay time for one world's scripts ( the Time class ). The deltas are the world's
     * ( World::Update scales them by the world's time scale ); the elapsed times count from Play.
     */
    struct ScriptClock {
        core::f32 mDelta{};
        core::f32 mUnscaledDelta{};
        core::f32 mFixedDelta{};
        core::f64 mElapsed{};
        core::f64 mUnscaledElapsed{};
        core::u32 mFrames{};

        /** Inside FixedUpdate, DeltaTime is the fixed step ( as in Unity ). */
        bool mInFixedUpdate{};
    };

    /**
     * The worlds scripts run in, and the one whose scripts run now. Every script call happens
     * on the engine thread inside a Scope, so an ActorRef is resolved against a world that is
     * alive. World ids start at 1 and are never reused, so a reference to a closed world
     * resolves to nothing rather than to an actor of the next world.
     */
    class ScriptContext {
    public:
        /** Sets the current world for the duration of a script dispatch. */
        class Scope {
        public:
            explicit Scope( scene::World &world );

            Scope( const Scope & ) = delete;

            auto operator=( const Scope & ) -> Scope & = delete;

            ~Scope();

        private:
            scene::World *mPrevious{};
        };

        /** Marks the dispatch of FixedUpdate: Time.DeltaTime reads the fixed step meanwhile. */
        class FixedScope {
        public:
            explicit FixedScope( scene::World &world );

            FixedScope( const FixedScope & ) = delete;

            auto operator=( const FixedScope & ) -> FixedScope & = delete;

            ~FixedScope();

        private:
            ScriptClock *mClock{};
        };

        /** Gives @p world an id ( once ) and a clock; Play calls it before the first dispatch. */
        static auto Register( scene::World &world ) -> core::u64;

        /** Forgets @p world when Play stops or the world closes. */
        static auto Unregister( const scene::World &world ) -> void;

        /** Advances @p world's clock by the world's last update, and removes the actors whose
         * delayed Destroy came due. @p fixedDelta is the physics step.
         */
        static auto Advance( scene::World &world, core::f32 fixedDelta ) -> void;

        /** Removes @p actor from the current world after @p delay scaled seconds. */
        static auto DestroyLater( core::u64 actor, core::f32 delay ) -> void;

        MKT_NODISCARD static auto FindWorld( core::u64 id ) -> scene::World *;
        MKT_NODISCARD static auto GetWorldId( const scene::World &world ) -> core::u64;

        /** The world whose scripts run now; nullptr outside a dispatch. */
        MKT_NODISCARD static auto GetCurrent() -> scene::World *;

        /** The current world, or an exception for a call outside any dispatch. */
        MKT_NODISCARD static auto RequireCurrent() -> scene::World &;

        /** The current world's clock; throws outside a dispatch. */
        MKT_NODISCARD static auto GetClock() -> ScriptClock &;

        /** @p actor's id within its world ( its TagComponent guid ). */
        MKT_NODISCARD static auto GetActorId( const scene::Actor &actor ) -> core::u64;
    };

}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_API_SCRIPT_CONTEXT_HH
