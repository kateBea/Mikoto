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

#include <EASTL/utility.h>

#include <Audio/AudioService.hh>

#include <Scene/Components/AudioRuntime.hh>

namespace mikoto::scene {

    AudioVoice::AudioVoice( AudioVoice &&other ) noexcept
        : mClip{ eastl::move( other.mClip ) }, mSource{ eastl::move( other.mSource ) }, mRevision{ other.mRevision }, mIsRunning{ other.mIsRunning } {
        other.mSource.Reset();
    }

    auto AudioVoice::operator=( AudioVoice &&other ) noexcept -> AudioVoice & {
        eastl::swap( mClip, other.mClip );
        eastl::swap( mSource, other.mSource );
        eastl::swap( mRevision, other.mRevision );
        eastl::swap( mIsRunning, other.mIsRunning );
        return *this;
    }

    AudioVoice::~AudioVoice() {
        if ( mSource ) {
            mSource->Stop();
        }
    }

    auto AudioVoice::Follow( const AudioSourceComponent &component ) -> audio::AudioSourceHandle {
        const auto clip{ component.GetClip() };
        const bool replaced{ clip != mClip };

        if ( replaced ) {
            if ( mSource ) {
                mSource->Stop();
            }

            mClip = clip;
            mSource = clip ? clip->CreateSource() : audio::AudioSourceHandle{};
        }

        if ( mSource && ( replaced || mRevision != component.GetRevision() ) ) {
            mSource->SetSettings( component.GetSettings() );
        }

        mRevision = component.GetRevision();
        return mSource;
    }

    auto AudioVoice::SetRunning( const bool isRunning ) -> void {
        if ( !mSource || isRunning == mIsRunning ) {
            return;
        }

        mIsRunning = isRunning;

        if ( isRunning ) {
            mSource->Play();
        }
        else {
            mSource->Stop();
        }
    }

    auto AudioVoice::GetSource() const -> audio::AudioSourceHandle {
        return mSource;
    }

    auto AudioMixerBuses::GetMixer( audio::AudioDevice *device ) -> audio::AudioMixer * {
        if ( device && device->IsInitialized() && ( !mMixer || !mMixer->IsInitialized() ) ) {
            // Published only after its native buses are ready.
            auto mixer{ eastl::make_shared<audio::AudioMixer>( device ) };
            mixer->Initialize();
            mMixer = eastl::move( mixer );
        }

        return mMixer && mMixer->IsInitialized() ? mMixer.get() : nullptr;
    }

    AudioListenerSlot::AudioListenerSlot( const core::float3 &position )
        : mListener{ audio::AudioService::Get()->CreateListener( position ) } {}

    AudioListenerSlot::AudioListenerSlot( AudioListenerSlot &&other ) noexcept
        : mListener{ eastl::exchange( other.mListener, nullptr ) } {}

    auto AudioListenerSlot::operator=( AudioListenerSlot &&other ) noexcept -> AudioListenerSlot & {
        eastl::swap( mListener, other.mListener );
        return *this;
    }

    AudioListenerSlot::~AudioListenerSlot() {
        if ( auto *service{ audio::AudioService::GetPtr() }; service && mListener ) {
            service->ReleaseListener( mListener );
        }
    }

    auto AudioListenerSlot::GetListener() const -> audio::AudioListener * {
        return mListener;
    }
}// namespace mikoto::scene
