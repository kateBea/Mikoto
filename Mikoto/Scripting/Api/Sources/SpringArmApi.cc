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

#include <glm/glm.hpp>

#include <Physics/PhysicsSceneBridge.hh>

#include <Scene/Actor.hh>
#include <Scene/Components/CoreComponents.hh>
#include <Scene/Components/SpringArmComponent.hh>
#include <Scene/World.hh>

#include <Scripting/Api/ScriptContext.hh>

#include "ScriptApiImplementation.g.hh"


namespace mikoto::scripting::api {

    static auto RequireArm( scene::Actor &self ) -> scene::SpringArmComponent & {
        if ( !self.HasComponent<scene::SpringArmComponent>() ) {
            ThrowScriptError( "the actor has no SpringArm" );
        }

        return self.GetComponent<scene::SpringArmComponent>();
    }

    // Applies a change and clamps the arm back to valid values.
    template<typename Change>
    static auto Modify( scene::Actor &self, Change &&change ) -> void {
        auto &arm{ RequireArm( self ) };
        change( arm );
        arm.Sanitize();
    }

    auto SpringArm::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::SpringArmComponent>();
    }

    auto SpringArm::GetTarget( scene::Actor &self ) -> scene::Actor * {
        const auto target{ RequireArm( self ).mTarget };
        return target != 0 ? ScriptContext::RequireCurrent().FindByID( target ) : nullptr;
    }

    auto SpringArm::SetTarget( scene::Actor &self, scene::Actor *value ) -> void {
        RequireArm( self ).mTarget = value ? static_cast<core::u64>( value->GetComponent<scene::TagComponent>().GetGuid() ) : 0;
    }

    auto SpringArm::GetArmLength( scene::Actor &self ) -> core::f32 {
        return RequireArm( self ).mArmLength;
    }

    auto SpringArm::SetArmLength( scene::Actor &self, core::f32 value ) -> void {
        Modify( self, [value]( scene::SpringArmComponent &arm ) { arm.mArmLength = value; } );
    }

    auto SpringArm::GetYaw( scene::Actor &self ) -> core::f32 {
        return RequireArm( self ).mYaw;
    }

    auto SpringArm::SetYaw( scene::Actor &self, core::f32 value ) -> void {
        Modify( self, [value]( scene::SpringArmComponent &arm ) { arm.mYaw = value; } );
    }

    auto SpringArm::GetPitch( scene::Actor &self ) -> core::f32 {
        return RequireArm( self ).mPitch;
    }

    auto SpringArm::SetPitch( scene::Actor &self, core::f32 value ) -> void {
        Modify( self, [value]( scene::SpringArmComponent &arm ) { arm.mPitch = value; } );
    }

    auto SpringArm::GetRoll( scene::Actor &self ) -> core::f32 {
        return RequireArm( self ).mRoll;
    }

    auto SpringArm::SetRoll( scene::Actor &self, core::f32 value ) -> void {
        Modify( self, [value]( scene::SpringArmComponent &arm ) { arm.mRoll = value; } );
    }

    auto SpringArm::GetShoulderOffset( scene::Actor &self ) -> core::f32 {
        return RequireArm( self ).mShoulderOffset;
    }

    auto SpringArm::SetShoulderOffset( scene::Actor &self, core::f32 value ) -> void {
        Modify( self, [value]( scene::SpringArmComponent &arm ) { arm.mShoulderOffset = value; } );
    }

    auto SpringArm::GetRightShoulder( scene::Actor &self ) -> bool {
        return RequireArm( self ).mRightShoulder;
    }

    auto SpringArm::SetRightShoulder( scene::Actor &self, bool value ) -> void {
        RequireArm( self ).mRightShoulder = value;
    }

    auto SpringArm::GetAiming( scene::Actor &self ) -> bool {
        return RequireArm( self ).mAiming;
    }

    auto SpringArm::SetAiming( scene::Actor &self, bool value ) -> void {
        RequireArm( self ).mAiming = value;
    }

    auto SpringArm::GetFieldOfView( scene::Actor &self ) -> core::f32 {
        return RequireArm( self ).mFieldOfView;
    }

    auto SpringArm::SetFieldOfView( scene::Actor &self, core::f32 value ) -> void {
        Modify( self, [value]( scene::SpringArmComponent &arm ) { arm.mFieldOfView = value; } );
    }

    auto SpringArm::GetRotationSpeed( scene::Actor &self ) -> core::f32 {
        return RequireArm( self ).mRotationSpeed;
    }

    auto SpringArm::SetRotationSpeed( scene::Actor &self, core::f32 value ) -> void {
        Modify( self, [value]( scene::SpringArmComponent &arm ) { arm.mRotationSpeed = value; } );
    }

    auto SpringArm::GetZoomSensitivity( scene::Actor &self ) -> core::f32 {
        return RequireArm( self ).mZoomSensitivity;
    }

    auto SpringArm::SetZoomSensitivity( scene::Actor &self, core::f32 value ) -> void {
        Modify( self, [value]( scene::SpringArmComponent &arm ) { arm.mZoomSensitivity = value; } );
    }

    auto SpringArm::Orbit( scene::Actor &self, const core::float2 &mouseDelta ) -> void {
        RequireArm( self ).Orbit( mouseDelta );
    }

    auto SpringArm::Zoom( scene::Actor &self, core::f32 notches ) -> void {
        RequireArm( self ).Zoom( notches );
    }

    auto SpringArm::SwapShoulder( scene::Actor &self ) -> void {
        RequireArm( self ).SwapShoulder();
    }

    auto SpringArm::GetAimPoint( scene::Actor &self, core::f32 maxDistance ) -> core::float3 {
        const auto &arm{ RequireArm( self ) };
        const auto pose{ self.GetComponent<scene::TransformComponent>().GetWorldPose() };

        // The view's direction: the camera looks down its -Z.
        const auto forward{ -glm::normalize( pose.mBasis[2] ) };

        // From the target's depth on, so a wall behind the target ( between it and the camera )
        // doesn't stop the ray; the arm reaches about its length behind the target.
        const auto skip{ glm::min( arm.mArmLength, glm::max( maxDistance, 0.0f ) ) };
        const auto origin{ pose.mPosition + core::double3{ forward * skip } };
        const auto reach{ glm::max( maxDistance - skip, 0.0f ) };
        const auto *physics{ ScriptContext::RequireCurrent().GetPhysics() };

        if ( physics && reach > 0.0f ) {
            const auto hit{ physics->GetWorld().CastRay( { .mOrigin = origin, .mDirection = forward * reach }, {} ) };

            if ( hit.mHit ) {
                return core::float3{ hit.mPosition };
            }
        }

        return core::float3{ origin + core::double3{ forward * reach } };
    }

}// namespace mikoto::scripting::api
