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

#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Scripting/Api/LuaState.hh>

namespace mikoto::scripting::api {

    /** Registers the scripting API in @p lua: the generated part ( LuaScriptApi.g.cc ) and the
     * maths ( LuaMath.cc ), so Lua sees the same names as C#.
     */
    auto RegisterLuaScriptApi( lua_State *lua ) -> void;

    /**
     * Each value type's functions, constants and operators, which C# writes in its own partial
     * structs. On top of the stack: the type's metatable, and below it its global table. The
     * generated registration calls them after adding the fields.
     */
    auto ExtendLuaVector2( lua_State *lua ) -> void;
    auto ExtendLuaVector3( lua_State *lua ) -> void;
    auto ExtendLuaVector4( lua_State *lua ) -> void;
    auto ExtendLuaQuaternion( lua_State *lua ) -> void;
    auto ExtendLuaColor( lua_State *lua ) -> void;

    /** The hand-written rest of the Lua API ( Mathf ), registered after the generated types. */
    auto ExtendLuaScriptApi( lua_State *lua ) -> void;

    /** Actor:GetBehaviour( name ), the Lua behaviour of that script ( the file name without its
     * extension ). The behaviour runtime implements it.
     */
    auto GetLuaBehaviour( lua_State *lua ) -> int;

    /** Pushes a behaviour message's argument ( a Collision, the other Collider ); nil for
     * messages without one. Generated from ScriptApi.yaml's messages.
     */
    auto PushBehaviourMessageArgument( lua_State *lua, abi::BehaviourMessage message, const void *argument ) -> void;

    /** Globals whose members change while a script runs ( Time.DeltaTime ), ended by nullptr: the
     * compiler must read them each time.
     */
    MKT_NODISCARD auto GetLuaMutableGlobals() -> const char *const *;

    /** The API for Luau's type checker ( mikoto.d.luau ). */
    MKT_NODISCARD auto GetLuaTypeDefinitions() -> const char *;

    /** A function by its name in Lua. */
    struct LuaFunction {
        const char *mName{};
        lua_CFunction mFunction{};
    };

    /** Vector3's tag: it is Luau's vector, not userdata. */
    inline constexpr int kLuaVectorTag{ -1 };

    /** A value or object type: its metatable, and the global table with its functions. */
    struct LuaType {
        const char *mName{};
        int mTag{};
        bool mIsObject{};

        /** __index and __namecall get the global table as their upvalue. */
        lua_CFunction mIndex{};
        lua_CFunction mNamecall{};
        lua_CFunction mNewIndex{};

        /** Makes the global table callable: Vector2( 1, 2 ). */
        lua_CFunction mConstructor{};
        eastl::span<const LuaFunction> mFunctions{};

        // One of the functions above.
        void ( *mExtend )( lua_State * ){};

        /** What the garbage collector calls, for what Lua owns. */
        lua_Destructor mRelease{};
    };

    /** A static class: one global table. */
    struct LuaStatic {
        const char *mName{};

        // Its properties; nullptr when it has none.
        lua_CFunction mIndex{};
        lua_CFunction mNewIndex{};
        eastl::span<const LuaFunction> mFunctions{};
    };

    /** An enumeration by its name in Lua. */
    struct LuaEnum {
        const char *mName{};
        eastl::span<const char *const> mValues{};
    };

    auto RegisterLuaType( lua_State *lua, const LuaType &type ) -> void;
    auto RegisterLuaStatic( lua_State *lua, const LuaStatic &type ) -> void;
    auto RegisterLuaEnum( lua_State *lua, const LuaEnum &type ) -> void;

    /** An argument of memory: a buffer as it is, a string's characters, or a table whose numbers and vectors become floats. */
    MKT_NODISCARD auto CheckBytes( lua_State *lua, int index ) -> eastl::vector<core::ubyte>;

    /** Memory as Luau's buffer. */
    auto PushBytes( lua_State *lua, const eastl::vector<core::ubyte> &bytes ) -> int;

    /** Lets go of a resource that Lua held ( LuaType::mRelease ). */
    auto ReleaseLuaResource( lua_State *lua, void *held ) -> void;

    /** Adds @p functions to the table on top of the stack. */
    auto AddLuaFunctions( lua_State *lua, eastl::span<const LuaFunction> functions ) -> void;

    /** __index and __namecall for what a metatable does not know itself: the functions of the
     * type's global table, the call's upvalue.
     */
    auto IndexLuaTypeTable( lua_State *lua ) -> int;
    auto CallLuaTypeTable( lua_State *lua ) -> int;

    [[noreturn]] auto RaiseUnknownMember( lua_State *lua, const char *type, bool writing ) -> void;

}// namespace mikoto::scripting::api

#endif// MIKOTO_SCRIPTING_API_LUA_SCRIPT_API_HH
