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

#include <exception>
#include <filesystem>
#include <string>

#include <EASTL/unique_ptr.h>

#include <ankerl/unordered_dense.h>

#include <Assets/Prefab.hh>

#include <Scene/Actor.hh>
#include <Scene/World.hh>
#include <Scene/Components/CoreComponents.hh>

#include <Scripting/Api/ScriptContext.hh>
#include <Scripting/Behaviour/ProjectScripts.hh>

#include "ScriptApiImplementation.g.hh"

namespace mikoto::scripting::api {

    /** A prefab file read once and kept while the file is unchanged: spawners instantiate the
     * same prefab many times.
     */
    struct CachedPrefab {
        std::filesystem::file_time_type mWritten{};
        eastl::unique_ptr<asset::Prefab> mPrefab{};
    };

    // Engine thread only, as every API call.
    static ankerl::unordered_dense::map<std::string, CachedPrefab> sPrefabs{};

    static auto LoadPrefab( eastl::string_view path ) -> const asset::Prefab & {
        const auto absolute{ ProjectScripts::Resolve( path ).GetPathTyped<std::filesystem::path>() };
        std::error_code error{};
        const auto written{ std::filesystem::last_write_time( absolute, error ) };

        if ( error ) {
            ThrowScriptError( "the prefab file was not found" );
        }

        auto &cached{ sPrefabs[absolute.string()] };

        if ( cached.mPrefab && cached.mWritten == written ) {
            return *cached.mPrefab;
        }

        auto prefab{ eastl::make_unique<asset::Prefab>() };

        try {
            prefab->Deserialize( filesystem::Path{ absolute } );
        }
        catch ( const std::exception & ) {
            ThrowScriptError( "the prefab file could not be read" );
        }

        cached = { .mWritten = written, .mPrefab = eastl::move( prefab ) };
        return *cached.mPrefab;
    }

    auto Actor::GetName( scene::Actor &self ) -> eastl::string {
        return self.GetComponent<scene::TagComponent>().GetTag();
    }

    auto Actor::SetName( scene::Actor &self, eastl::string_view value ) -> void {
        self.GetComponent<scene::TagComponent>().SetTag( value );
    }

    auto Actor::GetActiveSelf( scene::Actor &self ) -> bool {
        return self.GetComponent<scene::TagComponent>().IsActive();
    }

    // An inactive parent deactivates everything under it, as in Unity's hierarchy.
    auto Actor::GetActiveInHierarchy( scene::Actor &self ) -> bool {
        auto &world{ ScriptContext::RequireCurrent() };

        for ( const auto *current{ &self }; current != nullptr; ) {
            if ( !current->GetComponent<scene::TagComponent>().IsActive() ) {
                return false;
            }

            const auto &parent{ current->GetComponent<scene::RelationComponent>().GetParent() };
            current = parent ? world.FindByID( *parent ) : nullptr;
        }

        return true;
    }

    auto Actor::GetTransform( scene::Actor &self ) -> scene::Actor * {
        return &self;
    }

    auto Actor::SetActive( scene::Actor &self, bool value ) -> void {
        self.GetComponent<scene::TagComponent>().SetActive( value );
    }

    auto Actor::Find( eastl::string_view name ) -> scene::Actor * {
        return ScriptContext::RequireCurrent().FindFirstByName( name );
    }

    auto Actor::Destroy( scene::Actor *actor, core::f32 delay ) -> void {
        if ( actor == nullptr ) {
            return;
        }

        const auto id{ ScriptContext::GetActorId( *actor ) };

        if ( delay > 0.0f ) {
            ScriptContext::DestroyLater( id, delay );
            return;
        }

        ScriptContext::RequireCurrent().RemoveActor( id );
    }

    auto Actor::HasComponent( scene::Actor &self, ComponentType type ) -> bool {
        return HasComponentOf( self, type );
    }

    // The world copies the actor with its children and components; behaviours are data, so the
    // copy's instances are created at the next frame, as Unity's Start follows Instantiate.
    auto Actor::Instantiate( scene::Actor *original, const core::float3 &position, const core::quat &rotation, scene::Actor *parent ) -> scene::Actor * {
        if ( original == nullptr ) {
            ThrowScriptError( "Instantiate needs an actor to copy" );
        }

        auto *copy{ ScriptContext::RequireCurrent().DuplicateActor( original ) };

        if ( copy == nullptr ) {
            ThrowScriptError( "the actor could not be copied" );
        }

        Transform::SetParent( *copy, parent, false );
        Transform::SetPosition( *copy, position );
        Transform::SetRotation( *copy, rotation );
        return copy;
    }

    // As Instantiate: the new actors' behaviours are created at the next frame.
    auto Actor::InstantiatePrefab( eastl::string_view path, const core::float3 &position, const core::quat &rotation, scene::Actor *parent ) -> scene::Actor * {
        auto *root{ LoadPrefab( path ).Instantiate( ScriptContext::RequireCurrent() ) };

        if ( root == nullptr ) {
            ThrowScriptError( "the prefab could not be instantiated" );
        }

        Transform::SetParent( *root, parent, false );
        Transform::SetPosition( *root, position );
        Transform::SetRotation( *root, rotation );
        return root;
    }

}// namespace mikoto::scripting::api
