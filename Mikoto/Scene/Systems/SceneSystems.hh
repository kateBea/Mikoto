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

// =================================================
// World systems for components the scene module owns: property keyframes,
// particles, spatial audio, water and render-to-texture captures. SceneManager
// registers them; scripts and video register their own from their services.
// =================================================

#ifndef MIKOTO_SCENE_SYSTEMS_SCENE_SYSTEMS_HH
#define MIKOTO_SCENE_SYSTEMS_SCENE_SYSTEMS_HH

#include <EASTL/shared_ptr.h>

#include <Audio/AudioMixer.hh>

#include <Core/Core.hh>

#include <Scene/WorldSystem.hh>

namespace mikoto::scene {

    /** World partition: splits the world into cells when it starts playing,
     * then loads the cells near the streaming sources and unloads the far ones every update.
     * It runs first, so scripts, animation and physics see this frame's cells. The editor's
     * scene is never split: Play runs on a copy, and Simulate does not stream.
     */
    class WorldPartitionSystem final : public WorldSystem {
    public:
        auto OnClear( World &world ) -> void override;
        auto Update( WorldFrame &frame ) -> void override;
        auto OnStateChanged( World &world, WorldState previous, WorldState next ) -> void override;

        MKT_NODISCARD auto GetPhase() const -> WorldPhase override;
    };

    /** The animation phase: keyframed properties first, then the world's skeletal animators, sprites
     * and decals.
     * It runs after scripts and before world matrices and physics, so ragdolls are driven
     * from this frame's pose. Keyframe previews in Idle use the same evaluator as Play;
     * animators run in every state unless suspended.
     */
    class AnimationWorldSystem final : public WorldSystem {
    public:
        auto Update( WorldFrame &frame ) -> void override;
        auto OnStateChanged( World &world, WorldState previous, WorldState next ) -> void override;

        MKT_NODISCARD auto GetPhase() const -> WorldPhase override;
    };

    /** Refreshes the world's wind areas from their components and advances wind time and
     * emitters. It runs in the animation phase, before physics steps cloth in the wind.
     */
    class WindSystem final : public WorldSystem {
    public:
        auto OnClear( World &world ) -> void override;
        auto Update( WorldFrame &frame ) -> void override;

        MKT_NODISCARD auto GetPhase() const -> WorldPhase override;
    };

    /** Mixer volumes and routing, then listener and source positions. */
    class AudioSystem final : public WorldSystem {
    public:
        auto Update( WorldFrame &frame ) -> void override;

        MKT_NODISCARD auto GetPhase() const -> WorldPhase override;

    private:
        /** Where every sound goes while the world has no focus. */
        eastl::shared_ptr<audio::AudioMixer> mMuted{};
    };

    /** Advances water simulations in every state, previews included. */
    class WaterSystem final : public WorldSystem {
    public:
        auto Update( WorldFrame &frame ) -> void override;

        MKT_NODISCARD auto GetPhase() const -> WorldPhase override;
    };

    /** Builds grooms' strands when their shapes change, in every state. */
    class GroomSystem final : public WorldSystem {
    public:
        auto Update( WorldFrame &frame ) -> void override;

        MKT_NODISCARD auto GetPhase() const -> WorldPhase override;
    };

    /** Captures additional camera views once the world is synchronized. */
    class CaptureSystem final : public WorldSystem {
    public:
        auto Update( WorldFrame &frame ) -> void override;

        MKT_NODISCARD auto GetPhase() const -> WorldPhase override;
    };

    auto RegisterSceneSystems() -> void;
    auto UnregisterSceneSystems() -> void;
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_SYSTEMS_SCENE_SYSTEMS_HH
