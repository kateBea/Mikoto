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

#ifndef MIKOTO_SCENE_COMPONENTS_AUDIO_COMPONENTS_HH
#define MIKOTO_SCENE_COMPONENTS_AUDIO_COMPONENTS_HH

#include <EASTL/optional.h>

#include <Audio/AudioClip.hh>
#include <Audio/AudioSettings.hh>
#include <Audio/AudioSource.hh>

#include <Core/Core.hh>
#include <Core/Serializer.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Math/CoordinateSystem.hh>

namespace mikoto::scene {

    /** The world's master volume. */
    class AudioMixerComponent {
    public:
        auto SetMute( bool mute ) -> void;
        auto SetVolume( core::f32 volume ) -> void;

        MKT_NODISCARD auto IsMuted() const -> bool;
        MKT_NODISCARD auto GetVolume() const -> core::f32;

    private:
        core::f32 mVolume{ 1 };
        bool mIsMuted{};
    };

    /** A group of sounds with a volume of its own. */
    struct AudioMixerGroupComponent {
        core::u64 mMixerID{};
        core::u64 mOutputID{};
        float mVolume{ 1 };
        bool mMuted{};
    };

    /** A sound an actor plays: its clip, settings and output. AudioVoice plays it. The revision
     * changes with the settings. */
    class AudioSourceComponent : public core::RevisionTracked {
    public:
        AudioSourceComponent() = default;
        explicit AudioSourceComponent( const filesystem::Path &path );

        auto SetClip( const audio::AudioHandle &clip ) -> void;
        auto SetSettings( const audio::SourceSettings &settings ) -> void;

        MKT_NODISCARD auto GetClip() const -> audio::AudioHandle;
        MKT_NODISCARD auto GetSettings() const -> const audio::SourceSettings &;

    public:
        core::u64 mOutputID{};

        /** Plays as soon as it runs in the game, without a script. */
        bool mPlaysOnStart{};

    private:
        audio::AudioHandle mClip{};
        audio::SourceSettings mSettings{};
    };

    /** Where a listener is, where it faces and how it moves. */
    struct AudioListenerPose {
        core::float3 mPosition{};

        // Any length but zero will do.
        core::float3 mForward{ 0.0f, 0.0f, -1.0f };
        core::float3 mUp{ 0.0f, 1.0f, 0.0f };

        /** In meters per second, for the Doppler effect. */
        core::float3 mVelocity{};
    };

    /** The same pose, written in another coordinate system. */
    MKT_NODISCARD auto ConvertListenerPose( const AudioListenerPose &pose, math::CoordinateSystem from, math::CoordinateSystem to ) -> AudioListenerPose;

    /**
     * The ears of the scene: where the actor stands, or at a pose of their own. AudioListenerSlot
     * holds the device's side.
     */
    class AudioListenerComponent {
    public:
        auto SetEnabled( bool value ) -> void;
        /** Whether it listens from its actor's transform ( the default ) or from its own pose. */
        auto SetFollowsTransform( bool value ) -> void;
        /** Its own pose, in world space and in its coordinate system. */
        auto SetPose( const AudioListenerPose &pose ) -> void;
        /**
         * Which axes are forward and up: its actor's, when it follows the transform, or those its
         * own pose is written in, which is converted so the listener stays where it is. Empty for
         * the renderer's.
         */
        auto SetCoordinateSystem( eastl::optional<math::CoordinateSystem> system ) -> void;

        MKT_NODISCARD auto IsEnabled() const -> bool;
        MKT_NODISCARD auto FollowsTransform() const -> bool;

        MKT_NODISCARD auto UsesRendererCoordinates() const -> bool;
        MKT_NODISCARD auto GetCoordinateSystem() const -> math::CoordinateSystem;

        /** Its own pose, used when it doesn't follow the transform. */
        MKT_NODISCARD auto GetPose() const -> const AudioListenerPose &;

        /**
         * The pose it listens from, relative to the world's origin and in the engine's coordinate
         * system, as transforms are. One that follows its transform has no velocity here: that
         * comes from its movement.
         */
        MKT_NODISCARD auto GetListeningPose( const core::float4x4 &transform, const core::double3 &origin ) const -> AudioListenerPose;

    private:
        bool mEnabled{ true };
        bool mFollowsTransform{ true };
        eastl::optional<math::CoordinateSystem> mCoordinateSystem{};// the renderer's when empty
        AudioListenerPose mPose{};
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_AUDIO_COMPONENTS_HH
