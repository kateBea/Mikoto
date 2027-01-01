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

#ifndef MIKOTO_SCRIPTING_GAME_TABLES_HH
#define MIKOTO_SCRIPTING_GAME_TABLES_HH

#include <string>
#include <string_view>

#include <nlohmann/json_fwd.hpp>

#include <Core/Core.hh>

#include <Filesystem/Path.hh>

namespace mikoto::scripting {

    /**
     * Tables of a game, such as its weapons, from .csv files that spreadsheet programs write. The first row names the
     * columns, each other one is an entry.
     *
     * Commas, semicolons or tabs may stand between the cells, whatever the first row has most of. With semicolons a
     * number may have a decimal comma, as such programs write it in many countries. Empty rows and those that start with
     * # are left out.
     */
    class GameTables final {
    public:
        /**
         * @return A list of objects, each with the cells of a row by their columns' names: numbers, true and false, or
         * texts. Empty cells are left out.
         * @throws std::runtime_error With the line of what is wrong.
         */
        MKT_NODISCARD static auto Parse( std::string_view text ) -> nlohmann::json;

        /** The same for a file of the project. */
        MKT_NODISCARD static auto Read( const filesystem::Path &path ) -> nlohmann::json;
    };
}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_GAME_TABLES_HH
