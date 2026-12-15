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

#ifndef MIKOTO_EDITOR_APPLICATION_START_SCREEN_HH
#define MIKOTO_EDITOR_APPLICATION_START_SCREEN_HH

#include <EASTL/hash_map.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <imgui.h>

#include <Application/RecentProjects.hh>
#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Filesystem/Path.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Texture.hh>

namespace mikoto::editor {

    enum class StartScreenAction {
        eNone,
        eNewProject,
        eOpenProject,
        /** Open the project GetChosenProject names. */
        eOpenRecentProject,
        eOpenSceneFile,
        eDemoProjects,
        eSandbox,
    };

    /**
     * @brief The windows the editor starts on: Recent projects on the left, Start on the right.
     *
     * The left side shows the chosen recent project ( its cached preview, name, folder and dates )
     * above the rest of the list; every row of the list has its own Open and Remove buttons; with no recent projects yet, the splash art and a welcome. The
     * right side has the buttons: New project, Open project, Open a scene file, Demo projects and,
     * before any workspace is open, Sandbox. With a workspace open it is reached from
     * File > Start screen and can be closed.
     */
    class StartScreen final {
    public:
        /** Shows it over the workspace and reads the list again ( previews may have changed ). */
        auto Open() -> void;
        auto Close() -> void;
        MKT_NODISCARD auto IsOpen() const -> bool;

        /**
         * @param hasWorkspace Without one the screen always shows and cannot be closed.
         * @return What the user chose this frame; the screen closes for every choice.
         */
        MKT_NODISCARD auto Draw( renderer::rhi::IGpuDevice *device, ImVec2 workspacePosition, ImVec2 workspaceSize,
            bool hasWorkspace ) -> StartScreenAction;

        /** @return The recent project to open, for eOpenRecentProject. */
        MKT_NODISCARD auto GetChosenProject() const -> const filesystem::Path &;

        /** The list the workspace updates when a project is created, opened or saved. */
        MKT_NODISCARD auto GetRecentProjects() -> RecentProjects &;

    private:
        auto Reload() -> void;
        // One of the two windows, fixed in place; End is always the caller's.
        MKT_NODISCARD auto BeginPanel( const char *title, ImVec2 position, ImVec2 size, bool *open ) -> bool;
        auto DrawProject( renderer::rhi::IGpuDevice *device, const RecentProject &project ) -> void;
        auto DrawList( renderer::rhi::IGpuDevice *device, StartScreenAction &action ) -> void;
        auto DrawWelcome( renderer::rhi::IGpuDevice *device ) -> void;
        auto DrawButtons( bool hasWorkspace, StartScreenAction &action ) -> void;
        MKT_NODISCARD auto GetPreview( renderer::rhi::IGpuDevice *device, const filesystem::Path &projectFile ) -> const renderer::rhi::TextureHandle &;

        RecentProjects mRecent{ RecentProjects::Load() };
        // Previews by project path, an empty handle for a project without one. A replaced
        // texture is kept one more frame: ImGui may still draw it.
        eastl::hash_map<eastl::string, renderer::rhi::TextureHandle> mPreviews{};
        eastl::vector<renderer::rhi::TextureHandle> mRetired{};
        renderer::rhi::TextureHandle mWelcomeImage{};
        bool mWelcomeChecked{};

        filesystem::Path mChosen{};
        core::usize mSelected{};
        bool mVisible{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_START_SCREEN_HH
