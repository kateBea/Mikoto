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

#ifndef MIKOTO_SCRIPTING_LUA_BEHAVIOUR_RUNTIME_HH
#define MIKOTO_SCRIPTING_LUA_BEHAVIOUR_RUNTIME_HH

#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>

#include <Scripting/Behaviour/BehaviourRuntime.hh>

namespace mikoto::scripting {

    struct LuaSession;
    struct LuaSessions;

    /**
     * Lua behaviours, in Luau ( https://luau.org ): a script file returns its class, a table of message functions and a
     * Properties table of saved fields:
     *
     *     local Spinner = {
     *         Properties = {
     *             Speed = { Default = 90, Range = { 0, 360 }, Header = "Motion", Tooltip = "Degrees per second" },
     *             Target = { Type = "Component", Of = "Light" },
     *             Icon = { Type = "Asset", Of = "Texture" },
     *             Tint = Color( 1, 1, 1, 1 ),
     *         },
     *         RequireComponent = { "Rigidbody" },
     *         ExecutionOrder = 0,
     *     }
     *
     *     function Spinner:Update()
     *         self.Transform:Rotate( Vector3( 0, self.Speed * Time.DeltaTime, 0 ) )
     *     end
     *
     *     return Spinner
     *
     * A property is its default, or a descriptor with Default and the Inspector metadata C# has
     * as attributes: Type ( BehaviourSchema.hh's names; inferred from the default otherwise, where
     * a number is a Float: whole numbers say Type = "Int" ),
     * Of, Values ( Enum ), List, Header, Tooltip, Range, Min, Lines, Hidden, and Order ( Lua
     * tables have no order: fields sort by Order, then name ). Class keys: Menu,
     * RequireComponent, DisallowMultiple, ExecutionOrder, ExecuteInEditMode; Kind =
     * "ScriptableAsset" with Menu and FileName makes a scriptable asset class instead, and Kind =
     * "GameInstance", "GameInstanceSubsystem", "GameMode", "GameState" or "WorldSubsystem" one of
     * the game framework's objects ( GameFlow.hh ).
     *
     * An instance is a table whose metatable reads the class, then the engine's Behaviour
     * ( Enabled, Actor, Transform ). Each world's session has its own Lua state, with the
     * scripting API registered and every class loaded once. Every script has globals of its own; what
     * scripts share goes in the table Shared. ScriptableAsset.Load( path ) and
     * scriptable asset fields give the asset's table, loaded once per session.
     */
    class LuaBehaviourRuntime final : public IBehaviourRuntime {
    public:
        LuaBehaviourRuntime();

        auto Reload() -> void override;
        auto EndSession( scene::World &world ) -> void override;
        auto BeginSession( scene::World &world ) -> void override;
        auto Tick( scene::World &world, BehaviourTick tick ) -> bool override;

        MKT_NODISCARD auto GetLanguage() const -> ScriptLanguage override;

        MKT_NODISCARD auto GetGeneration() const -> core::u64 override;

        MKT_NODISCARD auto ListClasses( const filesystem::Path &source ) -> eastl::vector<BehaviourSchema> override;
        MKT_NODISCARD auto Create( const BehaviourCreateInfo &info ) -> eastl::unique_ptr<IBehaviourInstance> override;
        MKT_NODISCARD auto Describe( scene::World &world, const scene::BehaviourSlot &slot ) -> eastl::optional<BehaviourClassInfo> override;

        /**
         * Runs Lua in the world's state, as a console would: an expression gives its value.
         * @param[out] output What print wrote, then the values returned, or the error.
         * @returns False when the code does not compile or raises an error.
         */
        MKT_NODISCARD auto Execute( const scene::World &world, eastl::string_view code, eastl::string &output ) -> bool;

        ~LuaBehaviourRuntime() override;

    private:
        // [Internal usage]

        /** The world's Lua state with the API registered, made on first use. */
        MKT_NODISCARD auto GetSession( const scene::World &world ) -> LuaSession &;

    private:
        // Per world, defined in the source so this header needs no Lua.
        eastl::unique_ptr<LuaSessions> mSessions;
    };

}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_LUA_BEHAVIOUR_RUNTIME_HH
