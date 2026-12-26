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


#include <Core/Profiler.hh>

#include <Scene/SceneManager.hh>
#include <Scene/World.hh>

#include <Scripting/ScriptingService.hh>

#include <Layers/ServerLayer.hh>

namespace mikoto::runtime {

    ServerLayer::ServerLayer( project::Project &project, const NetworkStart &network )
        : mProject{ project },
          mNetwork{ network } {
    }

    auto ServerLayer::OnCreate() -> void {
        MKT_BEGIN_PROFILER();

        mScene = LoadFirstScene( mProject );
        mScene->Update( 0.0f );
        mScene->SetState( scene::WorldState::ePlaying );
        StartNetwork( *mScene, mNetwork );
    }

    auto ServerLayer::OnUpdate( const float timeStep ) -> void {
        MKT_BEGIN_PROFILER();

        scripting::ScriptingService::Get()->SetInputFocus( false, false );
        mScene->Update( timeStep );
    }

    auto ServerLayer::OnRender( float ) -> void {
    }

    auto ServerLayer::OnEvent( platform::Event & ) -> void {
    }

    auto ServerLayer::GetName() const -> eastl::string_view {
        return "Server";
    }

    auto ServerLayer::OnDestroy() -> void {
        MKT_BEGIN_PROFILER();

        if ( !mScene ) {
            return;
        }

        mScene->SetState( scene::WorldState::eIdle );
        scene::SceneManager::Get()->Unload( mScene );
        mScene = nullptr;
        scene::SceneManager::Get()->CollectRetiredScenes();
    }

}// namespace mikoto::runtime
