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

#include <cstring>

#include <Scripting/Api/LuaScriptApi.hh>

#include "LuaScriptApi.g.hh"
#include "ScriptApiImplementation.g.hh"

namespace mikoto::scripting::api {

    auto AddLuaFunctions( lua_State *lua, eastl::span<const LuaFunction> functions ) -> void {
        for ( const auto &function: functions ) {
            lua_pushcfunction( lua, function.mFunction, function.mName );
            lua_setfield( lua, -2, function.mName );
        }
    }

    auto IndexLuaTypeTable( lua_State *lua ) -> int {
        lua_pushvalue( lua, 2 );
        lua_rawget( lua, lua_upvalueindex( 1 ) );
        return 1;
    }

    auto CallLuaTypeTable( lua_State *lua ) -> int {
        const auto *name{ lua_namecallatom( lua, nullptr ) };
        lua_rawgetfield( lua, lua_upvalueindex( 1 ), name );

        if ( !lua_isfunction( lua, -1 ) ) {
            luaL_error( lua, "'%s' is not a function of this type", name );
        }

        const auto arguments{ lua_gettop( lua ) - 1 };
        lua_insert( lua, 1 );
        lua_call( lua, arguments, LUA_MULTRET );
        return lua_gettop( lua );
    }

    // References are equal when they name the same actor ( and the same behaviour of it ).
    static auto EqualObjects( lua_State *lua ) -> int {
        const auto *first{ static_cast<const abi::ActorRef *>( lua_touserdata( lua, 1 ) ) };
        const auto *second{ static_cast<const abi::ActorRef *>( lua_touserdata( lua, 2 ) ) };
        return Push( lua, first->mWorld == second->mWorld && first->mActor == second->mActor && first->mInstance == second->mInstance );
    }

    // The type's name, which is the function's upvalue.
    static auto DescribeObject( lua_State *lua ) -> int {
        lua_pushvalue( lua, lua_upvalueindex( 1 ) );
        return 1;
    }

    // Sets a function whose upvalue is the type's global table, two below the metatable's top.
    static auto SetTypeFunction( lua_State *lua, const char *name, lua_CFunction function ) -> void {
        lua_pushvalue( lua, -2 );
        lua_pushcclosure( lua, function, name, 1 );
        lua_setfield( lua, -2, name );
    }

    static auto SetFunction( lua_State *lua, const char *name, lua_CFunction function ) -> void {
        if ( function ) {
            lua_pushcfunction( lua, function, name );
            lua_setfield( lua, -2, name );
        }
    }

    static auto AppendFloat( eastl::vector<core::ubyte> &bytes, core::f32 value ) -> void {
        const auto *first{ reinterpret_cast<const core::ubyte *>( &value ) };
        bytes.insert( bytes.end(), first, first + sizeof( value ) );
    }

    auto CheckBytes( lua_State *lua, int index ) -> eastl::vector<core::ubyte> {
        size_t length{};

        if ( const auto *data{ static_cast<const core::ubyte *>( lua_tobuffer( lua, index, &length ) ) } ) {
            return { data, data + length };
        }

        if ( lua_type( lua, index ) == LUA_TSTRING ) {
            const auto *text{ reinterpret_cast<const core::ubyte *>( lua_tolstring( lua, index, &length ) ) };
            return { text, text + length };
        }

        luaL_checktype( lua, index, LUA_TTABLE );
        eastl::vector<core::ubyte> bytes{};
        const auto count{ lua_objlen( lua, index ) };

        for ( int position{ 1 }; position <= count; ++position ) {
            lua_rawgeti( lua, index, position );

            if ( const auto *vector{ lua_tovector( lua, -1 ) } ) {
                for ( int component{}; component < LUA_VECTOR_SIZE; ++component ) {
                    AppendFloat( bytes, vector[component] );
                }
            }
            else if ( lua_isnumber( lua, -1 ) ) {
                AppendFloat( bytes, static_cast<core::f32>( lua_tonumber( lua, -1 ) ) );
            }
            else {
                luaL_error( lua, "item %d of the data is not a number or a Vector3", position );
            }

            lua_pop( lua, 1 );
        }

        return bytes;
    }

    auto PushBytes( lua_State *lua, const eastl::vector<core::ubyte> &bytes ) -> int {
        auto *data{ lua_newbuffer( lua, bytes.size() ) };

        if ( !bytes.empty() ) {
            std::memcpy( data, bytes.data(), bytes.size() );
        }

        return 1;
    }

    auto ReleaseLuaResource( [[maybe_unused]] lua_State *lua, void *held ) -> void {
        Graphics::Release( *static_cast<const core::u64 *>( held ) );
    }

    auto RegisterLuaType( lua_State *lua, const LuaType &type ) -> void {
        lua_newtable( lua );
        AddLuaFunctions( lua, type.mFunctions );

        if ( type.mConstructor ) {
            lua_newtable( lua );
            SetFunction( lua, "__call", type.mConstructor );
            lua_setmetatable( lua, -2 );
        }

        lua_newtable( lua );
        SetTypeFunction( lua, "__index", type.mIndex );
        SetTypeFunction( lua, "__namecall", type.mNamecall );
        SetFunction( lua, "__newindex", type.mNewIndex );
        Push( lua, type.mName );
        lua_setfield( lua, -2, "__type" );

        if ( type.mIsObject ) {
            SetFunction( lua, "__eq", &EqualObjects );
            Push( lua, type.mName );
            lua_pushcclosure( lua, &DescribeObject, "__tostring", 1 );
            lua_setfield( lua, -2, "__tostring" );
        }

        // Constants are values of the type, so its metatable has to be in place first. Vectors
        // share one metatable.
        if ( type.mTag == kLuaVectorTag ) {
            lua_pushvector( lua, 0.0f, 0.0f, 0.0f );
            lua_pushvalue( lua, -2 );
            lua_setmetatable( lua, -2 );
            lua_pop( lua, 1 );
        }
        else {
            lua_pushvalue( lua, -1 );
            lua_setuserdatametatable( lua, type.mTag );

            if ( type.mRelease ) {
                lua_setuserdatadtor( lua, type.mTag, type.mRelease );
            }
        }

        if ( type.mExtend ) {
            type.mExtend( lua );
        }

        lua_setreadonly( lua, -1, true );
        lua_pop( lua, 1 );
        lua_setglobal( lua, type.mName );
    }

    auto RegisterLuaStatic( lua_State *lua, const LuaStatic &type ) -> void {
        lua_newtable( lua );
        AddLuaFunctions( lua, type.mFunctions );

        if ( type.mIndex ) {
            lua_newtable( lua );
            SetFunction( lua, "__index", type.mIndex );
            SetFunction( lua, "__newindex", type.mNewIndex );
            lua_setmetatable( lua, -2 );
        }

        lua_setglobal( lua, type.mName );
    }

    auto RegisterLuaEnum( lua_State *lua, const LuaEnum &type ) -> void {
        lua_newtable( lua );
        core::u32 number{};

        for ( const auto *value: type.mValues ) {
            Push( lua, number++ );
            lua_setfield( lua, -2, value );
        }

        lua_setglobal( lua, type.mName );
    }

    auto RaiseUnknownMember( lua_State *lua, const char *type, bool writing ) -> void {
        const auto *name{ lua_tostring( lua, 2 ) };
        luaL_error( lua, writing ? "%s has no member '%s' to set" : "%s has no method '%s'", type, name ? name : "?" );
    }

}// namespace mikoto::scripting::api
