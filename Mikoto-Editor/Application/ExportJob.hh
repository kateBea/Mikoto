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

#ifndef MIKOTO_EDITOR_APPLICATION_EXPORT_JOB_HH
#define MIKOTO_EDITOR_APPLICATION_EXPORT_JOB_HH

#include <mutex>

#include <EASTL/array.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Project/ExportCheck.hh>
#include <Project/ExportPlayer.hh>
#include <Project/ExportProgress.hh>

namespace mikoto::editor {

    class BackgroundTasks;

    /** What a worker found out about a project that is to be exported. */
    struct ExportFindings {
        project::ExportReport mReport{};
        eastl::array<project::ExportPlayer, project::kExportSystemCount> mPlayers{};
        eastl::array<bool, project::kExportSystemCount> mIsOtherVersion{}; /**< its player belongs to another one than this editor */
    };

    /** The player that came with this editor. It makes the games, and is the one for this system. */
    MKT_NODISCARD auto FindOwnPlayer() -> project::ExportPlayer;

    /** Reads the project's files and looks at the players. It takes a while, so it belongs on a worker. */
    MKT_NODISCARD auto FindExportIssues( const project::ExportCheckInput &input, const eastl::array<filesystem::Path, project::kExportSystemCount> &playerFolders ) -> ExportFindings;

    /** What StartExport needs to know; the project's file says the rest. */
    struct ExportOrder {
        filesystem::Path mProject{};
        eastl::string mTitle{}; /**< what the status bar says */
        project::ExportPlayer mPlayer{};
        eastl::vector<project::ExportSystem> mSystems{};
        eastl::array<filesystem::Path, project::kExportSystemCount> mPlayerFolders{};
        eastl::string mKeyPassword{}; /**< of the key that a game for Android is signed with */
    };

    /** How far an export is. */
    struct ExportJobState {
        eastl::array<project::ExportProgress, project::kExportStepCount> mSteps{};
        eastl::optional<project::ExportStep> mStep{}; /**< what is done now; nothing before the first one */
        eastl::vector<eastl::string> mMessages{};     /**< what else the player said */

        bool mIsFinished{};
        bool mIsStopped{};
        eastl::string mError{}; /**< why there is no game */
        core::f64 mSeconds{};
    };

    /** One run of the player that makes games. Its worker writes, the Export window reads. */
    class ExportJob final {
    public:
        auto HearLine( std::string_view line ) -> void;
        auto Finish( eastl::string error, bool isStopped, core::f64 seconds ) -> void;

        MKT_NODISCARD auto GetState() const -> ExportJobState;

    private:
        mutable std::mutex mMutex{};
        ExportJobState mState{};
    };

    /** Under this key the export runs in the background. */
    inline constexpr core::cstr kExportTask{ "export" };

    /** Runs the player in the background, which makes the games. Nothing comes back while another export runs. */
    MKT_NODISCARD auto StartExport( BackgroundTasks &tasks, const ExportOrder &order ) -> eastl::shared_ptr<ExportJob>;
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_EXPORT_JOB_HH
