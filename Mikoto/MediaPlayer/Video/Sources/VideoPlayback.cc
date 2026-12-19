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

#include <atomic>
#include <cmath>

#include <EASTL/algorithm.h>

#include <Core/Exception.hh>

#include <Logging/Logger.hh>

#include <Threading/TaskService.hh>

#include <MediaPlayer/Video/VideoPlayback.hh>

namespace mikoto::mediaplayer {

    // https://wickedengine.net/category/devblog/2023/05/07/vulkan-video-decoding/index.html

    using namespace mikoto::core;

    // At most this many playbacks parse or decode audio on the workers at once.
    static constexpr u32 kMaxActiveJobs{ 4 };
    // Pictures parsed per job, and how far ahead of the clock a job may read.
    static constexpr u32 kPicturesPerJob{ 4 };
    static constexpr usize kMaxQueuedPictures{ 4 };
    static constexpr f64 kVideoReadAheadSeconds{ 0.25 };
    // AAC packets decoded per job, and how much PCM the device may hold before reading stops.
    static constexpr u32 kAudioPacketsPerJob{ 24 };
    static constexpr f64 kAudioQueueSeconds{ 0.5 };
    // Sound starts once this much PCM is queued, so the first callbacks don't starve.
    static constexpr f64 kAudioStartSeconds{ 0.1 };
    // Playback speeds the media clock accepts; miniaudio resamples the sound across this range.
    static constexpr f64 kMinSpeed{ 0.25 };
    static constexpr f64 kMaxSpeed{ 4.0 };

    // Shared by every playback: counts jobs in flight. A plain counter, not a service.
    static std::atomic<u32> sActiveJobs{};

    struct VideoPlayback::Job {
        std::atomic<bool> mFinished{};
        u64 mEpoch{};
        u64 mNextVideoSample{};
        u64 mNextAudioSample{};
        u32 mAudioTrack{};
        eastl::vector<PcmBlock> mPcm{};
        eastl::vector<Ref<H264Picture>> mPictures{};
        eastl::string mError{};
        eastl::shared_ptr<AacDecoder> mAudioDecoder{};
        bool mAudioEnded{};
    };

    static auto FindPreviewSample( eastl::span<const SampleInfo> samples ) -> u64 {
        // Container presentation order can differ from decode order, including edit-list preroll.
        u64 first{};
        bool found{};

        for ( u64 index{}; index < samples.size(); ++index ) {
            const auto &sample{ samples[index] };

            if ( sample.mPresentationTime.ToSeconds() + sample.mDuration.ToSeconds() <= 0 ) {
                continue;
            }

            if ( !found || sample.mPresentationTime.ToSeconds() < samples[first].mPresentationTime.ToSeconds() ) {
                first = index;
                found = true;
            }
        }

        return first;
    }

    static auto TrimPcmBefore( PcmBlock &block, f64 seconds ) -> void {
        const auto skip{ static_cast<usize>( eastl::max( 0.0, std::ceil( ( seconds - block.mPresentationTime.ToSeconds() ) * block.mSampleRate ) ) ) };
        const auto frames{ block.mSamples.size() / block.mChannels };

        if ( skip ) {
            const auto trimmed{ eastl::min( skip, frames ) };
            block.mSamples.erase( block.mSamples.begin(), block.mSamples.begin() + trimmed * block.mChannels );
            block.mPresentationTime = { static_cast<i64>( seconds * block.mSampleRate ), block.mSampleRate };
        }
    }

    VideoPlayback::VideoPlayback( VideoPlaybackDescription description )
        : mClip{ eastl::move( description.mClip ) },
          mAsset{ eastl::move( description.mAsset ) },
          mSettings{ description.mSettings },
          mAudioDevice{ description.mAudioDevice },
          mPreview{ description.mPreview },
          mPosterFrameOnly{ description.mPreview } {
    }

    // An abandoned job finishes into its own state; nothing here waits for it.
    VideoPlayback::~VideoPlayback() = default;

    auto VideoPlayback::SetSettings( const PlaybackSettings &settings ) -> void {
        const bool audioChanged{ mSettings.mAudioEnabled != settings.mAudioEnabled || mSettings.mAudioTrack != settings.mAudioTrack };
        mSettings = settings;

        // Only adding, removing or switching the sound track needs cursor reconstruction.
        // Live gain, spatial and speed edits must not seek or invalidate decoded pictures.
        if ( audioChanged && mClip && !mPosterFrameOnly && !mSeekTime ) {
            mSeekTime = mTimeSeconds;
        }

        if ( mAudio ) {
            mAudio->SetSettings( settings.mAudio, GetSpeed() );
        }
    }

    auto VideoPlayback::SetPosition( float3 position ) -> void {
        mPosition = position;
    }

    auto VideoPlayback::SetFailure( eastl::string_view error ) -> void {
        mError.assign( error.data(), error.size() );
        mState = PlaybackState::eFailed;
        mAudio.reset();
        mJob.reset();
    }

    auto VideoPlayback::ConsumePicture() -> void {
        mPictures.pop_front();
    }

    auto VideoPlayback::GetPicture() const -> Ref<H264Picture> {
        return mPictures.empty() ? Ref<H264Picture>{} : mPictures.front();
    }

    auto VideoPlayback::GetEpoch() const -> u64 {
        return mEpoch;
    }

    auto VideoPlayback::GetPreviewSample() const -> u64 {
        return mPreviewSample;
    }

    auto VideoPlayback::IsPreview() const -> bool {
        return mPreview;
    }

    auto VideoPlayback::IsPosterFrameOnly() const -> bool {
        return mPosterFrameOnly;
    }

    auto VideoPlayback::Play() -> void {
        if ( mState == PlaybackState::eFailed ) {
            return;
        }

        const bool atEnd{ mState == PlaybackState::eEnded || ( mClip && mTimeSeconds >= mClip->GetInfo().mDurationSeconds ) };

        if ( mPosterFrameOnly || atEnd ) {
            // Rebuild the decode and audio cursors once when a held poster becomes a
            // real player. Keep editor ownership so the scene does not recreate it.
            mPosterFrameOnly = false;
            mSeekTime = atEnd ? 0.0 : mTimeSeconds;
        }

        mState = PlaybackState::ePlaying;
    }

    auto VideoPlayback::Pause() -> void {
        if ( mState == PlaybackState::ePlaying ) {
            mState = PlaybackState::ePaused;

            if ( mAudio ) {
                mAudio->GetSource()->Pause();
            }
        }
    }

    auto VideoPlayback::Stop() -> void {
        Pause();
        // Some MP4s start at a positive presentation timestamp. The poster
        // path still presents their first frame when the stopped clock is zero.
        mPosterFrameOnly = true;
        mSeekTime = 0;
        mState = PlaybackState::eStopped;
    }

    auto VideoPlayback::Seek( f64 seconds ) -> void {
        if ( mState == PlaybackState::eFailed ) {
            return;
        }

        mPosterFrameOnly = seconds <= 0 && mState != PlaybackState::ePlaying;
        mSeekTime = eastl::max( 0.0, seconds );
    }

    auto VideoPlayback::GetState() const -> PlaybackState {
        return mState;
    }

    auto VideoPlayback::GetError() const -> const eastl::string & {
        return mError;
    }

    auto VideoPlayback::GetTimeSeconds() const -> f64 {
        return mTimeSeconds;
    }

    auto VideoPlayback::GetClip() const -> Ref<asset::VideoClip> {
        return mClip;
    }

    auto VideoPlayback::GetSettings() const -> const PlaybackSettings & {
        return mSettings;
    }

    auto VideoPlayback::GetSpeed() const -> f64 {
        return eastl::max( kMinSpeed, eastl::min( static_cast<f64>( mSettings.mSpeed ), kMaxSpeed ) );
    }

    auto VideoPlayback::Reset( f64 seconds ) -> void {
        // A new epoch and a dropped job let old worker results expire without blocking a seek.
        ++mEpoch;
        mJob.reset();
        mPictures.clear();
        mPendingPcm.clear();
        mAudio.reset();
        mAudioDecoder.reset();
        mParser = eastl::make_shared<H264Parser>( mClip->GetInfo().mVideo );
        mTimeSeconds = eastl::min( seconds, mClip->GetInfo().mDurationSeconds );
        mNextVideoSample = mClip->FindRandomAccessSample( mTimeSeconds );
        mNextAudioSample = 0;
        mVideoEnded = mAudioEnded = mStartedAudio = false;
        mSeekTime.reset();

        mPreviewSample = FindPreviewSample( mClip->GetSamples( TrackKind::eVideo ) );

        // Decode from the initial IDR through the first displayable picture, then hold it.
        // Wicked also decodes an initial frame independently of its Playing flag:
        // https://github.com/turanszkij/WickedEngine/blob/master/WickedEngine/wiVideo.cpp (IsDecodingRequired)
        if ( mPosterFrameOnly ) {
            mNextVideoSample = 0;
            mTimeSeconds = 0;
        }

        const auto &tracks{ mClip->GetInfo().mAudioTracks };
        mAudioTrack = mSettings.mAudioTrack < tracks.size() ? mSettings.mAudioTrack : 0;
        const bool audible{ !mPosterFrameOnly && mSettings.mAudioEnabled && mAudioDevice && !tracks.empty() };

        if ( !audible ) {
            mAudioEnded = true;
            return;
        }

        const auto &track{ tracks[mAudioTrack] };

        if ( track.mCodec != AudioCodec::eAac ) {
            MKT_THROW_RUNTIME_ERROR( "This video's audio codec is not supported." );
        }

        const auto samples{ mClip->GetSamples( TrackKind::eAudio, mAudioTrack ) };

        while ( mNextAudioSample + 1 < samples.size() && samples[mNextAudioSample + 1].mPresentationTime.ToSeconds() < mTimeSeconds ) {
            ++mNextAudioSample;
        }

        mAudio = eastl::make_unique<VideoAudioStream>( *mAudioDevice, track, mSettings.mAudio, GetSpeed() );
    }

    auto VideoPlayback::CollectJob() -> void {
        if ( !mJob || !mJob->mFinished.load( std::memory_order_acquire ) ) {
            return;
        }

        const auto job{ eastl::move( mJob ) };

        if ( job->mEpoch != mEpoch ) {
            return;
        }

        if ( !job->mError.empty() ) {
            SetFailure( job->mError );
            MKT_CORE_LOGGER_ERROR( "Video playback: {}", mError );
            return;
        }

        mNextVideoSample = job->mNextVideoSample;
        mNextAudioSample = job->mNextAudioSample;
        mAudioDecoder = eastl::move( job->mAudioDecoder );
        mAudioEnded = job->mAudioEnded;
        mVideoEnded = mNextVideoSample == mClip->GetSamples( TrackKind::eVideo ).size();

        for ( auto &picture: job->mPictures ) {
            mPictures.push_back( eastl::move( picture ) );
        }

        for ( auto &pcm: job->mPcm ) {
            TrimPcmBefore( pcm, mTimeSeconds );

            if ( !pcm.mSamples.empty() ) {
                mPendingPcm.push_back( eastl::move( pcm ) );
            }
        }
    }

    auto VideoPlayback::ScheduleJob() -> void {
        const auto videoSamples{ mClip->GetSamples( TrackKind::eVideo ) };

        // Read-ahead is in media time, so a faster clock reads further ahead in the same real time.
        const auto speed{ eastl::max( GetSpeed(), 1.0 ) };
        const u64 videoEnd{ mPosterFrameOnly ? mPreviewSample + 1 : videoSamples.size() };
        const bool videoNeeded{ !mVideoEnded && mNextVideoSample < videoEnd && mPictures.size() < kMaxQueuedPictures &&
                                ( mPosterFrameOnly || videoSamples[mNextVideoSample].mDecodeTime.ToSeconds() <= mTimeSeconds + kVideoReadAheadSeconds * speed ) };

        const bool audioNeeded{ mAudio && !mAudioEnded && mPendingPcm.empty() && mAudio->GetQueuedSeconds() < kAudioQueueSeconds * speed };

        if ( mJob || ( !videoNeeded && !audioNeeded ) ) {
            return;
        }

        if ( sActiveJobs.fetch_add( 1, std::memory_order_acq_rel ) >= kMaxActiveJobs ) {
            sActiveJobs.fetch_sub( 1, std::memory_order_acq_rel );
            return;
        }

        auto job{ eastl::make_shared<Job>() };
        job->mEpoch = mEpoch;
        job->mNextVideoSample = mNextVideoSample;
        job->mNextAudioSample = mNextAudioSample;
        job->mAudioTrack = mAudioTrack;
        job->mAudioEnded = mAudioEnded;
        job->mAudioDecoder = mAudioDecoder;
        mJob = job;

        try {
            threading::TaskService::Get()->ExecuteWorkerTask( [job, clip = mClip, parser = mParser, videoNeeded, videoEnd, audioNeeded]() {
                try {
                    EncodedPacket packet{};

                    for ( u32 count{}; videoNeeded && count < kPicturesPerJob && job->mNextVideoSample < videoEnd &&
                                       clip->ReadSample( TrackKind::eVideo, job->mNextVideoSample, packet );
                          ++count ) {
                        job->mPictures.push_back( parser->ParsePicture( packet ) );
                        ++job->mNextVideoSample;
                    }

                    if ( audioNeeded ) {
                        if ( !job->mAudioDecoder ) {
                            job->mAudioDecoder = eastl::make_shared<AacDecoder>( clip->GetInfo().mAudioTracks[job->mAudioTrack] );
                        }

                        for ( u32 count{}; count < kAudioPacketsPerJob && clip->ReadSample( TrackKind::eAudio, job->mNextAudioSample, packet, job->mAudioTrack ); ++count ) {
                            for ( auto &block: job->mAudioDecoder->Decode( packet ) ) {
                                job->mPcm.push_back( eastl::move( block ) );
                            }

                            ++job->mNextAudioSample;
                        }

                        if ( job->mNextAudioSample == clip->GetSamples( TrackKind::eAudio, job->mAudioTrack ).size() ) {
                            for ( auto &block: job->mAudioDecoder->Drain() ) {
                                job->mPcm.push_back( eastl::move( block ) );
                            }

                            job->mAudioEnded = true;
                        }
                    }
                } catch ( const std::exception &error ) {
                    job->mError = error.what();
                }

                job->mFinished.store( true, std::memory_order_release );
                sActiveJobs.fetch_sub( 1, std::memory_order_acq_rel );
            } );
        } catch ( ... ) {
            mJob.reset();
            sActiveJobs.fetch_sub( 1, std::memory_order_acq_rel );
            throw;
        }
    }

    auto VideoPlayback::Update( f64 timeStep ) -> void {
        if ( mState == PlaybackState::eFailed ) {
            return;
        }

        try {
            if ( !mClip ) {
                mClip = mAsset.GetIfReady();

                if ( !mClip ) {
                    if ( mAsset.GetState() == asset::AssetState::eFailed ) {
                        MKT_THROW_RUNTIME_ERROR( mAsset.GetError() );
                    }

                    return;
                }

                // Play-on-start applies to runtime ownership only. Editor
                // previews stay silent until the Inspector explicitly starts one.
                const bool playOnStart{ !mPreview && mSettings.mPlayOnStart };
                mPosterFrameOnly = !playOnStart;
                Reset( 0 );
                mState = playOnStart ? PlaybackState::ePlaying : PlaybackState::eStopped;
            }

            CollectJob();

            if ( mState == PlaybackState::eFailed ) {
                return;
            }

            if ( mSeekTime ) {
                Reset( *mSeekTime );
            }

            while ( mAudio && !mPendingPcm.empty() && mAudio->Push( mPendingPcm.front() ) ) {
                mPendingPcm.pop_front();
            }

            if ( mAudio && mAudioEnded && mPendingPcm.empty() ) {
                mAudio->Finish();
            }

            if ( mState == PlaybackState::ePlaying ) {
                if ( mAudio ) {
                    auto *sound{ mAudio->GetSource() };
                    const bool drained{ mStartedAudio && mAudioEnded && mPendingPcm.empty() && mAudio->GetQueuedSeconds() == 0 };

                    // A shorter audio track must not freeze the final video frames or looping.
                    if ( drained ) {
                        mTimeSeconds += timeStep * GetSpeed();
                    }
                    else {
                        if ( mStartedAudio || mAudio->GetQueuedSeconds() >= kAudioStartSeconds || mAudioEnded ) {
                            sound->Play();
                            mStartedAudio = true;
                        }

                        mTimeSeconds = mAudio->GetPlaybackTime().value_or( mTimeSeconds );
                    }
                }
                else {
                    mTimeSeconds += timeStep * GetSpeed();
                }
            }

            if ( mAudio ) {
                mAudio->GetSource()->UpdatePosition( mPosition, static_cast<f32>( timeStep ) );
            }

            if ( mState == PlaybackState::ePlaying && !mPosterFrameOnly && mTimeSeconds >= mClip->GetInfo().mDurationSeconds ) {
                if ( mSettings.mLooping ) {
                    Reset( 0 );
                }
                else {
                    mState = PlaybackState::eEnded;
                }
            }

            ScheduleJob();
        } catch ( const std::exception &error ) {
            SetFailure( error.what() );
            MKT_CORE_LOGGER_ERROR( "Video playback: {}", error.what() );
        }
    }
}// namespace mikoto::mediaplayer
