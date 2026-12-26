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


#ifndef MIKOTO_RUNTIME_SERVER_LAYER_HH
#define MIKOTO_RUNTIME_SERVER_LAYER_HH

#include <Application/GameStart.hh>

#include <Engine/Layer.hh>

namespace mikoto::runtime {

    /** Runs the game for the players that connect. There is no picture, no sound and nobody at the keyboard. */
    class ServerLayer final : public engine::ILayer {
    public:
        ServerLayer( project::Project &project, const NetworkStart &network );

        auto OnCreate() -> void override;
        auto OnDestroy() -> void override;
        auto OnUpdate( float timeStep ) -> void override;
        auto OnRender( float deltaTime ) -> void override;
        auto OnEvent( platform::Event &event ) -> void override;

        MKT_NODISCARD auto GetName() const -> eastl::string_view override;

    private:
        project::Project &mProject;
        NetworkStart mNetwork{};
        scene::World *mScene{};
    };
}// namespace mikoto::runtime

#endif// MIKOTO_RUNTIME_SERVER_LAYER_HH
