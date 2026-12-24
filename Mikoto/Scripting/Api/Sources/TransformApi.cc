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

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <EASTL/vector.h>

#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/matrix.hpp>

#include <Math/Math.hh>

#include <Scene/Actor.hh>
#include <Scene/World.hh>
#include <Scene/Components/CoreComponents.hh>

#include <Scripting/Api/ScriptContext.hh>

#include "ScriptApiImplementation.g.hh"

namespace mikoto::scripting::api {

    // Unity's axes: +Z forward, +X right, +Y up ( Transform.forward, right, up ).
    static constexpr core::float3 kForward{ 0.0f, 0.0f, 1.0f };
    static constexpr core::float3 kRight{ 1.0f, 0.0f, 0.0f };
    static constexpr core::float3 kUp{ 0.0f, 1.0f, 0.0f };

    // A look direction shorter than this, or parallel to up, has no rotation to turn to.
    static constexpr core::f32 kMinLookLength{ 1.0e-6f };

    static auto GetComponent( scene::Actor &actor ) -> scene::TransformComponent & {
        return actor.GetComponent<scene::TransformComponent>();
    }

    static auto FindParent( scene::Actor &actor ) -> scene::Actor * {
        const auto &parent{ actor.GetComponent<scene::RelationComponent>().GetParent() };
        return parent ? ScriptContext::RequireCurrent().FindByID( *parent ) : nullptr;
    }

    // The world pose composed from local poses up the hierarchy. The world's cached poses are
    // published after the scripts run, so this sees edits made earlier in the same update.
    static auto GetWorldPose( scene::Actor &actor ) -> scene::TransformPose {
        auto pose{ GetComponent( actor ).GetLocalPose() };

        for ( auto *parent{ FindParent( actor ) }; parent != nullptr; parent = FindParent( *parent ) ) {
            pose = GetComponent( *parent ).GetLocalPose().Compose( pose );
        }

        return pose;
    }

    static auto GetParentPose( scene::Actor &actor ) -> scene::TransformPose {
        auto *parent{ FindParent( actor ) };
        return parent ? GetWorldPose( *parent ) : scene::TransformPose{};
    }

    // A basis carries rotation, scale and any shear from a scaled parent: its columns,
    // normalized, give the rotation. A mirrored basis ( negative determinant ) flips one axis
    // first, so the quaternion stays a proper rotation.
    static auto RotationOf( const core::float3x3 &basis ) -> core::quat {
        core::float3x3 rotation{ glm::normalize( basis[0] ), glm::normalize( basis[1] ), glm::normalize( basis[2] ) };

        if ( glm::determinant( rotation ) < 0.0f ) {
            rotation[0] = -rotation[0];
        }

        return glm::normalize( glm::quat_cast( rotation ) );
    }

    static auto EulerToQuaternion( const core::float3 &degrees ) -> core::quat {
        return glm::normalize( glm::quat_cast( math::EntityRotationMatrix( degrees ) ) );
    }

    static auto QuaternionToEuler( const core::quat &rotation ) -> core::float3 {
        return math::EntityRotationDegrees( glm::mat4_cast( rotation ) );
    }

    static auto SetWorldPosition( scene::Actor &actor, const core::double3 &position ) -> void {
        const auto parent{ GetParentPose( actor ) };
        GetComponent( actor ).SetTranslation( core::double3x3{ glm::inverse( parent.mBasis ) } * ( position - parent.mPosition ) );
    }

    static auto SetWorldRotation( scene::Actor &actor, const core::quat &rotation ) -> void {
        const auto parent{ RotationOf( GetParentPose( actor ).mBasis ) };
        GetComponent( actor ).SetRotation( glm::inverse( parent ) * rotation );
    }

    auto Transform::GetPosition( scene::Actor &self ) -> core::float3 {
        return core::float3{ GetWorldPose( self ).mPosition };
    }

    auto Transform::SetPosition( scene::Actor &self, const core::float3 &value ) -> void {
        SetWorldPosition( self, core::double3{ value } );
    }

    auto Transform::GetLocalPosition( scene::Actor &self ) -> core::float3 {
        return core::float3{ GetComponent( self ).GetTranslation() };
    }

    auto Transform::SetLocalPosition( scene::Actor &self, const core::float3 &value ) -> void {
        GetComponent( self ).SetTranslation( core::double3{ value } );
    }

    auto Transform::GetRotation( scene::Actor &self ) -> core::quat {
        return RotationOf( GetWorldPose( self ).mBasis );
    }

    auto Transform::SetRotation( scene::Actor &self, const core::quat &value ) -> void {
        SetWorldRotation( self, glm::normalize( value ) );
    }

    auto Transform::GetLocalRotation( scene::Actor &self ) -> core::quat {
        return GetComponent( self ).GetRotationQuat();
    }

    auto Transform::SetLocalRotation( scene::Actor &self, const core::quat &value ) -> void {
        GetComponent( self ).SetRotation( glm::normalize( value ) );
    }

    auto Transform::GetEulerAngles( scene::Actor &self ) -> core::float3 {
        return QuaternionToEuler( GetRotation( self ) );
    }

    auto Transform::SetEulerAngles( scene::Actor &self, const core::float3 &value ) -> void {
        SetWorldRotation( self, EulerToQuaternion( value ) );
    }

    auto Transform::GetLocalEulerAngles( scene::Actor &self ) -> core::float3 {
        return GetComponent( self ).GetRotation();
    }

    auto Transform::SetLocalEulerAngles( scene::Actor &self, const core::float3 &value ) -> void {
        GetComponent( self ).SetRotation( value );
    }

    auto Transform::GetLocalScale( scene::Actor &self ) -> core::float3 {
        return GetComponent( self ).GetScale();
    }

    auto Transform::SetLocalScale( scene::Actor &self, const core::float3 &value ) -> void {
        GetComponent( self ).SetScale( value );
    }

    auto Transform::GetForward( scene::Actor &self ) -> core::float3 {
        return GetRotation( self ) * kForward;
    }

    auto Transform::GetRight( scene::Actor &self ) -> core::float3 {
        return GetRotation( self ) * kRight;
    }

    auto Transform::GetUp( scene::Actor &self ) -> core::float3 {
        return GetRotation( self ) * kUp;
    }

    auto Transform::GetParent( scene::Actor &self ) -> scene::Actor * {
        return FindParent( self );
    }

    auto Transform::GetChildCount( scene::Actor &self ) -> core::i32 {
        return static_cast<core::i32>( self.GetComponent<scene::RelationComponent>().GetChildren().size() );
    }

    auto Transform::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::TransformComponent>();
    }

    // A path of child names separated by '/', each step among the current actor's children.
    auto Transform::Find( scene::Actor &self, eastl::string_view name ) -> scene::Actor * {
        static constexpr char kSeparator{ '/' };
        auto &world{ ScriptContext::RequireCurrent() };
        auto *current{ &self };

        while ( current != nullptr && !name.empty() ) {
            const auto end{ name.find( kSeparator ) };
            const auto step{ name.substr( 0, end ) };
            name = end == eastl::string_view::npos ? eastl::string_view{} : name.substr( end + 1 );

            scene::Actor *next{};

            for ( const auto id: current->GetComponent<scene::RelationComponent>().GetChildren() ) {
                auto *child{ world.FindByID( id ) };

                if ( child != nullptr && child->GetComponent<scene::TagComponent>().GetTag() == step ) {
                    next = child;
                    break;
                }
            }

            current = next;
        }

        return current;
    }

    // Children are a set: sorting their ids gives every script the same, stable order.
    auto Transform::GetChild( scene::Actor &self, core::i32 index ) -> scene::Actor * {
        const auto &children{ self.GetComponent<scene::RelationComponent>().GetChildren() };

        if ( index < 0 || static_cast<core::usize>( index ) >= children.size() ) {
            return nullptr;
        }

        eastl::vector<core::u64> ids{};
        ids.reserve( children.size() );

        for ( const auto id: children ) {
            ids.push_back( id );
        }

        eastl::sort( ids.begin(), ids.end() );
        return ScriptContext::RequireCurrent().FindByID( ids[static_cast<core::usize>( index )] );
    }

    auto Transform::SetParent( scene::Actor &self, scene::Actor *parent, bool worldPositionStays ) -> void {
        const auto pose{ GetWorldPose( self ) };
        auto &world{ ScriptContext::RequireCurrent() };
        const auto parentId{ parent ? ScriptContext::GetActorId( *parent ) : core::u64{} };

        if ( !world.ReparentActor( ScriptContext::GetActorId( self ), parentId ) ) {
            ThrowScriptError( "the new parent would make a cycle, or is a group" );
        }

        // ReparentActor keeps the local pose; staying in place means re-expressing the old
        // world pose under the new parent.
        if ( worldPositionStays ) {
            const auto local{ GetParentPose( self ).ToLocal( pose ) };
            GetComponent( self ).SetLocalPose( local.mPosition, local.mBasis );
        }
    }

    auto Transform::Translate( scene::Actor &self, const core::float3 &translation, Space relativeTo ) -> void {
        const auto offset{ relativeTo == Space::eSelf ? GetRotation( self ) * translation : translation };
        SetWorldPosition( self, GetWorldPose( self ).mPosition + core::double3{ offset } );
    }

    // Self turns about the actor's own axes ( the rotation applied on the right ); World about
    // the world's ( on the left ), as Unity's Rotate.
    auto Transform::Rotate( scene::Actor &self, const core::float3 &eulerAngles, Space relativeTo ) -> void {
        const auto turn{ EulerToQuaternion( eulerAngles ) };

        if ( relativeTo == Space::eSelf ) {
            GetComponent( self ).SetRotation( glm::normalize( GetComponent( self ).GetRotationQuat() * turn ) );
            return;
        }

        SetWorldRotation( self, glm::normalize( turn * GetRotation( self ) ) );
    }

    // Forward is +Z and right is up x forward, so the basis ( right, up, forward ) is a rotation.
    auto Transform::LookAt( scene::Actor &self, const core::float3 &target, const core::float3 &worldUp ) -> void {
        const auto direction{ target - GetPosition( self ) };
        const auto right{ glm::cross( worldUp, direction ) };

        if ( glm::length( direction ) < kMinLookLength || glm::length( right ) < kMinLookLength ) {
            return;
        }

        const auto forward{ glm::normalize( direction ) };
        const auto side{ glm::normalize( right ) };
        SetWorldRotation( self, glm::normalize( glm::quat_cast( core::float3x3{ side, glm::cross( forward, side ), forward } ) ) );
    }

    auto Transform::TransformPoint( scene::Actor &self, const core::float3 &position ) -> core::float3 {
        const auto pose{ GetWorldPose( self ) };
        return core::float3{ pose.mPosition + core::double3{ pose.mBasis * position } };
    }

    auto Transform::InverseTransformPoint( scene::Actor &self, const core::float3 &position ) -> core::float3 {
        const auto pose{ GetWorldPose( self ) };
        return glm::inverse( pose.mBasis ) * core::float3{ core::double3{ position } - pose.mPosition };
    }

    auto Transform::TransformDirection( scene::Actor &self, const core::float3 &direction ) -> core::float3 {
        return GetRotation( self ) * direction;
    }

    auto Transform::InverseTransformDirection( scene::Actor &self, const core::float3 &direction ) -> core::float3 {
        return glm::inverse( GetRotation( self ) ) * direction;
    }

}// namespace mikoto::scripting::api
