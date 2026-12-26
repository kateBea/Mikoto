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

#ifndef MIKOTO_EDITOR_APPLICATION_SCENE_VIEWER_HH
#define MIKOTO_EDITOR_APPLICATION_SCENE_VIEWER_HH

#include <filesystem>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Filesystem/Path.hh>
#include <Renderer/Core/SceneRenderer.hh>
#include <Renderer/Rhi/GpuDevice.hh>

namespace mikoto::editor {

    /**
     * The scene viewer opens a model ( glTF, GLB, FBX, OBJ ) or a Mikoto scene from anywhere
     * to look at it, as vk_gltf_renderer does ( https://github.com/nvpro-samples/vk_gltf_renderer ).
     * Each file opens in a temporary project under `<temp>/MikotoViewer`, read-only, which is
     * deleted when another workspace opens, when the editor closes, or at the next start after
     * a crash.
     */
    enum class ViewerRenderer : core::u8 {
        eRaster,
        ePathTracer,
    };

    /** What surrounds the opened file. */
    enum class ViewerEnvironment : core::u8 {
        eScene, /**< the scene file's own ( Mikoto scenes only ) */
        eAtmosphere,
        eImage, /**< an equirectangular HDR image */
        eColor,
    };

    /** Which lights fall on the opened file. */
    enum class ViewerLighting : core::u8 {
        eFile,
        eSun,
        eFileAndSun,
    };

    /** Where the viewer looks from first. */
    enum class ViewerCamera : core::u8 {
        eFile, /**< the file's camera, or a framed one when it has none */
        eFramed,
    };

    /** What the viewer's dialog sets before a file opens; the last choices are remembered. */
    struct SceneViewerSettings {
        ViewerRenderer mRenderer{ ViewerRenderer::eRaster };
        renderer::rhi::RenderResolution mResolution{ renderer::rhi::RenderResolution::e1080P };
        renderer::AntiAliasing mAntiAliasing{ renderer::AntiAliasing::eTemporal };
        renderer::rhi::Multisampling mMultisampling{ renderer::rhi::Multisampling::eMsaaX4 };

        /** Compressed textures take longer to load the first time and less memory after. */
        bool mCompressTextures{ true };

        ViewerEnvironment mEnvironment{ ViewerEnvironment::eAtmosphere };
        filesystem::Path mEnvironmentImage{};
        core::float3 mBackgroundColor{ 0.18f, 0.19f, 0.21f };

        ViewerLighting mLighting{ ViewerLighting::eFileAndSun };
        ViewerCamera mCamera{ ViewerCamera::eFile };

        /** The remembered choices, or the defaults. */
        MKT_NODISCARD static auto Load() -> SceneViewerSettings;
        auto Save() const -> void;

        /** Writes the renderer choices over a project's renderer settings. */
        auto ApplyTo( renderer::SceneRenderSettings &settings ) const -> void;
    };

    /** Whether the viewer opens @p path: a model the importer reads, or a Mikoto scene. */
    MKT_NODISCARD auto IsSceneViewerFile( const filesystem::Path &path ) -> bool;
    MKT_NODISCARD auto IsMikotoSceneFile( const filesystem::Path &path ) -> bool;

    /** The temporary folder of @p source: `<temp>/MikotoViewer/<name>-<hash of its path>`. */
    MKT_NODISCARD auto GetSceneViewerFolder( const filesystem::Path &source ) -> std::filesystem::path;

    /** Whether a project file lives in the viewer's temporary folders. */
    MKT_NODISCARD auto IsSceneViewerProject( const filesystem::Path &projectFile ) -> bool;

    /** Deletes the viewer's temporary folders, all but @p keep. A folder still in use by
     * another process stays and goes at a later cleanup. */
    auto RemoveSceneViewerFolders( const std::filesystem::path &keep = {} ) -> void;

    /** What the user chose this frame. */
    enum class SceneViewerAction : core::u8 {
        eNone,
        eOpen,
        eCancel,
    };

    /** The modal that sets renderer, environment, lighting and camera for a file. */
    class SceneViewerDialog final {
    public:
        auto Open( const filesystem::Path &file ) -> void;

        MKT_NODISCARD auto IsOpen() const -> bool;
        MKT_NODISCARD auto GetFile() const -> const filesystem::Path &;
        MKT_NODISCARD auto GetSettings() const -> const SceneViewerSettings &;

        /** Draws the modal. On Open the choices are saved for the next time. */
        MKT_NODISCARD auto Draw( renderer::rhi::IGpuDevice *device ) -> SceneViewerAction;

    private:
        // [Internal usage]
        auto DrawEnvironment() -> void;

    private:
        filesystem::Path mFile{};
        SceneViewerSettings mSettings{};
        eastl::string mImagePath{};
        bool mVisible{};
        bool mPopupOpened{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_SCENE_VIEWER_HH
