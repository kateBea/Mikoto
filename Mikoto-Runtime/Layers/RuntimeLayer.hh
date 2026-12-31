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

#ifndef MIKOTO_RUNTIME_RUNTIME_LAYER_HH
#define MIKOTO_RUNTIME_RUNTIME_LAYER_HH

#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>

#include <Application/GameStart.hh>

#include <Engine/Layer.hh>

#include <Renderer/Core/SceneRenderer.hh>

#include <Scene/SceneCamera.hh>

#include <Project/Project.hh>

namespace mikoto::runtime {

    /**
     * Runs the project's startup scene and renders its active Main Camera.
     * SceneManager owns the scene; this layer owns the renderer. OnDestroy
     * stops Play and releases GPU resources before unloading the scene.
     */
    class RuntimeLayer final : public engine::ILayer {
    public:
        RuntimeLayer( platform::IWindow* window, project::Project& project, const NetworkStart &network, const DebugStart &debug );

        auto OnCreate() -> void override;
        auto OnDestroy() -> void override;
        auto OnUpdate( float timeStep ) -> void override;
        auto OnRender( float deltaTime ) -> void override;
        auto OnEvent( platform::Event& event ) -> void override;

        auto CancelInput() -> void;

        MKT_NODISCARD auto GetName() const -> eastl::string_view override;

    private:
        // [Internal usage]
        auto UpdateCamera() -> void;

        /** The project's renderer settings with the player's quality over them ( GameSettings ). */
        auto ApplyRendererSettings() -> void;

    private:
        eastl::string mName{};

        platform::IWindow* mWindow{};
        project::Project* mProject{};
        NetworkStart mNetwork{};
        DebugStart mDebug{};
        scene::World* mScene{};
        scene::SceneCamera mCamera{};
        eastl::unique_ptr<renderer::ISceneRenderer> mRenderer{};
        bool mPointerDown{};

        // The GameSettings revision the renderer last took.
        core::u64 mSettingsRevision{};
    };
}// namespace mikoto::runtime

#endif// MIKOTO_RUNTIME_RUNTIME_LAYER_HH
