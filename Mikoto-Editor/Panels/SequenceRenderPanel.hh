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

#ifndef MIKOTO_EDITOR_PANELS_SEQUENCE_RENDER_PANEL_HH
#define MIKOTO_EDITOR_PANELS_SEQUENCE_RENDER_PANEL_HH

#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>

#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <MediaPlayer/Video/VideoRecorder.hh>

#include <Renderer/Core/SceneRenderer.hh>
#include <Renderer/Rhi/GpuDevice.hh>

#include <Scene/SceneCamera.hh>

#include <Panels/Panel.hh>

namespace mikoto::editor {
    struct EditorState;

    /** What the Sequence Render panel is made with. */
    struct SequenceRenderPanelCreateInfo {
        EditorState *mState{};
        renderer::rhi::IGpuDevice *mDevice{};
        eastl::string mGroup{ "Rendering" };
        bool mIsToggleable{ true };
    };

    /**
     * Renders the open scene frame by frame with the path tracer to numbered OpenEXR files or an
     * MP4 video, like Unreal's Movie Render Queue.
     * The panel traces with its own renderer, without a denoiser, from the editor or the
     * game camera. While it runs it owns the world's clock ( EditorState::mSequenceStepping ): the
     * world advances by one frame at the sequence's rate, then holds still while that frame gathers
     * its samples, in Edit as in Play. Each frame is written to `Renders/<name>/<name>.<frame>.exr`
     * in the project, the beauty with the reference AOV layers; a video is `Renders/<name>/<name>.mp4`,
     * with the picture as the view shows it. With motion blur, each camera
     * sample is taken somewhere along the shutter, between where the camera was a shutter's
     * length before the frame and where it is ( ViewInputs::mShutterOpen ).
     */
    class SequenceRenderPanel final : public Panel {
    public:
        explicit SequenceRenderPanel( const SequenceRenderPanelCreateInfo &description );

        auto OnRender( float timeStep ) -> void override;

        ~SequenceRenderPanel() override;

    private:
        // [Internal types]
        enum class Phase : core::u32 { eIdle, eStepping, eRendering, eDone };
        /** The last one renders the sequence that is open in the Sequencer, through its cameras. */
        enum class CameraSource : core::i32 { eEditor, eGame, eSequence };
        enum class OutputFormat : core::i32 { eFrames, eVideo };

    private:
        // [Internal usage]
        auto DrawSettings() -> void;
        auto DrawProgress() -> void;

        auto Trace() -> void;
        auto BeginFrame() -> void;
        /** Shows the open sequence as it is at mFrame, for the world's next step. */
        auto ShowSequence() -> void;
        auto StopSequence() -> void;
        auto StartSequence() -> void;
        auto FinishFrame() -> void;
        auto WriteFrame( const renderer::ReferenceImage &image ) -> void;

        MKT_NODISCARD auto IsVideo() const -> bool;
        MKT_NODISCARD auto GetFrameTime( core::u32 frame ) const -> core::f64;

        MKT_NODISCARD auto GetOutputFolder() const -> filesystem::Path;
        MKT_NODISCARD auto RendersSequence() const -> bool;
        MKT_NODISCARD auto GetSourceCamera() const -> const scene::SceneCamera *;
        MKT_NODISCARD auto GetResolution() const -> renderer::rhi::RenderResolution;
        MKT_NODISCARD auto GetFramePath( core::u32 frame ) const -> filesystem::Path;
        MKT_NODISCARD auto GetVideoPath() const -> filesystem::Path;

    private:
        EditorState *mState{};
        renderer::rhi::IGpuDevice *mDevice{};

        eastl::unique_ptr<renderer::ISceneRenderer> mRenderer{};
        renderer::rhi::RenderResolution mRendererResolution{};
        eastl::unique_ptr<mediaplayer::VideoRecorder> mRecorder{};// while a video renders

        // This frame's camera, the shutter's opening and the last frame's camera, for motion blur.
        scene::SceneCamera mCamera{};
        scene::SceneCamera mShutterOpen{};
        core::float3 mPreviousPosition{};
        core::float3 mPreviousForward{};
        bool mHasShutter{};

        // Settings
        eastl::string mName{};

        core::i32 mResolutionIndex{};
        core::i32 mCameraSource{};
        /** What the open sequence shows at the frame. */
        scene::SceneCamera mSequenceCamera{};
        core::u64 mShownCamera{};
        bool mWasCut{};
        core::i32 mOutputFormat{};

        // Length, and samples of each frame.
        core::i32 mFrameCount{};
        core::i32 mFrameRate{};
        core::i32 mTargetSamples{};
        core::i32 mSamplesPerFrame{};

        bool mMotionBlur{};
        core::f32 mShutterAngle{};

        Phase mPhase{ Phase::eIdle };
        core::u32 mFrame{};
        bool mCapturing{};
        eastl::string mError{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_PANELS_SEQUENCE_RENDER_PANEL_HH
