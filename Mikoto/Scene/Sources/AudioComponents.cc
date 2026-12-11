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

#include <EASTL/memory.h>
#include <EASTL/utility.h>

#include <Assets/AssetRegistryService.hh>

#include <Audio/Utility.hh>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Filesystem/FileService.hh>

#include <Logging/Logger.hh>

#include <Math/Math.hh>

#include <Renderer/Core/RenderSystem.hh>

#include <Scene/Components/AudioComponents.hh>
#include <Scene/Actor.hh>

#include <Scripting/ScriptingService.hh>

namespace mikoto::scene {

    auto AudioListenerComponent::operator=( const AudioListenerComponent &other ) -> AudioListenerComponent & {
        MKT_BEGIN_PROFILER();
        // Keep the destination entity's allocated listener slot.
        SetEnabled( other.mEnabled );
        return *this;
    }

    AudioMixerComponent::AudioMixerComponent( const AudioMixerComponent &other )
        : mVolume{ other.mVolume }, mIsMuted{ other.mIsMuted } {
    }

    auto AudioMixerComponent::operator=( const AudioMixerComponent &other ) -> AudioMixerComponent & {
        if ( this != &other ) {
            mRuntime.reset();
            mVolume = other.mVolume;
            mIsMuted = other.mIsMuted;
        }

        return *this;
    }

    auto AudioMixerComponent::SetMute( bool mute ) -> void {
        mIsMuted = mute;
    }

    auto AudioMixerComponent::SetVolume( core::f32 volume ) -> void {
        mVolume = math::Clamp( volume, 0.0f, 1000.0f );
    }

    auto AudioMixerComponent::IsMuted() const -> bool {
        return mIsMuted;
    }

    auto AudioMixerComponent::GetVolume() const -> core::f32 {
        return mVolume;
    }

    auto AudioMixerComponent::GetMixer( audio::AudioDevice *device ) -> audio::AudioMixer * {
        if ( device && device->IsInitialized() && ( !mRuntime || !mRuntime->IsInitialized() ) ) {
            // Publish the runtime only after its native buses are ready.
            auto mixer{ eastl::make_shared<audio::AudioMixer>( device ) };
            mixer->Initialize();
            mRuntime = eastl::move( mixer );
        }

        return mRuntime && mRuntime->IsInitialized() ? mRuntime.get() : nullptr;
    }

    AudioSourceComponent::AudioSourceComponent( const filesystem::Path &path ) {
        MKT_BEGIN_PROFILER();

        if ( path.IsEmpty() ) {
            return;
        }

        if ( auto file{ filesystem::FileService::Get()->LoadFile( path ) }; !file ) {
            MKT_CORE_LOGGER_ERROR( "AudioSourceComponent - Failed to load audio file: {}", path.GetC_Str() );
        }
        else {
            const asset::AudioLoadDescription desc{
                .mVolume = 0.5f,
                .mFile = file,
            };

            if ( audio::AudioHandle handle{ asset::AssetRegistryService::Get()->LoadNow<asset::AudioClip>( desc ).GetResource() }; handle.IsEmpty() ) {
                MKT_CORE_LOGGER_ERROR( "AudioSourceComponent - Audio handle is empty: {}", path.GetC_Str() );
            }
            else {
                SetClip( handle );
            }
        }
    }

    AudioSourceComponent::AudioSourceComponent( const AudioSourceComponent &other ) {
        MKT_BEGIN_PROFILER();
        *this = other;
    }

    AudioSourceComponent::~AudioSourceComponent() {
        MKT_BEGIN_PROFILER();

        if ( mAudioSource ) {
            mAudioSource->Stop();
        }
    }

    auto AudioSourceComponent::GetSource() const -> audio::AudioSourceHandle {
        MKT_BEGIN_PROFILER();
        return mAudioSource;
    }

    auto AudioSourceComponent::SetClip( const audio::AudioHandle &clip ) -> void {
        MKT_BEGIN_PROFILER();
        auto replacement = clip ? clip->CreateSource() : audio::AudioSourceHandle{};

        if ( clip && !replacement ) {
            return;// Failed replacement keeps the current working source.
        }

        mSettings = GetSettings();

        if ( replacement ) {
            replacement->SetSettings( mSettings );
        }

        if ( mAudioSource ) {
            mAudioSource->Stop();
        }

        mClip = clip;
        mAudioSource = eastl::move( replacement );
    }

    auto AudioSourceComponent::GetClip() const -> audio::AudioHandle {
        MKT_BEGIN_PROFILER();
        return mClip;
    }

    auto AudioSourceComponent::GetSettings() const -> const audio::SourceSettings & {
        return mAudioSource ? mAudioSource->GetSettings() : mSettings;
    }

    auto AudioSourceComponent::SetSettings( audio::SourceSettings settings ) -> void {
        mSettings = audio::SanitizeAudio( settings );

        if ( mAudioSource ) {
            mAudioSource->SetSettings( mSettings );
        }
    }

    AudioListenerComponent::AudioListenerComponent( const AudioListenerComponent &other )
        : mEnabled{ other.mEnabled } {
    }

    auto AudioListenerComponent::SetListener( audio::AudioListener *listener ) -> void {
        MKT_BEGIN_PROFILER();
        mListener = listener;
    }

    auto AudioListenerComponent::Disable() -> void {
        MKT_BEGIN_PROFILER();
        SetEnabled( false );
    }

    auto AudioListenerComponent::GetListenerPtr() const -> audio::AudioListener * {
        MKT_BEGIN_PROFILER();
        return mListener;
    }

    auto AudioListenerComponent::SetEnabled( bool value ) -> void {
        MKT_BEGIN_PROFILER();
        mEnabled = value;

        if ( mListener ) {
            mListener->SetEnabled( value );
        }
    }

    auto AudioListenerComponent::IsEnabled() const -> bool {
        MKT_BEGIN_PROFILER();
        return mEnabled;
    }

    auto AudioListenerComponent::IsActive() -> bool {
        MKT_BEGIN_PROFILER();
        return mListener != nullptr;
    }

    auto AudioListenerComponent::GetListener() -> audio::AudioListener & {
        MKT_BEGIN_PROFILER();
        return *mListener;
    }

    auto AudioListenerComponent::GetListener() const -> const audio::AudioListener & {
        MKT_BEGIN_PROFILER();
        return *mListener;
    }

    auto AudioSourceComponent::operator=( const AudioSourceComponent &other ) -> AudioSourceComponent & {
        if ( this != &other ) {
            auto copy = other.mAudioSource ? other.mAudioSource->Clone() : audio::AudioSourceHandle{};

            if ( mAudioSource ) {
                mAudioSource->Stop();
            }

            mClip = other.mClip;
            mSettings = other.GetSettings();
            mOutputID = other.mOutputID;
            mAudioSource = eastl::move( copy );
        }

        return *this;
    }

    auto AudioSourceComponent::operator=( AudioSourceComponent &&other ) noexcept -> AudioSourceComponent & {
        MKT_BEGIN_PROFILER();

        if ( this != &other ) {
            if ( mAudioSource ) {
                mAudioSource->Stop();
            }

            mClip = eastl::move( other.mClip );
            mSettings = other.GetSettings();
            mOutputID = other.mOutputID;
            mAudioSource = eastl::move( other.mAudioSource );
        }

        return *this;
    }
}// namespace mikoto::scene
