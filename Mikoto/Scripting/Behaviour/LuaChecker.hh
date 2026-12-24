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

#ifndef MIKOTO_SCRIPTING_LUA_CHECKER_HH
#define MIKOTO_SCRIPTING_LUA_CHECKER_HH

#include <filesystem>

#include <Core/Core.hh>

#include <Scripting/Behaviour/ScriptBuilder.hh>

namespace mikoto::scripting {

    /**
     * Checks every Lua script below @p scripts without running it: syntax and types, against the
     * scripting API's definitions ( mikoto.d.luau ), and which files run as native code. Fails on
     * syntax errors only; type errors are warnings, as untyped scripts are fine.
     *
     * A file is checked loosely unless it starts with "--!strict"; "--!nocheck" skips it.
     */
    MKT_NODISCARD auto CheckLuaScripts( const std::filesystem::path &scripts ) -> ScriptBuildResult;

}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_LUA_CHECKER_HH
