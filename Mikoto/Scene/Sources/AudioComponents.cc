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

#include <Scene/Components/AudioComponents.hh>

namespace mikoto::scene {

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

    auto AudioSourceComponent::SetClip( const audio::AudioHandle &clip ) -> void {
        mClip = clip;
    }

    auto AudioSourceComponent::SetSettings( const audio::SourceSettings &settings ) -> void {
        mSettings = audio::SanitizeAudio( settings );
        BumpRevision();
    }

    auto AudioSourceComponent::GetClip() const -> audio::AudioHandle {
        return mClip;
    }

    auto AudioSourceComponent::GetSettings() const -> const audio::SourceSettings & {
        return mSettings;
    }

    auto AudioListenerComponent::SetEnabled( bool value ) -> void {
        mEnabled = value;
    }

    auto AudioListenerComponent::IsEnabled() const -> bool {
        return mEnabled;
    }
}// namespace mikoto::scene
