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

#ifndef MIKOTO_SCRIPTING_LUA_COMPLETION_HH
#define MIKOTO_SCRIPTING_LUA_COMPLETION_HH

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scripting {

    /**
     * What can be written at a place of a Luau script: the members of the value before a point or a
     * colon, the variables and functions known there, the types, and the messages of a behaviour.
     *
     * It knows the types of the scripting API, and what a behaviour's `self` holds: the members of
     * every behaviour, the script's Properties, and whatever the script puts there itself.
     */
    class LuaCompletion final {
    public:
        LuaCompletion();
        ~LuaCompletion();

        LuaCompletion( const LuaCompletion & ) = delete;
        auto operator=( const LuaCompletion & ) -> LuaCompletion & = delete;

        /**
         * @param path The script, whose text may be newer than its file.
         * @param line Counted from 0.
         * @param column In bytes from the line's start, from 0: where the cursor is.
         * @return The words that fit there, whatever the one being typed starts with, the likelier ones first.
         */
        MKT_NODISCARD auto Complete( const std::filesystem::path &path, const std::string &text, core::u32 line, core::u32 column ) -> std::vector<std::string>;

    private:
        // Luau's analysis, whose headers stay out of this one.
        struct Analysis;

        std::unique_ptr<Analysis> mAnalysis{};
    };

}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_LUA_COMPLETION_HH
