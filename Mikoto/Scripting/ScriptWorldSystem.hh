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

#ifndef MIKOTO_SCRIPTING_SCRIPT_WORLD_SYSTEM_HH
#define MIKOTO_SCRIPTING_SCRIPT_WORLD_SYSTEM_HH

#include <EASTL/vector.h>

#include <entt/entt.hpp>

#include <Core/Core.hh>

#include <Scene/WorldSystem.hh>

namespace mikoto::scripting {

    /** Runs a world's scripts: loads them on Play, updates them each frame while playing,
     * stops them when Play ends, and keeps editor script objects for script components.
     */
    class ScriptWorldSystem final : public scene::WorldSystem {
    public:
        MKT_NODISCARD auto GetPhase() const -> scene::WorldPhase override;

        auto Attach( scene::World &world ) -> void override;
        auto Detach( scene::World &world ) -> void override;

        auto Update( scene::WorldFrame &frame ) -> void override;
        auto OnClear( scene::World &world ) -> void override;
        auto OnStateChanged( scene::World &world, scene::WorldState previous, scene::WorldState next ) -> void override;

        /** Registers the system for every world created from now on. */
        static auto Register() -> void;
        static auto Unregister() -> void;

    private:
        auto OnScriptAdded( entt::registry &registry, entt::entity handle ) -> void;

        auto StartScripts( scene::World &world ) -> void;
        auto StopScripts( scene::World &world ) -> void;

    private:
        scene::World *mWorld{};

        // Script callbacks can add components or queue removals: snapshot handles,
        // then resolve each one again instead of holding view references.
        eastl::vector<entt::entity> mUpdateOrder{};
    };
}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_SCRIPT_WORLD_SYSTEM_HH
