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

#include <cstdlib>
#include <fstream>
#include <string>
#include <string_view>

#include <Core/Types.hh>

#include <Application/Configuration.hh>
#include <Application/ProjectApiDialog.hh>
#include <Application/StartupPreferences.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    static constexpr std::string_view kRendering{ "rendering" };
    static constexpr std::string_view kGraphicsApi{ "graphics_api" };
    static constexpr std::string_view kProjectApi{ "project_api" };

    auto GetUserDirectory() -> std::filesystem::path {
#if defined( _WIN32 )
        if ( const char *path{ std::getenv( "APPDATA" ) } ) {
            return std::filesystem::path{ path } / "Mikoto";
        }
#else
        if ( const char *path{ std::getenv( "XDG_CONFIG_HOME" ) } ) {
            return std::filesystem::path{ path } / "Mikoto";
        }

        if ( const char *path{ std::getenv( "HOME" ) } ) {
            return std::filesystem::path{ path } / ".config" / "Mikoto";
        }
#endif
        return std::filesystem::temp_directory_path() / "Mikoto";
    }

    auto GetPreferencesPath() -> std::filesystem::path {
        return GetUserDirectory() / "preferences.toml";
    }

    MKT_NODISCARD static auto ReadPreferences() -> toml::table {
        std::ifstream file{ GetPreferencesPath() };

        if ( !file ) {
            return {};
        }

        auto result{ toml::parse( file ) };
        return result.failed() ? toml::table{} : std::move( result ).table();
    }

    auto ReadGraphicsApiPreference() -> eastl::string {
        const auto preferences{ ReadPreferences() };
        return preferences[kRendering][kGraphicsApi].value_or( std::string{} ).c_str();
    }

    static auto ForgetRenderingPreference( const std::string_view name ) -> void {
        auto preferences{ ReadPreferences() };

        if ( auto *rendering{ preferences[kRendering].as_table() }; rendering && rendering->erase( name ) > 0 ) {
            std::ofstream{ GetPreferencesPath() } << preferences;
        }
    }

    auto ForgetGraphicsApiPreference() -> void {
        ForgetRenderingPreference( kGraphicsApi );
    }

    auto ForgetProjectApiRestart() -> void {
        const auto preferences{ ReadPreferences() };

        if ( preferences[kRendering][kProjectApi].value_or( 0 ) == static_cast<i32>( ProjectApiAnswer::eRestart ) ) {
            ForgetRenderingPreference( kProjectApi );
        }
    }
}// namespace mikoto::editor
