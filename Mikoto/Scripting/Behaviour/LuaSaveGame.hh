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

#ifndef MIKOTO_SCRIPTING_BEHAVIOUR_LUA_SAVE_GAME_HH
#define MIKOTO_SCRIPTING_BEHAVIOUR_LUA_SAVE_GAME_HH

#include <nlohmann/json_fwd.hpp>

struct lua_State;

namespace mikoto::scripting {

    /**
     * Adds to Lua's SaveGame what takes and gives Lua's own values: Write( slot, value ), Read( slot ) and
     * List().
     *
     * A save comes back as it was written. What can't be kept, such as an actor or a function, is an error
     * that says where in the value it is, instead of a save that lacks something.
     */
    auto ExtendLuaSaveGame( lua_State *lua ) -> void;

    /** Pushes what a JSON value stands for: a table, a number, a text, or a vector or color as SaveGame keeps them. */
    auto PushLuaValue( lua_State *lua, const nlohmann::json &value ) -> void;

}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_BEHAVIOUR_LUA_SAVE_GAME_HH
