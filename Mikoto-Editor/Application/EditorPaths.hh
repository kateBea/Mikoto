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

#ifndef MIKOTO_EDITOR_APPLICATION_EDITOR_PATHS_HH
#define MIKOTO_EDITOR_APPLICATION_EDITOR_PATHS_HH

#include <filesystem>

#include <Core/Configuration.hh>
#include <Core/Core.hh>

namespace mikoto::editor {

    /**
     * The folders of the editor's own files, from [paths] in app-config.toml. Relative ones start
     * at the editor's working folder. The engine's resources stay in "Resources" beside it.
     */
    struct EditorPaths {
        std::filesystem::path mDemos{ "Resources/Editor/Demos" };
        std::filesystem::path mPrefabs{ "Resources/Editor/Prefabs" };
        std::filesystem::path mTemplates{ "Resources/Editor/Templates" };
        std::filesystem::path mPreviews{ "Resources/Editor/Previews" };
        std::filesystem::path mTerrain{ "Resources/Editor/Terrain" };
        std::filesystem::path mShaders{ "Resources/Editor/Shaders" };
        std::filesystem::path mThemes{ "Resources/Editor/Themes" };
        std::filesystem::path mIcons{ "Resources/Editor/Icons" };
        std::filesystem::path mFonts{ "Resources/Editor/Fonts" };
    };

    /** Takes the folders the configuration sets, once at startup. A folder that isn't there is logged. */
    auto SetEditorPaths( const core::Configuration &configuration ) -> void;

    MKT_NODISCARD auto GetEditorPaths() -> const EditorPaths &;
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_EDITOR_PATHS_HH
