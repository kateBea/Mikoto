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

#include <exception>

#include <EASTL/array.h>

#include <Assets/ImageProcessing.hh>

#include <Core/String.hh>

#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Logging/Logger.hh>

#include <Math/Math.hh>

#include <MediaPlayer/Video/VideoPreview.hh>

#include <Text/LocalizationService.hh>

#include <Threading/TaskService.hh>

#include <Application/SoundViews.hh>
#include <Application/VideoViews.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using mediaplayer::PlaybackState;

    static constexpr u32 kPictureCount{ 16 };
    static constexpr u32 kPictureHeight{ 96 };
    static constexpr u32 kSoundPieces{ 2048 };

    // How much of the strip's height the sound takes.
    static constexpr f32 kSoundShare{ 0.35f };

    // In font sizes.
    static constexpr f32 kRounding{ 0.3f };
    static constexpr f32 kScreenWidth{ 6.0f };

    static constexpr f64 kSecondsPerMinute{ 60.0 };

    // =================================================
    // Strip

    VideoStrip::~VideoStrip() {
        Reset();
    }

    auto VideoStrip::Reset() -> void {
        for ( auto *load: { &mPictureLoad, &mSoundLoad } ) {
            if ( *load ) {
                ( *load )->mIsWanted = false;
                load->reset();
            }
        }

        mClip = {};
        mPictures = {};
        mSound = {};
    }

    auto VideoStrip::GetPictures() const -> const renderer::rhi::TextureHandle & {
        return mPictures;
    }

    auto VideoStrip::GetPicturePart( const f32 share ) -> Part {
        const auto picture{ glm::min( glm::floor( glm::clamp( share, 0.0f, 1.0f ) * kPictureCount ), as<f32>( kPictureCount - 1 ) ) };
        return {
            .mMinimum = { picture / kPictureCount, 0.0f },
            .mMaximum = { ( picture + 1.0f ) / kPictureCount, 1.0f },
        };
    }

    auto VideoStrip::RequestPictures() -> void {
        mPictureLoad = eastl::make_shared<Load>();

        threading::TaskService::Get()->ExecuteWorkerTask( [load = mPictureLoad, clip = mClip] {
            asset::ImageHandle pictures{};

            try {
                pictures = load->mIsWanted ? mediaplayer::DecodeVideoStrip( *clip, kPictureCount, kPictureHeight ) : asset::ImageHandle{};
            } catch ( const std::exception &error ) {
                MKT_CORE_LOGGER_WARN( "No pictures of '{}': {}", clip->GetPath().GetC_Str(), error.what() );
            }

            const std::lock_guard lock{ load->mMutex };
            load->mPictures = eastl::move( pictures );
            load->mHasPictures = true;
        } );
    }

    auto VideoStrip::RequestSound() -> void {
        if ( mSoundLoad ) {
            mSoundLoad->mIsWanted = false;
            mSoundLoad.reset();
        }

        mSound = {};

        if ( mTrack >= mClip->GetInfo().mAudioTracks.size() ) {
            return;
        }

        mSoundLoad = eastl::make_shared<Load>();

        threading::TaskService::Get()->ExecuteWorkerTask( [load = mSoundLoad, clip = mClip, track = mTrack] {
            audio::Waveform sound{};

            try {
                sound = mediaplayer::ReadVideoWaveform( *clip, track, kSoundPieces, [&] { return load->mIsWanted.load(); } );
            } catch ( const std::exception &error ) {
                MKT_CORE_LOGGER_WARN( "No waveform of '{}': {}", clip->GetPath().GetC_Str(), error.what() );
            }

            const std::lock_guard lock{ load->mMutex };
            load->mSound = eastl::move( sound );
            load->mHasSound = true;
        } );
    }

    auto VideoStrip::TakeResults( renderer::rhi::IGpuDevice &device ) -> void {
        if ( mSoundLoad ) {
            const auto load{ mSoundLoad };
            const std::lock_guard lock{ load->mMutex };

            if ( load->mHasSound ) {
                mSound = eastl::move( load->mSound );
                mSoundLoad.reset();
            }
        }

        if ( !mPictureLoad ) {
            return;
        }

        asset::ImageHandle pictures{};

        {
            const auto load{ mPictureLoad };
            const std::lock_guard lock{ load->mMutex };

            if ( !load->mHasPictures ) {
                return;
            }

            pictures = eastl::move( load->mPictures );
            mPictureLoad.reset();
        }

        if ( pictures ) {
            try {
                mPictures = device.CreateTexture( asset::DescribeTexture( *pictures ).SetUsage( renderer::rhi::TextureUsageFlagsBits::ShaderResource ) );
            } catch ( const std::exception &error ) {
                MKT_CORE_LOGGER_ERROR( "The pictures of a video can't be shown: {}", error.what() );
            }
        }
    }

    auto VideoStrip::Draw( const cstr id, renderer::rhi::IGpuDevice &device, mediaplayer::VideoPlaybackHandle playback, const u32 track, const ImVec2 &size ) -> void {
        const auto clip{ playback ? playback->GetClip() : core::Ref<asset::VideoClip>{} };

        if ( clip != mClip ) {
            Reset();
            mClip = clip;
            mTrack = track;

            if ( mClip ) {
                RequestPictures();
                RequestSound();
            }
        }
        else if ( mClip && track != mTrack ) {
            mTrack = track;
            RequestSound();
        }

        TakeResults( device );

        const auto minimum{ ImGui::GetCursorScreenPos() };
        const ImVec2 maximum{ minimum.x + size.x, minimum.y + size.y };
        const auto duration{ clip ? clip->GetInfo().mDurationSeconds : 0.0 };
        const bool hasSound{ clip && !clip->GetInfo().mAudioTracks.empty() };
        const auto picturesEnd{ maximum.y - ( hasSound ? size.y * kSoundShare : 0.0f ) };
        const auto rounding{ ImGui::GetFontSize() * kRounding };
        ImGui::InvisibleButton( id, size );

        if ( duration > 0.0 ) {
            if ( ImGui::IsItemHovered() || ImGui::IsItemActive() ) {
                ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
                const auto share{ glm::clamp( ( ImGui::GetMousePos().x - minimum.x ) / size.x, 0.0f, 1.0f ) };
                ImGui::SetTooltip( "%s", FormatTimecode( share * duration ).c_str() );

                if ( ImGui::IsItemActive() ) {
                    playback->Seek( share * duration );
                }
            }
        }

        auto *draw{ ImGui::GetWindowDrawList() };
        draw->AddRectFilled( minimum, maximum, ImGui::GetColorU32( ImGuiCol_FrameBg ), rounding );

        if ( mPictures ) {
            // As many as fit in their own shape, each from the time it stands at.
            const auto pictureWidth{ ( picturesEnd - minimum.y ) * as<f32>( mPictures->GetWidth() ) / as<f32>( kPictureCount * mPictures->GetHeight() ) };
            const auto texture{ imgui::ImGuiService::Get()->GetTextureID( mPictures ) };
            draw->PushClipRect( minimum, maximum, true );

            for ( auto x{ minimum.x }; x < maximum.x; x += pictureWidth ) {
                const auto part{ GetPicturePart( ( x + pictureWidth * 0.5f - minimum.x ) / size.x ) };
                draw->AddImage( texture, { x, minimum.y }, { x + pictureWidth, picturesEnd }, part.mMinimum, part.mMaximum );
            }

            draw->PopClipRect();
        }

        const auto share{ duration > 0.0 ? as<f32>( glm::clamp( playback->GetTimeSeconds() / duration, 0.0, 1.0 ) ) : 0.0f };

        if ( !mSound.mRanges.empty() ) {
            DrawWaveformBars( mSound.mRanges, mSound.mPeak, { minimum.x, picturesEnd }, maximum, share );
        }

        if ( duration > 0.0 ) {
            const auto x{ minimum.x + share * size.x };
            draw->AddLine( { x, minimum.y }, { x, maximum.y }, imgui::GetColorU32( imgui::ThemeColor::eAccent ), 2.0f );
        }
    }

    // =================================================
    // Texts

    auto GetPlaybackStateKey( const PlaybackState state ) -> cstr {
        switch ( state ) {
            case PlaybackState::ePlaying: return "inspector_playing";
            case PlaybackState::ePaused: return "inspector_paused";
            case PlaybackState::eEnded: return "inspector_video_ended";
            case PlaybackState::eLoading: return "inspector_video_loading";
            default: return "inspector_stopped";
        }
    }

    auto FormatTimecode( const f64 seconds ) -> eastl::string {
        const auto minutes{ as<u32>( seconds / kSecondsPerMinute ) };
        return string::Format( "{:02}:{:06.3f}", minutes, seconds - minutes * kSecondsPerMinute );
    }

    auto GetFrameRate( const asset::VideoClip &clip ) -> f64 {
        const auto duration{ clip.GetInfo().mDurationSeconds };
        return duration > 0.0 ? as<f64>( clip.GetSamples( mediaplayer::TrackKind::eVideo ).size() ) / duration : 0.0;
    }

    auto DescribeVideo( const asset::VideoClip &clip ) -> eastl::string {
        const auto &info{ clip.GetInfo() };
        return string::Format( "{} x {}, {:.4g} fps, {:.1f} s", info.mVideo.mWidth, info.mVideo.mHeight, GetFrameRate( clip ), info.mDurationSeconds );
    }

    auto DrawSoundTracks( const cstr id, const asset::VideoClip &clip, u32 &track ) -> bool {
        const auto &tracks{ clip.GetInfo().mAudioTracks };
        const auto getName{ [&]( const u32 index ) { return index < tracks.size() ? string::Format( "{}, {}", index + 1, tracks[index].mLanguage ) : MKT_LOC( "video_viewer_no_audio" ); } };
        const auto before{ track < tracks.size() ? track : 0u };
        auto picked{ before };

        if ( imgui::widget::BeginDropdown( id, getName( before ).c_str() ) ) {
            for ( u32 index{}; index < tracks.size(); ++index ) {
                if ( ImGui::Selectable( getName( index ).c_str(), index == before ) ) {
                    picked = index;
                }
            }

            ImGui::EndCombo();
        }

        if ( picked == before ) {
            return false;
        }

        track = picked;
        return true;
    }

    // =================================================
    // Screens

    auto MakeScreenKind( const material::VideoMaterialPreset preset, const f32 aspect ) -> material::VideoMaterialDescription {
        auto description{ material::MakeVideoMaterialPreset( preset ) };
        description.mScreenAspect = aspect;
        return description;
    }

    // What the look does to the picture, coarser than on a real screen so that it can be told apart.
    static auto DrawLook( const material::VideoDisplayLook look, const ImVec2 &minimum, const ImVec2 &maximum ) -> void {
        static constexpr f32 kFineStep{ 3.0f };
        static constexpr f32 kCoarseStep{ 5.0f };
        static constexpr ImU32 kDark{ IM_COL32( 0, 0, 0, 110 ) };

        auto *draw{ ImGui::GetWindowDrawList() };
        const auto drawRows{ [&]( const f32 step ) {
            for ( auto y{ minimum.y }; y < maximum.y; y += step ) {
                draw->AddLine( { minimum.x, y }, { maximum.x, y }, kDark );
            }
        } };
        const auto drawColumns{ [&]( const f32 step ) {
            for ( auto x{ minimum.x }; x < maximum.x; x += step ) {
                draw->AddLine( { x, minimum.y }, { x, maximum.y }, kDark );
            }
        } };

        switch ( look ) {
            case material::VideoDisplayLook::eLcd:
                drawRows( kFineStep );
                drawColumns( kFineStep );
                break;
            case material::VideoDisplayLook::eLedWall:
                drawRows( kCoarseStep );
                drawColumns( kCoarseStep );
                drawRows( kCoarseStep * 0.5f );
                drawColumns( kCoarseStep * 0.5f );
                break;
            case material::VideoDisplayLook::eCrt:
                drawRows( kFineStep );
                break;
            default:
                break;
        }
    }

    auto DrawScreenKinds( const material::VideoMaterialDescription &current, const renderer::rhi::TextureHandle &pictures ) -> material::VideoMaterialPreset {
        using material::VideoMaterialPreset;
        static constexpr auto kCount{ static_cast<usize>( VideoMaterialPreset::eCount ) };
        static constexpr eastl::array<cstr, kCount> kNames{ "video_kind_monitor", "video_kind_television", "video_kind_led", "video_kind_projector", "video_kind_crt" };

        const auto fontSize{ ImGui::GetFontSize() };
        const auto gap{ ImGui::GetStyle().ItemSpacing.x };
        const auto available{ ImGui::GetContentRegionAvail().x };
        const auto columns{ glm::clamp( as<int>( ( available + gap ) / ( fontSize * kScreenWidth + gap ) ), 1, as<int>( kCount ) ) };
        const auto width{ ( available - gap * as<f32>( columns - 1 ) ) / as<f32>( columns ) };
        const auto height{ width * 9.0f / 16.0f };
        const auto part{ VideoStrip::GetPicturePart( 0.5f ) };
        auto *draw{ ImGui::GetWindowDrawList() };
        auto pressed{ VideoMaterialPreset::eCount };

        for ( usize index{}; index < kCount; ++index ) {
            const auto preset{ static_cast<VideoMaterialPreset>( index ) };
            const auto kind{ MakeScreenKind( preset, current.mScreenAspect ) };
            const bool isCurrent{ kind == current };

            if ( index % as<usize>( columns ) != 0 ) {
                ImGui::SameLine( 0.0f, gap );
            }

            ImGui::PushID( as<int>( index ) );
            const auto minimum{ ImGui::GetCursorScreenPos() };
            const ImVec2 maximum{ minimum.x + width, minimum.y + height };

            if ( ImGui::InvisibleButton( "Screen", { width, height + ImGui::GetTextLineHeight() + 4.0f } ) ) {
                pressed = preset;
            }

            const bool isHovered{ ImGui::IsItemHovered() };

            if ( pictures ) {
                draw->AddImageRounded( imgui::ImGuiService::Get()->GetTextureID( pictures ), minimum, maximum, part.mMinimum, part.mMaximum, IM_COL32_WHITE, fontSize * kRounding );
            }
            else {
                draw->AddRectFilled( minimum, maximum, ImGui::GetColorU32( ImGuiCol_Button ), fontSize * kRounding );
            }

            DrawLook( kind.mLook, minimum, maximum );

            if ( isCurrent || isHovered ) {
                draw->AddRect( minimum, maximum, isCurrent ? imgui::GetColorU32( imgui::ThemeColor::eAccent ) : ImGui::GetColorU32( ImGuiCol_TextDisabled ), fontSize * kRounding, ImDrawFlags_None, 2.0f );
            }

            draw->PushClipRect( minimum, { maximum.x, maximum.y + ImGui::GetTextLineHeight() + 4.0f }, true );
            draw->AddText( { minimum.x, maximum.y + 3.0f }, ImGui::GetColorU32( isCurrent ? ImGuiCol_Text : ImGuiCol_TextDisabled ), MKT_LOC( kNames[index] ).c_str() );
            draw->PopClipRect();
            imgui::widget::TooltipText( MKT_LOC( kNames[index] ) );
            ImGui::PopID();
        }

        return pressed;
    }

}// namespace mikoto::editor
