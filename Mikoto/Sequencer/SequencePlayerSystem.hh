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


#ifndef MIKOTO_SEQUENCER_SEQUENCE_PLAYER_SYSTEM_HH
#define MIKOTO_SEQUENCER_SEQUENCE_PLAYER_SYSTEM_HH

#include <EASTL/unique_ptr.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Scene/WorldSystem.hh>
#include <Sequencer/SequenceInstance.hh>
#include <Sequencer/SequenceOverlay.hh>
#include <Sequencer/Tweens.hh>

namespace mikoto::sequencer {

    /** The sequences that play in a world, by the actor whose SequencePlayerComponent plays them. */
    class SequencePlayers final : public core::INonCopyable {
    public:
        /** The actor's sequence, made ready the first time and after its component names another file; null
         * without one, or outside Play. */
        MKT_NODISCARD auto Resolve( scene::World &world, const scene::Actor &actor ) -> SequenceInstance *;

        MKT_NODISCARD static auto Get( scene::World &world ) -> SequencePlayers &;

    public:
        struct Player {
            eastl::unique_ptr<SequenceInstance> mInstance{};
            filesystem::Path mPath{};
        };

        ankerl::unordered_dense::map<core::u64, Player> mPlayers{};
        /** Values scripts move over time. */
        Tweens mTweens{};
    };

    /** Plays the scene's sequences and tweens: after the scripts, and before animation, physics and what follows
     * them, which all see what the sequences set. */
    class SequencePlayerSystem final : public scene::WorldSystem {
    public:
        static auto Register() -> void;
        static auto Unregister() -> void;

        auto Update( scene::WorldFrame &frame ) -> void override;
        auto LateUpdate( scene::WorldFrame &frame ) -> void override;
        auto OnClear( scene::World &world ) -> void override;
        auto OnStateChanged( scene::World &world, scene::WorldState previous, scene::WorldState next ) -> void override;

        MKT_NODISCARD auto GetPhase() const -> scene::WorldPhase override;

    private:
        // [Internal usage]
        auto StopAll( scene::World &world ) -> void;

    private:
        SequenceOverlay mOverlay{};
        /** Whether this frame's sequences chose the camera. */
        bool mCuts{};
        bool mTookInput{};
    };

}// namespace mikoto::sequencer

#endif// MIKOTO_SEQUENCER_SEQUENCE_PLAYER_SYSTEM_HH
