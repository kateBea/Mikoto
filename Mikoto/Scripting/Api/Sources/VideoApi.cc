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

#include <Material/VideoMaterial.hh>

#include <MediaPlayer/Video/VideoPlayback.hh>

#include <Scene/Actor.hh>
#include <Scene/Components/RenderingComponents.hh>
#include <Scene/Components/VideoScreen.hh>

#include <Scripting/Api/ScriptContext.hh>
#include <Scripting/Behaviour/ProjectScripts.hh>

#include "ScriptApiImplementation.g.hh"

// VideoPlayer ( scene::VideoComponent ). Material properties edit the screen's runtime override,
// so a script never rewrites the shared video material. Paths are relative to the project.

namespace mikoto::scripting::api {

    using mediaplayer::PlaybackState;

    // The furthest exposure ( in stops, either way ) and the brightest screen scripts can set.
    static constexpr core::f32 kMaxExposureStops{ 16.0f };
    static constexpr core::f32 kMaxBrightnessNits{ 100000.0f };
    // The playback speeds the media clock accepts.
    static constexpr core::f32 kMinSpeed{ 0.25f };
    static constexpr core::f32 kMaxSpeed{ 4.0f };

    static auto RequireVideo( scene::Actor &self ) -> scene::VideoComponent & {
        if ( !self.HasComponent<scene::VideoComponent>() ) {
            ThrowScriptError( "the actor has no VideoPlayer" );
        }

        return self.GetComponent<scene::VideoComponent>();
    }

    // What the component plays, made here when a script asks before the first update.
    static auto RequireScreen( scene::Actor &self ) -> scene::VideoScreen & {
        const auto &video{ RequireVideo( self ) };
        auto &screen{ self.GetOrEmplace<scene::VideoScreen>() };
        screen.GetMaterial().Follow( video.GetMaterialAsset() );
        return screen;
    }

    // Changes one playback setting and hands the result back to the component.
    template<typename Change>
    static auto ChangeSettings( scene::Actor &self, Change &&change ) -> void {
        auto &video{ RequireVideo( self ) };
        auto settings{ video.GetPlaybackSettings() };
        change( settings );
        video.SetPlaybackSettings( settings );
    }

    auto VideoPlayer::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::VideoComponent>();
    }

    auto VideoPlayer::GetClip( scene::Actor &self ) -> eastl::string {
        const auto &clip{ RequireVideo( self ).GetClip() };
        return clip.GetID() ? ProjectScripts::MakeRelative( clip.GetPath() ) : eastl::string{};
    }

    auto VideoPlayer::SetClip( scene::Actor &self, eastl::string_view value ) -> void {
        RequireVideo( self ).SetClip( value.empty() ? asset::AssetRef<asset::VideoClip>{} : asset::AssetRef<asset::VideoClip>{ ProjectScripts::Resolve( value ) } );
    }

    auto VideoPlayer::GetMaterial( scene::Actor &self ) -> eastl::string {
        const auto &asset{ RequireVideo( self ).GetMaterialAsset() };
        return asset.IsEmpty() ? eastl::string{} : ProjectScripts::MakeRelative( asset );
    }

    auto VideoPlayer::SetMaterial( scene::Actor &self, eastl::string_view value ) -> void {
        RequireVideo( self ).SetMaterialAsset( value.empty() ? filesystem::Path{} : ProjectScripts::Resolve( value ) );
    }

    auto VideoPlayer::GetIsPlaying( scene::Actor &self ) -> bool {
        const auto playback{ RequireScreen( self ).GetPlayback() };
        return playback && playback->GetState() == PlaybackState::ePlaying;
    }

    auto VideoPlayer::GetIsPrepared( scene::Actor &self ) -> bool {
        const auto playback{ RequireScreen( self ).GetPlayback() };
        return playback && playback->GetClip();
    }

    auto VideoPlayer::GetTime( scene::Actor &self ) -> core::f64 {
        const auto playback{ RequireScreen( self ).GetPlayback() };
        return playback ? playback->GetTimeSeconds() : 0.0;
    }

    auto VideoPlayer::SetTime( scene::Actor &self, core::f64 value ) -> void {
        if ( auto playback{ RequireScreen( self ).GetPlayback() } ) {
            playback->Seek( glm::max( value, 0.0 ) );
        }
    }

    auto VideoPlayer::GetLength( scene::Actor &self ) -> core::f64 {
        const auto playback{ RequireScreen( self ).GetPlayback() };
        const auto clip{ playback ? playback->GetClip() : core::Ref<asset::VideoClip>{} };
        return clip ? clip->GetInfo().mDurationSeconds : 0.0;
    }

    auto VideoPlayer::GetIsLooping( scene::Actor &self ) -> bool {
        return RequireVideo( self ).GetPlaybackSettings().mLooping;
    }

    auto VideoPlayer::SetIsLooping( scene::Actor &self, bool value ) -> void {
        ChangeSettings( self, [value]( auto &settings ) { settings.mLooping = value; } );
    }

    auto VideoPlayer::GetPlayOnAwake( scene::Actor &self ) -> bool {
        return RequireVideo( self ).GetPlaybackSettings().mPlayOnStart;
    }

    auto VideoPlayer::SetPlayOnAwake( scene::Actor &self, bool value ) -> void {
        ChangeSettings( self, [value]( auto &settings ) { settings.mPlayOnStart = value; } );
    }

    auto VideoPlayer::GetPlaybackSpeed( scene::Actor &self ) -> core::f32 {
        return RequireVideo( self ).GetPlaybackSettings().mSpeed;
    }

    auto VideoPlayer::SetPlaybackSpeed( scene::Actor &self, core::f32 value ) -> void {
        ChangeSettings( self, [value]( auto &settings ) { settings.mSpeed = glm::clamp( value, kMinSpeed, kMaxSpeed ); } );
    }

    auto VideoPlayer::GetAudioTrack( scene::Actor &self ) -> core::i32 {
        return static_cast<core::i32>( RequireVideo( self ).GetPlaybackSettings().mAudioTrack );
    }

    auto VideoPlayer::SetAudioTrack( scene::Actor &self, core::i32 value ) -> void {
        ChangeSettings( self, [value]( auto &settings ) { settings.mAudioTrack = static_cast<core::u32>( glm::max( value, 0 ) ); } );
    }

    auto VideoPlayer::GetVolume( scene::Actor &self ) -> core::f32 {
        return RequireVideo( self ).GetPlaybackSettings().mAudio.mVolume;
    }

    auto VideoPlayer::SetVolume( scene::Actor &self, core::f32 value ) -> void {
        ChangeSettings( self, [value]( auto &settings ) { settings.mAudio.mVolume = glm::max( value, 0.0f ); } );
    }

    auto VideoPlayer::GetMute( scene::Actor &self ) -> bool {
        return !RequireVideo( self ).GetPlaybackSettings().mAudioEnabled;
    }

    auto VideoPlayer::SetMute( scene::Actor &self, bool value ) -> void {
        ChangeSettings( self, [value]( auto &settings ) { settings.mAudioEnabled = !value; } );
    }

    auto VideoPlayer::GetBrightness( scene::Actor &self ) -> core::f32 {
        return RequireScreen( self ).GetMaterial().GetSettings().mLuminance;
    }

    auto VideoPlayer::SetBrightness( scene::Actor &self, core::f32 value ) -> void {
        RequireScreen( self ).GetMaterial().Edit().mLuminance = glm::clamp( value, 0.0f, kMaxBrightnessNits );
    }

    auto VideoPlayer::GetTint( scene::Actor &self ) -> core::float4 {
        return core::float4{ RequireScreen( self ).GetMaterial().GetSettings().mTint, 1.0f };
    }

    auto VideoPlayer::SetTint( scene::Actor &self, const core::float4 &value ) -> void {
        RequireScreen( self ).GetMaterial().Edit().mTint = glm::max( core::float3{ value }, core::float3{ 0.0f } );
    }

    auto VideoPlayer::GetExposure( scene::Actor &self ) -> core::f32 {
        return RequireScreen( self ).GetMaterial().GetSettings().mExposure;
    }

    auto VideoPlayer::SetExposure( scene::Actor &self, core::f32 value ) -> void {
        RequireScreen( self ).GetMaterial().Edit().mExposure = glm::clamp( value, -kMaxExposureStops, kMaxExposureStops );
    }

    auto VideoPlayer::GetContrast( scene::Actor &self ) -> core::f32 {
        return RequireScreen( self ).GetMaterial().GetSettings().mContrast;
    }

    auto VideoPlayer::SetContrast( scene::Actor &self, core::f32 value ) -> void {
        RequireScreen( self ).GetMaterial().Edit().mContrast = glm::max( value, 0.0f );
    }

    auto VideoPlayer::GetSaturation( scene::Actor &self ) -> core::f32 {
        return RequireScreen( self ).GetMaterial().GetSettings().mSaturation;
    }

    auto VideoPlayer::SetSaturation( scene::Actor &self, core::f32 value ) -> void {
        RequireScreen( self ).GetMaterial().Edit().mSaturation = glm::max( value, 0.0f );
    }

    // The script enum lists the looks in the engine's order.
    auto VideoPlayer::GetLook( scene::Actor &self ) -> VideoDisplayLook {
        return static_cast<VideoDisplayLook>( RequireScreen( self ).GetMaterial().GetSettings().mLook );
    }

    auto VideoPlayer::SetLook( scene::Actor &self, VideoDisplayLook value ) -> void {
        RequireScreen( self ).GetMaterial().Edit().mLook = static_cast<material::VideoDisplayLook>( value );
    }

    auto VideoPlayer::GetLookStrength( scene::Actor &self ) -> core::f32 {
        return RequireScreen( self ).GetMaterial().GetSettings().mLookStrength;
    }

    auto VideoPlayer::SetLookStrength( scene::Actor &self, core::f32 value ) -> void {
        RequireScreen( self ).GetMaterial().Edit().mLookStrength = glm::clamp( value, 0.0f, 1.0f );
    }

    // Before the playback exists ( the clip is still loading ), play and stop decide how it starts.
    auto VideoPlayer::Play( scene::Actor &self ) -> void {
        if ( auto playback{ RequireScreen( self ).GetPlayback() } ) {
            playback->Play();
        }
        else {
            SetPlayOnAwake( self, true );
        }
    }

    auto VideoPlayer::Pause( scene::Actor &self ) -> void {
        if ( auto playback{ RequireScreen( self ).GetPlayback() } ) {
            playback->Pause();
        }
    }

    auto VideoPlayer::Stop( scene::Actor &self ) -> void {
        if ( auto playback{ RequireScreen( self ).GetPlayback() } ) {
            playback->Stop();
        }
        else {
            SetPlayOnAwake( self, false );
        }
    }

    auto VideoPlayer::ResetMaterial( scene::Actor &self ) -> void {
        RequireScreen( self ).GetMaterial().ClearOverride();
    }
}// namespace mikoto::scripting::api
