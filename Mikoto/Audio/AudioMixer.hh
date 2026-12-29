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

#ifndef AUDIO_AUDIO_MIXER
#define AUDIO_AUDIO_MIXER

#include <EASTL/unique_ptr.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Service.hh>

namespace mikoto::audio {

    class AudioDevice;
    class AudioSource;

    /** Groups of sounds with a volume each, all mixed into the master group. */
    class AudioMixer final : public core::ServiceBase {
    public:
        explicit AudioMixer( AudioDevice* device );

        auto Shutdown() -> void override;
        auto Initialize() -> void override;

        /** Groups that went into this one go into the master from then on. */
        auto RemoveGroup( core::u64 id ) -> void;
        auto SetVolume( core::f32 volume, bool muted ) -> void;

        /** Sends a group into another one; 0 is the master. False when that would make a loop. */
        auto RouteGroup( core::u64 id, core::u64 output ) -> bool;

        /** Removes the groups that weren't updated since BeginUpdate. */
        auto EndUpdate() -> void;

        /** Starts a round of UpdateGroup calls, one for each group that still exists. */
        auto BeginUpdate() -> void;

        /** How loud all of it is, left and right: 1 is the loudest that plays without distortion. */
        MKT_NODISCARD auto GetLevels() const -> core::float2;

        /** The same for one group; silence for one that isn't here. */
        MKT_NODISCARD auto GetGroupLevels( core::u64 id ) const -> core::float2;

        /** Makes the group if needed and sets its volume. */
        MKT_NODISCARD auto UpdateGroup( core::u64 id, core::f32 volume, bool muted ) -> bool;

        ~AudioMixer() override;

    private:
        // [Internal types]
        friend class AudioSource;
        struct Impl;

    private:
        eastl::unique_ptr<Impl> mImpl{};
        AudioDevice* mDevice{};
    };
}// namespace mikoto::audio

#endif
