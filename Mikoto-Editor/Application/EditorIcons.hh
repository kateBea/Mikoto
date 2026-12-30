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

#ifndef MIKOTO_EDITOR_APPLICATION_EDITOR_ICONS_HH
#define MIKOTO_EDITOR_APPLICATION_EDITOR_ICONS_HH

#include <filesystem>

#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>
#include <entt/entity/fwd.hpp>

#include <Assets/TextureUploader.hh>

#include <Core/Core.hh>

#include <Filesystem/FileSystem.hh>
#include <Filesystem/Path.hh>

#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Types.hh>

#include <Scene/Actor.hh>
#include <Scene/World.hh>

namespace mikoto::editor {

    /** The folders of the editor's icons, in EditorPaths::mIcons. */
    inline constexpr core::cstr kExplorerIcons{ "Explorer" };
    inline constexpr core::cstr kViewportIcons{ "Viewport" };

    inline constexpr eastl::string_view kFolderIcon{ "folder" };
    inline constexpr eastl::string_view kOpenFolderIcon{ "folder_open" };

    /**
     * The icon in kExplorerIcons of a file, for what has no preview of its own.
     *
     * A material's file is opened to tell its kind, so keep the answer instead of asking every frame.
     */
    MKT_NODISCARD auto GetFileIcon( const filesystem::Path &path, filesystem::FileType type ) -> eastl::string_view;

    /**
     * The icon in kViewportIcons that marks an actor in the scene; empty for one that needs none.
     *
     * What nothing else shows ( a light, a camera, fog, a probe ) always has its icon. What usually
     * goes with a mesh ( a joint, a vehicle, a trigger ) has one only when the actor has no mesh.
     */
    MKT_NODISCARD auto GetActorIcon( const scene::Actor &actor ) -> eastl::string_view;

    /** The actors that may have an icon: far fewer than there are in a scene of many meshes. */
    MKT_NODISCARD auto GetIconActors( const scene::World &world ) -> eastl::vector<entt::entity>;

    /** A folder of icons. Each is loaded the first time it is asked for. */
    class IconSet final {
    public:
        IconSet( renderer::rhi::IGpuDevice &device, const std::filesystem::path &folder );

        /** The texture of "<name>.png". Empty when it can't be loaded, which is logged once. */
        MKT_NODISCARD auto GetTexture( eastl::string_view name ) -> renderer::rhi::TextureHandle;

        /** Uploads the icons that were asked for the first time, all at once. After drawing with them, each frame. */
        auto SubmitUploads() -> void;

    private:
        MKT_NODISCARD auto LoadIcon( const filesystem::Path &path ) -> renderer::rhi::TextureHandle;

    private:
        renderer::rhi::IGpuDevice *mDevice{};
        asset::TextureUploader mUploads;
        std::filesystem::path mFolder{};

        // Textures, not ImGui's IDs of them: an ID that goes unused for some frames is given up.
        ankerl::unordered_dense::map<eastl::string, renderer::rhi::TextureHandle> mTextures{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_EDITOR_ICONS_HH
