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

#ifndef MIKOTO_EDITOR_APPLICATION_RECENT_PROJECTS_HH
#define MIKOTO_EDITOR_APPLICATION_RECENT_PROJECTS_HH

#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Filesystem/Path.hh>

namespace mikoto::editor {

    struct RecentProject {
        /** The project file, absolute. */
        filesystem::Path mPath{};
        eastl::string mName{};

        /** When it was last opened or created, as SDL_Time ( nanoseconds since 1970, UTC ). */
        core::i64 mOpenedAt{};
        
        /** When it was last saved with Save Project; 0 when not since it was listed. */
        core::i64 mSavedAt{};
    };

    /**
     * @brief The projects the user opened last, newest first, shared by every editor instance.
     *
     * Kept in the editor's preference folder ( "Recent projects.yaml" ). Only the user's own
     * projects are listed: the bundled demos, the Sandbox and scene viewer projects are not.
     * Each project's preview is a capture of its scene in the editor's cache, named by the project
     * path's hash, so a project folder never gets editor files.
     */
    class RecentProjects final {
    public:
        static constexpr core::usize kMaxProjects{ 12 };

        /** Moves the project to the front as opened now, and saves the list. */
        auto MarkOpened( const filesystem::Path &projectFile, eastl::string_view name ) -> void;

        /** Moves the project to the front as saved now, and saves the list. */
        auto MarkSaved( const filesystem::Path &projectFile, eastl::string_view name ) -> void;

        /** Drops the project and its preview, and saves the list. */
        auto Remove( const filesystem::Path &projectFile ) -> void;

        MKT_NODISCARD auto GetProjects() const -> eastl::span<const RecentProject>;

        /** @return The list as saved, or an empty one when there is none or it is damaged. */
        MKT_NODISCARD static auto Load() -> RecentProjects;

        /** @return Whether the project belongs in the list: not a demo, not a scene viewer project. */
        MKT_NODISCARD static auto IsListable( const filesystem::Path &projectFile ) -> bool;

        /** @return Where the project's preview is kept: <editor cache>/ProjectPreviews/<hash>.png. */
        MKT_NODISCARD static auto GetPreviewPath( const filesystem::Path &projectFile ) -> filesystem::Path;

        /**
         * @return The picture to show for the project: its cached capture, else the
         * <project>.preview.png beside it ( "Save project preview" ), else an empty path.
         */
        MKT_NODISCARD static auto FindPreview( const filesystem::Path &projectFile ) -> filesystem::Path;

    private:
        // [Internal usage]
        auto Save() const -> void;

        // The entry for the project at the front, created if needed; null when it is not listable.
        auto Touch( const filesystem::Path &projectFile, eastl::string_view name ) -> RecentProject *;

        // Deletes the cached previews of projects no longer listed.
        auto PrunePreviews() const -> void;

    private:
        eastl::vector<RecentProject> mProjects{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_RECENT_PROJECTS_HH
