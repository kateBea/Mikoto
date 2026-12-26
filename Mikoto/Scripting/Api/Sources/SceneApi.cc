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


#include <Multiplayer/MultiplayerSystem.hh>

#include <Scripting/Api/ScriptContext.hh>
#include <Scripting/Game/GameFlow.hh>

#include "ScriptApiImplementation.g.hh"

// SceneManager and Game: the script side of GameFlowWorldSystem.

namespace mikoto::scripting::api {

    // The current world's game flow, which exists while the world plays.
    static auto RequireFlow() -> GameFlowWorldSystem & {
        auto *flow{ GameFlowWorldSystem::Find( ScriptContext::RequireCurrent() ) };

        if ( flow == nullptr ) {
            ThrowScriptError( "scenes load only during Play" );
        }

        return *flow;
    }

    // In somebody else's game the server says where everybody is.
    static auto RequireOwnGame() -> void {
        const auto *system{ multiplayer::MultiplayerSystem::Find( ScriptContext::RequireCurrent() ) };

        if ( system && !system->IsServer() ) {
            ThrowScriptError( "the server chooses the scene of a game that is played together" );
        }
    }

    static auto FindFlow() -> GameFlowWorldSystem * {
        auto *world{ ScriptContext::GetCurrent() };
        return world ? GameFlowWorldSystem::Find( *world ) : nullptr;
    }

    static auto RequirePath( eastl::string_view path ) -> eastl::string_view {
        if ( path.empty() ) {
            ThrowScriptError( "the scene path is empty" );
        }

        return path;
    }

    auto SceneManager::LoadScene( eastl::string_view path, core::f32 fadeSeconds ) -> void {
        RequireOwnGame();
        RequireFlow().LoadScene( RequirePath( path ), fadeSeconds, {} );
    }

    auto SceneManager::LoadSceneWithLoadingScreen( eastl::string_view path, eastl::string_view loadingScene, core::f32 fadeSeconds ) -> void {
        RequireOwnGame();
        RequireFlow().LoadScene( RequirePath( path ), fadeSeconds, RequirePath( loadingScene ) );
    }

    auto SceneManager::LoadSceneAdditive( eastl::string_view path ) -> void {
        RequireFlow().LoadSceneAdditive( RequirePath( path ) );
    }

    auto SceneManager::UnloadScene( eastl::string_view path ) -> void {
        RequireFlow().UnloadScene( RequirePath( path ) );
    }

    auto SceneManager::IsSceneLoaded( eastl::string_view path ) -> bool {
        const auto *flow{ FindFlow() };
        return flow && !path.empty() && flow->IsSceneLoaded( path );
    }

    auto SceneManager::GetActiveScene() -> eastl::string {
        const auto *flow{ FindFlow() };
        return flow ? flow->GetActiveScene() : eastl::string{};
    }

    auto SceneManager::GetIsLoading() -> bool {
        const auto *flow{ FindFlow() };
        return flow && flow->IsLoading();
    }

    auto SceneManager::GetLoadingProgress() -> core::f32 {
        const auto *flow{ FindFlow() };
        return flow ? flow->GetLoadingProgress() : 1.0f;
    }

    auto SceneManager::FadeOut( core::f32 seconds, const core::float4 &color ) -> void {
        RequireFlow().FadeOut( seconds, color );
    }

    auto SceneManager::FadeIn( core::f32 seconds ) -> void {
        RequireFlow().FadeIn( seconds );
    }

    auto SceneManager::GetFadeAmount() -> core::f32 {
        const auto *flow{ FindFlow() };
        return flow ? flow->GetFadeAmount() : 0.0f;
    }

    auto Game::GetInstanceActor() -> scene::Actor * {
        const auto *flow{ FindFlow() };
        return flow ? flow->GetInstanceActor() : nullptr;
    }

    auto Game::GetLevelActor() -> scene::Actor * {
        const auto *flow{ FindFlow() };
        return flow ? flow->GetLevelActor() : nullptr;
    }

}// namespace mikoto::scripting::api
