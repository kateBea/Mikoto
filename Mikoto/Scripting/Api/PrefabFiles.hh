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


#ifndef MIKOTO_SCRIPTING_API_PREFAB_FILES_HH
#define MIKOTO_SCRIPTING_API_PREFAB_FILES_HH

#include <EASTL/string_view.h>

#include <Core/Core.hh>

namespace mikoto::asset {
    class Prefab;
}

namespace mikoto::scripting::api {

    /** The prefab file at @p path, relative to the project. Read once, and again after it changed. Throws a ScriptError when it
     * can't be read. */
    MKT_NODISCARD auto LoadPrefab( eastl::string_view path ) -> const asset::Prefab &;

}// namespace mikoto::scripting::api

#endif// MIKOTO_SCRIPTING_API_PREFAB_FILES_HH
