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

// Physics, Rigidbody and Collider over the world's physics bridge. Positions are world positions,
// as Transform.Position gives them; the bodies live in the same absolute space.

#include <glm/geometric.hpp>

#include <Physics/PhysicsSceneBridge.hh>
#include <Physics/PhysicsWorld.hh>

#include <Scene/Actor.hh>
#include <Scene/TagsAndLayers.hh>
#include <Scene/World.hh>
#include <Scene/Components/CoreComponents.hh>
#include <Scene/Components/PhysicsComponents.hh>

#include <Scripting/Api/ScriptApiBridge.hh>
#include <Scripting/Api/ScriptContext.hh>

#include "ScriptApiImplementation.g.hh"

namespace mikoto::scripting::api {

    // A direction shorter than this has no direction: the query hits nothing.
    static constexpr core::f32 kMinDirectionLength{ 1.0e-6f };

    static auto RequirePhysics() -> physics::PhysicsSceneBridge & {
        auto *bridge{ ScriptContext::RequireCurrent().GetPhysics() };

        if ( bridge == nullptr ) {
            ThrowScriptError( "the world has no physics" );
        }

        return *bridge;
    }

    static auto ToPhysicsMode( ForceMode mode ) -> physics::PhysicsForceMode {
        switch ( mode ) {
            case ForceMode::eAcceleration: return physics::PhysicsForceMode::eAcceleration;
            case ForceMode::eImpulse: return physics::PhysicsForceMode::eImpulse;
            case ForceMode::eVelocityChange: return physics::PhysicsForceMode::eVelocityChange;
            default: return physics::PhysicsForceMode::eForce;
        }
    }

    // A ray of maxDistance metres along direction; false when the direction is zero.
    static auto MakeRay( const core::float3 &origin, const core::float3 &direction, core::f32 maxDistance, physics::PhysicsRay &ray ) -> bool {
        const auto length{ glm::length( direction ) };

        if ( length < kMinDirectionLength || maxDistance <= 0.0f ) {
            return false;
        }

        ray = { .mOrigin = core::double3{ origin }, .mDirection = direction / length * maxDistance };
        return true;
    }

    // ScriptApi.yaml writes DefaultRaycastLayers out as the queries' layerMask default.
    static_assert( core::as<core::i32>( scene::kDefaultRaycastLayers ) == -3, "the layerMask default in ScriptApi.yaml must stay DefaultRaycastLayers" );

    // Whether the actor a body belongs to is on a layer the query's mask includes; bodies of
    // actors the world no longer has are skipped.
    static auto IsOnMaskedLayer( const void *context, core::u64 userData ) -> bool {
        const auto &query{ *static_cast<const eastl::pair<scene::World *, core::u32> *>( context ) };
        const auto *actor{ query.first->FindByID( userData ) };
        return actor != nullptr && ( query.second & ( 1u << actor->GetComponent<scene::TagComponent>().GetLayer() ) ) != 0;
    }

    // A filter that asks IsOnMaskedLayer; @p query must outlive the query that uses it.
    static auto MakeFilter( const eastl::pair<scene::World *, core::u32> &query, bool staticOnly ) -> physics::PhysicsQueryFilter {
        // Every layer needs no test.
        if ( query.second == scene::kAllLayers ) {
            return { .mStaticOnly = staticOnly };
        }

        return { .mStaticOnly = staticOnly, .mAccept = &IsOnMaskedLayer, .mAcceptContext = &query };
    }

    static auto MakeQuery( core::i32 layerMask ) -> eastl::pair<scene::World *, core::u32> {
        return { &ScriptContext::RequireCurrent(), core::as<core::u32>( layerMask ) };
    }

    static auto FillHit( const physics::PhysicsRayHit &result, core::f32 maxDistance, abi::RaycastHit &hit ) -> bool {
        if ( !result.mHit ) {
            return false;
        }

        ToAbi( core::float3{ result.mPosition }, hit.mPoint );
        ToAbi( result.mNormal, hit.mNormal );
        hit.mDistance = result.mFraction * maxDistance;
        hit.mActor = MakeRef( ScriptContext::RequireCurrent().FindByID( result.mUserData ) );
        return true;
    }

    auto Physics::GetGravity() -> core::float3 {
        return RequirePhysics().GetGravity();
    }

    auto Physics::SetGravity( const core::float3 &value ) -> void {
        RequirePhysics().SetGravity( value );
    }

    static auto RequireLayer( const core::i32 layer ) -> core::u32 {
        if ( layer < 0 || layer >= core::as<core::i32>( scene::kLayerCount ) ) {
            ThrowScriptError( "a layer is a number from 0 to 31" );
        }

        return core::as<core::u32>( layer );
    }

    auto Physics::IgnoreLayerCollision( const core::i32 layerA, const core::i32 layerB, const bool ignore ) -> void {
        RequirePhysics().SetLayersCollide( RequireLayer( layerA ), RequireLayer( layerB ), !ignore );
    }

    auto Physics::GetIgnoreLayerCollision( const core::i32 layerA, const core::i32 layerB ) -> bool {
        return !RequirePhysics().DoLayersCollide( RequireLayer( layerA ), RequireLayer( layerB ) );
    }

    auto Physics::Raycast( const core::float3 &origin, const core::float3 &direction, abi::RaycastHit &hit, core::f32 maxDistance, core::i32 layerMask ) -> bool {
        physics::PhysicsRay ray{};
        const auto query{ MakeQuery( layerMask ) };
        return MakeRay( origin, direction, maxDistance, ray ) && FillHit( RequirePhysics().GetWorld().CastRay( ray, MakeFilter( query, false ) ), maxDistance, hit );
    }

    auto Physics::RaycastStatic( const core::float3 &origin, const core::float3 &direction, abi::RaycastHit &hit, core::f32 maxDistance, core::i32 layerMask ) -> bool {
        physics::PhysicsRay ray{};
        const auto query{ MakeQuery( layerMask ) };
        return MakeRay( origin, direction, maxDistance, ray ) && FillHit( RequirePhysics().GetWorld().CastRay( ray, MakeFilter( query, true ) ), maxDistance, hit );
    }

    auto Physics::SphereCast( const core::float3 &origin, core::f32 radius, const core::float3 &direction, abi::RaycastHit &hit, core::f32 maxDistance, core::i32 layerMask ) -> bool {
        physics::PhysicsRay ray{};
        const auto query{ MakeQuery( layerMask ) };
        return radius > 0.0f && MakeRay( origin, direction, maxDistance, ray ) &&
               FillHit( RequirePhysics().GetWorld().CastSphere( ray, radius, MakeFilter( query, false ) ), maxDistance, hit );
    }

    auto Physics::OverlapSphere( const core::float3 &center, core::f32 radius, core::i32 layerMask ) -> eastl::vector<scene::Actor *> {
        eastl::vector<core::u64> ids{};
        const auto query{ MakeQuery( layerMask ) };
        RequirePhysics().GetWorld().OverlapSphere( core::double3{ center }, radius, MakeFilter( query, false ), ids );

        eastl::vector<scene::Actor *> actors{};
        auto &world{ ScriptContext::RequireCurrent() };

        for ( const auto id: ids ) {
            if ( auto *actor{ world.FindByID( id ) } ) {
                actors.push_back( actor );
            }
        }

        return actors;
    }

    // ---------------------------------------------------------------- LayerMask

    auto LayerMask::GetEverything() -> core::i32 {
        return core::as<core::i32>( scene::kAllLayers );
    }

    auto LayerMask::GetDefaultRaycastLayers() -> core::i32 {
        return core::as<core::i32>( scene::kDefaultRaycastLayers );
    }

    auto LayerMask::NameToLayer( eastl::string_view layerName ) -> core::i32 {
        return scene::ProjectTagsAndLayers::Get().FindLayer( layerName );
    }

    auto LayerMask::LayerToName( core::i32 layer ) -> eastl::string {
        if ( layer < 0 || layer >= core::as<core::i32>( scene::kLayerCount ) ) {
            return {};
        }

        return scene::ProjectTagsAndLayers::Get().mLayers[core::as<core::u32>( layer )];
    }

    // Names separated by commas, each trimmed of spaces.
    auto LayerMask::GetMask( eastl::string_view layerNames ) -> core::i32 {
        constexpr eastl::string_view kSpaces{ " \t" };
        core::u32 mask{};

        while ( !layerNames.empty() ) {
            const auto comma{ layerNames.find( ',' ) };
            auto name{ layerNames.substr( 0, comma ) };
            layerNames = comma == eastl::string_view::npos ? eastl::string_view{} : layerNames.substr( comma + 1 );

            const auto first{ name.find_first_not_of( kSpaces ) };
            name = first == eastl::string_view::npos ? eastl::string_view{} : name.substr( first, name.find_last_not_of( kSpaces ) - first + 1 );

            if ( const auto layer{ scene::ProjectTagsAndLayers::Get().FindLayer( name ) }; layer >= 0 ) {
                mask |= 1u << core::as<core::u32>( layer );
            }
        }

        return core::as<core::i32>( mask );
    }

    // ---------------------------------------------------------------- Rigidbody

    auto Rigidbody::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::RigidBodyComponent>();
    }

    static auto RequireBodyComponent( scene::Actor &self ) -> scene::RigidBodyComponent & {
        if ( !self.HasComponent<scene::RigidBodyComponent>() ) {
            ThrowScriptError( "the actor has no Rigidbody" );
        }

        return self.GetComponent<scene::RigidBodyComponent>();
    }

    // The running body; the bridge builds it at Play's first physics update.
    // Bodies are built at the first physics update, after the scripts' first Start and Update.
    // Until then the component stands in: its values are what the body is created with, and
    // calls that need a moving body ( forces, moves, waking ) do nothing.
    static auto FindBody( scene::Actor &self ) -> physics::PhysicsActorID {
        ( void )RequireBodyComponent( self );
        return RequirePhysics().FindActorBody( ScriptContext::GetActorId( self ) );
    }

    /** The body's state, or false while it has none yet. */
    static auto ReadBody( scene::Actor &self, physics::PhysicsActorState &state ) -> bool {
        const auto body{ FindBody( self ) };
        return body.IsValid() && RequirePhysics().GetWorld().ReadActor( body, state );
    }

    auto Rigidbody::GetVelocity( scene::Actor &self ) -> core::float3 {
        physics::PhysicsActorState state{};
        return ReadBody( self, state ) ? state.mLinearVelocity : RequireBodyComponent( self ).GetLinearVelocity();
    }

    auto Rigidbody::SetVelocity( scene::Actor &self, const core::float3 &value ) -> void {
        const auto body{ FindBody( self ) };

        if ( !body.IsValid() ) {
            RequireBodyComponent( self ).SetLinearVelocity( value );
            return;
        }

        auto &world{ RequirePhysics().GetWorld() };
        world.SetActorLinearVelocity( body, value );
        world.ActivateActor( body );
    }

    auto Rigidbody::GetAngularVelocity( scene::Actor &self ) -> core::float3 {
        physics::PhysicsActorState state{};
        return ReadBody( self, state ) ? state.mAngularVelocity : RequireBodyComponent( self ).GetAngularVelocity();
    }

    auto Rigidbody::SetAngularVelocity( scene::Actor &self, const core::float3 &value ) -> void {
        const auto body{ FindBody( self ) };

        if ( !body.IsValid() ) {
            RequireBodyComponent( self ).SetAngularVelocity( value );
            return;
        }

        auto &world{ RequirePhysics().GetWorld() };
        world.SetActorAngularVelocity( body, value );
        world.ActivateActor( body );
    }

    auto Rigidbody::GetMass( scene::Actor &self ) -> core::f32 {
        return RequireBodyComponent( self ).GetMass();
    }

    // Settings go to the component, which the Inspector shows and the bridge keeps the body in
    // step with; a running body gets them now as well.
    auto Rigidbody::SetMass( scene::Actor &self, core::f32 value ) -> void {
        auto &component{ RequireBodyComponent( self ) };
        component.SetMass( value );

        if ( const auto body{ FindBody( self ) }; body.IsValid() ) {
            RequirePhysics().GetWorld().SetActorMass( body, component.GetMass() );
        }
    }

    auto Rigidbody::GetIsKinematic( scene::Actor &self ) -> bool {
        return RequireBodyComponent( self ).IsBodyType( scene::RigidBodyComponent::BodyType::eKinematic );
    }

    auto Rigidbody::SetIsKinematic( scene::Actor &self, bool value ) -> void {
        RequireBodyComponent( self ).SetBodyType( value ? scene::RigidBodyComponent::BodyType::eKinematic : scene::RigidBodyComponent::BodyType::eDynamic );

        if ( const auto body{ FindBody( self ) }; body.IsValid() ) {
            RequirePhysics().GetWorld().SetActorMotion( body, value ? physics::PhysicsMotionType::eKinematic : physics::PhysicsMotionType::eDynamic,
                physics::PhysicsActivation::eActivate );
        }
    }

    auto Rigidbody::GetUseGravity( scene::Actor &self ) -> bool {
        return RequireBodyComponent( self ).UseGravity();
    }

    auto Rigidbody::SetUseGravity( scene::Actor &self, bool value ) -> void {
        RequireBodyComponent( self ).SetUseGravity( value );

        if ( const auto body{ FindBody( self ) }; body.IsValid() ) {
            RequirePhysics().GetWorld().SetActorGravityFactor( body, value ? 1.0f : 0.0f );
        }
    }

    auto Rigidbody::GetFreezeRotation( scene::Actor &self ) -> bool {
        return RequireBodyComponent( self ).IsRotationFrozen();
    }

    auto Rigidbody::SetFreezeRotation( scene::Actor &self, bool value ) -> void {
        RequireBodyComponent( self ).SetFreezeRotation( value );

        if ( const auto body{ FindBody( self ) }; body.IsValid() ) {
            RequirePhysics().GetWorld().SetActorFreezeRotation( body, value );
        }
    }

    auto Rigidbody::GetIsSleeping( scene::Actor &self ) -> bool {
        physics::PhysicsActorState state{};
        return ReadBody( self, state ) && !state.mActive;
    }

    auto Rigidbody::AddForce( scene::Actor &self, const core::float3 &force, ForceMode mode ) -> void {
        if ( const auto body{ FindBody( self ) }; body.IsValid() ) {
            RequirePhysics().GetWorld().AddActorForce( body, force, ToPhysicsMode( mode ) );
        }
    }

    auto Rigidbody::AddTorque( scene::Actor &self, const core::float3 &torque, ForceMode mode ) -> void {
        if ( const auto body{ FindBody( self ) }; body.IsValid() ) {
            RequirePhysics().GetWorld().AddActorTorque( body, torque, ToPhysicsMode( mode ) );
        }
    }

    auto Rigidbody::MovePosition( scene::Actor &self, const core::float3 &position ) -> void {
        physics::PhysicsActorState state{};

        if ( ReadBody( self, state ) ) {
            state.mPose.mPosition = core::double3{ position };
            RequirePhysics().GetWorld().SetActorPose( FindBody( self ), state.mPose, physics::PhysicsActivation::eActivate );
        }
    }

    auto Rigidbody::MoveRotation( scene::Actor &self, const core::quat &rotation ) -> void {
        physics::PhysicsActorState state{};

        if ( ReadBody( self, state ) ) {
            state.mPose.mRotation = glm::normalize( rotation );
            RequirePhysics().GetWorld().SetActorPose( FindBody( self ), state.mPose, physics::PhysicsActivation::eActivate );
        }
    }

    auto Rigidbody::WakeUp( scene::Actor &self ) -> void {
        if ( const auto body{ FindBody( self ) }; body.IsValid() ) {
            RequirePhysics().GetWorld().ActivateActor( body );
        }
    }

    // ---------------------------------------------------------------- Collider

    // Every collider component the bridge builds shapes from.
    template<typename... Components>
    struct ColliderTypes {
        static auto Any( const scene::Actor &self ) -> bool {
            return ( self.HasComponent<Components>() || ... );
        }

        static auto AnyTrigger( const scene::Actor &self ) -> bool {
            return ( ( self.HasComponent<Components>() && self.GetComponent<Components>().IsTrigger() ) || ... );
        }
    };

    using Colliders = ColliderTypes<scene::BoxColliderComponent, scene::SphereColliderComponent, scene::CapsuleColliderComponent, scene::MeshColliderComponent,
        scene::HeightFieldColliderComponent, scene::CompoundColliderComponent>;

    auto Collider::Exists( scene::Actor &self ) -> bool {
        return Colliders::Any( self );
    }

    auto Collider::GetIsTrigger( scene::Actor &self ) -> bool {
        return Colliders::AnyTrigger( self );
    }

    // Shapes belong to the nearest body up the hierarchy, as the bridge builds compounds.
    auto Collider::GetAttachedRigidbody( scene::Actor &self ) -> scene::Actor * {
        auto &world{ ScriptContext::RequireCurrent() };

        for ( auto *current{ &self }; current != nullptr; ) {
            if ( current->HasComponent<scene::RigidBodyComponent>() ) {
                return current;
            }

            const auto &parent{ current->GetComponent<scene::RelationComponent>().GetParent() };
            current = parent ? world.FindByID( *parent ) : nullptr;
        }

        return nullptr;
    }

}// namespace mikoto::scripting::api
