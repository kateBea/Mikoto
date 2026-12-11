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

#include <EASTL/unique_ptr.h>

#include <Core/Core.hh>
#include <Core/Profiler.hh>

#include <Filesystem/Path.hh>

#include <Material/Graph/MaterialParameterCollection.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Scripting/Script.hh>
#include <Scripting/ScriptWorldSystem.hh>
#include <Scripting/ScriptingService.hh>

namespace mikoto::scripting {

    static constexpr eastl::string_view kScriptSystemName{ "Scripting.Scripts" };

    static auto OnScriptRemoved( entt::registry &registry, entt::entity entity ) -> void {
        MKT_BEGIN_PROFILER();

        auto script{ registry.get<scene::ScriptComponent>( entity ).GetHandle() };

        if ( !script ) {
            return;
        }

        script->Stop();

        if ( auto *service{ ScriptingService::GetPtr() } ) {
            if ( auto *lua{ service->GetLuaScriptingService() } ) {
                lua->ReleaseEntityScripts( script->GetEntity() );
            }
        }
    }

    auto ScriptWorldSystem::GetPhase() const -> scene::WorldPhase {
        return scene::WorldPhase::eScripts;
    }

    auto ScriptWorldSystem::Register() -> void {
        scene::WorldSystemRegistry::Register( kScriptSystemName, [] { return eastl::make_unique<ScriptWorldSystem>(); } );
    }

    auto ScriptWorldSystem::Unregister() -> void {
        scene::WorldSystemRegistry::Unregister( kScriptSystemName );
    }

    auto ScriptWorldSystem::Attach( scene::World &world ) -> void {
        mWorld = &world;

        auto &registry{ world.GetRegistry() };
        registry.on_construct<scene::ScriptComponent>().connect<&ScriptWorldSystem::OnScriptAdded>( *this );
        registry.on_destroy<scene::ScriptComponent>().connect<&OnScriptRemoved>();
    }

    auto ScriptWorldSystem::Detach( scene::World &world ) -> void {
        auto &registry{ world.GetRegistry() };
        registry.on_construct<scene::ScriptComponent>().disconnect<&ScriptWorldSystem::OnScriptAdded>( *this );
        registry.on_destroy<scene::ScriptComponent>().disconnect<&OnScriptRemoved>();

        mWorld = nullptr;
    }

    auto ScriptWorldSystem::OnScriptAdded( entt::registry &registry, entt::entity handle ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mWorld || mWorld->IsLoadingActorArchive() ) {
            return;
        }

        auto *service{ ScriptingService::GetPtr() };
        auto *entity{ mWorld->FindByHandle( handle ) };

        if ( !service || !entity ) {
            return;
        }

        const auto language{ registry.get<scene::ScriptComponent>( handle ).GetLanguage() };
        const filesystem::Path path{ registry.get<scene::ScriptComponent>( handle ).GetFilePath() };
        const bool playing{ mWorld->IsPlaying() };
        ScriptHandle script{};

        // Outside Play a component without a file gets an editor script object; in Play a
        // component with a file loads and runs it.
        if ( path.IsEmpty() && !playing ) {
            script = service->CreateScript( language, entity, true );
        }
        else if ( !path.IsEmpty() && playing ) {
            script = service->LoadScript( language, path, entity, false );
        }

        // Loading can run user code that changes the registry: resolve the component again.
        if ( registry.valid( handle ) ) {
            if ( auto *component{ registry.try_get<scene::ScriptComponent>( handle ) } ) {
                component->SetScript( script );
            }
        }
    }

    auto ScriptWorldSystem::Update( scene::WorldFrame &frame ) -> void {
        MKT_BEGIN_PROFILER();

        // Contacts from the last physics steps, drained in every state so a stale batch
        // never reaches scripts; delivered only while playing.
        frame.mWorld.DispatchPhysicsEvents();

        if ( frame.mState != scene::WorldState::ePlaying ) {
            return;
        }

        auto &registry{ frame.mWorld.GetRegistry() };
        mUpdateOrder.clear();

        for ( const auto handle: registry.view<scene::ScriptComponent, scene::TagComponent>() ) {
            mUpdateOrder.push_back( handle );
        }

        for ( const auto entity: mUpdateOrder ) {
            if ( !registry.valid( entity ) ) {
                continue;
            }

            const auto *tag{ registry.try_get<scene::TagComponent>( entity ) };
            auto *script{ registry.try_get<scene::ScriptComponent>( entity ) };

            if ( !tag || !tag->IsActive() || !script ) {
                continue;
            }

            // Components added or reassigned during Play load through the same path.
            if ( script->GetHandle().IsEmpty() ) {
                OnScriptAdded( registry, entity );
                script = registry.valid( entity ) ? registry.try_get<scene::ScriptComponent>( entity ) : nullptr;
            }

            if ( ScriptHandle handle{ script ? script->GetHandle() : ScriptHandle{} } ) {
                handle->Update( frame.mTime.mDelta );
            }
        }
    }

    auto ScriptWorldSystem::OnClear( scene::World &world ) -> void {
        if ( auto *service{ ScriptingService::GetPtr() } ) {
            if ( auto *dotnet{ service->GetDotnetScriptingService() } ) {
                dotnet->Stop( world );
            }
        }
    }

    auto ScriptWorldSystem::OnStateChanged( scene::World &world, scene::WorldState previous, scene::WorldState next ) -> void {
        if ( previous == next ) {
            return;
        }

        if ( previous == scene::WorldState::ePlaying ) {
            StopScripts( world );

            // Values scripts set on parameter collections end with play.
            material::graph::ClearCollectionValues();
        }

        if ( next == scene::WorldState::ePlaying ) {
            StartScripts( world );
        }
    }

    auto ScriptWorldSystem::StopScripts( scene::World &world ) -> void {
        for ( auto [entity, script]: world.GetRegistry().view<scene::ScriptComponent>().each() ) {
            if ( auto handle{ script.GetHandle() } ) {
                handle->Stop();
            }
        }

        if ( auto *service{ ScriptingService::GetPtr() } ) {
            service->GetDotnetScriptingService()->Stop( world );
        }
    }

    auto ScriptWorldSystem::StartScripts( scene::World &world ) -> void {
        auto *service{ ScriptingService::GetPtr() };

        if ( !service ) {
            return;
        }

        auto &registry{ world.GetRegistry() };
        mUpdateOrder.clear();

        for ( const auto handle: registry.view<scene::ScriptComponent>() ) {
            mUpdateOrder.push_back( handle );
        }

        for ( const auto handle: mUpdateOrder ) {
            const auto *script{ registry.valid( handle ) ? registry.try_get<scene::ScriptComponent>( handle ) : nullptr };

            if ( !script || script->GetFilePath().IsEmpty() ) {
                continue;
            }

            const filesystem::Path path{ script->GetFilePath() };
            auto loaded{ service->LoadScript( script->GetLanguage(), path, world.FindByHandle( handle ), false ) };

            // Loading can run Lua initialization, which can change the registry.
            if ( !registry.valid( handle ) ) {
                continue;
            }

            if ( auto *current{ registry.try_get<scene::ScriptComponent>( handle ) } ) {
                current->SetScript( loaded );

                if ( loaded ) {
                    loaded->Start( world );
                }
            }
        }
    }
}// namespace mikoto::scripting
