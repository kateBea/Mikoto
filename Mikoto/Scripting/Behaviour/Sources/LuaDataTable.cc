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

#include <exception>
#include <string>

#include <nlohmann/json.hpp>

#include <lua.h>
#include <lualib.h>

#include <EASTL/string_view.h>

#include <Scripting/Behaviour/LuaDataTable.hh>
#include <Scripting/Behaviour/LuaSaveGame.hh>
#include <Scripting/Game/GameTables.hh>
#include <Scripting/Behaviour/ProjectScripts.hh>

namespace mikoto::scripting {

    // Nothing with a destructor may be alive when Lua raises an error, so what went wrong comes back as a text.
    static auto PushTable( lua_State *lua, const eastl::string_view path, const char *column ) -> std::string {
        try {
            const auto entries = GameTables::Read( ProjectScripts::Resolve( path ) );

            if ( column == nullptr ) {
                PushLuaValue( lua, entries );
                return {};
            }

            lua_createtable( lua, 0, static_cast<int>( entries.size() ) );

            for ( const auto &entry: entries ) {
                const auto found{ entry.find( column ) };

                if ( found == entry.end() ) {
                    return std::string{ "a row has nothing in the column " } + column;
                }

                PushLuaValue( lua, *found );
                lua_pushvalue( lua, -1 );
                lua_rawget( lua, -3 );

                if ( !lua_isnil( lua, -1 ) ) {
                    return std::string{ "two rows have the same " } + column + ": " + found->dump();
                }

                lua_pop( lua, 1 );
                PushLuaValue( lua, entry );
                lua_rawset( lua, -3 );
            }
        } catch ( const std::exception &error ) {
            return error.what();
        }

        return {};
    }

    static auto ReadTable( lua_State *lua ) -> int {
        size_t length{};
        const auto *path{ luaL_checklstring( lua, 1, &length ) };
        const auto *column{ luaL_optstring( lua, 2, nullptr ) };
        bool isRead{};

        {
            const auto error{ PushTable( lua, { path, length }, column ) };
            isRead = error.empty();

            if ( !isRead ) {
                lua_pushlstring( lua, error.data(), error.size() );
            }
        }

        if ( !isRead ) {
            luaL_error( lua, "the table %s: %s", path, lua_tostring( lua, -1 ) );
        }

        return 1;
    }

    auto ExtendLuaDataTable( lua_State *lua ) -> void {
        lua_getglobal( lua, "DataTable" );
        lua_pushcfunction( lua, &ReadTable, "Read" );
        lua_setfield( lua, -2, "Read" );
        lua_pop( lua, 1 );
    }

}// namespace mikoto::scripting
