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

#include <nlohmann/json.hpp>

#include <Core/String.hh>

#include <Scripting/Api/ScriptContext.hh>
#include <Scripting/Game/GameTables.hh>
#include <Scripting/Behaviour/ProjectScripts.hh>

#include "ScriptApiImplementation.g.hh"

namespace mikoto::scripting::api {

    auto DataTable::ReadText( const eastl::string_view path ) -> eastl::string {
        try {
            const auto text{ GameTables::Read( ProjectScripts::Resolve( path ) ).dump( -1, ' ', false, nlohmann::json::error_handler_t::replace ) };
            return { text.data(), text.size() };
        } catch ( const std::exception &error ) {
            ThrowScriptError( string::Format( "the table {}: {}", eastl::string{ path }, error.what() ).c_str() );
        }
    }
}// namespace mikoto::scripting::api
