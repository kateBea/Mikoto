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

#include <glm/glm.hpp>

#include <Audio/AudioService.hh>

#include <Logging/Logger.hh>

#include <Renderer/Core/RenderSystem.hh>

#include <Scene/Components/VideoScreen.hh>

namespace mikoto::scene {

    auto VideoScreen::Update( const VideoComponent &video, core::f64 timeStep, bool preview, bool active, const core::float3 &position ) -> void {
        FollowMaterial( video );
        const auto clipID{ static_cast<core::u64>( video.GetClip().GetID() ) };

        if ( !active || !clipID ) {
            ReleasePlayback();
            return;
        }

        auto *renderer{ renderer::RenderSystem::GetPtr() };

        if ( !renderer || !renderer->GetGpuDevice() ) {
            return;
        }

        if ( !mPlayback || mPlayback->IsPreview() != preview || mClipID != clipID ) {
            ReleasePlayback();

            auto *audio{ audio::AudioService::GetPtr() };
            mPlayback = mediaplayer::VideoPlaybackHandle::New( mediaplayer::VideoPlaybackDescription{
                .mAsset = asset::AssetRegistryService::Get()->Load<asset::VideoClip>( video.GetClip() ),
                .mSettings = video.GetPlaybackSettings(),
                .mAudioDevice = audio ? audio->GetDevice() : nullptr,
                .mPreview = preview,
            } );
            mPlayer = mediaplayer::VideoPlayerHandle::New( *renderer->GetGpuDevice(), mPlayback, &renderer->GetVideoBitstreams() );
            mClipID = clipID;
        }
        else if ( mRevision != video.GetRevision() ) {
            mPlayback->SetSettings( video.GetPlaybackSettings() );
        }

        mRevision = video.GetRevision();
        mPlayback->SetPosition( position );
        mPlayback->Update( timeStep );

        // The picture fades in once a frame is shown and out when the video stops.
        const auto state{ mPlayback->GetState() };
        const bool showing{ mPlayer->GetCurrentFrame() && ( state == mediaplayer::PlaybackState::ePlaying || state == mediaplayer::PlaybackState::ePaused ||
                                                            GetMaterial().mOffState != material::VideoOffState::eOffColor ) };
        const auto fadeSeconds{ GetMaterial().mFadeSeconds };
        const auto step{ fadeSeconds > 0.0f ? static_cast<core::f32>( timeStep ) / fadeSeconds : 1.0f };
        mFade = glm::clamp( mFade + ( showing ? step : -step ), 0.0f, 1.0f );
    }

    auto VideoScreen::ReleasePlayback() -> void {
        mPlayer.Reset();
        mPlayback.Reset();
        mFade = 0.0f;
    }

    auto VideoScreen::ClearMaterialOverride() -> void {
        mMaterialOverride.reset();
    }

    auto VideoScreen::EditMaterial() -> material::VideoMaterialDescription & {
        if ( !mMaterialOverride ) {
            mMaterialOverride = GetMaterial();
        }

        return *mMaterialOverride;
    }

    auto VideoScreen::FollowMaterial( const VideoComponent &video ) -> void {
        if ( mMaterialAsset == video.GetMaterialAsset() ) {
            return;
        }

        mMaterialAsset = video.GetMaterialAsset();
        mMaterialRequest = {};
        mMaterial = {};
        mMaterialOverride.reset();

        if ( mMaterialAsset.IsEmpty() ) {
            return;
        }

        mMaterialRequest = asset::AssetRegistryService::Get()->LoadNow<asset::Material>( mMaterialAsset );
        const auto resource{ mMaterialRequest.GetResource() };

        if ( dynamic_cast<const material::VideoMaterial *>( resource.GetPtr() ) ) {
            mMaterial = resource.As<material::VideoMaterial>();
        }
        else {
            MKT_CORE_LOGGER_WARN( "'{}' is not a video material; the screen uses the default.", mMaterialAsset.GetC_Str() );
        }
    }

    auto VideoScreen::GetPlayback() const -> mediaplayer::VideoPlaybackHandle {
        return mPlayback;
    }

    auto VideoScreen::GetPlayer() const -> mediaplayer::VideoPlayerHandle {
        return mPlayer;
    }

    auto VideoScreen::GetFade() const -> core::f32 {
        return mFade;
    }

    auto VideoScreen::GetMaterial() const -> const material::VideoMaterialDescription & {
        static const material::VideoMaterialDescription kDefault{};
        return mMaterialOverride ? *mMaterialOverride : mMaterial ? mMaterial->GetSettings() : kDefault;
    }

    auto VideoScreen::GetMaterialResource() const -> material::VideoMaterialHandle {
        return mMaterial;
    }
}// namespace mikoto::scene
