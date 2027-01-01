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

#ifndef MIKOTO_AUDIO_AUDIO_BACKEND_HH
#define MIKOTO_AUDIO_AUDIO_BACKEND_HH

#include <atomic>
#include <chrono>
#include <mutex>
#include <utility>

#include <EASTL/array.h>
#include <EASTL/atomic.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <miniaudio.h>

#include <phonon.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Audio/AudioMeters.hh>
#include <Audio/AudioMixer.hh>
#include <Audio/AudioDevice.hh>
#include <Audio/AudioSource.hh>
#include <Audio/AudioSettings.hh>
#include <Audio/Echo.hh>

namespace mikoto::audio {

    // https://miniaud.io/docs/manual/index.html
    // https://miniaud.io/docs/examples/engine_advanced.html

    inline constexpr ma_uint32 kAudioBlockFrames{ 256 };

    /** A voice's second way out, which goes to the echo. */
    inline constexpr ma_uint32 kEchoBus{ 1 };

    /** Splits the time of a mix among its parts, which run one after the other on the audio thread. */
    class MixClock final {
    public:
        using Clock = std::chrono::steady_clock;

        auto Begin() -> void { mStart = mLast = Clock::now(); }

        /** Seconds since the previous part ended. */
        MKT_NODISCARD auto EndPart() -> core::f64 {
            const auto now{ Clock::now() };
            return std::chrono::duration<core::f64>{ now - std::exchange( mLast, now ) }.count();
        }

        MKT_NODISCARD auto GetSeconds() const -> core::f64 { return std::chrono::duration<core::f64>{ Clock::now() - mStart }.count(); }

    private:
        Clock::time_point mStart{};
        Clock::time_point mLast{};
    };

    /** Lets a group's sound through and measures it. */
    struct MeterNode {
        ma_node_base mNode{};
        ma_engine* mEngine{};
        LevelMeter mLevels{};

        /** Goes between two nodes. */
        MKT_NODISCARD auto Initialize( ma_engine& engine, ma_node* input, ma_node* output ) -> bool;

        auto Shutdown() -> void;
    };

    /** The echo of the places around the listener. Every voice in space goes in, what it makes goes to the output. */
    struct EchoNode {
        static constexpr core::usize kPlaces{ 4 };

        struct Slot {
            Echo mEcho{};
            core::u64 mID{};
        };

        ma_node_base mNode{};
        bool mIsReady{};

        /** What the device wants. The audio thread takes it over when nobody is writing. */
        std::mutex mPlacesMutex{};
        eastl::array<EchoPlace, kPlaces> mPlaces{};
        bool mHasNewPlaces{};

        // The audio thread's.
        eastl::array<Slot, kPlaces> mSlots{};

        MKT_NODISCARD auto Initialize( ma_engine& engine ) -> bool;

        auto Shutdown() -> void;
    };

    /**
     * Private graph adapter. Each voice owns its convolution
     * history, only the immutable HRTF dataset is shared across voices.
     */
    struct SteamAudioNode {
        ma_node_base mNode{};
        ma_sound* mSound{};

        // Steam Audio resources.
        IPLContext mContext{};
        IPLHRTF mHrtf{};
        IPLBinauralEffect mEffect{};

        // Audio-thread processing buffers and position.
        eastl::array<float, kAudioBlockFrames> mInput{};
        eastl::array<eastl::array<float, kAudioBlockFrames>, 2> mOutput{};

        ma_uint32 mCursor{};
        std::mutex mSettingsMutex;
        SourceSettings mPendingSettings{}, mSettings{};

        eastl::array<eastl::array<float, kAudioBlockFrames>, 2> mDry{};
        float mSampleRate{ 48000 };
        eastl::array<float, 2> mLowPassHistory{};

        /** Four damped combs followed by two all-pass diffusers per channel. */
        eastl::array<eastl::array<eastl::vector<float>, 6>, 2> mReverb{};
        eastl::array<eastl::array<core::usize, 6>, 2> mReverbCursor{};
        eastl::array<eastl::array<float, 4>, 2> mReverbDamping{};

        // Cross-thread reset requests, consumed by the audio thread.
        eastl::atomic<uint32_t> mResetRevision{};
        ma_uint32 mAppliedReset{};

        // What the audio thread measures.
        MixClock* mClock{};
        LevelMeter mLevels{};
        LoadMeter mLoad{};

        /** Set while something else is soloed. The audio thread fades to it, so nothing clicks. */
        std::atomic<bool> mIsSilenced{};
        float mFade{ 1.0f };

        // Processing and lifecycle state.
        bool mWasSpatialized{};
        bool mInitialized{};

        MKT_NODISCARD auto Initialize(
            ma_engine& engine, ma_sound& sound, MixClock& clock,
            IPLContext context, IPLHRTF hrtf, EchoNode& echo ) -> bool;

        auto Shutdown() -> void;

        /** Requests a history reset for the audio thread to apply. */
        auto RequestReset() -> void;
    };

    struct AudioDevice::Impl {
        ma_engine mAudioEngine{};
        ma_engine_config mEngineConfig{};

        /** miniaudio's own choice of what plays, unless the device is silent. */
        bool mIsSilent{};
        ma_context mSilentOutput{};

        IPLContext mContext{};
        IPLHRTF mHrtf{};
        EchoNode mEcho{};

        /**
         * Loading and shutdown can recursively destroy registered resources.
         * This lock is never acquired by the audio processing callback.
         */
        std::recursive_mutex mResourceMutex{};
        eastl::vector<AudioSource*> mLiveSources{};
        eastl::vector<Audio*> mLiveClips{};
        eastl::vector<AudioMixer*> mLiveMixers{};

        // What the audio thread measures.
        MixClock mClock{};
        LevelMeter mLevels{};
        LoadMeter mLoad{};

        /** What was played while a capture runs. The audio thread holds the lock only to append. */
        std::mutex mCaptureMutex{};
        eastl::vector<float> mCaptured{};
        std::atomic<bool> mIsCapturing{};
    };

    struct AudioSource::Impl {
        ma_sound mSound{};
        SteamAudioNode mBinaural{};
    };

    struct AudioMixer::Impl {
        struct Group {
            ma_sound_group mNode{};
            MeterNode mMeter{};
            core::u64 mOutput{};
            bool mUsed{};
        };
        ma_sound_group mMaster{};
        MeterNode mMeter{};
        ankerl::unordered_dense::map<core::u64, eastl::unique_ptr<Group>> mGroups{};
    };

}// namespace mikoto::audio

#endif