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

#include <system_error>

#include <EASTL/array.h>
#include <EASTL/string.h>

#include <Filesystem/CacheDirectories.hh>
#include <Filesystem/Path.hh>

#include <Logging/Logger.hh>

#include <Application/EditorPaths.hh>

namespace mikoto::editor {

    struct PathSetting {
        core::cstr mKey{};
        std::filesystem::path EditorPaths::*mFolder{};
    };

    static constexpr eastl::array<PathSetting, 9> kPathSettings{ {
        { "paths.demos", &EditorPaths::mDemos },
        { "paths.prefabs", &EditorPaths::mPrefabs },
        { "paths.templates", &EditorPaths::mTemplates },
        { "paths.previews", &EditorPaths::mPreviews },
        { "paths.terrain", &EditorPaths::mTerrain },
        { "paths.shaders", &EditorPaths::mShaders },
        { "paths.themes", &EditorPaths::mThemes },
        { "paths.icons", &EditorPaths::mIcons },
        { "paths.fonts", &EditorPaths::mFonts },
    } };

    static auto GetPaths() -> EditorPaths & {
        static EditorPaths paths{};
        return paths;
    }

    auto SetEditorPaths( const core::Configuration &configuration ) -> void {
        auto &paths{ GetPaths() };
        paths = {};

        for ( const auto &[key, member]: kPathSettings ) {
            auto &folder{ paths.*member };

            if ( const filesystem::Path configured{ configuration.Get<eastl::string>( key ) }; !configured.IsEmpty() ) {
                folder = configured.GetPathTyped<std::filesystem::path>().lexically_normal();
            }

            std::error_code error{};

            if ( !std::filesystem::is_directory( folder, error ) ) {
                MKT_CORE_LOGGER_WARN( "The folder '{}' doesn't exist. Set {} in app-config.toml.", filesystem::Path{ folder }.GetC_Str(), key );
            }
        }

        // The demos ship with the editor wherever they are, so their caches stay out of their folders.
        filesystem::CacheDirectories::SetBundledFolder( filesystem::Path{ paths.mDemos } );
    }

    auto GetEditorPaths() -> const EditorPaths & {
        return GetPaths();
    }
}// namespace mikoto::editor
