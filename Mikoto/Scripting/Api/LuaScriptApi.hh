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

#ifndef MIKOTO_SCRIPTING_API_LUA_SCRIPT_API_HH
#define MIKOTO_SCRIPTING_API_LUA_SCRIPT_API_HH

#include <sol/sol.hpp>

#include "MikotoScriptAbi.g.hh"

namespace mikoto::scripting::api {

    /** Registers the scripting API in @p lua: the generated part ( LuaScriptApi.g.cc ) and the
     * maths ( LuaMath.cc ), so Lua sees the same names as C#.
     */
    auto RegisterLuaScriptApi( sol::state &lua ) -> void;

    // Each value type's arithmetic and helpers, which C# writes in its own partial structs.
    // The generated registration calls them after adding the fields.
    auto ExtendLuaValueType( sol::state &lua, sol::usertype<abi::Vector2> &type ) -> void;
    auto ExtendLuaValueType( sol::state &lua, sol::usertype<abi::Vector3> &type ) -> void;
    auto ExtendLuaValueType( sol::state &lua, sol::usertype<abi::Vector4> &type ) -> void;
    auto ExtendLuaValueType( sol::state &lua, sol::usertype<abi::Quaternion> &type ) -> void;
    auto ExtendLuaValueType( sol::state &lua, sol::usertype<abi::Color> &type ) -> void;

    /** The hand-written rest of the Lua API ( Mathf, and later GetComponent and coroutines ),
     * registered after the generated types.
     */
    auto ExtendLuaScriptApi( sol::state &lua ) -> void;

    struct LuaActor;

    /** Adds what the schema cannot describe to Actor: GetBehaviour( name ), the Lua behaviour of
     * that script ( the file name without .lua ). The behaviour runtime implements it.
     */
    auto ExtendLuaActor( sol::state &lua, sol::usertype<LuaActor> &type ) -> void;

    /** A behaviour message's argument ( a Collision, the other Collider ) as a Lua value; nil
     * for messages without one. Generated from ScriptApi.yaml's messages.
     */
    auto MakeBehaviourMessageArgument( sol::state_view lua, abi::BehaviourMessage message, const void *argument ) -> sol::object;

}// namespace mikoto::scripting::api

#endif// MIKOTO_SCRIPTING_API_LUA_SCRIPT_API_HH
