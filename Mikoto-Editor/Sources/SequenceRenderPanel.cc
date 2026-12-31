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

#include <cmath>
#include <filesystem>

#include <imgui.h>

#include <Assets/ExrImage.hh>

#include <Core/String.hh>

#include <Logging/Logger.hh>

#include <ImGui/IconsFontAwesome6.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>

#include <Renderer/RayTracing/RayTracing.hh>

#include <Text/LocalizationService.hh>

#include <Application/EditorState.hh>
#include <Application/PropertyWidgets.hh>
#include <Application/RendererTools.hh>

#include <Panels/SequenceRenderPanel.hh>
#include <Scene/Component.hh>
#include <Scene/GameView.hh>
#include <Scene/World.hh>
#include <Sequencer/SequenceDocument.hh>

namespace mikoto::editor {

    using namespace mikoto::core;

    // The resolutions a sequence renders at, and their names in the combo.
    static constexpr renderer::rhi::RenderResolution kResolutions[]{ renderer::rhi::RenderResolution::e720P, renderer::rhi::RenderResolution::e1080P };
    static constexpr cstr kResolutionNames[]{ "1280 x 720", "1920 x 1080" };
    static constexpr i32 kDefaultResolution{ 1 };

    static constexpr i32 kDefaultFrameCount{ 48 };
    static constexpr i32 kMaxFrameCount{ 100000 };
    static constexpr i32 kDefaultFrameRate{ 24 };
    static constexpr i32 kMaxFrameRate{ 240 };
    static constexpr i32 kDefaultTargetSamples{ 256 };
    static constexpr i32 kMaxTargetSamples{ 1 << 16 };
    static constexpr i32 kDefaultSamplesPerFrame{ 4 };

    // A film camera's usual shutter: open for half of each frame ( 180° ).
    static constexpr f32 kDefaultShutterAngle{ 180.0f };
    static constexpr f32 kFullShutterAngle{ 360.0f };

    // Sequences live in the project, next to Assets: Renders/<name>/<name>.<frame>.exr, the frame
    // padded to four digits as compositing tools expect.
    static constexpr cstr kRenderFolder{ "Renders" };
    static constexpr cstr kFrameExtension{ ".exr" };
    static constexpr cstr kVideoExtension{ ".mp4" };

    // EXR header attributes saying how a frame was rendered.
    static constexpr cstr kFrameAttribute{ "mikoto.frame" };
    static constexpr cstr kFrameRateAttribute{ "mikoto.frameRate" };
    static constexpr cstr kSamplesAttribute{ "mikoto.samples" };
    static constexpr cstr kShutterAttribute{ "mikoto.shutterAngle" };

    SequenceRenderPanel::SequenceRenderPanel( const SequenceRenderPanelCreateInfo &description )
        : Panel{ "Sequence Render", "Panel", description.mGroup, description.mIsToggleable },
          mState{ description.mState },
          mDevice{ description.mDevice },
          mResolutionIndex{ kDefaultResolution },
          mCameraSource{ static_cast<i32>( CameraSource::eEditor ) },
          mFrameCount{ kDefaultFrameCount },
          mFrameRate{ kDefaultFrameRate },
          mTargetSamples{ kDefaultTargetSamples },
          mSamplesPerFrame{ kDefaultSamplesPerFrame },
          mShutterAngle{ kDefaultShutterAngle } {
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_FA_FILM, mPanelName );
        mPanelIsVisible = false;
    }

    SequenceRenderPanel::~SequenceRenderPanel() {
        StopSequence();

        if ( mRenderer ) {
            mRenderer->Shutdown();
        }
    }

    auto SequenceRenderPanel::GetResolution() const -> renderer::rhi::RenderResolution {
        return kResolutions[glm::clamp( mResolutionIndex, 0, static_cast<i32>( std::size( kResolutions ) ) - 1 )];
    }

    auto SequenceRenderPanel::RendersSequence() const -> bool {
        return static_cast<CameraSource>( mCameraSource ) == CameraSource::eSequence;
    }

    auto SequenceRenderPanel::ShowSequence() -> void {
        const auto document{ sequencer::SequenceDocument::Load( mState->mSequencePreview.GetSequence() ) };

        if ( !document || !mState->mActiveScene ) {
            return;
        }

        const auto time{ document->mRange.mStart + sequencer::ToTicks( GetFrameTime( mFrame ) ) };
        mState->mSequencePreview.Pause();
        mState->mSequencePreview.Show( *mState->mActiveScene, static_cast<f64>( time ) );
    }

    auto SequenceRenderPanel::GetSourceCamera() const -> const scene::SceneCamera * {
        if ( RendersSequence() ) {
            return mState->mSequencePreview.GetSequence().IsEmpty() ? nullptr : &mSequenceCamera;
        }

        if ( static_cast<CameraSource>( mCameraSource ) == CameraSource::eGame && mState->mGameCamera ) {
            return mState->mGameCamera;
        }

        return mState->mEditorCamera;
    }

    auto SequenceRenderPanel::GetOutputFolder() const -> filesystem::Path {
        const auto &getAssets{ mState->mCommands.mGetProjectAssets };
        const auto assets{ getAssets ? getAssets() : filesystem::Path{} };

        if ( assets.IsEmpty() || mName.empty() ) {
            return {};
        }

        const auto project{ assets.GetPathTyped<std::filesystem::path>().parent_path() };
        return filesystem::Path{ project / kRenderFolder / std::string{ mName.c_str() } };
    }

    auto SequenceRenderPanel::GetFramePath( const u32 frame ) const -> filesystem::Path {
        const auto folder{ GetOutputFolder() };
        const auto file{ string::Format( "{}.{:04}{}", mName, frame, kFrameExtension ) };
        return filesystem::Path{ folder.GetPathTyped<std::filesystem::path>() / std::string{ file.c_str() } };
    }

    auto SequenceRenderPanel::GetVideoPath() const -> filesystem::Path {
        const auto file{ string::Format( "{}{}", mName, kVideoExtension ) };
        return filesystem::Path{ GetOutputFolder().GetPathTyped<std::filesystem::path>() / std::string{ file.c_str() } };
    }

    auto SequenceRenderPanel::IsVideo() const -> bool {
        return static_cast<OutputFormat>( mOutputFormat ) == OutputFormat::eVideo;
    }

    auto SequenceRenderPanel::GetFrameTime( const u32 frame ) const -> f64 {
        return static_cast<f64>( frame ) / mFrameRate;
    }

    auto SequenceRenderPanel::StartSequence() -> void {
        const auto *source{ GetSourceCamera() };

        if ( !mState->mActiveScene || !source || !mDevice || GetOutputFolder().IsEmpty() ) {
            return;
        }

        const auto resolution{ GetResolution() };
        mError.clear();

        try {
            if ( !mRenderer || mRendererResolution != resolution ) {
                if ( mRenderer ) {
                    mRenderer->Shutdown();
                }

                mRenderer = renderer::ISceneRenderer::Create()
                    .SetName( "Sequence render" )
                    .SetDevice( mDevice )
                    .SetQuality( renderer::QualityDescription{}.SetResolution( resolution ).SetAntiAliasing( renderer::AntiAliasing::eNone ) )
                    .SetFlags( renderer::SceneRendererFlagsBits::EnableCaptures )
                    .Build();
                mRenderer->Initialize();
                mRendererResolution = resolution;
            }

            std::filesystem::create_directories( GetOutputFolder().GetPathTyped<std::filesystem::path>() );

            if ( IsVideo() ) {
                const auto dimensions{ renderer::rhi::GetRenderDimensions( resolution ) };
                mRecorder = eastl::make_unique<mediaplayer::VideoRecorder>( *mDevice, mediaplayer::VideoRecordDescription{
                    .mFile = GetVideoPath(),
                    .mSize = { static_cast<u32>( dimensions.x ), static_cast<u32>( dimensions.y ) },
                    .mFrameRate = static_cast<u32>( mFrameRate ),
                } );
            }
        } catch ( const std::exception &error ) {
            MKT_CORE_LOGGER_ERROR( "Sequence render: {}", error.what() );
            mError = error.what();
            mRenderer.reset();
            return;
        }

        // The editor's view settings with the path tracer on and nothing after the accumulation, as
        // the Reference Renders panel does; EXR frames have the AOVs beside the beauty.
        auto settings{ mState->mEditorRenderer ? mState->mEditorRenderer->GetSettings() : renderer::SceneRenderSettings{} };
        settings.mQuality.mResolution = resolution;
        settings.mRayTracing.mPathTracingEnabled = true;
        settings.mRayTracing.mPathMaxSamples = static_cast<u32>( mTargetSamples );
        settings.mRayTracing.mPathSamplesPerFrame = static_cast<u32>( mSamplesPerFrame );
        settings.mRayTracing.mClustersEnabled = false;// every triangle counts here
        settings.mRayTracing.mStartsOver = true;
        settings.mRayTracing.mPathSampleBudget = renderer::PathSampleBudget::eFixed;
        settings.mRayTracing.mPathAovsEnabled = !IsVideo();
        settings.mDenoiser.mEnabled = false;
        settings.mView = {};
        mRenderer->ApplySettings( settings );

        // Frame 0 is the world as it is; every later frame steps it first.
        mState->mSequenceStepping = true;
        mState->mSequenceStep = 0.0f;
        mHasShutter = false;
        mFrame = 0;
        mPhase = Phase::eStepping;

        if ( RendersSequence() ) {
            ShowSequence();
        }
    }

    auto SequenceRenderPanel::StopSequence() -> void {
        if ( mPhase == Phase::eStepping || mPhase == Phase::eRendering ) {
            mPhase = Phase::eIdle;
        }

        // A stopped video keeps the frames it has.
        if ( mRecorder ) {
            mRecorder->Finish( GetFrameTime( mFrame ) );
            mError = mRecorder->GetError();
            mRecorder.reset();
        }

        mState->mSequenceStepping = false;
        mState->mSequenceStep = 0.0f;
        mCapturing = false;
    }

    // The world has taken this frame's step: pose the camera, open the shutter and start over.
    auto SequenceRenderPanel::BeginFrame() -> void {
        if ( RendersSequence() && mState->mActiveScene ) {
            // What one actor holds of another follows the step the world has just taken.
            const auto dimensions{ renderer::rhi::GetRenderDimensions( GetResolution() ) };
            mState->mSequencePreview.Update( 0.0f );
            mState->mActiveScene->UpdateWorldTransformations();

            if ( !scene::UpdateGameView( *mState->mActiveScene, { dimensions.x, dimensions.y }, mSequenceCamera ) ) {
                mError = MKT_LOC( "sequence_render_no_camera" );
                StopSequence();
                return;
            }

            // Nothing blurs from one camera to the next.
            const auto *shown{ mState->mActiveScene->GetMainCamera() };
            const auto camera{ static_cast<u64>( shown->GetComponent<scene::TagComponent>().GetGuid() ) };
            mWasCut = eastl::exchange( mShownCamera, camera ) != camera;
        }

        const auto *source{ GetSourceCamera() };

        if ( !source ) {
            StopSequence();
            return;
        }

        static_cast<scene::Camera &>( mCamera ) = static_cast<const scene::Camera &>( *source );
        const auto dimensions{ renderer::rhi::GetRenderDimensions( GetResolution() ) };
        mCamera.SetViewportSize( static_cast<f32>( dimensions.x ), static_cast<f32>( dimensions.y ) );

        // The shutter opens a fraction s = angle / 360 of a frame before the frame's moment: the
        // camera's pose there is taken on the straight line from the last frame's pose to this one.
        const auto position{ mCamera.GetPosition() };
        const auto forward{ mCamera.GetTargetForward() };
        const f32 shutter{ glm::clamp( mShutterAngle, 0.0f, kFullShutterAngle ) / kFullShutterAngle };
        mHasShutter = mMotionBlur && mFrame > 0 && shutter > 0.0f && !( RendersSequence() && mWasCut );

        if ( mHasShutter ) {
            const f32 opening{ 1.0f - shutter };
            static_cast<scene::Camera &>( mShutterOpen ) = static_cast<const scene::Camera &>( mCamera );
            mShutterOpen.SetViewPose( glm::mix( mPreviousPosition, position, opening ), glm::normalize( glm::mix( mPreviousForward, forward, opening ) ) );
        }

        mPreviousPosition = position;
        mPreviousForward = forward;

        mRenderer->ResetPathAccumulation();

        if ( auto *capture{ mRenderer->GetCapture() } ) {
            ( void )capture->TakeReferenceCapture();
        }

        mCapturing = false;
        mPhase = Phase::eRendering;
    }

    auto SequenceRenderPanel::Trace() -> void {
        auto *capture{ mRenderer->GetCapture() };

        if ( !capture ) {
            StopSequence();
            return;
        }

        // The accumulation is read once it reaches the target; a count is only reached once the
        // path-tracing graph is up, so the request never lands on the raster graph built first.
        const bool complete{ GetDiagnostics( *mRenderer ).GetPathSampleCount() >= static_cast<u32>( mTargetSamples ) };

        if ( !IsVideo() && !mCapturing && complete && capture->RequestReferenceCapture() ) {
            mCapturing = true;
        }

        mRenderer->PrepareView( {
            .mWorld = mState->mActiveScene,
            .mCamera = &mCamera,
            .mShutterOpen = mHasShutter ? &mShutterOpen : nullptr,
        } );
        mRenderer->Render();

        if ( mRecorder ) {
            if ( complete ) {
                mRecorder->Submit( mRenderer->GetFinalImage(), GetFrameTime( mFrame ) );
                FinishFrame();
            }

            return;
        }

        if ( const auto image{ capture->TakeReferenceCapture() } ) {
            WriteFrame( *image );
            FinishFrame();
        }
    }

    auto SequenceRenderPanel::FinishFrame() -> void {
        const bool failed{ mRecorder && !mRecorder->GetError().empty() };

        // Writing the frame failed: the sequence has stopped, or stops here.
        if ( failed || mPhase != Phase::eRendering ) {
            StopSequence();
            return;
        }

        if ( ++mFrame >= static_cast<u32>( mFrameCount ) ) {
            MKT_CORE_LOGGER_INFO( "Sequence render: wrote {} frames to {}.", mFrame, GetOutputFolder().GetC_Str() );
            StopSequence();
            mPhase = mError.empty() ? Phase::eDone : Phase::eIdle;
            return;
        }

        // The next editor frame advances the world by one frame of the sequence.
        mState->mSequenceStep = 1.0f / static_cast<f32>( mFrameRate );
        mPhase = Phase::eStepping;

        if ( RendersSequence() ) {
            ShowSequence();
        }
    }

    auto SequenceRenderPanel::WriteFrame( const renderer::ReferenceImage &image ) -> void {
        const auto path{ GetFramePath( mFrame ) };

        try {
            asset::ExrImage exr{ .mWidth = image.mWidth, .mHeight = image.mHeight };
            exr.AddRgb( {}, image.mRgb.data(), renderer::kReferenceChannels );
            AddReferenceAovLayers( exr, image );
            exr.mAttributes = {
                { kFrameAttribute, string::Format( "{}", mFrame ) },
                { kFrameRateAttribute, string::Format( "{}", mFrameRate ) },
                { kSamplesAttribute, string::Format( "{}", mTargetSamples ) },
                { kShutterAttribute, string::Format( "{:.9g}", mHasShutter ? mShutterAngle : 0.0f ) },
            };

            // Half floats: frames go to compositing, where 16 bits per channel is the norm.
            asset::WriteExr( path, exr, asset::ExrPixelType::eHalf );
        } catch ( const std::exception &error ) {
            mError = error.what();
            MKT_CORE_LOGGER_ERROR( "Sequence render: {}", error.what() );
            StopSequence();
        }
    }

    auto SequenceRenderPanel::DrawSettings() -> void {
        const bool busy{ mPhase == Phase::eStepping || mPhase == Phase::eRendering };
        ImGui::BeginDisabled( busy );

        if ( mName.empty() && !mState->mActiveScenePath.IsEmpty() ) {
            mName = mState->mActiveScenePath.GetStem();
        }

        ( void )PropertyLabel( MKT_LOC( "sequence_render_name" ) );
        ( void )imgui::widget::InputText( mName, ImGuiInputTextFlags_None );

        ImGui::Combo( PropertyLabel( MKT_LOC( "sequence_render_resolution" ) ).c_str(), &mResolutionIndex, kResolutionNames, static_cast<i32>( std::size( kResolutionNames ) ) );

        const eastl::string cameraNames[]{ MKT_LOC( "sequence_render_camera_editor" ), MKT_LOC( "sequence_render_camera_game" ), MKT_LOC( "sequence_render_camera_sequence" ) };
        const cstr cameraLabels[]{ cameraNames[0].c_str(), cameraNames[1].c_str(), cameraNames[2].c_str() };
        ImGui::Combo( PropertyLabel( MKT_LOC( "sequence_render_camera" ) ).c_str(), &mCameraSource, cameraLabels, static_cast<i32>( std::size( cameraLabels ) ) );

        const eastl::string formatNames[]{ MKT_LOC( "sequence_render_format_frames" ), MKT_LOC( "sequence_render_format_video" ) };
        const cstr formatLabels[]{ formatNames[0].c_str(), formatNames[1].c_str() };
        ImGui::Combo( PropertyLabel( MKT_LOC( "sequence_render_format" ) ).c_str(), &mOutputFormat, formatLabels, static_cast<i32>( std::size( formatLabels ) ) );

        // A sequence says itself how long it is.
        const auto sequence{ RendersSequence() ? sequencer::SequenceDocument::Load( mState->mSequencePreview.GetSequence() ) : nullptr };

        if ( RendersSequence() && !sequence ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "sequence_render_no_sequence" ).c_str() );
        }

        if ( sequence ) {
            const auto seconds{ sequencer::ToSeconds( static_cast<f64>( sequence->mRange.GetLength() ) ) };
            mFrameCount = glm::clamp( static_cast<i32>( std::lround( seconds * static_cast<f64>( mFrameRate ) ) ), 1, kMaxFrameCount );
        }

        ImGui::BeginDisabled( sequence != nullptr );
        ImGui::DragInt( PropertyLabel( MKT_LOC( "sequence_render_frames" ) ).c_str(), &mFrameCount, 1.0f, 1, kMaxFrameCount, "%d", ImGuiSliderFlags_AlwaysClamp );
        ImGui::EndDisabled();

        ImGui::DragInt( PropertyLabel( MKT_LOC( "sequence_render_frame_rate" ) ).c_str(), &mFrameRate, 1.0f, 1, kMaxFrameRate, "%d fps", ImGuiSliderFlags_AlwaysClamp );

        ImGui::DragInt( PropertyLabel( MKT_LOC( "sequence_render_samples" ) ).c_str(), &mTargetSamples, 16.0f, 1, kMaxTargetSamples, "%d", ImGuiSliderFlags_AlwaysClamp );

        ImGui::SliderInt( PropertyLabel( MKT_LOC( "sequence_render_samples_per_frame" ) ).c_str(), &mSamplesPerFrame, 1,
            static_cast<i32>( renderer::RayTracingConfiguration::kMaxPathSamplesPerFrame ), "%d", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic );

        DrawSwitchProperty( MKT_LOC( "sequence_render_motion_blur" ), mMotionBlur );
        imgui::widget::TooltipText( MKT_LOC( "sequence_render_motion_blur_tooltip" ) );

        ImGui::BeginDisabled( !mMotionBlur );
        ImGui::SliderFloat( PropertyLabel( MKT_LOC( "sequence_render_shutter" ) ).c_str(), &mShutterAngle, 0.0f, kFullShutterAngle, "%.0f°", ImGuiSliderFlags_AlwaysClamp );
        ImGui::EndDisabled();

        ImGui::EndDisabled();

        const bool encoderMissing{ IsVideo() && mDevice && !mediaplayer::VideoRecorder::IsSupported( *mDevice ) };

        if ( busy ) {
            if ( ImGui::Button( ( eastl::string{ ICON_FA_STOP " " } + MKT_LOC( "sequence_render_stop" ) ).c_str() ) ) {
                StopSequence();
            }
        }
        else {
            ImGui::BeginDisabled( GetOutputFolder().IsEmpty() || !GetSourceCamera() || encoderMissing );

            if ( ImGui::Button( ( eastl::string{ ICON_FA_FILM " " } + MKT_LOC( "sequence_render_start" ) ).c_str() ) ) {
                StartSequence();
            }

            ImGui::EndDisabled();
        }

        if ( GetOutputFolder().IsEmpty() ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "sequence_render_no_project" ).c_str() );
        }

        if ( encoderMissing ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "video_encoder_missing" ).c_str() );
        }

        const auto output{ IsVideo() ? MKT_LOC( "sequence_render_output_video" ) : MKT_LOC( "sequence_render_output" ) };
        ImGui::TextWrapped( "%s", output.c_str() );
    }

    auto SequenceRenderPanel::DrawProgress() -> void {
        if ( !mError.empty() ) {
            ImGui::TextColored( { 1.0f, 0.4f, 0.4f, 1.0f }, "%s", mError.c_str() );
        }

        if ( mPhase == Phase::eDone ) {
            ImGui::TextUnformatted( string::Format( "{} {}", MKT_LOC( "sequence_render_done" ), GetOutputFolder().GetC_Str() ).c_str() );
            return;
        }

        if ( ( mPhase != Phase::eStepping && mPhase != Phase::eRendering ) || !mRenderer ) {
            return;
        }

        const auto frames{ static_cast<u32>( mFrameCount ) };
        const auto frameOverlay{ string::Format( "{} {} / {}", MKT_LOC( "sequence_render_frame" ), mFrame + 1, frames ) };
        ImGui::ProgressBar( static_cast<f32>( mFrame ) / static_cast<f32>( frames ), { -1.0f, 0.0f }, frameOverlay.c_str() );

        const auto &diagnostics{ GetDiagnostics( *mRenderer ) };
        const auto samples{ diagnostics.GetPathSampleCount() };
        const auto target{ static_cast<u32>( mTargetSamples ) };
        const auto sampleOverlay{ string::Format( "{} / {} spp", samples, target ) };
        ImGui::ProgressBar( static_cast<f32>( samples ) / static_cast<f32>( target ), { -1.0f, 0.0f }, sampleOverlay.c_str() );

        if ( const auto &error{ diagnostics.GetRayTracingError() }; !error.empty() ) {
            ImGui::TextColored( { 1.0f, 0.4f, 0.4f, 1.0f }, "%s", error.c_str() );
        }
    }

    auto SequenceRenderPanel::OnRender( float ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mPanelIsVisible ) {
            // Closing the panel stops the sequence and frees its renderer.
            if ( mRenderer ) {
                StopSequence();
                mRenderer->Shutdown();
                mRenderer.reset();
                mPhase = Phase::eIdle;
            }

            return;
        }

        if ( mPhase == Phase::eStepping || mPhase == Phase::eRendering ) {
            if ( !mState->mActiveScene || !mRenderer ) {
                StopSequence();
            }
            else {
                if ( mPhase == Phase::eStepping ) {
                    BeginFrame();
                }

                if ( mPhase == Phase::eRendering ) {
                    Trace();
                }
            }
        }

        if ( !imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible ) ) {
            ImGui::End();
            return;
        }

        mPanelIsHovered = ImGui::IsWindowHovered( ImGuiHoveredFlags_ChildWindows );
        mPanelIsFocused = ImGui::IsWindowFocused( ImGuiFocusedFlags_ChildWindows );

        if ( !mState->mActiveScene ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "sequence_render_no_scene" ).c_str() );
            ImGui::End();
            return;
        }

        DrawSettings();
        ImGui::Separator();
        DrawProgress();

        ImGui::End();
    }
}// namespace mikoto::editor
