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


#ifndef MIKOTO_RUNTIME_GAME_START_HH
#define MIKOTO_RUNTIME_GAME_START_HH

#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/YamlParser.hh>

#include <Multiplayer/NetworkTypes.hh>

#include <Project/Project.hh>

#include <Renderer/Core/SceneRenderer.hh>

namespace mikoto::scene {
    class World;
}

namespace mikoto::runtime {

    /** What a game does about other machines as it starts, before any script asks for it. */
    struct NetworkStart {
        multiplayer::NetworkRole mRole{ multiplayer::NetworkRole::eOffline };
        core::u16 mPort{ multiplayer::kDefaultNetworkPort };
        eastl::string mAddress{}; /**< a client's server */
    };

    /** What to show of the renderer's work, for looking into a game. */
    struct DebugStart {
        bool mShowsPerformance{};
        eastl::optional<renderer::FinalImageType> mView{};
    };

    /** The render output that goes by this name on the command line. */
    MKT_NODISCARD auto FindDebugView( eastl::string_view name ) -> eastl::optional<renderer::FinalImageType>;

    /** Every name FindDebugView knows, with commas between them. */
    MKT_NODISCARD auto GetDebugViewNames() -> eastl::string;

    /** What the Network entry of a game.yaml says: a Role ( Client, Host or Server ), an Address and a Port. Throws for a role there isn't. */
    MKT_NODISCARD auto ReadNetworkStart( const yaml::Node &node ) -> NetworkStart;
    MKT_NODISCARD auto WriteNetworkStart( const NetworkStart &start ) -> yaml::Node;

    /** Gives the project's settings to the services and loads its first scene. Throws without one. */
    MKT_NODISCARD auto LoadFirstScene( const project::Project &project ) -> scene::World *;

    /** Hosts, serves or joins, once the scene plays. Throws when the port or the address can't be used. */
    auto StartNetwork( const scene::World &world, const NetworkStart &start ) -> void;
}// namespace mikoto::runtime

#endif// MIKOTO_RUNTIME_GAME_START_HH
