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

#ifndef MIKOTO_SCENE_COMPONENTS_SCRIPTING_COMPONENTS_HH
#define MIKOTO_SCENE_COMPONENTS_SCRIPTING_COMPONENTS_HH

#include <array>
#include <string>

#include <EASTL/array.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/compatibility.hpp>
#include <glm/gtx/quaternion.hpp>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Scripting/Script.hh>

namespace mikoto::scene {

    // TODO: Support for multiple scripts
    class ScriptComponent {
    public:
        // The script can be constructed from a script on disk
        // if left empty we will use a blank script with minimal setup
        explicit ScriptComponent( const filesystem::Path &filePath = {},
            scripting::ScriptLanguage language = scripting::ScriptLanguage::eLua,
            eastl::string_view className = {} );

        ScriptComponent( const ScriptComponent &other ) = default;
        ScriptComponent( ScriptComponent &&other ) = default;

        auto operator=( const ScriptComponent &other ) -> ScriptComponent & = default;
        auto operator=( ScriptComponent &&other ) -> ScriptComponent & = default;

        /** @brief Adopts a loaded script without executing its initializer again. */
        auto SetScript( scripting::ScriptHandle handle ) -> void;
        auto SetLanguage( scripting::ScriptLanguage language ) -> void;
        auto SetManagedScript( const filesystem::Path &assembly, eastl::string_view className ) -> void;

        /** @brief Sets per-entity serialized property overrides, keyed by member name.
         * @param properties JSON object copied into the component and persisted in the scene.
         */
        auto SetProperties( eastl::string_view properties ) -> void;
        MKT_NODISCARD auto GetLanguage() const -> scripting::ScriptLanguage;
        // Not GetClassName: <windows.h> renames that to GetClassNameA in some translation units only.
        MKT_NODISCARD auto GetScriptClassName() const -> const eastl::string &;

        MKT_NODISCARD auto GetHandle() -> scripting::ScriptHandle;
        MKT_NODISCARD auto GetFilePath() const -> const filesystem::Path &;
        MKT_NODISCARD auto GetProperties() const -> const eastl::string &;

        ~ScriptComponent() = default;

    private:
        filesystem::Path mFilePath{};
        scripting::ScriptHandle mScript{};
        scripting::ScriptLanguage mLanguage{ scripting::ScriptLanguage::eLua };
        eastl::string mClassName{};
        eastl::string mProperties{ "{}" };
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_SCRIPTING_COMPONENTS_HH
