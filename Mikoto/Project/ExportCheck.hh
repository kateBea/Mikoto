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

#ifndef MIKOTO_PROJECT_EXPORT_CHECK_HH
#define MIKOTO_PROJECT_EXPORT_CHECK_HH

#include <EASTL/functional.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Project/ExportSettings.hh>

namespace mikoto::project {

    class Project;

    /** What is wrong with a project that is about to be exported. */
    enum class ExportIssueKind : core::u8 {
        // These stop the export.
        eNoFirstScene,
        eUnreadableFile,
        eOutsideFile, /**< a file that isn't in the project */
        eNeededFile,  /**< a model or a material that is missing: its scene doesn't load without it */
        eUnbuiltScripts,

        // The game starts, but something will be missing.
        eBrokenScript,
        eMissingFile,
        eNativeScripts, /**< C++ scripts run only on the system they were compiled for */
        eManagedScripts, /**< C# scripts don't run on phones */
        eUnusedScene,
    };

    struct ExportIssue {
        ExportIssueKind mKind{};
        filesystem::Path mFile{}; /**< what it is about */
        filesystem::Path mUser{}; /**< the scene or asset that names the file */
        eastl::string mDetail{};  /**< what the compiler or the reader says */

        /** Whether nothing can be exported with it. */
        MKT_NODISCARD auto IsError() const -> bool;
    };

    /** What goes into a game. */
    struct ExportReport {
        eastl::vector<ExportIssue> mIssues{}; /**< the worst first */
        eastl::vector<filesystem::Path> mScenes{}; /**< all of the project, those that are left out as well */

        core::u32 mSceneCount{};
        core::u32 mScriptCount{};
        core::u32 mTextureCount{};
        core::u32 mSoundCount{};

        MKT_NODISCARD auto HasErrors() const -> bool;
    };

    /** What the check needs of a project: a copy, so that it can run on a worker while the project is open. */
    struct ExportCheckInput {
        filesystem::Path mProject{}; /**< its file */
        filesystem::Path mAssets{};
        filesystem::Path mCache{};
        filesystem::Path mFirstScene{};
        filesystem::Path mUnbuiltScripts{}; /**< the C# project, if its scripts were never built */
        filesystem::Path mFolder{};         /**< where the games go, which may be in the project */
        ExportSettings mSettings{};

        MKT_NODISCARD static auto Make( const Project &project ) -> ExportCheckInput;
    };

    /** The scene that a game starts with. */
    MKT_NODISCARD auto GetFirstScene( const Project &project ) -> filesystem::Path;

    /** What the game is called. */
    MKT_NODISCARD auto GetExportName( const Project &project ) -> eastl::string;

    /** Where its folders go: the one that was chosen, or `Builds/<name>` beside the project's. */
    MKT_NODISCARD auto GetExportFolder( const Project &project ) -> filesystem::Path;

    /** The name of its folder and its archive for a system, such as "Onikiri-0.1.0-windows". */
    MKT_NODISCARD auto GetExportFileName( const Project &project, ExportSystem system ) -> eastl::string;

    /** Whether a folder in a project is no part of its game: caches, builds, and what Git and code editors keep. */
    MKT_NODISCARD auto IsLeftBehind( const std::filesystem::path &folder, const std::filesystem::path &cache ) -> bool;

    /**
     * Reads the scenes, prefabs, materials and scripts of a project, and looks for everything they name.
     * @param isStopped Asked between two files; what was found until then comes back.
     */
    MKT_NODISCARD auto CheckExport( const ExportCheckInput &input, const eastl::function<bool()> &isStopped = {} ) -> ExportReport;
}// namespace mikoto::project

#endif// MIKOTO_PROJECT_EXPORT_CHECK_HH
