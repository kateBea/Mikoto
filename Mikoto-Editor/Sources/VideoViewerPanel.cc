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

#include <ankerl/unordered_dense.h>

#include <imgui.h>

#include <Assets/AssetRegistryService.hh>

#include <Core/String.hh>

#include <Diagnostics/MemoryOwners.hh>

#include <Filesystem/FileSystem.hh>

#include <Logging/Logger.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Material/VideoMaterial.hh>

#include <Scene/Components/VideoScreen.hh>
#include <Scene/Actor.hh>
#include <Scene/Component.hh>

#include <Text/LocalizationService.hh>

#include <Application/AudioWidgets.hh>
#include <Application/EditorPaths.hh>
#include <Application/EditorState.hh>
#include <Application/RendererTools.hh>
#include <Application/SceneUndo.hh>
#include <Application/SettingsForm.hh>
#include <Application/VideoMaterialProperties.hh>

#include <Panels/VideoViewerPanel.hh>

namespace mikoto::editor {

    using namespace mikoto::core;
    using mediaplayer::PlaybackState;

    // The screen model, inside the preview folder: a 2 x 2 m quad in the XY plane facing +Z ( UVs span it ).
    static constexpr cstr kScreenModel{ "screen/Screen.gltf" };
    // The viewer's camera looks straight at it from this far, with this vertical field of view.
    static constexpr f32 kCameraDistance{ 2.8f };
    // Frame steps when the clip's rate is unknown.
    static constexpr f64 kDefaultFrameSeconds{ 1.0 / 30.0 };

    static constexpr SettingRange kSpeedRange{ .mMinimum = 0.25f, .mMaximum = 4.0f, .mFormat = "%.2fx" };
    static constexpr SettingRange kRoomRange{ .mMinimum = -6.0f, .mMaximum = 6.0f, .mFormat = "%.1f EV" };

    // In font sizes.
    static constexpr f32 kPadding{ 0.6f };
    static constexpr f32 kSideWidth{ 25.0f };
    static constexpr f32 kNarrowWidth{ 62.0f };
    static constexpr f32 kStripHeight{ 5.0f };
    static constexpr f32 kShortestPicture{ 10.0f };

    MKT_NODISCARD static auto GetTransferName( const u32 transfer ) -> cstr {
        switch ( transfer ) {
            case 1: return "BT.709";
            case 6: return "BT.601";
            case 13: return "sRGB";
            case 14:
            case 15: return "BT.2020";
            case 16: return "PQ (HDR)";
            case 18: return "HLG (HDR)";
            default: return "BT.709 (assumed)";
        }
    }

    MKT_NODISCARD static auto GetMatrixName( const u32 matrix ) -> cstr {
        switch ( matrix ) {
            case 5:
            case 6: return "BT.601";
            case 9: return "BT.2020";
            default: return "BT.709";
        }
    }

    VideoViewerPanel::VideoViewerPanel( const VideoViewerPanelCreateInfo &description )
        : Panel{ "Video Viewer", "Panel", description.mGroup, description.mIsToggleable },
          mState{ description.mState },
          mDevice{ description.mDevice } {
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MD_MOVIE, mPanelName );
        mPanelIsVisible = false;
    }

    VideoViewerPanel::~VideoViewerPanel() {
        Close();
    }

    auto VideoViewerPanel::Close() -> void {
        mStrip.Reset();
        mScreen = entt::null;
        mWorld.reset();

        if ( mRenderer ) {
            mRenderer->Shutdown();
            mRenderer.reset();
        }
    }

    auto VideoViewerPanel::EnsureWorld() -> bool {
        if ( mWorld && mScreen != entt::null ) {
            return true;
        }

        try {
            mWorld = eastl::make_unique<scene::World>( "Video viewer" );

            auto *light{ mWorld->CreateActor( "Viewer light" ) };
            light->AddComponent<scene::LightComponent>();

            const auto model{ asset::AssetRegistryService::Get()->LoadNow<asset::Model>( filesystem::Path{ GetEditorPaths().mPreviews / kScreenModel } ).Get() };
            ( void )mWorld->CreateActor( scene::ActorCreateInfo{
                .mName = "Screen",
                .mModel = model,
                .mEntityType = scene::ActorType::eMesh,
            } );

            // The model's mesh node is the screen; the video goes on it.
            for ( const auto entity: mWorld->GetRegistry().view<scene::MeshComponent>() ) {
                mScreen = entity;
                break;
            }

            if ( mScreen == entt::null ) {
                Close();
                return false;
            }

            mWorld->GetRegistry().emplace<scene::VideoComponent>( mScreen );

            if ( !mRenderer ) {
                mRenderer = renderer::ISceneRenderer::Create()
                    .SetName( "Video viewer" )
                    .SetDevice( mDevice )
                    .SetRenderResolution( renderer::rhi::RenderResolution::e720P )
                    .Build();
                mRenderer->Initialize();
            }

            return true;
        } catch ( const std::exception &error ) {
            MKT_CORE_LOGGER_ERROR( "Video viewer: {}", error.what() );
            Close();
            return false;
        }
    }

    auto VideoViewerPanel::GetVideo() -> scene::VideoComponent * {
        return mWorld && mScreen != entt::null ? mWorld->GetRegistry().try_get<scene::VideoComponent>( mScreen ) : nullptr;
    }

    auto VideoViewerPanel::GetScreen() const -> scene::VideoScreen * {
        return mWorld && mScreen != entt::null ? mWorld->GetRegistry().try_get<scene::VideoScreen>( mScreen ) : nullptr;
    }

    auto VideoViewerPanel::Open( const filesystem::Path &clip ) -> void {
        if ( !EnsureWorld() ) {
            return;
        }

        mClip = clip;
        auto *video{ GetVideo() };

        // The viewer plays the soundtrack as is, not from the screen's position.
        mediaplayer::PlaybackSettings settings{ video->GetPlaybackSettings() };
        settings.mAudio.mSpatialized = false;
        video->SetPlaybackSettings( settings );
        video->SetClip( asset::AssetRef<asset::VideoClip>{ clip } );
    }

    auto VideoViewerPanel::GetPlayback() const -> mediaplayer::VideoPlaybackHandle {
        const auto *screen{ GetScreen() };
        return screen ? screen->GetPlayback() : mediaplayer::VideoPlaybackHandle{};
    }

    auto VideoViewerPanel::GetClip() const -> core::Ref<asset::VideoClip> {
        const auto playback{ GetPlayback() };
        return playback ? playback->GetClip() : core::Ref<asset::VideoClip>{};
    }

    // =================================================
    // Picture

    // Which picture shows, and how bright the room around the screen is.
    auto VideoViewerPanel::DrawViews() -> void {
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, imgui::widget::GetToolbarPadding() };
        const eastl::array segments{
            imgui::widget::Segment{ .mName = MKT_LOC( "video_viewer_on_screen" ).c_str() },
            imgui::widget::Segment{ .mName = MKT_LOC( "video_viewer_frame" ).c_str() },
            imgui::widget::Segment{ .mName = MKT_LOC( "video_viewer_side_by_side" ).c_str() },
        };
        auto view{ static_cast<usize>( mView ) };

        if ( imgui::widget::SegmentedControl( "View", segments, view ) ) {
            mView = static_cast<View>( view );
        }

        const auto fontSize{ ImGui::GetFontSize() };
        const auto &name{ MKT_LOC( "video_viewer_room" ) };
        ImGui::SameLine( 0.0f, fontSize );
        ImGui::BeginDisabled( mView == View::eFrame );
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( name.c_str() );
        ImGui::SameLine();
        ImGui::SetNextItemWidth( glm::clamp( ImGui::GetContentRegionAvail().x, fontSize * 4.0f, fontSize * 12.0f ) );
        ImGui::SliderFloat( "##Room", &mExposure, kRoomRange.mMinimum, kRoomRange.mMaximum, kRoomRange.mFormat, kRoomRange.mFlags );

        if ( ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked( ImGuiMouseButton_Left ) ) {
            mExposure = 0.0f;
        }

        ImGui::EndDisabled();
    }

    auto VideoViewerPanel::DrawPicture( const f32 timeStep, const ImVec2 &size ) -> void {
        const bool showsBoth{ mView == View::eSideBySide };
        const auto gap{ ImGui::GetStyle().ItemSpacing.x };
        const ImVec2 each{ glm::max( showsBoth ? ( size.x - gap ) * 0.5f : size.x, 1.0f ), glm::max( size.y, 1.0f ) };

        // The world advances the playback and composes the frame every time it renders.
        mCamera.SetViewportSize( each.x, each.y );
        mCamera.LookAt( { 0.0f, 0.0f, kCameraDistance }, {} );
        auto look{ kDefaultViewLook };
        look.mClearFlags = scene::CameraClearFlags::eClearColor;
        mCamera.SetLook( look );
        mCamera.SetExposureSettings( scene::MakePreviewExposure( std::exp2( mExposure ) ) );

        mWorld->Update( timeStep );
        mRenderer->PrepareView( { .mWorld = mWorld.get(), .mCamera = &mCamera } );
        mRenderer->Render();

        const auto start{ ImGui::GetCursorPos() };
        ImGui::Dummy( size );
        const auto end{ ImGui::GetCursorPos() };

        if ( const auto image{ mRenderer->GetFinalImage() }; image && mView != View::eFrame ) {
            ImGui::SetCursorPos( start );
            imgui::widget::Image( image, each );
        }

        const auto *screen{ GetScreen() };
        const auto player{ screen ? screen->GetPlayer() : mediaplayer::VideoPlayerHandle{} };

        // The frame in its own shape, in the middle of its half.
        if ( mView != View::eScreen && player && player->GetPicture()->HasPicture() ) {
            const auto frame{ player->GetPicture()->GetTexture() };
            const auto aspect{ as<f32>( frame->GetWidth() ) / as<f32>( glm::max( frame->GetHeight(), 1u ) ) };
            const ImVec2 fitted{ glm::min( each.x, each.y * aspect ), glm::min( each.y, each.x / aspect ) };
            ImGui::SetCursorPos( { start.x + ( showsBoth ? each.x + gap : 0.0f ) + ( each.x - fitted.x ) * 0.5f, start.y + ( each.y - fitted.y ) * 0.5f } );
            imgui::widget::Image( frame, fitted );
        }

        ImGui::SetCursorPos( end );
    }

    // =================================================
    // Controls

    // What the clip plays with, in one row while there is room.
    auto VideoViewerPanel::DrawSettings() -> void {
        const auto fontSize{ ImGui::GetFontSize() };
        const ImVec2 buttonSize{ ImGui::GetFrameHeight() * 1.4f, ImGui::GetFrameHeight() };
        const auto clip{ GetClip() };
        auto *video{ GetVideo() };
        auto settings{ video->GetPlaybackSettings() };
        bool isEdited{};

        const auto makeRoom{ [&]( const f32 width ) {
            ImGui::SameLine();

            if ( ImGui::GetContentRegionAvail().x < width ) {
                ImGui::NewLine();
            }
        } };

        if ( imgui::widget::ToggleIconButton( "Loop", ICON_MD_LOOP, settings.mLooping, buttonSize ) ) {
            settings.mLooping = !settings.mLooping;
            isEdited = true;
        }

        imgui::widget::TooltipText( MKT_LOC( "inspector_loop" ) );
        makeRoom( buttonSize.x + fontSize * 8.0f );

        if ( imgui::widget::ToggleIconButton( "Sound", settings.mAudioEnabled ? ICON_MD_VOLUME_UP : ICON_MD_VOLUME_OFF, settings.mAudioEnabled, buttonSize ) ) {
            settings.mAudioEnabled = !settings.mAudioEnabled;
            isEdited = true;
        }

        imgui::widget::TooltipText( MKT_LOC( "video_viewer_sound" ) );
        ImGui::SameLine( 0.0f, 2.0f );
        ImGui::BeginDisabled( !settings.mAudioEnabled );
        ImGui::SetNextItemWidth( fontSize * 7.0f );
        isEdited |= DrawVolume( "##Volume", settings.mAudio.mVolume );
        imgui::widget::TooltipText( MKT_LOC( "sound_volume_help" ) );
        ImGui::EndDisabled();

        makeRoom( fontSize * 6.0f );
        ImGui::SetNextItemWidth( fontSize * 6.0f );
        isEdited |= ImGui::SliderFloat( "##Speed", &settings.mSpeed, kSpeedRange.mMinimum, kSpeedRange.mMaximum, kSpeedRange.mFormat, kSpeedRange.mFlags );
        imgui::widget::TooltipText( MKT_LOC( "inspector_speed" ) );

        if ( clip && clip->GetInfo().mAudioTracks.size() > 1 ) {
            makeRoom( fontSize * 8.0f );
            ImGui::SetNextItemWidth( fontSize * 8.0f );
            isEdited |= DrawSoundTracks( "##Track", *clip, settings.mAudioTrack );
            imgui::widget::TooltipText( MKT_LOC( "inspector_audio_track" ) );
        }

        if ( isEdited ) {
            video->SetPlaybackSettings( settings );
        }
    }

    auto VideoViewerPanel::DrawControls() -> void {
        const auto clip{ GetClip() };
        auto playback{ GetPlayback() };
        const auto state{ playback ? playback->GetState() : PlaybackState::eLoading };
        const bool hasFailed{ state == PlaybackState::eFailed };
        const bool isReady{ clip && !hasFailed };
        const auto fontSize{ ImGui::GetFontSize() };

        ImGui::BeginDisabled( !isReady );
        mStrip.Draw( "##Strip", *mDevice, playback, GetVideo()->GetPlaybackSettings().mAudioTrack, { ImGui::GetContentRegionAvail().x, fontSize * kStripHeight } );

        // Stepping pauses, then moves by one frame of the clip's average rate.
        const auto rate{ isReady ? GetFrameRate( *clip ) : 0.0 };
        const auto step{ [&]( const f64 frames ) {
            playback->Pause();
            playback->Seek( glm::clamp( playback->GetTimeSeconds() + frames * ( rate > 0.0 ? 1.0 / rate : kDefaultFrameSeconds ), 0.0, clip->GetInfo().mDurationSeconds ) );
        } };

        const ImVec2 buttonSize{ ImGui::GetFrameHeight() * 1.4f, ImGui::GetFrameHeight() };
        const bool isPlaying{ state == PlaybackState::ePlaying };

        if ( imgui::widget::IconButton( "Back", ICON_MD_SKIP_PREVIOUS, buttonSize ) ) {
            step( -1.0 );
        }

        imgui::widget::TooltipText( MKT_LOC( "video_viewer_frame_back" ) );
        ImGui::SameLine( 0.0f, 2.0f );

        if ( imgui::widget::IconButton( "Play", isPlaying ? ICON_MD_PAUSE : ICON_MD_PLAY_ARROW, buttonSize ) ) {
            isPlaying ? playback->Pause() : playback->Play();
        }

        imgui::widget::TooltipText( MKT_LOC( isPlaying ? "inspector_pause" : "inspector_play" ) );
        ImGui::SameLine( 0.0f, 2.0f );

        if ( imgui::widget::IconButton( "Forward", ICON_MD_SKIP_NEXT, buttonSize ) ) {
            step( 1.0 );
        }

        imgui::widget::TooltipText( MKT_LOC( "video_viewer_frame_forward" ) );
        ImGui::SameLine( 0.0f, 2.0f );

        if ( imgui::widget::IconButton( "Stop", ICON_MD_STOP, buttonSize ) ) {
            playback->Stop();
        }

        imgui::widget::TooltipText( MKT_LOC( "inspector_stop" ) );
        ImGui::EndDisabled();
        ImGui::SameLine( 0.0f, 2.0f );
        DrawSettings();

        // The exact position, for notes about a single frame.
        const auto time{ FormatTimecode( isReady ? playback->GetTimeSeconds() : 0.0 ) };
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( time.c_str() );
        ImGui::SameLine();

        if ( ImGui::Button( MKT_LOC( "video_viewer_copy_timecode" ).c_str() ) ) {
            ImGui::SetClipboardText( time.c_str() );
        }

        ImGui::SameLine();
        ImGui::TextDisabled( "%s", MKT_LOC( GetPlaybackStateKey( state ) ).c_str() );

        if ( hasFailed ) {
            ImGui::PushStyleColor( ImGuiCol_Text, imgui::GetColor( imgui::ThemeColor::eError ) );
            ImGui::TextWrapped( "%s", playback->GetError().c_str() );
            ImGui::PopStyleColor();
        }
    }

    // =================================================
    // Side

    auto VideoViewerPanel::DrawFile() -> void {
        const auto clip{ GetClip() };
        SettingsForm form{};
        form.BeginPage( "video_viewer_details" );

        if ( !clip ) {
            form.Note( MKT_LOC( "inspector_video_loading" ) );
            return;
        }

        const auto &info{ clip->GetInfo() };
        const auto &video{ info.mVideo };
        // What it holds in memory is the compressed file with its table of samples.
        const auto bytes{ clip->GetResidentMemoryUsage().mCpuBytes };
        const auto bitrate{ info.mDurationSeconds > 0.0 ? as<f64>( bytes ) * 8.0 / info.mDurationSeconds / 1.0e6 : 0.0 };
        form.Metric( "video_file_size", string::Format( "{}, {:.2f} Mbit/s", FormatMemory( bytes ), bitrate ) );
        form.Metric( "video_file_picture", string::Format( "H.264, {} x {}", video.mWidth, video.mHeight ) );
        form.Metric( "video_file_rate", string::Format( "{:.3f} fps", GetFrameRate( *clip ) ) );
        form.Metric( "video_file_length", FormatTimecode( info.mDurationSeconds ) );
        form.Metric( "video_file_color", string::Format( "{}, {}, {}", GetMatrixName( video.mMatrixCoefficients ), GetTransferName( video.mTransferCharacteristics ), MKT_LOC( video.mFullRange ? "video_viewer_full_range" : "video_viewer_limited_range" ) ) );

        eastl::string sound{};

        for ( const auto &track: info.mAudioTracks ) {
            sound += string::Format( "{}{}, {:g} kHz, {}, {}", sound.empty() ? "" : "\n", track.mCodec == mediaplayer::AudioCodec::eAac ? "AAC" : "?", as<f32>( track.mSampleRate ) / 1000.0f, string::Format( fmt::runtime( MKT_LOC( "sound_channels" ).c_str() ), track.mChannels ), track.mLanguage );
        }

        form.Metric( "video_file_sound", sound.empty() ? MKT_LOC( "video_viewer_no_audio" ) : sound );

        if ( const auto player{ GetScreen()->GetPlayer() } ) {
            form.Metric( "video_viewer_skipped", string::Format( "{}", player->GetSkippedPictureCount() ) );
        }
    }

    // From the material in use, shaped like the clip so that it fills a screen of the same shape.
    auto VideoViewerPanel::SaveMaterial() -> void {
        const auto *screen{ GetScreen() };
        const auto resource{ screen->GetMaterial().GetResource() };
        material::VideoMaterial created{ resource ? material::VideoMaterial{ *resource } : material::VideoMaterial{ "Video", {} } };
        auto settings{ screen->GetMaterial().GetSettings() };

        if ( const auto clip{ GetClip() }; clip && clip->GetInfo().mVideo.mHeight > 0 ) {
            settings.mScreenAspect = as<f32>( clip->GetInfo().mVideo.mWidth ) / as<f32>( clip->GetInfo().mVideo.mHeight );
        }

        created.SetAuthored( settings );

        if ( const auto file{ SaveVideoMaterialAs( created ) }; !file.IsEmpty() ) {
            GetVideo()->SetMaterialAsset( file );
        }
    }

    auto VideoViewerPanel::DrawMaterial() -> void {
        auto *video{ GetVideo() };
        auto *screen{ GetScreen() };

        if ( !screen ) {
            return;
        }

        const auto &settings{ screen->GetMaterial().GetSettings() };

        // Only for this panel until it is saved.
        if ( const auto kind{ DrawScreenKinds( settings, mStrip.GetPictures() ) }; kind != material::VideoMaterialPreset::eCount ) {
            screen->GetMaterial().Edit() = MakeScreenKind( kind, settings.mScreenAspect );
        }

        ImGui::Spacing();
        imgui::widget::ReadOnlyField( "##Material", video->GetMaterialAsset().GetFilename(), MKT_LOC( "video_material_default" ).c_str() );
        imgui::widget::TooltipText( video->GetMaterialAsset().IsEmpty() ? MKT_LOC( "video_viewer_material_help" ) : eastl::string{ video->GetMaterialAsset().GetC_Str() } );

        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( "CONTENT_BROWSER_TEXT_MATERIAL" ) } ) {
                if ( const filesystem::Path dropped{ static_cast<const char *>( payload->Data ) }; IsVideoMaterialFile( dropped ) ) {
                    screen->GetMaterial().ClearOverride();
                    video->SetMaterialAsset( dropped );
                }
            }

            ImGui::EndDragDropTarget();
        }

        if ( ImGui::Button( MKT_LOC( "video_viewer_create_material" ).c_str() ) ) {
            SaveMaterial();
        }

        ImGui::SameLine();

        if ( ImGui::Button( MKT_LOC( "video_viewer_clear_material" ).c_str() ) ) {
            screen->GetMaterial().ClearOverride();
            video->SetMaterialAsset( {} );
        }

        ImGui::PushStyleColor( ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );
        ImGui::TextWrapped( "%s", MKT_LOC( "video_viewer_material_help" ).c_str() );
        ImGui::PopStyleColor();
    }

    auto VideoViewerPanel::DrawSide() -> void {
        const auto clip{ GetClip() };
        imgui::widget::ReadOnlyField( "##Name", mClip.GetFilename() );
        imgui::widget::TooltipText( mClip.GetC_Str() );
        ImGui::PushStyleColor( ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );
        imgui::widget::FittedText( clip ? DescribeVideo( *clip ).c_str() : MKT_LOC( "inspector_video_loading" ).c_str() );
        ImGui::PopStyleColor();
        ImGui::Spacing();
        ImGui::BeginDisabled( !mState->mActiveScene || mState->mRuntimeActive );

        if ( imgui::widget::AccentButton( MKT_LOC( "video_viewer_add_to_scene" ).c_str(), { ImGui::GetContentRegionAvail().x, 0.0f } ) ) {
            AddToScene();
        }

        ImGui::EndDisabled();

        if ( imgui::widget::Section( "video_viewer_screen", true ) ) {
            DrawMaterial();
        }

        if ( imgui::widget::Section( "video_viewer_details", true ) ) {
            DrawFile();
        }
    }

    // =================================================
    // Scene

    auto VideoViewerPanel::AddToScene() -> void {
        auto *video{ GetVideo() };
        auto &scene{ *mState->mActiveScene };

        try {
            // Meshes that existed before, so the screen's own mesh node can be found after.
            ankerl::unordered_dense::set<entt::entity> existing{};

            for ( const auto entity: scene.GetRegistry().view<scene::MeshComponent>() ) {
                existing.insert( entity );
            }

            const auto model{ asset::AssetRegistryService::Get()->LoadNow<asset::Model>( filesystem::Path{ GetEditorPaths().mPreviews / kScreenModel } ).Get() };
            auto *actor{ scene.CreateActor( scene::ActorCreateInfo{
                .mName = string::Format( "Screen ({})", eastl::string{ mClip.GetStem() }.c_str() ),
                .mModel = model,
                .mEntityType = scene::ActorType::eMesh,
            } ) };

            if ( !actor ) {
                return;
            }

            // The video goes on the mesh node, whether the model made it the root or a child.
            auto target{ actor->Get() };

            if ( !scene.GetRegistry().all_of<scene::MeshComponent>( target ) ) {
                for ( const auto entity: scene.GetRegistry().view<scene::MeshComponent>() ) {
                    if ( !existing.contains( entity ) ) {
                        target = entity;
                        break;
                    }
                }
            }

            auto &component{ scene.GetRegistry().emplace_or_replace<scene::VideoComponent>( target ) };
            component.SetClip( asset::AssetRef<asset::VideoClip>{ mClip } );
            component.SetMaterialAsset( video->GetMaterialAsset() );

            RecordCreatedActor( *mState, *actor );
            mState->SelectEntity( actor );
        } catch ( const std::exception &error ) {
            MKT_CORE_LOGGER_ERROR( "Video viewer: cannot add the screen: {}", error.what() );
        }
    }

    auto VideoViewerPanel::OnRender( const float timeStep ) -> void {
        MKT_BEGIN_PROFILER();

        if ( const auto requested{ mState->mOpen.mVideo.Take() } ) {
            mPanelIsVisible = true;
            Open( *requested );
            ImGui::SetNextWindowFocus();
        }

        if ( !mPanelIsVisible ) {
            // Closing the viewer stops its playback and sound.
            if ( mWorld ) {
                Close();
                mClip = {};
            }

            return;
        }

        ImGui::SetNextWindowSize( { 1180.0f, 760.0f }, ImGuiCond_FirstUseEver );
        const auto fontSize{ ImGui::GetFontSize() };
        const ImVec2 padding{ fontSize * kPadding, fontSize * kPadding };
        ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2{} );
        const bool isOpen{ imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible ) };
        ImGui::PopStyleVar();

        if ( !isOpen ) {
            ImGui::End();
            return;
        }

        mPanelIsHovered = ImGui::IsWindowHovered( ImGuiHoveredFlags_ChildWindows );
        mPanelIsFocused = ImGui::IsWindowFocused( ImGuiFocusedFlags_ChildWindows );

        if ( mClip.IsEmpty() || !EnsureWorld() ) {
            ImGui::SetCursorPos( { ImGui::GetCursorPosX() + padding.x, ImGui::GetCursorPosY() + padding.y } );
            ImGui::TextDisabled( "%s", MKT_LOC( "video_viewer_empty" ).c_str() );
            ImGui::End();
            return;
        }

        // The side comes below where both don't fit beside each other.
        const auto width{ ImGui::GetContentRegionAvail().x };
        const bool isNarrow{ width < fontSize * kNarrowWidth };
        ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, padding );
        const bool isVisible{ ImGui::BeginChild( "Video", { isNarrow ? 0.0f : width - fontSize * kSideWidth, 0.0f }, ImGuiChildFlags_AlwaysUseWindowPadding ) };
        ImGui::PopStyleVar();

        if ( isVisible ) {
            DrawViews();
            const auto available{ ImGui::GetContentRegionAvail() };
            const auto below{ fontSize * kStripHeight + ImGui::GetFrameHeightWithSpacing() * 2.0f + ImGui::GetStyle().ItemSpacing.y };
            const auto height{ isNarrow ? available.x * 9.0f / 16.0f : available.y - below };
            DrawPicture( timeStep, { available.x, glm::max( height, fontSize * kShortestPicture ) } );
            DrawControls();

            if ( isNarrow ) {
                ImGui::Separator();
                DrawSide();
            }
        }

        ImGui::EndChild();

        if ( !isNarrow ) {
            ImGui::SameLine( 0.0f, 0.0f );

            if ( imgui::widget::BeginStrip( "Side", {}, padding ) ) {
                DrawSide();
            }

            ImGui::EndChild();
        }

        ImGui::End();
    }
}// namespace mikoto::editor
