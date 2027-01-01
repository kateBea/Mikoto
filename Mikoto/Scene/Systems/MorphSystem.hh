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

#ifndef MIKOTO_SCENE_SYSTEMS_MORPH_SYSTEM_HH
#define MIKOTO_SCENE_SYSTEMS_MORPH_SYSTEM_HH

#include <atomic>

#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <entt/entt.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Scene/Components/MorphComponents.hh>
#include <Scene/WorldSystem.hh>

namespace mikoto::scene {

    class Actor;

    /**
     * Brings together what moves the morph targets of a model and gives each mesh its weights: what was set for them, the
     * curves of the clips that play, blinking, and a mouth that follows a voice. Where several ask for one target the
     * strongest counts, so eyes that are closed already stay as they are when they blink. The renderer does the rest.
     */
    class MorphSystem final : public WorldSystem {
    public:
        auto Update( WorldFrame &frame ) -> void override;
        auto OnClear( World &world ) -> void override;
        auto OnStateChanged( World &world, WorldState previous, WorldState next ) -> void override;

        MKT_NODISCARD auto GetPhase() const -> WorldPhase override;

        /** The names of all morph targets that a MorphTargetsComponent at @p actor speaks for, in the order of the meshes. */
        MKT_NODISCARD static auto GetNames( const World &world, const Actor &actor ) -> eastl::vector<eastl::string>;
        /** How much of a target the model shows by itself. */
        MKT_NODISCARD static auto GetModelWeight( const World &world, const Actor &actor, eastl::string_view name ) -> core::f32;

    private:
        // [Internal types]
        struct Blink {
            core::f32 mWait{};
            core::f32 mTime{ -1.0f }; /**< into one that is under way, or negative */
            core::u32 mRandom{};
        };

        /** How far a voice opens the mouth over time. Read once from its file, by a worker. */
        struct Speech {
            eastl::vector<core::f32> mOpenings{};
            core::f32 mPerSecond{};
            std::atomic<bool> mIsReady{};
        };

        /** What an actor's components ask for at the moment. */
        struct Request {
            eastl::vector<eastl::string> mTargets{};
            core::f32 mValue{};
        };

        struct Face {
            core::u64 mLastSeen{};
            core::u64 mHierarchy{ ~core::u64{} }; /**< of the world when the meshes were looked up */
            eastl::vector<entt::entity> mMeshes{};
            eastl::vector<eastl::string> mBlinkTargets{};
            eastl::vector<eastl::string> mMouthTargets{};
            Blink mBlink{};
            core::f32 mMouth{};
        };

    private:
        // [Internal usage]
        auto FollowMeshes( const World &world, const Actor &actor, Face &face ) -> void;
        auto Show( World &world, const Actor &actor, const Face &face, eastl::span<const Request> requests ) -> void;
        auto ForgetMeshes( World &world ) -> void;

        MKT_NODISCARD auto MoveEyes( const BlinkComponent &component, Blink &blink, core::f32 seconds ) const -> core::f32;
        MKT_NODISCARD auto MoveMouth( const World &world, const Actor &actor, const LipSyncComponent &component, Face &face, core::f32 seconds ) -> core::f32;
        MKT_NODISCARD auto GetSpeech( const eastl::string &path ) -> const Speech &;

    private:
        ankerl::unordered_dense::map<entt::entity, Face> mFaces{};
        ankerl::unordered_dense::map<eastl::string, eastl::shared_ptr<Speech>> mSpeeches{}; /**< by sound file */
        eastl::vector<entt::entity> mShown{};
        eastl::vector<entt::entity> mShownBefore{};
        core::u64 mFrame{};
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_SYSTEMS_MORPH_SYSTEM_HH
