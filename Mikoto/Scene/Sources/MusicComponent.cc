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

#include <glm/common.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/trigonometric.hpp>

#include <Scene/Components/AudioRuntime.hh>
#include <Scene/Components/MusicComponent.hh>

namespace mikoto::scene {

    // Until then all moods have their first sounds ready, so they begin with the same one.
    static constexpr core::f32 kStartDelay{ 0.1f };

    auto MusicPlayer::SetMood( const eastl::string_view mood, const eastl::optional<core::f32> seconds ) -> void {
        mMood = eastl::string{ mood };
        mOwnSeconds = seconds;
    }

    auto MusicPlayer::Advance( const MusicComponent &music, const bool isRunning, const core::f32 seconds, const core::u64 frame, const core::u32 sampleRate ) -> void {
        mChange = music.mChange;
        mFrame = frame;
        mSampleRate = sampleRate;

        if ( isRunning && !mIsRunning ) {
            mFirstFrame = frame + static_cast<core::u64>( kStartDelay * static_cast<core::f32>( sampleRate ) );

            if ( !mMood ) {
                mMood = music.mMood;
            }

            // Nothing was heard before that it could fade from.
            mStep = 1.0f;
        }
        else {
            const auto length{ mOwnSeconds.value_or( music.mFadeSeconds ) };
            mStep = length > 0.0f ? seconds / length : 1.0f;
        }

        if ( !isRunning && mIsRunning ) {
            mMood.reset();
            mOwnSeconds.reset();
        }

        mIsRunning = isRunning;
    }

    auto MusicPlayer::Start( AudioVoice &voice, Track &track, const bool isWanted ) -> void {
        auto source{ voice.GetSource() };

        if ( mChange != MusicChange::eTogether ) {
            if ( isWanted ) {
                source->Play();
                track.mIsStarted = true;
            }

            return;
        }

        // One that comes later joins the others where they are.
        if ( mFrame > mFirstFrame && mSampleRate > 0 ) {
            const auto length{ source->GetAudioDuration() };
            const auto played{ static_cast<core::f64>( mFrame - mFirstFrame ) / mSampleRate };
            ( void )source->Seek( length > 0.0f ? static_cast<core::f32>( std::fmod( played, static_cast<core::f64>( length ) ) ) : 0.0f );
        }

        source->PlayAt( mFirstFrame );
        track.mIsStarted = true;
    }

    auto MusicPlayer::Stop( AudioVoice &voice, Track &track, const bool isWanted ) -> void {
        if ( mChange == MusicChange::eTogether || isWanted || track.mGain > 0.0f ) {
            return;
        }

        if ( mChange == MusicChange::eGoesOn ) {
            voice.GetSource()->Pause();
        }
        else {
            voice.GetSource()->Stop();
        }

        track.mIsStarted = false;
    }

    auto MusicPlayer::Conduct( AudioVoice &voice, const core::u64 actor, const eastl::string_view mood, const bool isActive ) -> void {
        auto source{ voice.GetSource() };

        if ( !source ) {
            return;
        }

        if ( !mIsRunning || !isActive ) {
            if ( mTracks.erase( actor ) != 0 ) {
                source->Stop();
                source->SetFade( 1.0f );
            }

            return;
        }

        auto &track{ mTracks[actor] };
        const bool isWanted{ !mMood->empty() && mood == *mMood };

        if ( track.mIsStarted ) {
            track.mGain = glm::clamp( track.mGain + ( isWanted ? mStep : -mStep ), 0.0f, 1.0f );
            Stop( voice, track, isWanted );
        }
        else {
            track.mGain = isWanted ? glm::min( mStep, 1.0f ) : 0.0f;
            Start( voice, track, isWanted );
        }

        // Different music together is as loud as one of them when the squares add up to one. Parts of the same music
        // that play the same notes add up by themselves.
        source->SetFade( mChange == MusicChange::eTogether ? track.mGain : glm::sin( track.mGain * glm::half_pi<core::f32>() ) );
    }

    auto MusicPlayer::GetMood() const -> const eastl::string & {
        static const eastl::string kSilence{};
        return mMood ? *mMood : kSilence;
    }

    auto MusicPlayer::IsRunning() const -> bool {
        return mIsRunning;
    }
}// namespace mikoto::scene
