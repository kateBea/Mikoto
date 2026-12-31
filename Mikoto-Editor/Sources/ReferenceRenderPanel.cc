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

#include <bit>
#include <chrono>
#include <cstdio>
#include <filesystem>

#include <imgui.h>
#include <implot.h>

#include <Assets/ExrImage.hh>
#include <Assets/Image.hh>
#include <Assets/ImageProcessing.hh>
#include <Assets/TextureCook.hh>
#include <Assets/TextureUploader.hh>

#include <Core/String.hh>

#include <Logging/Logger.hh>

#include <ImGui/IconsFontAwesome6.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>

#include <Memory/BufferSpan.hh>

#include <Renderer/RayTracing/RayTracing.hh>

#include <Text/LocalizationService.hh>

#include <Application/EditorState.hh>
#include <Application/PbrtExport.hh>
#include <Application/PropertyWidgets.hh>
#include <Application/RendererTools.hh>

#include <Panels/ReferenceRenderPanel.hh>

namespace mikoto::editor {

    using namespace mikoto::core;

    // The resolutions a reference renders at, and their names in the combo.
    static constexpr renderer::rhi::RenderResolution kResolutions[]{ renderer::rhi::RenderResolution::e720P, renderer::rhi::RenderResolution::e1080P };
    static constexpr cstr kResolutionNames[]{ "1280 x 720", "1920 x 1080" };
    static constexpr i32 kDefaultResolution{ 0 };

    // A golden should carry far less noise than the renders compared with it: relative MSE
    // against a golden levels off at the golden's own error, so it needs 4 to 16 times the samples.
    static constexpr i32 kDefaultTargetSamples{ 1024 };
    static constexpr i32 kMaxTargetSamples{ 1 << 16 };
    static constexpr i32 kDefaultSamplesPerFrame{ 4 };
    // Frames raster renders before Compare raster reads it: long enough for temporal anti-aliasing,
    // eye adaptation and the other history-based filters to converge.
    static constexpr u32 kRasterSettleFrames{ 64 };

    // Goldens live in the project, next to Assets: References/<name>.exr.
    static constexpr cstr kReferenceFolder{ "References" };

    // A render's pbrt-v4 export goes beside its golden: References/<name>_pbrt/scene.pbrt.
    static constexpr cstr kPbrtFolderSuffix{ "_pbrt" };
    static constexpr cstr kGoldenExtension{ ".exr" };

    // EXR header attributes saying how a golden was rendered.
    static constexpr cstr kSamplesAttribute{ "mikoto.samples" };
    static constexpr cstr kPositionAttribute{ "mikoto.camera.position" };
    static constexpr cstr kForwardAttribute{ "mikoto.camera.forward" };
    static constexpr cstr kFieldOfViewAttribute{ "mikoto.camera.fov" };

    // Height of the convergence plot, in font sizes.
    static constexpr f32 kPlotHeight{ 14.0f };

    // The energy table plot: lost energy over the view cosine at these roughnesses, and the
    // dielectric's IOR ( common glass ).
    static constexpr f32 kPlotRoughnesses[]{ 0.25f, 0.5f, 0.75f, 1.0f };
    static constexpr f32 kPlotDielectricIor{ 1.5f };
    static constexpr u32 kPlotPoints{ 64 };
    static constexpr u32 kErrorMapChannels{ 4 };

    static auto FormatFloat3( const float3 &value ) -> eastl::string {
        return string::Format( "{:.9g} {:.9g} {:.9g}", value.x, value.y, value.z );
    }

    static auto ParseFloat3( const eastl::string *text, float3 &value ) -> bool {
        return text && std::sscanf( text->c_str(), "%f %f %f", &value.x, &value.y, &value.z ) == 3;
    }

    static auto ParseFloat( const eastl::string *text, f32 &value ) -> bool {
        return text && std::sscanf( text->c_str(), "%f", &value ) == 1;
    }

    ReferenceRenderPanel::ReferenceRenderPanel( const ReferenceRenderPanelCreateInfo &description )
        : Panel{ "Reference Renders", "Panel", description.mGroup, description.mIsToggleable },
          mState{ description.mState },
          mDevice{ description.mDevice },
          mResolutionIndex{ kDefaultResolution },
          mTargetSamples{ kDefaultTargetSamples },
          mSamplesPerFrame{ kDefaultSamplesPerFrame } {
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_FA_SCALE_BALANCED, mPanelName );
        mPanelIsVisible = false;
    }

    ReferenceRenderPanel::~ReferenceRenderPanel() {
        StopRender();

        if ( mRenderer ) {
            mRenderer->Shutdown();
        }
    }

    auto ReferenceRenderPanel::GetResolution() const -> renderer::rhi::RenderResolution {
        return kResolutions[glm::clamp( mResolutionIndex, 0, static_cast<i32>( std::size( kResolutions ) ) - 1 )];
    }

    auto ReferenceRenderPanel::GetGoldenPath() const -> filesystem::Path {
        const auto &getAssets{ mState->mCommands.mGetProjectAssets };
        const auto assets{ getAssets ? getAssets() : filesystem::Path{} };

        if ( assets.IsEmpty() || mName.empty() ) {
            return {};
        }

        const auto project{ assets.GetPathTyped<std::filesystem::path>().parent_path() };
        const std::filesystem::path golden{ project / kReferenceFolder / ( std::string{ mName.c_str() } + kGoldenExtension ) };
        return filesystem::Path{ golden };
    }

    auto ReferenceRenderPanel::LoadGolden() -> void {
        mGolden.reset();
        mGoldenInfo = {};
        mGoldenError.clear();
        mConvergence.clear();
        mComparison.reset();

        const auto path{ GetGoldenPath() };

        if ( path.IsEmpty() || !path.Exists() ) {
            return;
        }

        try {
            const auto exr{ asset::ReadExr( path ) };
            auto rgb{ exr.GetRgb() };

            if ( rgb.empty() ) {
                MKT_THROW_RUNTIME_ERROR( "The golden has no R, G and B channels." );
            }

            mGolden = renderer::ReferenceImage{ .mWidth = exr.mWidth, .mHeight = exr.mHeight, .mRgb = eastl::move( rgb ) };

            f32 samples{};
            const bool hasCamera{ ParseFloat3( exr.FindAttribute( kPositionAttribute ), mGoldenInfo.mPosition ) &&
                                  ParseFloat3( exr.FindAttribute( kForwardAttribute ), mGoldenInfo.mForward ) &&
                                  ParseFloat( exr.FindAttribute( kFieldOfViewAttribute ), mGoldenInfo.mFieldOfView ) };

            mGoldenInfo.mSamples = ParseFloat( exr.FindAttribute( kSamplesAttribute ), samples ) ? static_cast<u32>( samples ) : 0u;
            mUseGoldenCamera = hasCamera;
        } catch ( const std::exception &error ) {
            mGolden.reset();
            mGoldenError = error.what();
        }
    }

    auto ReferenceRenderPanel::SaveGolden() -> void {
        const auto path{ GetGoldenPath() };

        if ( !mRender || path.IsEmpty() ) {
            return;
        }

        try {
            asset::ExrImage exr{ .mWidth = mRender->mWidth, .mHeight = mRender->mHeight };
            exr.AddRgb( {}, mRender->mRgb.data(), renderer::kReferenceChannels );
            AddReferenceAovLayers( exr, *mRender );
            exr.mAttributes = {
                { kSamplesAttribute, string::Format( "{}", mRenderInfo.mSamples ) },
                { kPositionAttribute, FormatFloat3( mRenderInfo.mPosition ) },
                { kForwardAttribute, FormatFloat3( mRenderInfo.mForward ) },
                { kFieldOfViewAttribute, string::Format( "{:.9g}", mRenderInfo.mFieldOfView ) },
            };

            std::filesystem::create_directories( path.GetPathTyped<std::filesystem::path>().parent_path() );

            // Full floats: a golden is compared down to its noise, which half floats would add to.
            asset::WriteExr( path, exr, asset::ExrPixelType::eFloat );

            mGolden = mRender;
            mGoldenInfo = mRenderInfo;
            mGoldenError.clear();
            mConvergence.clear();
            mComparison.reset();
            mErrorMap = renderer::rhi::TextureHandle::CreateEmpty();
            MKT_CORE_LOGGER_INFO( "Saved the golden image {}.", path.GetC_Str() );
        } catch ( const std::exception &error ) {
            mGoldenError = error.what();
        }
    }

    auto ReferenceRenderPanel::ExportPbrt() -> void {
        // The same view a render would take: the golden's pose when it is used, the editor camera's otherwise.
        const bool goldenPose{ mGolden && mUseGoldenCamera };
        const auto &camera{ *mState->mEditorCamera };
        const auto golden{ GetGoldenPath().GetPathTyped<std::filesystem::path>() };
        const auto folder{ golden.parent_path() / ( std::string{ mName.c_str() } + kPbrtFolderSuffix ) };

        const PbrtExportView view{
            .mPosition = goldenPose ? mGoldenInfo.mPosition : camera.GetPosition(),
            .mForward = goldenPose ? mGoldenInfo.mForward : camera.GetTargetForward(),
            .mVerticalFieldOfView = goldenPose ? mGoldenInfo.mFieldOfView : camera.GetFOV(),
            .mResolution = renderer::rhi::GetRenderDimensions( GetResolution() ),
            .mSamples = static_cast<u32>( mTargetSamples ),
            .mMaxDepth = mState->mEditorRenderer ? mState->mEditorRenderer->GetSettings().mRayTracing.mPathMaxBounces : PbrtExportView{}.mMaxDepth,
        };

        try {
            const auto result{ ExportPbrtScene( *mState->mActiveScene, view, filesystem::Path{ folder } ) };
            MKT_CORE_LOGGER_INFO( "Exported {} for pbrt-v4: {} meshes, {} lights.", result.mScene.GetC_Str(), result.mMeshes, result.mLights );

            for ( const auto &message: result.mMessages ) {
                MKT_CORE_LOGGER_WARN( "pbrt export: {}", message.c_str() );
            }
        } catch ( const std::exception &error ) {
            MKT_CORE_LOGGER_ERROR( "pbrt export failed: {}", error.what() );
        }
    }

    auto ReferenceRenderPanel::StartRender( const RenderMode mode ) -> void {
        if ( !mState->mActiveScene || !mState->mEditorCamera || !mDevice ) {
            return;
        }

        const auto resolution{ GetResolution() };

        try {
            if ( !mRenderer || mRendererResolution != resolution ) {
                if ( mRenderer ) {
                    mRenderer->Shutdown();
                }

                mRenderer = renderer::ISceneRenderer::Create()
                    .SetName( "Reference render" )
                    .SetDevice( mDevice )
                    .SetQuality( renderer::QualityDescription{}.SetResolution( resolution ).SetAntiAliasing( renderer::AntiAliasing::eNone ) )
                    .SetFlags( renderer::SceneRendererFlagsBits::EnableCaptures )
                    .Build();
                mRenderer->Initialize();
                mRendererResolution = resolution;
            }
        } catch ( const std::exception &error ) {
            MKT_CORE_LOGGER_ERROR( "Reference render: {}", error.what() );
            mRenderer.reset();
            return;
        }

        // The editor's view settings ( spectral rendering, bounces, environment ) with the path
        // tracer on and nothing after the accumulation that would change it: no denoiser.
        // Compare raster keeps the editor's raster settings instead: what it measures is the
        // view as users see it.
        auto settings{ mState->mEditorRenderer ? mState->mEditorRenderer->GetSettings() : renderer::SceneRenderSettings{} };
        settings.mQuality.mResolution = resolution;
        settings.mRayTracing.mPathTracingEnabled = mode == RenderMode::ePathTraced;
        settings.mRayTracing.mPathMaxSamples = static_cast<u32>( mTargetSamples );
        settings.mRayTracing.mPathSamplesPerFrame = static_cast<u32>( mSamplesPerFrame );
        settings.mRayTracing.mClustersEnabled = false;// every triangle counts here
        settings.mRayTracing.mStartsOver = true;
        settings.mRayTracing.mPathSampleBudget = renderer::PathSampleBudget::eFixed;
        settings.mRayTracing.mPathAovsEnabled = true;// saved beside the beauty ( SaveGolden )
        settings.mDenoiser.mEnabled = false;
        settings.mView.mFinalImage = renderer::FinalImageType::eTonemap_Output;
        mRenderer->ApplySettings( settings );

        // The editor camera's lens and look, posed where the golden was rendered when asked to.
        static_cast<scene::Camera &>( mCamera ) = static_cast<const scene::Camera &>( *mState->mEditorCamera );
        const auto dimensions{ renderer::rhi::GetRenderDimensions( resolution ) };
        mCamera.SetViewportSize( static_cast<f32>( dimensions.x ), static_cast<f32>( dimensions.y ) );

        if ( mGolden && mUseGoldenCamera ) {
            mCamera.SetFieldOfView( mGoldenInfo.mFieldOfView );
            mCamera.SetViewPose( mGoldenInfo.mPosition, mGoldenInfo.mForward );
        }

        mRenderInfo = {
            .mSamples = static_cast<u32>( mTargetSamples ),
            .mPosition = mCamera.GetPosition(),
            .mForward = mCamera.GetTargetForward(),
            .mFieldOfView = mCamera.GetFOV(),
        };

        mRenderer->ResetPathAccumulation();

        if ( auto *capture{ mRenderer->GetCapture() } ) {
            ( void )capture->TakeReferenceCapture();
        }

        mRender.reset();
        mComparison.reset();
        mComparisonError.clear();
        mErrorMap = renderer::rhi::TextureHandle::CreateEmpty();
        mConvergence.clear();
        mCapture = CaptureKind::eNone;
        mNextCheckpoint = 1;
        mMode = mode;
        mRasterFrames = 0;
        mPhase = Phase::eRendering;

        if ( mode == RenderMode::eDenoisers ) {
            mBenchmark.Start( *mRenderer, settings, *mGolden );
        }
    }

    auto ReferenceRenderPanel::StopRender() -> void {
        if ( mPhase == Phase::eRendering ) {
            mPhase = Phase::eIdle;
        }

        mBenchmark.Stop();

        mCapture = CaptureKind::eNone;
    }

    auto ReferenceRenderPanel::Trace() -> void {
        auto *capture{ mRenderer->GetCapture() };

        if ( !capture ) {
            StopRender();
            return;
        }

        if ( mMode == RenderMode::eDenoisers ) {
            mBenchmark.Update( *mRenderer, { .mWorld = mState->mActiveScene, .mCamera = &mCamera } );
            mPhase = mBenchmark.IsRunning() ? Phase::eRendering : Phase::eDone;
            return;
        }

        const auto &diagnostics{ GetDiagnostics( *mRenderer ) };
        const auto target{ static_cast<u32>( mTargetSamples ) };
        const auto before{ diagnostics.GetPathSampleCount() };

        // Raster settles for a fixed number of frames ( its temporal filters ), then is read once.
        if ( mMode == RenderMode::eRaster ) {
            // Until its shaders are built, the view may be drawn without rays.
            mRasterFrames = mRenderer->IsPreparing() ? 0 : mRasterFrames + 1;
            const bool settled{ mCapture == CaptureKind::eNone && mRasterFrames >= kRasterSettleFrames };
            const bool requested{ settled && capture->RequestReferenceCapture() };

            if ( requested ) {
                mCapture = CaptureKind::eFinal;
            }

            mRenderer->PrepareView( { .mWorld = mState->mActiveScene, .mCamera = &mCamera } );
            mRenderer->Render();

            if ( auto image{ capture->TakeReferenceCapture() } ) {
                OnCaptured( eastl::move( *image ) );
            }

            return;
        }

        // The path tracer started over ( a scene edit ): so does the convergence plot.
        if ( mCapture == CaptureKind::eNone && !mConvergence.empty() && before < mConvergence.back().mSamples ) {
            mConvergence.clear();
            mNextCheckpoint = 1;
        }

        // The accumulation is read back at every power of two for the plot, and at the target.
        // A count is only reached once the path-tracing graph is up, so the request never lands
        // on the raster graph that renders while it builds.
        auto request{ CaptureKind::eNone };

        if ( mCapture == CaptureKind::eNone ) {
            if ( before >= target ) {
                request = CaptureKind::eFinal;
            }
            else if ( mGolden && before >= mNextCheckpoint ) {
                request = CaptureKind::eCheckpoint;
            }
        }

        if ( request != CaptureKind::eNone && capture->RequestReferenceCapture() ) {
            mCapture = request;
        }
        else {
            request = CaptureKind::eNone;
        }

        mRenderer->PrepareView( { .mWorld = mState->mActiveScene, .mCamera = &mCamera } );
        mRenderer->Render();

        // The copy is of this frame, so its count is the one after it.
        if ( request != CaptureKind::eNone ) {
            mCaptureSamples = diagnostics.GetPathSampleCount();
        }

        if ( auto image{ capture->TakeReferenceCapture() } ) {
            OnCaptured( eastl::move( *image ) );
        }
    }

    auto ReferenceRenderPanel::OnCaptured( renderer::ReferenceImage image ) -> void {
        const auto kind{ mCapture };
        mCapture = CaptureKind::eNone;

        const bool comparable{ mGolden && mGolden->mWidth == image.mWidth && mGolden->mHeight == image.mHeight };

        if ( comparable && mMode == RenderMode::ePathTraced ) {
            mConvergence.push_back( { .mSamples = static_cast<f64>( mCaptureSamples ), .mRelativeMse = ComputeRelativeMse( *mGolden, image ) } );
        }

        if ( kind == CaptureKind::eCheckpoint ) {
            mNextCheckpoint = eastl::max( mNextCheckpoint * 2, std::bit_ceil( mCaptureSamples + 1 ) );
            return;
        }

        mRender = eastl::move( image );

        if ( !comparable ) {
            mPhase = Phase::eDone;
            return;
        }

        // FLIP takes seconds on the CPU at 1080p: off the UI thread, on copies.
        mPhase = Phase::eComparing;
        mPendingComparison = std::async( std::launch::async, [golden = *mGolden, render = *mRender] {
            return CompareImages( golden, render );
        } );
    }

    auto ReferenceRenderPanel::PollComparison() -> void {
        if ( !mPendingComparison.valid() || mPendingComparison.wait_for( std::chrono::seconds{ 0 } ) != std::future_status::ready ) {
            return;
        }

        mPhase = Phase::eDone;

        try {
            auto comparison{ mPendingComparison.get() };

            auto image{ asset::ImageHandle::New() };
            image->mWidth = comparison.mWidth;
            image->mHeight = comparison.mHeight;
            image->mChannels = kErrorMapChannels;
            image->mFormat = asset::ImageFormat::eRGBA8_UINT;
            image->mBufferSpan = memory::BufferSpanHandle::New( comparison.mErrorMap.data(), comparison.mErrorMap.size() );
            image = asset::PrepareImageForUpload( image, *mDevice );

            mErrorMap = asset::CreateImageTexture( *mDevice, *image, "Reference FLIP error" );

            comparison.mErrorMap.clear();
            mComparison = eastl::move( comparison );
        } catch ( const std::exception &error ) {
            mComparisonError = error.what();
        }
    }

    auto ReferenceRenderPanel::DrawSettings() -> void {
        const bool busy{ mPhase == Phase::eRendering || mPhase == Phase::eComparing };
        ImGui::BeginDisabled( busy );

        if ( mName.empty() && !mState->mActiveScenePath.IsEmpty() ) {
            mName = mState->mActiveScenePath.GetStem();
            LoadGolden();
        }

        ( void )PropertyLabel( MKT_LOC( "reference_render_name" ) );

        if ( imgui::widget::InputText( mName, ImGuiInputTextFlags_EnterReturnsTrue ) || ImGui::IsItemDeactivatedAfterEdit() ) {
            LoadGolden();
        }

        ImGui::Combo( PropertyLabel( MKT_LOC( "reference_render_resolution" ) ).c_str(), &mResolutionIndex, kResolutionNames, static_cast<i32>( std::size( kResolutionNames ) ) );

        ImGui::DragInt( PropertyLabel( MKT_LOC( "reference_render_samples" ) ).c_str(), &mTargetSamples, 16.0f, 1, kMaxTargetSamples, "%d", ImGuiSliderFlags_AlwaysClamp );

        ImGui::SliderInt( PropertyLabel( MKT_LOC( "reference_render_samples_per_frame" ) ).c_str(), &mSamplesPerFrame, 1,
            static_cast<i32>( renderer::RayTracingConfiguration::kMaxPathSamplesPerFrame ), "%d", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic );

        ImGui::BeginDisabled( !mGolden );
        DrawSwitchProperty( MKT_LOC( "reference_render_golden_camera" ), mUseGoldenCamera );
        ImGui::EndDisabled();
        imgui::widget::TooltipText( MKT_LOC( "reference_render_golden_camera_tooltip" ) );

        ImGui::EndDisabled();

        if ( mPhase == Phase::eRendering ) {
            if ( ImGui::Button( ( eastl::string{ ICON_FA_STOP " " } + MKT_LOC( "reference_render_stop" ) ).c_str() ) ) {
                StopRender();
            }
        }
        else {
            ImGui::BeginDisabled( busy || !mState->mActiveScene );

            if ( ImGui::Button( ( eastl::string{ ICON_FA_PLAY " " } + MKT_LOC( "reference_render_start" ) ).c_str() ) ) {
                StartRender( RenderMode::ePathTraced );
            }

            ImGui::SameLine();
            ImGui::BeginDisabled( !mGolden );

            if ( ImGui::Button( ( eastl::string{ ICON_FA_SCALE_BALANCED " " } + MKT_LOC( "reference_render_compare_raster" ) ).c_str() ) ) {
                StartRender( RenderMode::eRaster );
            }

            ImGui::EndDisabled();
            imgui::widget::TooltipText( MKT_LOC( "reference_render_compare_raster_tooltip" ) );

            const auto size{ renderer::rhi::GetRenderDimensions( GetResolution() ) };
            ImGui::BeginDisabled( !mGolden || mGolden->mWidth != size.x || mGolden->mHeight != size.y );

            if ( ImGui::Button( ( eastl::string{ ICON_FA_TABLE " " } + MKT_LOC( "denoiser_table" ) ).c_str() ) ) {
                StartRender( RenderMode::eDenoisers );
            }

            ImGui::EndDisabled();
            imgui::widget::TooltipText( MKT_LOC( "denoiser_table_help" ) );
            ImGui::EndDisabled();
        }

        ImGui::SameLine();
        // Only a path-traced render can become the golden.
        const bool canSave{ mRender && mMode == RenderMode::ePathTraced && mPhase != Phase::eRendering && !GetGoldenPath().IsEmpty() };
        ImGui::BeginDisabled( !canSave );

        if ( ImGui::Button( ( eastl::string{ ICON_FA_FLOPPY_DISK " " } + MKT_LOC( mGolden ? "reference_render_replace_golden" : "reference_render_save_golden" ) ).c_str() ) ) {
            if ( mGolden ) {
                ImGui::OpenPopup( "##ReplaceGolden" );
            }
            else {
                SaveGolden();
            }
        }

        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled( !mState->mActiveScene || !mState->mEditorCamera || GetGoldenPath().IsEmpty() );

        if ( ImGui::Button( ( eastl::string{ ICON_FA_FILE_EXPORT " " } + MKT_LOC( "reference_render_export_pbrt" ) ).c_str() ) ) {
            ExportPbrt();
        }

        ImGui::EndDisabled();
        imgui::widget::TooltipText( MKT_LOC( "reference_render_export_pbrt_tooltip" ) );

        if ( ImGui::BeginPopup( "##ReplaceGolden" ) ) {
            ImGui::TextUnformatted( MKT_LOC( "reference_render_replace_golden_confirm" ).c_str() );

            if ( ImGui::Button( MKT_LOC( "reference_render_replace_golden" ).c_str() ) ) {
                SaveGolden();
                ImGui::CloseCurrentPopup();
            }

            ImGui::SameLine();

            if ( ImGui::Button( MKT_LOC( "editor_layer_cancel" ).c_str() ) ) {
                ImGui::CloseCurrentPopup();
            }

            ImGui::EndPopup();
        }

        if ( GetGoldenPath().IsEmpty() ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "reference_render_no_project" ).c_str() );
        }
        else if ( !mGoldenError.empty() ) {
            ImGui::TextColored( { 1.0f, 0.4f, 0.4f, 1.0f }, "%s", mGoldenError.c_str() );
        }
        else if ( mGolden ) {
            ImGui::TextDisabled( "%s: %u x %u, %u spp", MKT_LOC( "reference_render_golden" ).c_str(), mGolden->mWidth, mGolden->mHeight, mGoldenInfo.mSamples );
        }
        else {
            ImGui::TextDisabled( "%s", MKT_LOC( "reference_render_no_golden" ).c_str() );
        }
    }

    auto ReferenceRenderPanel::DrawProgress() -> void {
        if ( mPhase != Phase::eRendering || !mRenderer ) {
            return;
        }

        if ( mMode == RenderMode::eDenoisers ) {
            ImGui::ProgressBar( mBenchmark.GetProgress(), { -1.0f, 0.0f } );
            return;
        }

        if ( mMode == RenderMode::eRaster ) {
            const auto overlay{ string::Format( "{} {} / {}", MKT_LOC( "reference_render_raster_settling" ), mRasterFrames, kRasterSettleFrames ) };
            ImGui::ProgressBar( static_cast<f32>( mRasterFrames ) / static_cast<f32>( kRasterSettleFrames ), { -1.0f, 0.0f }, overlay.c_str() );
            return;
        }

        const auto &diagnostics{ GetDiagnostics( *mRenderer ) };
        const auto samples{ diagnostics.GetPathSampleCount() };
        const auto target{ static_cast<u32>( mTargetSamples ) };
        const auto overlay{ string::Format( "{} / {} spp", samples, target ) };
        ImGui::ProgressBar( static_cast<f32>( samples ) / static_cast<f32>( target ), { -1.0f, 0.0f }, overlay.c_str() );

        if ( const auto &error{ diagnostics.GetRayTracingError() }; !error.empty() ) {
            ImGui::TextColored( { 1.0f, 0.4f, 0.4f, 1.0f }, "%s", error.c_str() );
        }
    }

    auto ReferenceRenderPanel::DrawResults() -> void {
        mBenchmark.Draw();

        if ( mPhase == Phase::eComparing ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "reference_render_comparing" ).c_str() );
        }

        if ( !mComparisonError.empty() ) {
            ImGui::TextColored( { 1.0f, 0.4f, 0.4f, 1.0f }, "%s", mComparisonError.c_str() );
        }

        if ( mRender && mGolden && ( mGolden->mWidth != mRender->mWidth || mGolden->mHeight != mRender->mHeight ) ) {
            ImGui::TextColored( { 1.0f, 0.8f, 0.3f, 1.0f }, "%s", MKT_LOC( "reference_render_size_mismatch" ).c_str() );
        }

        if ( mComparison && mMode == RenderMode::eRaster ) {
            ImGui::TextUnformatted( MKT_LOC( "reference_render_raster_result" ).c_str() );
        }

        if ( mComparison ) {
            ImGui::Text( "%s: %.5f", MKT_LOC( "reference_render_mean_flip" ).c_str(), mComparison->mMeanFlip );
            ImGui::SameLine( 0.0f, ImGui::GetFontSize() * 2 );
            ImGui::Text( "%s: %.3e", MKT_LOC( "reference_render_relative_mse" ).c_str(), mComparison->mRelativeMse );

            if ( mComparison->mNonFinitePixels > 0 ) {
                ImGui::TextColored( { 1.0f, 0.4f, 0.4f, 1.0f }, "%s: %u", MKT_LOC( "reference_render_non_finite" ).c_str(), mComparison->mNonFinitePixels );
            }
        }

        // The render as the view presents it, and FLIP's error map beside it.
        const auto image{ mRenderer && mPhase != Phase::eIdle ? mRenderer->GetFinalImage() : renderer::rhi::TextureHandle{} };

        if ( image ) {
            const auto aspect{ static_cast<f32>( image->GetHeight() ) / static_cast<f32>( image->GetWidth() ) };
            const auto columns{ mErrorMap ? 2.0f : 1.0f };
            const auto width{ ( ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * ( columns - 1.0f ) ) / columns };
            const ImVec2 size{ width, width * aspect };

            imgui::widget::Image( image, size );

            if ( mErrorMap ) {
                ImGui::SameLine();
                imgui::widget::Image( mErrorMap, size );
                imgui::widget::TooltipText( MKT_LOC( "reference_render_error_map" ) );
            }
        }

        if ( mConvergence.empty() ) {
            return;
        }

        // An unbiased Monte Carlo estimate's variance falls as 1 / N, so on log-log axes its
        // relative MSE runs parallel to the 1 / N line drawn through the first point. A tail that
        // flattens means bias, or that the golden's own noise has been reached.
        eastl::vector<f64> samples{};
        eastl::vector<f64> measured{};
        eastl::vector<f64> expected{};

        for ( const auto &point: mConvergence ) {
            samples.push_back( point.mSamples );
            measured.push_back( point.mRelativeMse );
            expected.push_back( mConvergence.front().mRelativeMse * mConvergence.front().mSamples / point.mSamples );
        }

        if ( ImPlot::BeginPlot( MKT_LOC( "reference_render_convergence" ).c_str(), { -1.0f, ImGui::GetFontSize() * kPlotHeight } ) ) {
            ImPlot::SetupAxes( "spp", MKT_LOC( "reference_render_relative_mse" ).c_str(), ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_AutoFit );
            ImPlot::SetupAxisScale( ImAxis_X1, ImPlotScale_Log10 );
            ImPlot::SetupAxisScale( ImAxis_Y1, ImPlotScale_Log10 );
            ImPlot::PlotLine( "1 / N", samples.data(), expected.data(), static_cast<i32>( samples.size() ) );
            ImPlot::PlotLine( MKT_LOC( "reference_render_relative_mse" ).c_str(), samples.data(), measured.data(), static_cast<i32>( samples.size() ),
                ImPlotSpec{ ImPlotProp_Marker, ImPlotMarker_Circle } );
            ImPlot::EndPlot();
        }
    }

    auto ReferenceRenderPanel::DrawEnergyTables() -> void {
        if ( !ImGui::CollapsingHeader( MKT_LOC( "reference_render_energy_tables" ).c_str() ) ) {
            return;
        }

        if ( !mTables && mTablesError.empty() ) {
            try {
                mTables = material::LoadOpenPbrTables();
            } catch ( const std::exception &error ) {
                mTablesError = error.what();
            }
        }

        if ( !mTables ) {
            ImGui::TextColored( { 1.0f, 0.4f, 0.4f, 1.0f }, "%s", mTablesError.c_str() );
            return;
        }

        // 1 - E( mu ): what single-scattering GGX loses, which compensation and layering give back.
        // It grows with roughness and toward grazing angles; a smooth surface loses nothing.
        ImGui::TextWrapped( "%s", MKT_LOC( "reference_render_energy_tables_tooltip" ).c_str() );

        const auto plot{ [&]( cstr title, auto &&lookUp ) {
            if ( !ImPlot::BeginPlot( title, { -1.0f, ImGui::GetFontSize() * kPlotHeight } ) ) {
                return;
            }

            ImPlot::SetupAxes( "cos theta", "1 - E", ImPlotAxisFlags_None, ImPlotAxisFlags_AutoFit );
            ImPlot::SetupAxisLimits( ImAxis_X1, 0.0, 1.0, ImPlotCond_Always );

            for ( const auto roughness: kPlotRoughnesses ) {
                eastl::vector<f32> cosines( kPlotPoints );
                eastl::vector<f32> values( kPlotPoints );

                for ( u32 point{}; point < kPlotPoints; ++point ) {
                    cosines[point] = static_cast<f32>( point ) / static_cast<f32>( kPlotPoints - 1 );
                    values[point] = lookUp( roughness, cosines[point] );
                }

                const auto label{ string::Format( "r = {:.2f}", roughness ) };
                ImPlot::PlotLine( label.c_str(), cosines.data(), values.data(), static_cast<i32>( kPlotPoints ) );
            }

            ImPlot::EndPlot();
        } };

        plot( MKT_LOC( "reference_render_energy_metal" ).c_str(), [&]( const f32 roughness, const f32 cosine ) {
            return material::LookUpMetalEnergyComplement( *mTables, roughness, cosine );
        } );

        plot( MKT_LOC( "reference_render_energy_dielectric" ).c_str(), [&]( const f32 roughness, const f32 cosine ) {
            return material::LookUpOpaqueDielectricEnergyComplement( *mTables, kPlotDielectricIor, roughness, cosine );
        } );
    }

    auto ReferenceRenderPanel::OnRender( float ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mPanelIsVisible ) {
            // Closing the panel stops the render and frees its renderer.
            if ( mRenderer && mPhase != Phase::eComparing ) {
                StopRender();
                mRenderer->Shutdown();
                mRenderer.reset();
                mPhase = Phase::eIdle;
            }

            return;
        }

        PollComparison();

        if ( mPhase == Phase::eRendering ) {
            if ( mState->mActiveScene && mRenderer ) {
                Trace();
            }
            else {
                StopRender();
            }
        }

        if ( !imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible ) ) {
            ImGui::End();
            return;
        }

        mPanelIsHovered = ImGui::IsWindowHovered( ImGuiHoveredFlags_ChildWindows );
        mPanelIsFocused = ImGui::IsWindowFocused( ImGuiFocusedFlags_ChildWindows );

        if ( !mState->mActiveScene ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "reference_render_no_scene" ).c_str() );
            ImGui::End();
            return;
        }

        DrawSettings();
        ImGui::Separator();
        DrawProgress();
        DrawResults();
        DrawEnergyTables();

        ImGui::End();
    }
}// namespace mikoto::editor
