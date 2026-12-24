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

#ifndef MIKOTO_SCRIPTING_API_LUA_STATE_HH
#define MIKOTO_SCRIPTING_API_LUA_STATE_HH

#include <concepts>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>

#include <lua.h>
#include <lualib.h>

#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/utility.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Exception.hh>

#include "MikotoScriptAbi.g.hh"

// What the Lua bindings and the behaviour runtime share: values on the Lua stack, references to
// them, and engine exceptions as Lua errors. The language is Luau. https://luau.org/api
namespace mikoto::scripting::api {

    /** The userdata tag and the script name of a type held as userdata ( LuaScriptApi.g.hh ). */
    template<typename Value>
    struct LuaTypeTraits;

    template<typename Value>
    concept LuaUserdata = requires {
        { LuaTypeTraits<Value>::kTag } -> std::convertible_to<int>;
        { LuaTypeTraits<Value>::kName } -> std::convertible_to<const char *>;
    };

    static_assert( LUA_VECTOR_SIZE == 3, "Vector3 is Luau's vector" );

    // ---- Values to the stack. Each returns 1, the number of values pushed.

    inline auto Push( lua_State *lua, std::same_as<bool> auto value ) -> int {
        lua_pushboolean( lua, value );
        return 1;
    }

    template<typename Number>
        requires( std::is_arithmetic_v<Number> && !std::same_as<Number, bool> )
    auto Push( lua_State *lua, Number value ) -> int {
        lua_pushnumber( lua, static_cast<double>( value ) );
        return 1;
    }

    template<typename Enum>
        requires std::is_enum_v<Enum>
    auto Push( lua_State *lua, Enum value ) -> int {
        return Push( lua, static_cast<core::u32>( value ) );
    }

    inline auto Push( lua_State *lua, const char *value ) -> int {
        lua_pushstring( lua, value ? value : "" );
        return 1;
    }

    inline auto Push( lua_State *lua, const eastl::string &value ) -> int {
        lua_pushlstring( lua, value.data(), value.size() );
        return 1;
    }

    inline auto Push( lua_State *lua, eastl::string_view value ) -> int {
        lua_pushlstring( lua, value.data(), value.size() );
        return 1;
    }

    inline auto Push( lua_State *lua, const std::string &value ) -> int {
        lua_pushlstring( lua, value.data(), value.size() );
        return 1;
    }

    /** Vector3 is the language's own vector: it lives in the value itself, without garbage. */
    inline auto Push( lua_State *lua, const abi::Vector3 &value ) -> int {
        lua_pushvector( lua, value.mX, value.mY, value.mZ );
        return 1;
    }

    template<LuaUserdata Value>
    auto Push( lua_State *lua, const Value &value ) -> int {
        static_assert( std::is_trivially_destructible_v<Value>, "the collector runs no destructor" );
        new ( lua_newuserdatataggedwithmetatable( lua, sizeof( Value ), LuaTypeTraits<Value>::kTag ) ) Value{ value };
        return 1;
    }

    template<typename Value>
    auto Push( lua_State *lua, const std::optional<Value> &value ) -> int {
        if ( value ) {
            return Push( lua, *value );
        }

        lua_pushnil( lua );
        return 1;
    }

    // ---- Values from the stack.

    /** The userdata at @p index as @p Value, or nullptr for anything else. */
    template<LuaUserdata Value>
    MKT_NODISCARD auto To( lua_State *lua, int index ) -> Value * {
        return static_cast<Value *>( lua_touserdatatagged( lua, index, LuaTypeTraits<Value>::kTag ) );
    }

    /** The argument at @p index; raises Lua's type error when it is something else. */
    template<typename Value>
    MKT_NODISCARD auto Check( lua_State *lua, int index ) -> Value {
        if constexpr ( std::same_as<Value, bool> ) {
            return luaL_checkboolean( lua, index ) != 0;
        }
        else if constexpr ( std::same_as<Value, eastl::string_view> ) {
            size_t length{};
            const auto *text{ luaL_checklstring( lua, index, &length ) };
            return { text, length };
        }
        else if constexpr ( std::same_as<Value, abi::Vector3> ) {
            const auto *vector{ luaL_checkvector( lua, index ) };
            return { .mX = vector[0], .mY = vector[1], .mZ = vector[2] };
        }
        else if constexpr ( std::is_arithmetic_v<Value> ) {
            return static_cast<Value>( luaL_checknumber( lua, index ) );
        }
        else {
            if ( const auto *value{ To<Value>( lua, index ) } ) {
                return *value;
            }

            luaL_typeerror( lua, index, LuaTypeTraits<Value>::kName );
        }
    }

    /** An enum argument: enums are numbers in Lua. */
    template<typename Enum>
    MKT_NODISCARD auto CheckEnum( lua_State *lua, int index, core::u32 count ) -> Enum {
        const auto value{ luaL_checknumber( lua, index ) };

        if ( value < 0 || value >= count ) {
            luaL_argerror( lua, index, "not a value of this enum" );
        }

        return static_cast<Enum>( static_cast<core::u32>( value ) );
    }

    /** Runs @p body, whose engine calls throw: an exception becomes an error with the script's line. */
    template<typename Body>
    auto Protect( lua_State *lua, Body &&body ) -> int {
        // Luau's own exception passes through: it derives from std::exception directly.
        try {
            return body();
        } catch ( const core::Exception &error ) {
            luaL_error( lua, "%s", error.what() );
        } catch ( const core::RuntimeException &error ) {
            luaL_error( lua, "%s", error.what() );
        } catch ( const std::runtime_error &error ) {
            luaL_error( lua, "%s", error.what() );
        } catch ( const std::logic_error &error ) {
            luaL_error( lua, "%s", error.what() );
        }
    }

    /** Which member an __index or __newindex call names: a LuaAtom ( LuaScriptApi.g.hh ). */
    MKT_NODISCARD inline auto GetMemberAtom( lua_State *lua ) -> int {
        int atom{ -1 };
        ( void )lua_tostringatom( lua, 2, &atom );
        return atom;
    }

    /** Restores the stack height it was made at. */
    class LuaStackScope final {
    public:
        explicit LuaStackScope( lua_State *lua ) : mLua{ lua }, mTop{ lua_gettop( lua ) } {
        }

        DISABLE_COPY_AND_MOVE_FOR( LuaStackScope );

        ~LuaStackScope() {
            lua_settop( mLua, mTop );
        }

    private:
        lua_State *mLua{};
        int mTop{};
    };

    /** Keeps a Lua value alive. Must go before the state closes. */
    class LuaReference final {
    public:
        LuaReference() = default;

        /** Takes the value on top of the stack. */
        explicit LuaReference( lua_State *lua ) : mLua{ lua_mainthread( lua ) }, mReference{ lua_ref( lua, -1 ) } {
            lua_pop( lua, 1 );
        }

        LuaReference( const LuaReference & ) = delete;

        LuaReference( LuaReference &&other ) noexcept
            : mLua{ eastl::exchange( other.mLua, nullptr ) }, mReference{ eastl::exchange( other.mReference, LUA_REFNIL ) } {
        }

        auto operator=( const LuaReference & ) -> LuaReference & = delete;

        auto operator=( LuaReference &&other ) noexcept -> LuaReference & {
            eastl::swap( mLua, other.mLua );
            eastl::swap( mReference, other.mReference );
            return *this;
        }

        /** Pushes the value; nil when empty. */
        auto Push( lua_State *lua ) const -> void {
            if ( mReference <= LUA_REFNIL ) {
                lua_pushnil( lua );
                return;
            }

            lua_getref( lua, mReference );
        }

        MKT_NODISCARD explicit operator bool() const {
            return mReference > LUA_REFNIL;
        }

        ~LuaReference() {
            if ( mReference > LUA_REFNIL ) {
                lua_unref( mLua, mReference );
            }
        }

    private:
        lua_State *mLua{};
        int mReference{ LUA_REFNIL };
    };

}// namespace mikoto::scripting::api

#endif// MIKOTO_SCRIPTING_API_LUA_STATE_HH
