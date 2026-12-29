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

#ifndef MIKOTO_EDITOR_PANELS_VIDEO_VIEWER_PANEL_HH
#define MIKOTO_EDITOR_PANELS_VIDEO_VIEWER_PANEL_HH

#include <EASTL/unique_ptr.h>

#include <entt/entity/entity.hpp>

#include <Filesystem/Path.hh>

#include <Renderer/Core/SceneRenderer.hh>
#include <Renderer/Rhi/GpuDevice.hh>

#include <Scene/SceneCamera.hh>
#include <Scene/World.hh>

#include <Application/VideoViews.hh>

#include <Panels/Panel.hh>

namespace mikoto::scene {
    class VideoScreen;
}

namespace mikoto::editor {
    struct EditorState;

    /** What the Video Viewer panel is made with. */
    struct VideoViewerPanelCreateInfo {
        EditorState *mState{};
        renderer::rhi::IGpuDevice *mDevice{};
        eastl::string mGroup{ "Video" };
        bool mIsToggleable{ true };
    };

    /**
     * Plays a clip from the Content Browser on its own: the picture as it is or on a screen in a small lit world, a
     * timeline of pictures with the sound below, and what the clip and the screen are like. The world is the panel's own;
     * nothing in the open scene changes until the screen is added to it.
     */
    class VideoViewerPanel final : public Panel {
    public:
        explicit VideoViewerPanel( const VideoViewerPanelCreateInfo &description );

        auto OnRender( float timeStep ) -> void override;

        ~VideoViewerPanel() override;

    private:
        // [Internal types]
        enum class View : core::usize { eScreen, eFrame, eSideBySide };

    private:
        // [Internal usage]
        auto Close() -> void;
        auto AddToScene() -> void;
        auto EnsureWorld() -> bool;
        auto Open( const filesystem::Path &clip ) -> void;
        auto SaveMaterial() -> void;

        auto DrawViews() -> void;
        auto DrawPicture( core::f32 timeStep, const ImVec2 &size ) -> void;
        auto DrawControls() -> void;
        auto DrawSettings() -> void;
        auto DrawSide() -> void;
        auto DrawFile() -> void;
        auto DrawMaterial() -> void;

        MKT_NODISCARD auto GetVideo() -> scene::VideoComponent *;

        /** What the screen plays; null before its first update. */
        MKT_NODISCARD auto GetScreen() const -> scene::VideoScreen *;
        MKT_NODISCARD auto GetPlayback() const -> mediaplayer::VideoPlaybackHandle;
        MKT_NODISCARD auto GetClip() const -> core::Ref<asset::VideoClip>;

    private:
        EditorState *mState{};
        renderer::rhi::IGpuDevice *mDevice{};

        eastl::unique_ptr<scene::World> mWorld{};
        eastl::unique_ptr<renderer::ISceneRenderer> mRenderer{};
        scene::SceneCamera mCamera{};
        entt::entity mScreen{ entt::null };

        filesystem::Path mClip{};
        VideoStrip mStrip{};
        View mView{ View::eScreen };
        core::f32 mExposure{};
    };
}// namespace mikoto::editor

#endif
