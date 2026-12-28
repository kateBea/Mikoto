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

#include <nlohmann/json.hpp>

#include <Assets/Prefab.hh>

#include <Physics/PhysicsComponentCapabilities.hh>
#include <Physics/PhysicsSceneBridge.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/TagsAndLayers.hh>
#include <Scene/Utility.hh>
#include <Scene/World.hh>

#include <Scripting/Api/PrefabFiles.hh>
#include <Scripting/Api/ScriptContext.hh>
#include <Scripting/Behaviour/BehaviourRuntime.hh>
#include <Scripting/Behaviour/BehaviourWorldSystem.hh>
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

    auto LoadPrefab( eastl::string_view path ) -> const asset::Prefab & {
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
            case ComponentType::eRagdoll: return visit.template operator()<scene::RagdollComponent>();
            case ComponentType::eCharacterController: return visit.template operator()<scene::CharacterControllerComponent>();
            case ComponentType::eVehicle: return visit.template operator()<scene::VehicleComponent>();
            case ComponentType::eCanvas: return visit.template operator()<scene::CanvasComponent>();
            case ComponentType::eParticleSystem: return visit.template operator()<particles::ParticleSimulatorComponent>();
            case ComponentType::eText: return visit.template operator()<scene::TextComponent>();
            case ComponentType::eSpriteRenderer: return visit.template operator()<scene::SpriteRendererComponent>();
            case ComponentType::eTilemap: return visit.template operator()<scene::TilemapComponent>();
            case ComponentType::eDecal: return visit.template operator()<scene::DecalComponent>();
            case ComponentType::eVideoPlayer: return visit.template operator()<scene::VideoComponent>();
            case ComponentType::eCameraCapture: return visit.template operator()<scene::TextureRenderComponent>();
            case ComponentType::eReflectionProbe: return visit.template operator()<scene::ReflectionProbeComponent>();
            case ComponentType::eSpline: return visit.template operator()<scene::SplineComponent>();
            case ComponentType::eWater: return visit.template operator()<scene::WaterSimulationComponent>();
            case ComponentType::eDryArea: return visit.template operator()<scene::DryAreaComponent>();
            case ComponentType::eSequencePlayer: return visit.template operator()<scene::SequencePlayerComponent>();
            case ComponentType::eNetworkActor: return visit.template operator()<scene::NetworkActorComponent>();
            case ComponentType::eSpringArm: return visit.template operator()<scene::SpringArmComponent>();
            case ComponentType::eCameraShakeSource: return visit.template operator()<scene::CameraShakeSourceComponent>();
            case ComponentType::eOutline: return visit.template operator()<scene::OutlineComponent>();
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

    static auto ToLanguage( const BehaviourLanguage language ) -> eastl::optional<ScriptLanguage> {
        switch ( language ) {
            case BehaviourLanguage::eCSharp: return ScriptLanguage::eCSharp;
            case BehaviourLanguage::eLua: return ScriptLanguage::eLua;
            case BehaviourLanguage::eCpp: return ScriptLanguage::eNative;
            default: return eastl::nullopt;
        }
    }

    /** The actor's first behaviour of the class called @p className, or null. */
    static auto FindBehaviourSlot( scene::Actor &self, const eastl::string_view className, const eastl::optional<ScriptLanguage> language = {} ) -> const scene::BehaviourSlot * {
        if ( !self.HasComponent<scene::BehaviourComponent>() ) {
            return nullptr;
        }

        for ( const auto &slot: self.GetComponent<scene::BehaviourComponent>().GetSlots() ) {
            if ( GetBehaviourClassName( slot ) == className && language.value_or( slot.mLanguage ) == slot.mLanguage ) {
                return &slot;
            }
        }

        return nullptr;
    }

    static auto RequireBehaviourSlot( scene::Actor &self, const eastl::string_view className ) -> const scene::BehaviourSlot & {
        const auto *slot{ FindBehaviourSlot( self, className ) };

        if ( slot == nullptr ) {
            ThrowScriptError( std::string{ "the actor has no behaviour called '" } + std::string{ className.data(), className.size() } + "'" );
        }

        return *slot;
    }

    static auto RequireBehaviours() -> BehaviourWorldSystem & {
        auto *system{ BehaviourWorldSystem::Find( ScriptContext::RequireCurrent() ) };

        if ( system == nullptr ) {
            ThrowScriptError( "this world runs no behaviours" );
        }

        return *system;
    }

    /** All the behaviour's fields as they are now, with @p field in them. */
    static auto ReadBehaviourFields( scene::Actor &self, const eastl::string_view className, const eastl::string_view field ) -> nlohmann::json {
        const auto &slot{ RequireBehaviourSlot( self, className ) };
        const auto text{ RequireBehaviours().ReadFields( ScriptContext::GetActorId( self ), slot ) };
        auto fields = nlohmann::json::parse( text.c_str(), nullptr, false );

        if ( !fields.is_object() || !fields.contains( std::string{ field.data(), field.size() } ) ) {
            ThrowScriptError( std::string{ "the behaviour '" } + std::string{ className.data(), className.size() } + "' has no saved field called '" + std::string{ field.data(), field.size() } + "'" );
        }

        return fields;
    }

    template<typename Value>
    static auto ReadBehaviourField( scene::Actor &self, const eastl::string_view className, const eastl::string_view field, bool ( nlohmann::json::*isKind )() const noexcept ) -> Value {
        const auto fields = ReadBehaviourFields( self, className, field );
        const auto &value{ fields[std::string{ field.data(), field.size() }] };

        if ( !( value.*isKind )() ) {
            ThrowScriptError( std::string{ "the field '" } + std::string{ field.data(), field.size() } + "' holds another kind of value" );
        }

        return value.get<Value>();
    }

    template<typename Value>
    static auto WriteBehaviourField( scene::Actor &self, const eastl::string_view className, const eastl::string_view field, const Value &value ) -> void {
        auto fields = ReadBehaviourFields( self, className, field );
        fields[std::string{ field.data(), field.size() }] = value;

        const auto slot{ RequireBehaviourSlot( self, className ).mId };
        ( void )self.GetComponent<scene::BehaviourComponent>().SetFields( slot, fields.dump().c_str() );
        RequireBehaviours().RefreshFields( ScriptContext::GetActorId( self ), slot );
    }

    auto Actor::AddBehaviour( scene::Actor &self, const eastl::string_view className, const BehaviourLanguage language ) -> bool {
        auto slot{ BehaviourRuntimes::MakeSlot( className, ToLanguage( language ) ) };

        if ( !slot ) {
            return false;
        }

        ( void )self.GetOrEmplace<scene::BehaviourComponent>().Add( eastl::move( *slot ) );
        RequireBehaviours().RefreshActor( ScriptContext::GetActorId( self ) );
        return true;
    }

    auto Actor::RemoveBehaviour( scene::Actor &self, const eastl::string_view className, const BehaviourLanguage language ) -> bool {
        const auto *slot{ FindBehaviourSlot( self, className, ToLanguage( language ) ) };
        return slot != nullptr && self.GetComponent<scene::BehaviourComponent>().Remove( slot->mId );
    }

    auto Actor::HasBehaviour( scene::Actor &self, const eastl::string_view className, const BehaviourLanguage language ) -> bool {
        return FindBehaviourSlot( self, className, ToLanguage( language ) ) != nullptr;
    }

    auto Actor::GetBehaviourEnabled( scene::Actor &self, const eastl::string_view className ) -> bool {
        const auto *slot{ FindBehaviourSlot( self, className ) };
        return slot != nullptr && slot->mEnabled;
    }

    auto Actor::SetBehaviourEnabled( scene::Actor &self, const eastl::string_view className, const bool value ) -> void {
        const auto slot{ RequireBehaviourSlot( self, className ).mId };
        ( void )self.GetComponent<scene::BehaviourComponent>().SetEnabled( slot, value );
        RequireBehaviours().RefreshSlot( ScriptContext::GetActorId( self ), slot );
    }

    auto Actor::GetBehaviourFloat( scene::Actor &self, const eastl::string_view className, const eastl::string_view field ) -> core::f32 {
        return ReadBehaviourField<core::f32>( self, className, field, &nlohmann::json::is_number );
    }

    auto Actor::SetBehaviourFloat( scene::Actor &self, const eastl::string_view className, const eastl::string_view field, const core::f32 value ) -> void {
        WriteBehaviourField( self, className, field, value );
    }

    auto Actor::GetBehaviourBool( scene::Actor &self, const eastl::string_view className, const eastl::string_view field ) -> bool {
        return ReadBehaviourField<bool>( self, className, field, &nlohmann::json::is_boolean );
    }

    auto Actor::SetBehaviourBool( scene::Actor &self, const eastl::string_view className, const eastl::string_view field, const bool value ) -> void {
        WriteBehaviourField( self, className, field, value );
    }

    auto Actor::GetBehaviourString( scene::Actor &self, const eastl::string_view className, const eastl::string_view field ) -> eastl::string {
        return ReadBehaviourField<std::string>( self, className, field, &nlohmann::json::is_string ).c_str();
    }

    auto Actor::SetBehaviourString( scene::Actor &self, const eastl::string_view className, const eastl::string_view field, const eastl::string_view value ) -> void {
        WriteBehaviourField( self, className, field, std::string{ value.data(), value.size() } );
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

    // Behaviours are data in the world. Whoever makes an actor can reach its behaviours at once, as
    // in Unity; they wake at the next frame.
    static auto CreateBehaviours( const scene::Actor &root ) -> void {
        if ( auto *behaviours{ BehaviourWorldSystem::Find( ScriptContext::RequireCurrent() ) } ) {
            behaviours->CreateBehaviours( root );
        }
    }

    // The world copies the actor with its children and components.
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
        CreateBehaviours( *copy );
        return copy;
    }

    auto Actor::InstantiatePrefab( eastl::string_view path, const core::float3 &position, const core::quat &rotation, scene::Actor *parent ) -> scene::Actor * {
        auto *root{ LoadPrefab( path ).Instantiate( ScriptContext::RequireCurrent() ) };

        if ( root == nullptr ) {
            ThrowScriptError( "the prefab could not be instantiated" );
        }

        Transform::SetParent( *root, parent, false );
        Transform::SetPosition( *root, position );
        Transform::SetRotation( *root, rotation );
        CreateBehaviours( *root );
        return root;
    }

}// namespace mikoto::scripting::api
