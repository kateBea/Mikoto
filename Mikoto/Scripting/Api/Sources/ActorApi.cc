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

#include <Physics/PhysicsComponentCapabilities.hh>
#include <Physics/PhysicsSceneBridge.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/TagsAndLayers.hh>
#include <Scene/Utility.hh>
#include <Scene/World.hh>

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

    // An actor stores no tag for Untagged; scripts see Unity's name for it.
    auto Actor::GetTag( scene::Actor &self ) -> eastl::string {
        const auto &tag{ self.GetComponent<scene::TagComponent>().GetActorTag() };
        return tag.empty() ? eastl::string{ scene::kUntagged } : tag;
    }

    auto Actor::SetTag( scene::Actor &self, eastl::string_view value ) -> void {
        if ( !scene::ProjectTagsAndLayers::Get().HasTag( value ) ) {
            ThrowScriptError( std::string{ "the project has no tag \"" } + std::string{ value.data(), value.size() } + "\" ( Project Settings > Tags and layers )" );
        }

        self.GetComponent<scene::TagComponent>().SetActorTag( value );
    }

    auto Actor::GetLayer( scene::Actor &self ) -> core::i32 {
        return core::as<core::i32>( self.GetComponent<scene::TagComponent>().GetLayer() );
    }

    auto Actor::SetLayer( scene::Actor &self, core::i32 value ) -> void {
        if ( value < 0 || value >= core::as<core::i32>( scene::kLayerCount ) ) {
            ThrowScriptError( "a layer is a number from 0 to 31" );
        }

        self.GetComponent<scene::TagComponent>().SetLayer( core::as<core::u32>( value ) );
    }

    auto Actor::CompareTag( scene::Actor &self, eastl::string_view tag ) -> bool {
        return GetTag( self ) == tag;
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

    // Untagged matches actors that store no tag.
    static auto HasActorTag( const scene::Actor &actor, eastl::string_view tag ) -> bool {
        const auto &own{ actor.GetComponent<scene::TagComponent>().GetActorTag() };
        return tag == scene::kUntagged ? own.empty() : own == tag;
    }

    // Actors in creation order, as Find walks them.
    auto Actor::FindWithTag( eastl::string_view tag ) -> scene::Actor * {
        for ( const auto &[id, actor]: ScriptContext::RequireCurrent().GetActors() ) {
            if ( HasActorTag( *actor, tag ) ) {
                return actor.get();
            }
        }

        return nullptr;
    }

    auto Actor::FindActorsWithTag( eastl::string_view tag ) -> eastl::vector<scene::Actor *> {
        eastl::vector<scene::Actor *> found{};

        for ( const auto &[id, actor]: ScriptContext::RequireCurrent().GetActors() ) {
            if ( HasActorTag( *actor, tag ) ) {
                found.push_back( actor.get() );
            }
        }

        return found;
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

    /** Calls @p visit with the engine component a script adds or removes for @p type. Transform
     * is every actor's; Collider stands for several shape components and Renderer for a mesh's
     * material, so none of them has one to add. Returns false for those.
     */
    template<typename Visitor>
    static auto VisitScriptComponent( ComponentType type, Visitor &&visit ) -> bool {
        switch ( type ) {
            case ComponentType::eRigidbody: return visit.template operator()<scene::RigidBodyComponent>();
            case ComponentType::eHingeJoint: return visit.template operator()<scene::HingeJointComponent>();
            case ComponentType::eSliderJoint: return visit.template operator()<scene::SliderJointComponent>();
            case ComponentType::eDistanceJoint: return visit.template operator()<scene::DistanceJointComponent>();
            case ComponentType::eLight: return visit.template operator()<scene::LightComponent>();
            case ComponentType::eCamera: return visit.template operator()<scene::CameraComponent>();
            case ComponentType::eAudioSource: return visit.template operator()<scene::AudioSourceComponent>();
            case ComponentType::eAnimator: return visit.template operator()<scene::AnimatorComponent>();
            case ComponentType::eCharacterController: return visit.template operator()<scene::CharacterControllerComponent>();
            case ComponentType::eVehicle: return visit.template operator()<scene::VehicleComponent>();
            case ComponentType::eCanvas: return visit.template operator()<scene::CanvasComponent>();
            case ComponentType::eParticleSystem: return visit.template operator()<particles::ParticleSimulatorComponent>();
            case ComponentType::eText: return visit.template operator()<scene::TextComponent>();
            case ComponentType::eSpriteRenderer: return visit.template operator()<scene::SpriteRendererComponent>();
            case ComponentType::eTilemap: return visit.template operator()<scene::TilemapComponent>();
            case ComponentType::eDecal: return visit.template operator()<scene::DecalComponent>();
            case ComponentType::eVideoPlayer: return visit.template operator()<scene::VideoComponent>();
            case ComponentType::eReflectionProbe: return visit.template operator()<scene::ReflectionProbeComponent>();
            case ComponentType::eSpringArm: return visit.template operator()<scene::SpringArmComponent>();
            case ComponentType::eCameraShakeSource: return visit.template operator()<scene::CameraShakeSourceComponent>();
            case ComponentType::eUiDocument: return visit.template operator()<scene::UiDocumentComponent>();
            default: return false;
        }
    }

    // The component starts with the values the Add Component menu gives it; the world's
    // observers ( physics, audio, rendering ) pick it up as they do an editor edit.
    auto Actor::AddEngineComponent( scene::Actor &self, ComponentType type ) -> bool {
        return VisitScriptComponent( type, [&self]<typename Component>() {
            if ( self.HasComponent<Component>() ) {
                return true;
            }

            // Physics components the scene's engine cannot simulate are refused, as the menu does.
            if constexpr ( static_cast<bool>( physics::GetComponentCapability<Component>() ) ) {
                const auto *bridge{ ScriptContext::RequireCurrent().GetPhysics() };

                if ( bridge != nullptr && !physics::IsComponentSupported<Component>( bridge->GetCapabilities() ) ) {
                    return false;
                }
            }

            ( void )scene::AddDefaultComponent<Component>( self );
            return true;
        } );
    }

    auto Actor::RemoveEngineComponent( scene::Actor &self, ComponentType type ) -> bool {
        return VisitScriptComponent( type, [&self]<typename Component>() {
            if ( !self.HasComponent<Component>() ) {
                return false;
            }

            self.RemoveComponent<Component>();
            return true;
        } );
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
