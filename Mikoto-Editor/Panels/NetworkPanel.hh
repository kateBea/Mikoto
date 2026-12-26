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


#ifndef MIKOTO_PANELS_NETWORK_PANEL_HH
#define MIKOTO_PANELS_NETWORK_PANEL_HH

#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Panels/Panel.hh>

namespace mikoto::multiplayer {
    struct ActorReport;
    class MultiplayerSystem;
}

namespace mikoto::editor {
    struct EditorState;

    /** What the Network panel is made with. */
    struct NetworkPanelCreateInfo {
        EditorState* mState{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** Who plays the running game, what goes between them, and which actors and values cost the most of it. */
    class NetworkPanel final : public Panel {
    public:
        explicit NetworkPanel( const NetworkPanelCreateInfo& info );

        auto OnRender( core::f32 timeStep ) -> void override;

    private:
        /** What an actor has cost, and what it costs now. */
        struct Cost {
            core::u64 mBytes{};
            core::f32 mPerSecond{};
        };

    private:
        // [Internal usage]
        auto DrawPlayers( multiplayer::MultiplayerSystem& system ) -> void;
        auto DrawTraffic( const multiplayer::MultiplayerSystem& system ) -> void;
        auto DrawActors( multiplayer::MultiplayerSystem& system ) -> void;
        auto DrawActor( const multiplayer::MultiplayerSystem& system, const multiplayer::ActorReport& report, core::f32 most ) -> void;
        auto MeasureCosts( const eastl::vector<multiplayer::ActorReport>& reports ) -> void;

        /** The game of the player that is looked at, or null while nothing is played together. */
        MKT_NODISCARD auto FindSystem() -> multiplayer::MultiplayerSystem*;

    private:
        EditorState* mState{};

        core::u32 mShownPlayer{};

        core::f64 mMeasured{};
        ankerl::unordered_dense::map<core::u32, Cost> mCosts{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_NETWORK_PANEL_HH
