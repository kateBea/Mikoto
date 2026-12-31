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

#ifndef MIKOTO_EDITOR_APPLICATION_PROJECT_CREATION_DIALOG_HH
#define MIKOTO_EDITOR_APPLICATION_PROJECT_CREATION_DIALOG_HH

#include <EASTL/array.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>
#include <EASTL/hash_map.h>
#include <EASTL/optional.h>

#include <imgui.h>

#include <Application/GitCommands.hh>
#include <Application/ProjectTemplates.hh>
#include <Application/StarterWorld.hh>

namespace mikoto::editor {
    class GitRepository;

    /** What the user chose for the new project. */
    struct ProjectCreationSettings {
        eastl::string mName{ "New Project" };
        eastl::string mLocation{};
        eastl::optional<renderer::rhi::GraphicsAPI> mGraphicsApi{};// empty leaves it to the editor's preferences
        renderer::SceneRenderSettings mRenderer{};
        bool mCompressTextures{ true };
        bool mCompressScene{};
        ProjectTemplate mTemplate{};

        bool mIsRepository{ true };
        GitCreation mRepository{};

        /** Resolves the project file under Location/Name, without creating files.
         * @return Absolute project manifest path.
         */
        MKT_NODISCARD auto GetProjectFile() const -> filesystem::Path;

        /** Checks the user-entered name and destination without writing files.
         * @return A localization key on failure, or an empty string when creation is allowed.
         */
        MKT_NODISCARD auto GetValidationError() const -> eastl::string;
    };

    /** A label row of the setup tables ( New Project, the scene viewer ): the label in the first
     * column, the next item fills the second. */
    auto SetupPropertyRow( core::cstr key ) -> void;

    /** A list of the ways to smooth edges, MSAA once for each number of samples the device has.
     * Give it the row's width. @return Whether another was chosen. */
    auto DrawAntiAliasingCombo( core::cstr id, renderer::rhi::IGpuDevice *device, renderer::SceneRenderSettings &settings ) -> bool;

    /** The render resolution and anti-aliasing rows, shared by New Project and the scene viewer. */
    auto DrawRendererSetupRows( renderer::rhi::IGpuDevice *device, renderer::SceneRenderSettings &settings ) -> void;

    /** What the user chose this frame. */
    enum class ProjectCreationAction {
        eNone,
        eCreate,
        eCancel,
    };

    /** Asks for a new project's template, name and folder: kinds on the left, their templates, and what the chosen one has. */
    class ProjectCreationDialog final {
    public:
        auto Close() -> void;
        auto Reset() -> void;
        auto SetError( eastl::string_view message ) -> void;
        auto Open( const filesystem::Path &location ) -> void;

        MKT_NODISCARD auto IsOpen() const -> bool;
        MKT_NODISCARD auto GetSettings() const -> const ProjectCreationSettings &;

        /** Draws the setup modal; project creation remains with the editor layer.
         * @param git Knows whether git is installed.
         * @return The user's action for this frame; failures can keep the form open.
         */
        MKT_NODISCARD auto Draw( renderer::rhi::IGpuDevice *device, asset::ModelHandle cube, GitRepository &git ) -> ProjectCreationAction;

    private:
        // [Internal usage]
        auto ReleasePictures() -> void;
        auto RefreshValidation() -> void;
        auto Select( const ProjectTemplate &chosen ) -> void;
        auto SelectKind( const eastl::string &kind ) -> void;

        auto DrawKinds( renderer::rhi::IGpuDevice *device ) -> void;
        auto DrawKindList() -> void;
        /** @return Whether a template was double-clicked. */
        MKT_NODISCARD auto DrawTemplates( renderer::rhi::IGpuDevice *device ) -> bool;
        auto DrawDetails( renderer::rhi::IGpuDevice *device, const asset::ModelHandle &cube ) -> void;
        auto DrawDestination() -> void;
        auto DrawRepository( GitRepository &git ) -> void;
        MKT_NODISCARD auto DrawLowerPart( GitRepository &git ) -> ProjectCreationAction;
        MKT_NODISCARD auto DrawFooter() -> ProjectCreationAction;

        /** A template's picture. Few are read in one frame, so the window opens at once. */
        MKT_NODISCARD auto GetPicture( renderer::rhi::IGpuDevice *device, const filesystem::Path &file ) -> renderer::rhi::TextureHandle;
        /** The scene itself for one that is built in code, or its picture. */
        MKT_NODISCARD auto GetLargePicture( renderer::rhi::IGpuDevice *device, const asset::ModelHandle &cube ) -> renderer::rhi::TextureHandle;

    private:
        ProjectCreationSettings mSettings{};

        eastl::vector<ProjectTemplate> mTemplates{};// sorted by kind
        eastl::hash_map<eastl::string, renderer::rhi::TextureHandle> mPictures{};
        core::u32 mPicturesToRead{};// how many more in this frame
        core::f32 mLowerHeight{};   // of what is below the templates, as it was drawn last

        // The scenes that are built in code are rendered, one for each while the window is open.
        eastl::array<eastl::unique_ptr<StarterWorldPreview>, kStarterTemplateCount> mStarterScenes{};

        // What is wrong, shown over the buttons.
        eastl::string mValidation{};
        eastl::string mError{};

        // Popup state.
        bool mVisible{};
        bool mPopupOpened{};
        bool mCloseRequested{};
        bool mReleasePictures{};
    };
}

#endif// MIKOTO_EDITOR_APPLICATION_PROJECT_CREATION_DIALOG_HH
