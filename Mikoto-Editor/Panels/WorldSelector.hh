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

#ifndef MIKOTO_PANELS_WORLD_SELECTOR_HH
#define MIKOTO_PANELS_WORLD_SELECTOR_HH

#include <imgui.h>

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Renderer/Rhi/Texture.hh>
#include <Renderer/Rhi/GpuDevice.hh>

namespace mikoto::editor {

    /** Browses the bundled demo manifests and returns the chosen path to the project launcher. */
    class WorldSelector final {
    public:
        auto Open() -> void;
        auto Close() -> void;

        MKT_NODISCARD auto IsOpen() const -> bool;
        MKT_NODISCARD auto Draw( renderer::rhi::IGpuDevice* device, ImVec2 workspacePosition, ImVec2 workspaceSize,
            bool dimWorkspace ) -> filesystem::Path;

        /** Whether "Open a scene file" was pressed since the last call ( the scene viewer ). */
        MKT_NODISCARD auto ConsumeSceneFileRequest() -> bool;

        MKT_NODISCARD static auto FindDemoProjects() -> eastl::vector<filesystem::Path>;

    private:
        // [Internal types]
        struct Group {
            eastl::string mTitleKey{};
            eastl::vector<eastl::string> mDemos{}; /**< folder names, in the order they show */
        };

        struct World {
            filesystem::Path mProject{};
            filesystem::Path mPreviewPath{};

            // Where it shows: its group, and its place in it.
            core::usize mGroup{};
            core::usize mPlace{};

            // Its guide ( README.md ), read when it is first selected.
            eastl::string mGuide{};
            bool mGuideChecked{};

            // Title and description, by localization key.
            eastl::string mFallbackTitle{};
            eastl::string mTitleKey{};
            eastl::string mDescriptionKey{};

            // Preview image, loaded when first shown.
            renderer::rhi::TextureHandle mPreview{};
            bool mPreviewChecked{};
        };

    private:
        // [Internal usage]
        auto Refresh() -> void;

        /** Reads which demo belongs where ( Demos/Groups.yaml ). Those it doesn't name come in a last group. */
        auto LoadGroups() -> void;

        auto DrawSearch() -> void;
        auto DrawDetails( renderer::rhi::IGpuDevice* device ) -> filesystem::Path;
        auto DrawGrid( renderer::rhi::IGpuDevice* device, core::f32 width ) -> filesystem::Path;

        MKT_NODISCARD auto FindSelection() -> World*;
        MKT_NODISCARD auto PassesFilter( const World& world ) const -> bool;
        MKT_NODISCARD auto DrawCard( World& world, renderer::rhi::IGpuDevice* device, core::f32 width ) -> bool;

        MKT_NODISCARD static auto GetTitle( const World& world ) -> const eastl::string&;
        MKT_NODISCARD static auto GetDescription( const World& world ) -> const eastl::string&;
        MKT_NODISCARD static auto LoadGuide( World& world ) -> const eastl::string&;
        MKT_NODISCARD static auto LoadPreview( World& world, renderer::rhi::IGpuDevice* device ) -> const renderer::rhi::TextureHandle&;

    private:
        eastl::vector<Group> mGroups{};
        eastl::vector<World> mWorlds{};
        ImGuiTextFilter mSearch{};
        filesystem::Path mSelectedProject{};

        bool mVisible{};
        bool mSceneFileRequested{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_WORLD_SELECTOR_HH
