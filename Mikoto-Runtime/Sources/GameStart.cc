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


#include <string>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/iterator.h>
#include <EASTL/string_view.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Filesystem/CacheDirectories.hh>

#include <Logging/Logger.hh>

#include <Multiplayer/MultiplayerSystem.hh>

#include <Physics/PhysicSystem.hh>

#include <Platform/InputSystem.hh>

#include <Scene/SceneManager.hh>
#include <Scene/TagsAndLayers.hh>
#include <Scene/World.hh>

#include <Scripting/Behaviour/ExecutionOrder.hh>
#include <Scripting/Game/GameFlow.hh>
#include <Scripting/ScriptingService.hh>

#include <Application/GameStart.hh>

namespace mikoto::runtime {

    using namespace core;

    // In the order of NetworkRole.
    static constexpr const char *kRoleNames[]{ "Offline", "Client", "Host", "Server" };

    static constexpr const char *kRoleKey{ "Role" };
    static constexpr const char *kAddressKey{ "Address" };
    static constexpr const char *kPortKey{ "Port" };

    struct DebugView {
        eastl::string_view mName{};
        renderer::FinalImageType mImage{};
    };

    static constexpr eastl::array kDebugViews{
        DebugView{ "wireframe", renderer::FinalImageType::eWireframe },
        DebugView{ "overdraw", renderer::FinalImageType::eOverdraw },
        DebugView{ "normals", renderer::FinalImageType::eGBuffer_Normals },
        DebugView{ "color", renderer::FinalImageType::eGBuffer_Color },
        DebugView{ "depth", renderer::FinalImageType::eDepthPrepass },
        DebugView{ "motion", renderer::FinalImageType::eMotion },
        DebugView{ "lods", renderer::FinalImageType::eLevelsOfDetail },
        DebugView{ "lights", renderer::FinalImageType::eLightContributionOverlay },
    };

    auto FindDebugView( const eastl::string_view name ) -> eastl::optional<renderer::FinalImageType> {
        const auto *found{ eastl::find_if( kDebugViews.begin(), kDebugViews.end(), [name]( const DebugView &view ) { return view.mName == name; } ) };
        return found == kDebugViews.end() ? eastl::nullopt : eastl::make_optional( found->mImage );
    }

    auto GetDebugViewNames() -> eastl::string {
        eastl::string names{};

        for ( const auto &view: kDebugViews ) {
            names += names.empty() ? "" : ", ";
            names.append( view.mName.data(), view.mName.size() );
        }

        return names;
    }

    auto ReadNetworkStart( const yaml::Node &node ) -> NetworkStart {
        NetworkStart start{};

        if ( !node ) {
            return start;
        }

        const auto role{ node[kRoleKey].as<std::string>( kRoleNames[0] ) };
        const auto found{ eastl::find( eastl::begin( kRoleNames ), eastl::end( kRoleNames ), eastl::string_view{ role.data(), role.size() } ) };

        if ( found == eastl::end( kRoleNames ) ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "game.yaml: '{}' is no network role. Use Client, Host or Server.", role ) );
        }

        start.mRole = static_cast<multiplayer::NetworkRole>( found - eastl::begin( kRoleNames ) );
        start.mAddress = node[kAddressKey].as<std::string>( "" ).c_str();
        start.mPort = node[kPortKey].as<u16>( start.mPort );
        return start;
    }

    auto WriteNetworkStart( const NetworkStart &start ) -> yaml::Node {
        yaml::Node node{};
        node[kRoleKey] = kRoleNames[static_cast<usize>( start.mRole )];
        node[kPortKey] = start.mPort;

        if ( !start.mAddress.empty() ) {
            node[kAddressKey] = start.mAddress.c_str();
        }

        return node;
    }

    auto LoadFirstScene( const project::Project &project ) -> scene::World * {
        MKT_BEGIN_PROFILER();

        // Before the scene: its assets are cached by project, and its behaviours name scripts
        // relative to it.
        filesystem::CacheDirectories::SetProject( project.GetLocation().GetDirectory(), project.GetCacheDirectory() );
        scripting::ScriptingService::Get()->SetProject( project.GetLocation().GetDirectory(), project.GetAssetsDirectory(), project.GetCacheDirectory(), false );

        if ( project.GetScenePath().IsEmpty() ) {
            MKT_THROW_RUNTIME_ERROR( "The project has no startup scene. Save a scene in the editor first." );
        }

        // Streamed hierarchies come from cooked cell files when the scene has a current cook.
        scene::World::SetCookedCellsEnabled( true );
        auto *world{ scene::SceneManager::Get()->Load( project.GetScenePath() ) };

        if ( !world ) {
            MKT_THROW_RUNTIME_ERROR( "Could not load the project's startup scene." );
        }

        physics::PhysicSystem::Get()->SetFixedStepRate( project.GetPhysicsStepRate() );

        if ( auto *input{ platform::InputSystem::GetPtr() } ) {
            input->SetActionMap( project.GetInputActions() );
        }

        scripting::ExecutionOrderTable::Set( project.GetExecutionOrder() );
        scene::ProjectTagsAndLayers::Set( project.GetTagsAndLayers() );
        scripting::GameFlowWorldSystem::SetProjectClasses( project.GetGameClasses() );
        scripting::GameFlowWorldSystem::SetStartScene( project.GetScenePath().GetC_Str() );
        return world;
    }

    auto StartNetwork( const scene::World &world, const NetworkStart &start ) -> void {
        using multiplayer::NetworkRole;

        auto *system{ multiplayer::MultiplayerSystem::Find( world ) };

        if ( start.mRole == NetworkRole::eOffline || !system ) {
            return;
        }

        if ( start.mRole == NetworkRole::eClient ) {
            if ( !system->Connect( start.mAddress ) ) {
                MKT_THROW_RUNTIME_ERROR( string::Format( "Cannot connect to '{}'.", start.mAddress ) );
            }

            return;
        }

        if ( !system->Host( start.mPort, start.mRole == NetworkRole::eHost ) ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Cannot host on port {}: another program may use it.", start.mPort ) );
        }

        MKT_CORE_LOGGER_INFO( "Network: waiting for players on port {}.", start.mPort );
    }

}// namespace mikoto::runtime
