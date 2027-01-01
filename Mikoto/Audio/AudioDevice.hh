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

#ifndef MIKOTO_AUDIO_AUDIO_DEVICE_HH
#define MIKOTO_AUDIO_AUDIO_DEVICE_HH

#include <EASTL/span.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Profiler.hh>
#include <Core/Resource.hh>

#include <Audio/Utility.hh>
#include <Audio/AudioClip.hh>
#include <Audio/Echo.hh>

namespace mikoto::audio {

    /**
     * Parameters controlling creation of an AudioDevice.
     */
    struct AudioDeviceDescription {
        /**
         * Requested listener capacity, clamped to the backend's supported limits.
         *
         * The closest enabled listener hears each spatialized source unless explicitly pinned.
         */
        core::u32 mMaxListeners{ 4 };

        /**
         * Offline mixing/tests: do not open hardware or start an audio thread.
         */
        bool mNoDevice{};

        /**
         * A machine without speakers, such as a server: sounds take their time and nobody hears them.
         */
        bool mIsSilent{};
    };

    /**
     * Owns audio playback and the shared headphone spatialization data.
     *
     * miniaudio decodes, mixes and sends stereo samples to the device. Steam
     * Audio spatializes 3D sources using HRTF; 2D sources preserve their stereo
     * channels. Native resources stay private so clients need neither SDK.
     * Sources are invalidated before the shared backend is shut down.
     */
    class AudioDevice final : core::INonCopyable {
    public:
        /**
         * Stores configuration and prepares an uninitialized stereo device.
         *
         * @param desc Listener capacity and offline mode. Listener count is clamped to backend
         * limits.
         */
        explicit AudioDevice( const AudioDeviceDescription& desc );

        /**
         * Initializes the mixer and shared Steam Audio HRTF resources.
         *
         * @note Repeated calls are a no-op. Offline mode creates no hardware playback thread.
         * @throws core::RuntimeException If mixer or HRTF initialization fails.
         */
        auto Initialize() -> void;

        /**
         * Invalidates registered sources and clips before releasing shared backend state.
         *
         * @note Repeated calls are a no-op. Outstanding handles may remain, but their resources are
         * no longer ready.
         */
        auto Shutdown() -> void;

        /**
         * Stops or continues the whole playback, where it is: for a game that is out of sight.
         */
        auto SetSuspended( bool isSuspended ) -> void;

        /**
         * Applies sanitized master gain when initialized.
         *
         * @param volume Linear gain clamped to [0,20].
         */
        auto SetMasterVolume( float volume ) -> void;

        /**
         * Creates and registers a clip referencing an encoded audio file.
         *
         * @param file Encoded audio file to retain.
         * @param volume Default linear source gain, clamped to [0,20].
         * @return Clip handle, or empty if the device is uninitialized or the file is missing.
         * @note Decoding is performed when a playback source is created.
         */
        MKT_NODISCARD auto LoadAudio( filesystem::FileHandle file, core::f32 volume ) -> AudioHandle;

        /**
         * Creates and initializes an independent playback source.
         *
         * @param path Existing audio file to decode.
         * @return Ready stopped source, or empty for an uninitialized device, invalid file, or
         * initialization failure.
         */
        MKT_NODISCARD auto CreateSource( const filesystem::Path &path ) -> AudioSourceHandle;

        /**
         * Creates and initializes playback from a borrowed miniaudio data source.
         *
         * @param source Initialized, caller-owned data source that must outlive the playback source.
         * @return Ready stopped source, or empty for an uninitialized device, null source, or
         * initialization failure.
         */
        MKT_NODISCARD auto CreateSource( ma_data_source_base *source ) -> AudioSourceHandle;

        /**
         * Mixes audio synchronously into a caller-owned stereo buffer.
         *
         * @param output Writable interleaved float buffer with space for at least frames * 2
         * samples.
         * @param frames Number of stereo frames to produce.
         * @return True on success; false for null output, uninitialized/non-offline devices, or
         * backend failure.
         */
        MKT_NODISCARD auto RenderOffline( float *output, core::u64 frames ) -> bool;

        /**
         * Checks backend initialization state.
         *
         * @return True after successful Init() until Shutdown().
         */
        MKT_NODISCARD auto IsInitialized() const -> bool;

        /**
         * Queries the initialized backend's listener capacity.
         *
         * @return Actual listener slot count, or zero before initialization/after shutdown.
         */
        MKT_NODISCARD auto GetListenerCount() const -> core::u32;

        /**
         * Queries master output gain.
         *
         * @return Linear gain, or zero when uninitialized.
         */
        MKT_NODISCARD auto GetMasterVolume() const -> float;

        /** How loud the output is, left and right: 1 is the loudest that plays without distortion. */
        MKT_NODISCARD auto GetLevels() const -> core::float2;

        /** The share of the time that mixing takes: at 1 the sound cuts out. */
        MKT_NODISCARD auto GetLoad() const -> core::f32;

        /**
         * Queries how long mixed audio waits in the device before it is heard.
         *
         * @return Seconds of output buffering ( every period the device keeps ), or zero without a device.
         */
        MKT_NODISCARD auto GetOutputLatencySeconds() const -> core::f64;

        /** The places around the listener, from now on. Those that are gone ring out. Four can be heard at once. */
        auto SetEchoes( eastl::span<const EchoPlace> places ) -> void;

        /** How many frames it has played. */
        MKT_NODISCARD auto GetFrame() const -> core::u64;

        /** Starts keeping what the device plays, dropping what an earlier capture left. */
        auto StartCapture() -> void;
        auto StopCapture() -> void;

        /** Hands over what was played since the last call, as interleaved stereo samples. */
        MKT_NODISCARD auto TakeCapture() -> eastl::vector<float>;

        /** Queries the mixer's sample rate, or zero when uninitialized. */
        MKT_NODISCARD auto GetSampleRate() const -> core::u32;

        /**
         * Constructs a device with exclusive EASTL ownership.
         *
         * @param description Device configuration.
         * @return Owning pointer to an uninitialized device; call Init() before use.
         * Construction/allocation errors propagate.
         */
        MKT_NODISCARD static auto Create( const AudioDeviceDescription& description ) -> eastl::unique_ptr<AudioDevice>;

        /**
         * Calls Shutdown() before destroying backend storage.
         * Defined for pimpl purposes
         */
        ~AudioDevice();

    private:
        // [Internal types]
        friend class Audio;
        friend class AudioListener;
        friend class AudioSource;
        friend class AudioMixer;

        struct Impl;

    private:
        eastl::unique_ptr<Impl> mImpl;
        bool mInitialized{};
    };
}// namespace mikoto::audio

#endif// MIKOTO_AUDIO_AUDIO_DEVICE_HH
