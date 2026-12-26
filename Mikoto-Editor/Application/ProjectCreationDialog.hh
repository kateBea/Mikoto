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

#include <imgui.h>

#include <Application/StarterWorld.hh>

namespace mikoto::editor {

    /** What the user chose for the new project. */
    struct ProjectCreationSettings {
        eastl::string mName{ "New Project" };
        eastl::string mLocation{};
        renderer::SceneRenderSettings mRenderer{};
        bool mCompressTextures{ true };
        bool mCompressScene{};
        StarterTemplate mTemplate{ StarterTemplate::ePlayground };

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

    /** The render resolution and MSAA rows, shared by New Project and the scene viewer. */
    /** A list of the ways to smooth edges, MSAA once for each number of samples the device has.
     * Give it the row's width. @return Whether another was chosen. */
    auto DrawAntiAliasingCombo( core::cstr id, renderer::rhi::IGpuDevice *device, renderer::SceneRenderSettings &settings ) -> bool;

    auto DrawRendererSetupRows( renderer::rhi::IGpuDevice *device, renderer::SceneRenderSettings &settings ) -> void;

    /** What the user chose this frame. */
    enum class ProjectCreationAction {
        eNone,
        eCreate,
        eCancel,
    };

    /** Asks for a new project's name, folder and template. */
    class ProjectCreationDialog final {
    public:
        auto Close() -> void;
        auto Reset() -> void;
        auto SetError( eastl::string_view message ) -> void;
        auto Open( const filesystem::Path &location ) -> void;

        MKT_NODISCARD auto IsOpen() const -> bool;
        MKT_NODISCARD auto GetSettings() const -> const ProjectCreationSettings &;

        /** Draws the setup modal; project creation remains with the editor layer.
         * @return The user's action for this frame; failures can keep the form open.
         */
        MKT_NODISCARD auto Draw( renderer::rhi::IGpuDevice *device, asset::ModelHandle cube ) -> ProjectCreationAction;

    private:
        // [Internal usage]
        auto ReleasePreviews() -> void;
        auto RefreshValidation() -> void;
        auto DrawProperties( renderer::rhi::IGpuDevice *device, bool focusName ) -> void;
        auto DrawPreview( renderer::rhi::IGpuDevice *device, asset::ModelHandle cube ) -> void;

    private:
        ProjectCreationSettings mSettings{};

        eastl::array<eastl::unique_ptr<StarterWorldPreview>, kStarterTemplateCount> mPreviews{};// one per template, kept while browsing

        // Messages shown under the options.
        eastl::string mPreviewError{};
        eastl::string mValidation{};
        eastl::string mError{};

        // Popup state.
        bool mVisible{};
        bool mPopupOpened{};
        bool mCloseRequested{};
        bool mReleasePreview{};
    };
}

#endif// MIKOTO_EDITOR_APPLICATION_PROJECT_CREATION_DIALOG_HH
