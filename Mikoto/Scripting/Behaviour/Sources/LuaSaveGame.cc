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

#include <cmath>
#include <string>

#include <nlohmann/json.hpp>

#include <lua.h>
#include <lualib.h>

#include <EASTL/array.h>
#include <EASTL/optional.h>

#include <Logging/Logger.hh>

#include <Scripting/Api/LuaScriptApi.hh>
#include <Scripting/Behaviour/LuaSaveGame.hh>
#include <Scripting/Game/GameSaves.hh>

#include "LuaScriptApi.g.hh"

namespace mikoto::scripting {

    // JSON has no word for these: each is an object with one of the keys and a list of numbers.
    static constexpr const char *kVector2Key{ "$vector2" };
    static constexpr const char *kVector3Key{ "$vector3" };
    static constexpr const char *kVector4Key{ "$vector4" };
    static constexpr const char *kQuaternionKey{ "$quaternion" };
    static constexpr const char *kColorKey{ "$color" };

    // Tables inside tables, at most: one that holds itself has no end.
    static constexpr int kMostTableDepth{ 64 };

    // Whole numbers up to here are exact in Lua's numbers.
    static constexpr core::f64 kLargestWhole{ 9007199254740992.0 };

    static constexpr int kIndent{ 2 };

    // What an error shows of a place inside a value, in characters.
    static constexpr core::usize kLongestPath{ 60 };

    template<typename Value, typename... Members>
    static auto NumbersJson( const char *key, const Value &value, Members... members ) -> nlohmann::json {
        auto object = nlohmann::json::object();
        object[key] = nlohmann::json::array( { ( value.*members )... } );
        return object;
    }

    [[noreturn]] static auto RaiseUnsaveable( lua_State *lua, const std::string &what, const std::string &path ) -> void {
        const auto place{ path.size() > kLongestPath ? path.substr( 0, kLongestPath ) + "..." : path };
        luaL_error( lua, "SaveGame can't keep %s%s%s", what.c_str(), place.empty() ? "" : " at ", place.c_str() );
    }

    static auto ToJson( lua_State *lua, int index, const std::string &path, int depth ) -> nlohmann::json;

    static auto TableJson( lua_State *lua, const int index, const std::string &path, const int depth ) -> nlohmann::json {
        if ( depth >= kMostTableDepth ) {
            RaiseUnsaveable( lua, "a table that holds itself", path );
        }

        luaL_checkstack( lua, LUA_MINSTACK, "saved tables" );

        // A list where there are as many entries as its length says, a table with names otherwise.
        const auto length{ lua_objlen( lua, index ) };
        auto list = nlohmann::json::array();
        auto object = nlohmann::json::object();

        for ( int element{ 1 }; element <= length; ++element ) {
            lua_rawgeti( lua, index, element );
            list.push_back( ToJson( lua, lua_gettop( lua ), path + "[" + std::to_string( element ) + "]", depth + 1 ) );
            lua_pop( lua, 1 );
        }

        int others{ -length };
        lua_pushnil( lua );

        while ( lua_next( lua, index ) ) {
            ++others;

            if ( lua_type( lua, -2 ) == LUA_TSTRING ) {
                const std::string name{ lua_tostring( lua, -2 ) };
                object[name] = ToJson( lua, lua_gettop( lua ), path.empty() ? name : path + "." + name, depth + 1 );
            }
            else if ( lua_type( lua, -2 ) != LUA_TNUMBER ) {
                RaiseUnsaveable( lua, "a table whose keys are neither names nor numbers", path );
            }

            lua_pop( lua, 1 );
        }

        if ( others != static_cast<int>( object.size() ) || ( length > 0 && others > 0 ) ) {
            RaiseUnsaveable( lua, "a table with gaps, or with both numbers and names as keys,", path );
        }

        return length > 0 ? list : object;
    }

    static auto ToJson( lua_State *lua, const int index, const std::string &path, const int depth ) -> nlohmann::json {
        switch ( lua_type( lua, index ) ) {
            case LUA_TNIL: return nullptr;
            case LUA_TBOOLEAN: return lua_toboolean( lua, index ) != 0;
            case LUA_TNUMBER: {
                const auto number{ lua_tonumber( lua, index ) };

                if ( !std::isfinite( number ) ) {
                    RaiseUnsaveable( lua, "a number that is infinite or not a number", path );
                }

                const bool isWhole{ std::abs( number ) <= kLargestWhole && std::trunc( number ) == number };
                return isWhole ? nlohmann::json( static_cast<core::i64>( number ) ) : nlohmann::json( number );
            }
            case LUA_TSTRING: {
                size_t length{};
                const auto *text{ lua_tolstring( lua, index, &length ) };
                return std::string{ text, length };
            }
            case LUA_TVECTOR: {
                const auto *vector{ lua_tovector( lua, index ) };
                auto object = nlohmann::json::object();
                object[kVector3Key] = nlohmann::json::array( { vector[0], vector[1], vector[2] } );
                return object;
            }
            case LUA_TTABLE: return TableJson( lua, index, path, depth );
            default: break;
        }

        if ( const auto *vector{ api::To<abi::Vector2>( lua, index ) } ) {
            return NumbersJson( kVector2Key, *vector, &abi::Vector2::mX, &abi::Vector2::mY );
        }

        if ( const auto *vector{ api::To<abi::Vector4>( lua, index ) } ) {
            return NumbersJson( kVector4Key, *vector, &abi::Vector4::mX, &abi::Vector4::mY, &abi::Vector4::mZ, &abi::Vector4::mW );
        }

        if ( const auto *quaternion{ api::To<abi::Quaternion>( lua, index ) } ) {
            return NumbersJson( kQuaternionKey, *quaternion, &abi::Quaternion::mX, &abi::Quaternion::mY, &abi::Quaternion::mZ, &abi::Quaternion::mW );
        }

        if ( const auto *color{ api::To<abi::Color>( lua, index ) } ) {
            return NumbersJson( kColorKey, *color, &abi::Color::mR, &abi::Color::mG, &abi::Color::mB, &abi::Color::mA );
        }

        // Actors and components are other ones the next time the game runs.
        RaiseUnsaveable( lua, std::string{ "a value of the type " } + luaL_typename( lua, index ), path );
    }

    /** The numbers under the only key of an object, or nothing when it is none of these values. */
    template<core::usize Count>
    static auto ReadNumbers( const nlohmann::json &value, const char *key ) -> eastl::optional<eastl::array<core::f32, Count>> {
        const auto found{ value.find( key ) };

        if ( value.size() != 1 || found == value.end() || !found->is_array() || found->size() != Count ) {
            return eastl::nullopt;
        }

        eastl::array<core::f32, Count> numbers{};

        for ( core::usize index{}; index < Count; ++index ) {
            if ( !( *found )[index].is_number() ) {
                return eastl::nullopt;
            }

            numbers[index] = ( *found )[index].get<core::f32>();
        }

        return numbers;
    }

    auto PushLuaValue( lua_State *lua, const nlohmann::json &value ) -> void {
        luaL_checkstack( lua, LUA_MINSTACK, "saved values" );

        if ( value.is_boolean() ) {
            api::Push( lua, value.get<bool>() );
        }
        else if ( value.is_number() ) {
            api::Push( lua, value.get<core::f64>() );
        }
        else if ( value.is_string() ) {
            api::Push( lua, value.get<std::string>() );
        }
        else if ( value.is_array() ) {
            lua_createtable( lua, static_cast<int>( value.size() ), 0 );
            int position{};

            for ( const auto &element: value ) {
                PushLuaValue( lua, element );
                lua_rawseti( lua, -2, ++position );
            }
        }
        else if ( !value.is_object() ) {
            lua_pushnil( lua );
        }
        else if ( const auto vector2{ ReadNumbers<2>( value, kVector2Key ) } ) {
            api::Push( lua, abi::Vector2{ .mX = ( *vector2 )[0], .mY = ( *vector2 )[1] } );
        }
        else if ( const auto vector3{ ReadNumbers<3>( value, kVector3Key ) } ) {
            lua_pushvector( lua, ( *vector3 )[0], ( *vector3 )[1], ( *vector3 )[2] );
        }
        else if ( const auto vector4{ ReadNumbers<4>( value, kVector4Key ) } ) {
            api::Push( lua, abi::Vector4{ .mX = ( *vector4 )[0], .mY = ( *vector4 )[1], .mZ = ( *vector4 )[2], .mW = ( *vector4 )[3] } );
        }
        else if ( const auto quaternion{ ReadNumbers<4>( value, kQuaternionKey ) } ) {
            api::Push( lua, abi::Quaternion{ .mX = ( *quaternion )[0], .mY = ( *quaternion )[1], .mZ = ( *quaternion )[2], .mW = ( *quaternion )[3] } );
        }
        else if ( const auto color{ ReadNumbers<4>( value, kColorKey ) } ) {
            api::Push( lua, abi::Color{ .mR = ( *color )[0], .mG = ( *color )[1], .mB = ( *color )[2], .mA = ( *color )[3] } );
        }
        else {
            lua_createtable( lua, 0, static_cast<int>( value.size() ) );

            for ( const auto &[name, member]: value.items() ) {
                PushLuaValue( lua, member );
                lua_rawsetfield( lua, -2, name.c_str() );
            }
        }
    }

    static auto CheckSlot( lua_State *lua ) -> eastl::string_view {
        size_t length{};
        const auto *text{ luaL_checklstring( lua, 1, &length ) };
        const eastl::string_view slot{ text, length };

        if ( !GameSaves::IsValidSlot( slot ) ) {
            luaL_argerror( lua, 1, "a slot's name has up to 64 letters, digits, spaces and _ - . characters, with a letter or digit at both ends" );
        }

        return slot;
    }

    static auto WriteSave( lua_State *lua ) -> int {
        const auto slot{ CheckSlot( lua ) };
        luaL_checkany( lua, 2 );
        const auto text{ ToJson( lua, 2, {}, 0 ).dump( kIndent, ' ', false, nlohmann::json::error_handler_t::replace ) };
        return api::Push( lua, GameSaves::Write( slot, { text.data(), text.size() } ) );
    }

    static auto ReadSave( lua_State *lua ) -> int {
        const auto slot{ CheckSlot( lua ) };
        const auto text{ GameSaves::Read( slot ) };
        const auto value = text ? nlohmann::json::parse( text->begin(), text->end(), nullptr, false ) : nlohmann::json( nullptr );

        if ( value.is_discarded() ) {
            MKT_CORE_LOGGER_ERROR( "The saved game '{}' is damaged and was not read.", eastl::string{ slot }.c_str() );
        }

        PushLuaValue( lua, value );
        return 1;
    }

    static auto ListSaves( lua_State *lua ) -> int {
        lua_newtable( lua );
        int position{};

        for ( const auto &slot: GameSaves::GetSlots() ) {
            lua_pushlstring( lua, slot.data(), slot.size() );
            lua_rawseti( lua, -2, ++position );
        }

        return 1;
    }

    auto ExtendLuaSaveGame( lua_State *lua ) -> void {
        static constexpr api::LuaFunction kFunctions[]{
            { "Write", &WriteSave },
            { "Read", &ReadSave },
            { "List", &ListSaves },
        };

        lua_getglobal( lua, "SaveGame" );

        for ( const auto &function: kFunctions ) {
            lua_pushcfunction( lua, function.mFunction, function.mName );
            lua_setfield( lua, -2, function.mName );
        }

        lua_pop( lua, 1 );
    }

}// namespace mikoto::scripting
