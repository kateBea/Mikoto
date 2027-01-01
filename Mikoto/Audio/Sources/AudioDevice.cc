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

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Profiler.hh>
#include <Core/Exception.hh>

#include <Logging/Logger.hh>

#include <Audio/Utility.hh>
#include <Audio/AudioDevice.hh>
#include <Audio/AudioBackend.hh>

namespace mikoto::audio {

    using namespace mikoto::core;

    static constexpr u32 kChannelCount{ 2 };

    AudioDevice::AudioDevice( const AudioDeviceDescription& desc )
        : mImpl{ eastl::make_unique<Impl>() } {
        MKT_BEGIN_PROFILER();
        mImpl->mEngineConfig = ma_engine_config_init();
        mImpl->mEngineConfig.listenerCount = glm::clamp( desc.mMaxListeners, 1u, core::u32( MA_ENGINE_MAX_LISTENERS ) );
        mImpl->mEngineConfig.noDevice = desc.mNoDevice ? MA_TRUE : MA_FALSE;
        mImpl->mIsSilent = desc.mIsSilent && !desc.mNoDevice;

        // A stereo graph lets 2D voices pass through unchanged and 3D voices
        // deliver Steam Audio's binaural output on the same endpoint.
        mImpl->mEngineConfig.channels = kChannelCount;
        mImpl->mEngineConfig.sampleRate = kSampleRate;
        mImpl->mEngineConfig.periodSizeInFrames = kAudioBlockFrames;
        mImpl->mEngineConfig.pProcessUserData = mImpl.get();

        // As miniaudio's own callback does, with the time taken around it.
        mImpl->mEngineConfig.dataCallback = []( ma_device *device, void *output, const void *, ma_uint32 count ) {
            auto *engine{ static_cast<ma_engine *>( device->pUserData ) };
            static_cast<Impl *>( engine->pProcessUserData )->mClock.Begin();
            ma_engine_read_pcm_frames( engine, output, count, nullptr );
        };

        mImpl->mEngineConfig.onProcess = []( void *self, float *frames, ma_uint64 count ) {
            auto &impl{ *static_cast<Impl *>( self ) };
            impl.mLevels.Measure( frames, static_cast<u32>( count ), ma_engine_get_time_in_pcm_frames( &impl.mAudioEngine ) );
            impl.mLoad.Measure( impl.mClock.GetSeconds(), static_cast<u32>( count ) );

            if ( impl.mIsCapturing ) {
                const std::lock_guard lock{ impl.mCaptureMutex };
                impl.mCaptured.insert( impl.mCaptured.end(), frames, frames + count * kChannelCount );
            }
        };
    }

    auto AudioDevice::Initialize() -> void {
        MKT_BEGIN_PROFILER();

        // https://valvesoftware.github.io/steam-audio/doc/capi/getting-started.html

        std::lock_guard lock{ mImpl->mResourceMutex };

        if ( mInitialized ) {
            return;
        }

        MKT_CORE_LOGGER_INFO( "Initializing AudioDevice..." );

        if ( mImpl->mIsSilent ) {
            constexpr ma_backend kBackend{ ma_backend_null };

            if ( ma_context_init( &kBackend, 1, nullptr, &mImpl->mSilentOutput ) != MA_SUCCESS ) {
                MKT_THROW_RUNTIME_ERROR( "AudioDevice::Init failed: no silent output." );
            }

            mImpl->mEngineConfig.pContext = &mImpl->mSilentOutput;
        }

        const auto result{ ma_engine_init( &mImpl->mEngineConfig, &mImpl->mAudioEngine ) };

        if ( result != MA_SUCCESS ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "AudioDevice::Init failed: {}", ma_result_description( result ) ) );
        }

        IPLContextSettings context{};
        context.version = STEAMAUDIO_VERSION;

        IPLAudioSettings audio{ static_cast<IPLint32>( ma_engine_get_sample_rate( &mImpl->mAudioEngine ) ), kAudioBlockFrames };
        IPLHRTFSettings hrtf{};
        hrtf.type = IPL_HRTFTYPE_DEFAULT;
        hrtf.volume = 1.0f;

        if ( iplContextCreate( &context, &mImpl->mContext ) != IPL_STATUS_SUCCESS ||
             iplHRTFCreate( mImpl->mContext, &audio, &hrtf, &mImpl->mHrtf ) != IPL_STATUS_SUCCESS ) {
            if ( mImpl->mHrtf ) {
                iplHRTFRelease( &mImpl->mHrtf );
            }

            if ( mImpl->mContext ) {
                iplContextRelease( &mImpl->mContext );
            }

            ma_engine_uninit( &mImpl->mAudioEngine );
            MKT_THROW_RUNTIME_ERROR( "AudioDevice::Init could not initialize Steam Audio HRTF" );
        }

        if ( !mImpl->mEcho.Initialize( mImpl->mAudioEngine ) ) {
            MKT_CORE_LOGGER_WARN( "AudioDevice: places will have no echo." );
        }

        mInitialized = true;
    }

    auto AudioDevice::Shutdown() -> void {
        MKT_BEGIN_PROFILER();
        std::lock_guard lock{ mImpl->mResourceMutex };

        if ( !mInitialized ) {
            return;
        }

        MKT_CORE_LOGGER_INFO( "Shutting down AudioDevice..." );
        // Sources detach their graph nodes before the shared HRTF/context die.
        while ( !mImpl->mLiveSources.empty() ) {
            mImpl->mLiveSources.back()->Destroy();
        }

        while ( !mImpl->mLiveClips.empty() ) {
            mImpl->mLiveClips.back()->Destroy();
        }

        while ( !mImpl->mLiveMixers.empty() ) {
            mImpl->mLiveMixers.back()->Shutdown();
        }

        mImpl->mEcho.Shutdown();
        ma_engine_uninit( &mImpl->mAudioEngine );

        if ( mImpl->mIsSilent ) {
            ma_context_uninit( &mImpl->mSilentOutput );
        }

        iplHRTFRelease( &mImpl->mHrtf );
        iplContextRelease( &mImpl->mContext );
        mInitialized = false;
    }

    auto AudioDevice::LoadAudio( filesystem::FileHandle file, core::f32 volume ) -> AudioHandle {
        MKT_BEGIN_PROFILER();
        std::lock_guard lock{ mImpl->mResourceMutex };

        if ( !mInitialized || !file || !file->GetPath().IsFile() ) {
            return AudioHandle{};
        }

        auto audio = AudioHandle::New( eastl::move( file ), volume );

        if ( audio ) {
            audio->Init( this );
        }

        return audio;
    }

    auto AudioDevice::CreateSource( const filesystem::Path& path ) -> AudioSourceHandle {
        MKT_BEGIN_PROFILER();
        std::lock_guard lock{ mImpl->mResourceMutex };

        if ( !mInitialized || !path.IsFile() ) {
            return AudioSourceHandle{};
        }

        auto source{ AudioSourceHandle::New( this, path ) };
        source->Initialize();

        if ( !source->IsReady() ) {
            return AudioSourceHandle{};
        }

        return source;
    }

    auto AudioDevice::IsInitialized() const -> bool {
        MKT_BEGIN_PROFILER();
        return mInitialized;
    }

    auto AudioDevice::CreateSource( ma_data_source_base* dataSource ) -> AudioSourceHandle {
        std::lock_guard lock{ mImpl->mResourceMutex };

        if ( !mInitialized || !dataSource ) {
            return {};
        }

        auto source{ AudioSourceHandle::New( this, dataSource ) };
        source->Initialize();
        return source->IsReady() ? source : AudioSourceHandle{};
    }

    auto AudioDevice::GetListenerCount() const -> core::u32 {
        MKT_BEGIN_PROFILER();
        return mInitialized ? ma_engine_get_listener_count( &mImpl->mAudioEngine ) : 0;
    }

    auto AudioDevice::SetSuspended( const bool isSuspended ) -> void {
        if ( !mInitialized ) {
            return;
        }

        const auto result{ isSuspended ? ma_engine_stop( &mImpl->mAudioEngine ) : ma_engine_start( &mImpl->mAudioEngine ) };

        if ( result != MA_SUCCESS ) {
            MKT_CORE_LOGGER_ERROR( "Cannot {} the sound: {}", isSuspended ? "stop" : "continue", ma_result_description( result ) );
        }
    }

    auto AudioDevice::SetMasterVolume( float volume ) -> void {
        if ( mInitialized ) {
            ma_engine_set_volume( &mImpl->mAudioEngine, SanitizeAudio( SourceSettings{ .mVolume = volume } ).mVolume );
        }
    }

    auto AudioDevice::GetMasterVolume() const -> float {
        return mInitialized ? ma_engine_get_volume( &mImpl->mAudioEngine ) : 0.0f;
    }

    auto AudioDevice::GetLevels() const -> core::float2 {
        return mInitialized ? mImpl->mLevels.Read( ma_engine_get_time_in_pcm_frames( &mImpl->mAudioEngine ) ) : core::float2{};
    }

    auto AudioDevice::GetLoad() const -> f32 {
        return mInitialized ? mImpl->mLoad.Read() : 0.0f;
    }

    auto AudioDevice::GetOutputLatencySeconds() const -> f64 {
        if ( !mInitialized ) {
            return 0.0;
        }

        const auto *device{ ma_engine_get_device( &mImpl->mAudioEngine ) };

        if ( !device || !device->playback.internalSampleRate ) {
            return 0.0;
        }

        // The engine fills one period while the device plays the ones before it.
        const auto frames{ static_cast<f64>( device->playback.internalPeriodSizeInFrames ) * device->playback.internalPeriods };
        return frames / device->playback.internalSampleRate;
    }

    auto AudioDevice::GetSampleRate() const -> u32 {
        return mInitialized ? ma_engine_get_sample_rate( &mImpl->mAudioEngine ) : 0;
    }

    auto AudioDevice::SetEchoes( const eastl::span<const EchoPlace> places ) -> void {
        auto &echo{ mImpl->mEcho };
        eastl::array<EchoPlace, EchoNode::kPlaces> wanted{};
        eastl::copy_n( places.begin(), eastl::min( places.size(), wanted.size() ), wanted.begin() );
        const std::lock_guard lock{ echo.mPlacesMutex };

        if ( wanted != echo.mPlaces ) {
            echo.mPlaces = wanted;
            echo.mHasNewPlaces = true;
        }
    }

    auto AudioDevice::GetFrame() const -> core::u64 {
        return mInitialized ? ma_engine_get_time_in_pcm_frames( &mImpl->mAudioEngine ) : 0;
    }

    auto AudioDevice::StartCapture() -> void {
        const std::lock_guard lock{ mImpl->mCaptureMutex };
        mImpl->mCaptured.clear();
        mImpl->mIsCapturing = true;
    }

    auto AudioDevice::StopCapture() -> void {
        mImpl->mIsCapturing = false;
    }

    auto AudioDevice::TakeCapture() -> eastl::vector<float> {
        eastl::vector<float> samples{};
        const std::lock_guard lock{ mImpl->mCaptureMutex };
        samples.swap( mImpl->mCaptured );
        return samples;
    }

    AudioDevice::~AudioDevice() {
        // Empty. Defined for pimpl purposes
        // 'Attempting to call the destructor of an incomplete type'
    }

    auto AudioDevice::RenderOffline( float* output, core::u64 frames ) -> bool {
        MKT_BEGIN_PROFILER();
        mImpl->mClock.Begin();
        return mInitialized && mImpl->mEngineConfig.noDevice && output &&
               ma_engine_read_pcm_frames( &mImpl->mAudioEngine, output, frames, nullptr ) == MA_SUCCESS;
    }

    auto AudioDevice::Create( const AudioDeviceDescription& desc ) -> eastl::unique_ptr<AudioDevice> {
        MKT_BEGIN_PROFILER();
        return eastl::make_unique<AudioDevice>( desc );
    }
}// namespace mikoto::audio
