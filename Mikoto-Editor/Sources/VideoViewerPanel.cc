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

#include <Filesystem/FileSystem.hh>

#include <Logging/Logger.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>

#include <Material/VideoMaterial.hh>

#include <Scene/Components/VideoScreen.hh>
#include <Scene/Actor.hh>
#include <Scene/Component.hh>

#include <Text/LocalizationService.hh>

#include <Application/EditorPaths.hh>
#include <Application/EditorState.hh>
#include <Application/PropertyWidgets.hh>
#include <Application/RendererTools.hh>
#include <Application/SceneUndo.hh>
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
    static constexpr f32 kSecondsPerMinute{ 60.0f };

    static auto GetStateKey( PlaybackState state ) -> cstr {
        switch ( state ) {
            case PlaybackState::ePlaying: return "inspector_playing";
            case PlaybackState::ePaused: return "inspector_paused";
            case PlaybackState::eEnded: return "inspector_video_ended";
            case PlaybackState::eLoading: return "inspector_video_loading";
            default: return "inspector_stopped";
        }
    }

    static auto GetTransferName( u32 transfer ) -> cstr {
        switch ( transfer ) {
            case 1: return "BT.709";
            case 6: return "BT.601";
            case 13: return "sRGB";
            case 14:
            case 15: return "BT.2020";
            case 16: return "PQ ( HDR )";
            case 18: return "HLG ( HDR )";
            default: return "BT.709 ( assumed )";
        }
    }

    static auto GetMatrixName( u32 matrix ) -> cstr {
        switch ( matrix ) {
            case 5:
            case 6: return "BT.601";
            case 9: return "BT.2020";
            default: return "BT.709";
        }
    }

    // The playback speeds the slider offers ( the media clock accepts 0.25 to 4 ).
    static constexpr f32 kMinSpeed{ 0.25f };
    static constexpr f32 kMaxSpeed{ 4.0f };

    // Chooses among the clip's sound tracks by language; hidden for a clip with one track or none.
    static auto DrawAudioTrackCombo( const core::Ref<asset::VideoClip> &clip, mediaplayer::PlaybackSettings &settings ) -> bool {
        const auto tracks{ clip ? eastl::span<const mediaplayer::AudioTrackInfo>{ clip->GetInfo().mAudioTracks.data(), clip->GetInfo().mAudioTracks.size() }
                                : eastl::span<const mediaplayer::AudioTrackInfo>{} };

        if ( tracks.size() < 2 ) {
            return false;
        }

        const auto selected{ settings.mAudioTrack < tracks.size() ? settings.mAudioTrack : 0u };
        const auto label{ [&]( u32 index ) { return string::Format( "{} ( {} )", index + 1, tracks[index].mLanguage.c_str() ); } };
        bool changed{};
        ImGui::SameLine();
        ImGui::SetNextItemWidth( ImGui::GetFontSize() * 7 );

        if ( ImGui::BeginCombo( "##ViewerAudioTrack", label( selected ).c_str() ) ) {
            for ( u32 index{}; index < tracks.size(); ++index ) {
                if ( ImGui::Selectable( label( index ).c_str(), index == selected ) ) {
                    settings.mAudioTrack = index;
                    changed = true;
                }
            }

            ImGui::EndCombo();
        }

        return changed;
    }

    static auto FormatTimecode( f64 seconds ) -> eastl::string {
        const auto minutes{ static_cast<i32>( seconds / kSecondsPerMinute ) };
        return string::Format( "{:02}:{:06.3f}", minutes, seconds - minutes * kSecondsPerMinute );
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

    auto VideoViewerPanel::GetScreen() const -> const scene::VideoScreen * {
        return mWorld && mScreen != entt::null ? mWorld->GetRegistry().try_get<scene::VideoScreen>( mScreen ) : nullptr;
    }

    auto VideoViewerPanel::Open( const filesystem::Path &clip ) -> void {
        if ( !EnsureWorld() ) {
            return;
        }

        mClip = clip;
        auto *video{ GetVideo() };
        const auto *screen{ GetScreen() };

        // The viewer plays the soundtrack as is, not from the screen's position.
        mediaplayer::PlaybackSettings settings{ video->GetPlaybackSettings() };
        settings.mAudio.mSpatialized = false;
        video->SetPlaybackSettings( settings );
        video->SetClip( asset::AssetRef<asset::VideoClip>{ clip } );
    }

    auto VideoViewerPanel::DrawControls() -> void {
        auto *video{ GetVideo() };
        const auto *screen{ GetScreen() };
        auto playback{ screen ? screen->GetPlayback() : mediaplayer::VideoPlaybackHandle{} };
        const auto clip{ playback ? playback->GetClip() : core::Ref<asset::VideoClip>{} };
        const bool ready{ clip && playback->GetState() != PlaybackState::eFailed };
        const auto state{ playback ? playback->GetState() : PlaybackState::eLoading };

        const auto samples{ clip ? clip->GetSamples( mediaplayer::TrackKind::eVideo ).size() : 0 };
        const auto duration{ clip ? clip->GetInfo().mDurationSeconds : 0.0 };
        const auto frameSeconds{ samples && duration > 0 ? duration / samples : kDefaultFrameSeconds };

        ImGui::BeginDisabled( !ready );

        if ( state == PlaybackState::ePlaying ) {
            if ( ImGui::Button( ICON_MD_PAUSE ) ) {
                playback->Pause();
            }
        }
        else if ( ImGui::Button( ICON_MD_PLAY_ARROW ) ) {
            playback->Play();
        }

        ImGui::SameLine();

        if ( ImGui::Button( ICON_MD_STOP ) ) {
            playback->Stop();
        }

        // Stepping pauses, then moves by one frame of the clip's average rate.
        ImGui::SameLine();

        if ( ImGui::Button( ICON_MD_SKIP_PREVIOUS ) ) {
            playback->Pause();
            playback->Seek( glm::max( 0.0, playback->GetTimeSeconds() - frameSeconds ) );
        }

        ImGui::SameLine();

        if ( ImGui::Button( ICON_MD_SKIP_NEXT ) ) {
            playback->Pause();
            playback->Seek( glm::min( duration, playback->GetTimeSeconds() + frameSeconds ) );
        }

        ImGui::EndDisabled();

        if ( video ) {
            auto settings{ video->GetPlaybackSettings() };
            bool changed{};
            ImGui::SameLine();
            changed |= DrawInlineSwitch( MKT_LOC( "inspector_loop" ), settings.mLooping );
            ImGui::SameLine();
            changed |= DrawInlineSwitch( MKT_LOC( "video_viewer_sound" ), settings.mAudioEnabled );

            if ( settings.mAudioEnabled ) {
                ImGui::SameLine();
                ImGui::SetNextItemWidth( ImGui::GetFontSize() * 8 );
                changed |= ImGui::SliderFloat( "##ViewerVolume", &settings.mAudio.mVolume, 0.0f, 2.0f, "%.2f" );
            }

            ImGui::SameLine();
            ImGui::SetNextItemWidth( ImGui::GetFontSize() * 6 );
            changed |= ImGui::SliderFloat( "##ViewerSpeed", &settings.mSpeed, kMinSpeed, kMaxSpeed, "%.2fx" );
            changed |= DrawAudioTrackCombo( clip, settings );

            if ( changed ) {
                video->SetPlaybackSettings( settings );
            }
        }

        auto cursor{ playback ? playback->GetTimeSeconds() : 0.0 };
        ImGui::BeginDisabled( !ready );

        if ( imgui::widget::MediaTimeline( "##ViewerTimeline", cursor, ready ? duration : 0.0 ) ) {
            playback->Seek( cursor );
        }

        ImGui::EndDisabled();
        // The exact position, to the millisecond, for frame-accurate notes.
        ImGui::TextDisabled( "%s  %s", FormatTimecode( cursor ).c_str(), MKT_LOC( GetStateKey( state ) ).c_str() );

        ImGui::SameLine();

        if ( ImGui::SmallButton( MKT_LOC( "video_viewer_copy_timecode" ).c_str() ) ) {
            ImGui::SetClipboardText( FormatTimecode( cursor ).c_str() );
        }

        if ( playback && playback->GetState() == PlaybackState::eFailed ) {
            ImGui::TextWrapped( "%s", playback->GetError().c_str() );
        }
    }

    auto VideoViewerPanel::DrawPicture( f32 timeStep ) -> void {
        const auto *screen{ GetScreen() };

        ImGui::RadioButton( MKT_LOC( "video_viewer_on_screen" ).c_str(), reinterpret_cast<int *>( &mView ), static_cast<int>( View::eScreen ) );
        ImGui::SameLine();
        ImGui::RadioButton( MKT_LOC( "video_viewer_frame" ).c_str(), reinterpret_cast<int *>( &mView ), static_cast<int>( View::eFrame ) );
        ImGui::SameLine();
        ImGui::RadioButton( MKT_LOC( "video_viewer_side_by_side" ).c_str(), reinterpret_cast<int *>( &mView ), static_cast<int>( View::eSideBySide ) );

        if ( mView != View::eFrame ) {
            ImGui::SameLine();
            ImGui::SetNextItemWidth( ImGui::GetFontSize() * 8 );
            ImGui::SliderFloat( "##ViewerExposure", &mExposure, -6.0f, 6.0f, "EV %.1f" );
        }

        const auto available{ ImGui::GetContentRegionAvail() };
        const auto height{ glm::max( available.y * 0.6f, ImGui::GetFontSize() * 8 ) };
        const bool both{ mView == View::eSideBySide };
        const ImVec2 size{ both ? available.x * 0.5f - ImGui::GetStyle().ItemSpacing.x : available.x, height };

        // The world advances the playback and composes the frame every time it renders.
        mCamera.SetViewportSize( glm::max( size.x, 1.0f ), glm::max( size.y, 1.0f ) );
        mCamera.LookAt( { 0.0f, 0.0f, kCameraDistance }, {} );
        auto look{ kDefaultViewLook };
        look.mClearFlags = scene::CameraClearFlags::eClearColor;
        mCamera.SetLook( look );
        mCamera.SetExposureSettings( scene::MakePreviewExposure( std::exp2( mExposure ) ) );

        mWorld->Update( timeStep );
        mRenderer->PrepareView( { .mWorld = mWorld.get(), .mCamera = &mCamera } );
        mRenderer->Render();

        if ( mView != View::eFrame ) {
            if ( const auto image{ mRenderer->GetFinalImage() } ) {
                imgui::widget::Image( image, size );
            }

            if ( both ) {
                ImGui::SameLine();
            }
        }

        if ( mView != View::eScreen ) {
            const auto player{ screen ? screen->GetPlayer() : mediaplayer::VideoPlayerHandle{} };

            if ( player && player->GetPicture()->HasPicture() ) {
                // Fit the composed frame inside the area, keeping its aspect.
                const auto frame{ player->GetPicture()->GetTexture() };
                const auto aspect{ static_cast<f32>( frame->GetWidth() ) / static_cast<f32>( frame->GetHeight() ) };
                const ImVec2 fitted{ glm::min( size.x, size.y * aspect ), glm::min( size.y, size.x / aspect ) };
                imgui::widget::Image( frame, fitted );
            }
            else {
                ImGui::Dummy( size );
            }
        }
    }

    auto VideoViewerPanel::DrawDetails() -> void {
        const auto *screen{ GetScreen() };
        const auto playback{ screen ? screen->GetPlayback() : mediaplayer::VideoPlaybackHandle{} };
        const auto clip{ playback ? playback->GetClip() : core::Ref<asset::VideoClip>{} };

        if ( !clip || !ImGui::CollapsingHeader( MKT_LOC( "video_viewer_details" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
            return;
        }

        const auto &info{ clip->GetInfo() };
        const auto samples{ clip->GetSamples( mediaplayer::TrackKind::eVideo ).size() };
        const auto rate{ info.mDurationSeconds > 0 ? samples / info.mDurationSeconds : 0.0 };
        // The resident bytes are the compressed file ( plus its small sample table ).
        const auto bytes{ clip->GetResidentMemoryUsage().mCpuBytes };
        const auto bitrate{ info.mDurationSeconds > 0 ? bytes * 8.0 / info.mDurationSeconds / 1.0e6 : 0.0 };

        ImGui::TextUnformatted( clip->GetPath().GetFilename().data() );
        ImGui::Text( "H.264  %u x %u  %.3f fps  %.2f Mbit/s", info.mVideo.mWidth, info.mVideo.mHeight, rate, bitrate );
        ImGui::Text( "%s  %s  %s", GetMatrixName( info.mVideo.mMatrixCoefficients ), GetTransferName( info.mVideo.mTransferCharacteristics ),
            info.mVideo.mFullRange ? MKT_LOC( "video_viewer_full_range" ).c_str() : MKT_LOC( "video_viewer_limited_range" ).c_str() );

        for ( const auto &track: info.mAudioTracks ) {
            ImGui::Text( "%s  %u Hz  %u ch  %s", track.mCodec == mediaplayer::AudioCodec::eAac ? "AAC" : "?", track.mSampleRate, track.mChannels, track.mLanguage.c_str() );
        }

        if ( info.mAudioTracks.empty() ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "video_viewer_no_audio" ).c_str() );
        }

        if ( const auto player{ screen->GetPlayer() } ) {
            ImGui::TextDisabled( "%s: %llu", MKT_LOC( "video_viewer_skipped" ).c_str(), static_cast<unsigned long long>( player->GetSkippedPictureCount() ) );
        }
    }

    auto VideoViewerPanel::DrawMaterial() -> void {
        auto *video{ GetVideo() };
        const auto *screen{ GetScreen() };

        if ( !video || !ImGui::CollapsingHeader( MKT_LOC( "video_material" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
            return;
        }

        eastl::string path{ video->GetMaterialAsset().GetC_Str() };
        ImGui::SetNextItemWidth( -FLT_MIN );
        ImGui::InputTextWithHint( "##ViewerMaterial", MKT_LOC( "video_material_default" ).c_str(), path.data(), path.size() + 1, ImGuiInputTextFlags_ReadOnly );

        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( "CONTENT_BROWSER_TEXT_MATERIAL" ) } ) {
                const filesystem::Path file{ static_cast<const char *>( payload->Data ) };

                if ( IsVideoMaterialFile( file ) ) {
                    video->SetMaterialAsset( file );
                }
            }

            ImGui::EndDragDropTarget();
        }

        if ( ImGui::Button( MKT_LOC( "video_viewer_create_material" ).c_str() ) ) {
            // Start from the material in use, shaped like the clip so it fills a matching screen.
            const auto current{ screen ? screen->GetMaterial().GetResource() : material::VideoMaterialHandle{} };
            material::VideoMaterial created{ current ? material::VideoMaterial{ *current } : material::VideoMaterial{ "Video", screen ? screen->GetMaterial().GetSettings() : material::VideoMaterialDescription{} } };
            auto settings{ created.GetAuthored() };
            const auto playback{ screen ? screen->GetPlayback() : mediaplayer::VideoPlaybackHandle{} };

            if ( const auto clip{ playback ? playback->GetClip() : core::Ref<asset::VideoClip>{} } ) {
                const auto &info{ clip->GetInfo().mVideo };
                settings.mScreenAspect = info.mHeight ? static_cast<f32>( info.mWidth ) / static_cast<f32>( info.mHeight ) : settings.mScreenAspect;
            }

            created.SetAuthored( settings );

            if ( const auto file{ SaveVideoMaterialAs( created ) }; !file.IsEmpty() ) {
                video->SetMaterialAsset( file );
            }
        }

        ImGui::SameLine();

        if ( ImGui::Button( MKT_LOC( "video_viewer_clear_material" ).c_str() ) ) {
            video->SetMaterialAsset( {} );
        }

        ImGui::SameLine();
        ImGui::BeginDisabled( !mState || !mState->mActiveScene || mState->mRuntimeActive );

        if ( ImGui::Button( MKT_LOC( "video_viewer_add_to_scene" ).c_str() ) ) {
            AddToScene();
        }

        ImGui::EndDisabled();
    }

    auto VideoViewerPanel::AddToScene() -> void {
        auto *video{ GetVideo() };
        const auto *screen{ GetScreen() };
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

        if ( !imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible ) ) {
            ImGui::End();
            return;
        }

        mPanelIsHovered = ImGui::IsWindowHovered( ImGuiHoveredFlags_ChildWindows );
        mPanelIsFocused = ImGui::IsWindowFocused( ImGuiFocusedFlags_ChildWindows );

        if ( mClip.IsEmpty() || !EnsureWorld() ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "video_viewer_empty" ).c_str() );
            ImGui::End();
            return;
        }

        DrawControls();
        DrawPicture( timeStep );
        DrawDetails();
        DrawMaterial();

        ImGui::End();
    }
}// namespace mikoto::editor
