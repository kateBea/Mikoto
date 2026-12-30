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

#ifndef MIKOTO_EDITOR_APPLICATION_HOME_SCREEN_HH
#define MIKOTO_EDITOR_APPLICATION_HOME_SCREEN_HH

#include <EASTL/hash_map.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <imgui.h>

#include <Application/DemoCatalog.hh>
#include <Application/RecentProjects.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Texture.hh>

namespace mikoto::editor {

    // The size of the editor's window while only the home screen shows.
    inline constexpr core::i32 kHomeWindowWidth{ 1280 };
    inline constexpr core::i32 kHomeWindowHeight{ 820 };

    /** What the user chose this frame. */
    enum class HomeAction {
        eNone,
        eNewProject,
        eOpenProject,       /**< with a file dialog */
        eOpenChosenProject, /**< HomeScreen::GetChosenProject */
        eOpenSceneFile,
    };

    enum class HomePage {
        eHome,
        eProjects,
        eDemos,
        eGettingStarted,
    };

    /**
     * What the editor opens with: the last project, the ones before it, the demos with their guides, and first
     * steps. Pages are on the left, beside the ways into a project.
     *
     * Without a project it is all there is, and fills the window. With one it is reached from the File menu, stands
     * over the panels and can be closed.
     */
    class HomeScreen final {
    public:
        auto Open( HomePage page = HomePage::eHome ) -> void;
        auto Close() -> void;

        MKT_NODISCARD auto IsOpen() const -> bool;
        MKT_NODISCARD auto GetRecentProjects() -> RecentProjects &;
        MKT_NODISCARD auto GetChosenProject() const -> const filesystem::Path &;

        /**
         * @param position Where it may be on the screen.
         * @param hasWorkspace Without one the screen always shows and cannot be closed.
         * @return What the user chose this frame; the screen closes for every choice.
         */
        MKT_NODISCARD auto Draw( renderer::rhi::IGpuDevice *device, ImVec2 position, ImVec2 size, bool hasWorkspace ) -> HomeAction;

    private:
        // [Internal types]
        struct Project {
            RecentProject mEntry{};
            filesystem::Path mPreview{};
            eastl::string mFolder{};
            bool mExists{};
        };

    private:
        // [Internal usage]
        auto Reload() -> void;
        auto ReleasePictures() -> void;
        auto GoTo( HomePage page ) -> void;
        auto Choose( const filesystem::Path &project ) -> void;

        auto DrawSide() -> void;
        auto DrawPage() -> void;

        auto DrawHome() -> void;
        auto DrawLastProject() -> void;
        auto DrawWelcome() -> void;
        auto DrawProjects() -> void;
        auto DrawProject( const Project &project ) -> void;
        auto DrawDemos() -> void;
        auto DrawDemo( const Demo &demo ) -> void;
        auto DrawGettingStarted() -> void;

        /** What shows over the last item, and its right-click menu. */
        auto DrawProjectDetails( const Project &project ) -> void;

        /** A picture over a name; the whole card is one button. */
        MKT_NODISCARD auto DrawCard( core::cstr id, const filesystem::Path &picture, const eastl::string &title, const eastl::string &text, ImVec2 size, core::f32 pictureHeight,
            bool isDimmed = false ) -> bool;

        /** Empty until it is read, a few in each frame, and for a file that is missing. */
        MKT_NODISCARD auto GetPicture( const filesystem::Path &file ) -> renderer::rhi::TextureHandle;

    private:
        RecentProjects mRecent{ RecentProjects::Load() };
        eastl::vector<Project> mProjects{};
        DemoCatalog mCatalog{};

        // By path. Those let go of are kept one more frame: ImGui may still draw them.
        eastl::hash_map<eastl::string, renderer::rhi::TextureHandle> mPictures{};
        eastl::vector<renderer::rhi::TextureHandle> mRetired{};
        core::u32 mPicturesToRead{};
        renderer::rhi::IGpuDevice *mDevice{};

        HomePage mPage{ HomePage::eHome };
        core::usize mGroup{};
        eastl::string mDemo{}; /**< the folder of the demo whose guide shows; empty for the list */
        eastl::string mGuide{};
        ImGuiTextFilter mSearch{};

        // This frame.
        HomeAction mAction{ HomeAction::eNone };
        filesystem::Path mRemoved{};

        filesystem::Path mChosen{};
        bool mIsLoaded{};
        bool mIsVisible{};
    };

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_HOME_SCREEN_HH
