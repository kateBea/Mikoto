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

#include <glm/trigonometric.hpp>

#include <Physics/PhysicsSceneBridge.hh>

#include <Scene/Actor.hh>
#include <Scene/Components/CoreComponents.hh>
#include <Scene/Components/PhysicsComponents.hh>
#include <Scene/World.hh>

#include <Scripting/Api/ScriptContext.hh>

#include "ScriptApiImplementation.g.hh"

namespace mikoto::scripting::api {

    // A hinge's limits, in degrees.
    static constexpr core::f32 kHalfTurn{ 180.0f };

    // Every setter goes to the component, which the physics bridge keeps the running joint in step
    // with: limits and motors change in place, bodies and anchors rebuild the joint.

    template<typename Joint>
    static auto RequireJoint( scene::Actor &self ) -> Joint & {
        if ( !self.HasComponent<Joint>() ) {
            ThrowScriptError( "the actor has no joint of this kind" );
        }

        return self.GetComponent<Joint>();
    }

    /** Where the running joint is on its axis, or 0 while it is not simulated. */
    static auto ReadPosition( scene::Actor &self ) -> core::f32 {
        const auto *bridge{ ScriptContext::RequireCurrent().GetPhysics() };
        core::f32 position{};
        return bridge != nullptr && bridge->ReadJoint( ScriptContext::GetActorId( self ), position ) ? position : 0.0f;
    }

    static auto FindBodyActor( const core::u64 guid ) -> scene::Actor * {
        return guid != 0 ? ScriptContext::RequireCurrent().FindByID( guid ) : nullptr;
    }

    static auto GetBodyId( const scene::Actor *body ) -> core::u64 {
        return body != nullptr ? ScriptContext::GetActorId( *body ) : 0;
    }

    /** Changes one of the motor's settings. */
    template<typename Joint, typename Change>
    static auto ModifyMotor( scene::Actor &self, Change &&change ) -> void {
        auto &joint{ RequireJoint<Joint>( self ) };
        auto motor{ joint.GetMotor() };
        change( motor );
        joint.SetMotor( motor );
    }

    /** Changes the spring of a distance joint. */
    template<typename Change>
    static auto ModifySpring( scene::Actor &self, Change &&change ) -> void {
        auto &joint{ RequireJoint<scene::DistanceJointComponent>( self ) };
        auto spring{ joint.GetSpring() };
        change( spring );
        joint.SetSpring( spring );
    }

    // A torque, force, frequency or damping below zero has no meaning; the engine refuses it.
    static auto AtLeastZero( const core::f32 value ) -> core::f32 {
        return glm::max( value, 0.0f );
    }

    auto HingeJoint::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::HingeJointComponent>();
    }

    auto HingeJoint::GetBreakForce( scene::Actor &self ) -> core::f32 {
        return RequireJoint<scene::HingeJointComponent>( self ).GetBreakForce();
    }

    auto HingeJoint::SetBreakForce( scene::Actor &self, core::f32 value ) -> void {
        RequireJoint<scene::HingeJointComponent>( self ).SetBreakForce( value );
    }

    auto HingeJoint::GetEnabled( scene::Actor &self ) -> bool {
        return RequireJoint<scene::HingeJointComponent>( self ).IsEnabled();
    }

    auto HingeJoint::SetEnabled( scene::Actor &self, bool value ) -> void {
        RequireJoint<scene::HingeJointComponent>( self ).SetEnabled( value );
    }

    auto HingeJoint::GetBodyA( scene::Actor &self ) -> scene::Actor * {
        return FindBodyActor( RequireJoint<scene::HingeJointComponent>( self ).GetBodyAEntityID() );
    }

    auto HingeJoint::SetBodyA( scene::Actor &self, scene::Actor *value ) -> void {
        RequireJoint<scene::HingeJointComponent>( self ).SetBodyAEntityID( GetBodyId( value ) );
    }

    auto HingeJoint::GetBodyB( scene::Actor &self ) -> scene::Actor * {
        return FindBodyActor( RequireJoint<scene::HingeJointComponent>( self ).GetBodyBEntityID() );
    }

    auto HingeJoint::SetBodyB( scene::Actor &self, scene::Actor *value ) -> void {
        RequireJoint<scene::HingeJointComponent>( self ).SetBodyBEntityID( GetBodyId( value ) );
    }

    auto HingeJoint::GetAnchorA( scene::Actor &self ) -> core::float3 {
        return RequireJoint<scene::HingeJointComponent>( self ).GetAnchorA();
    }

    auto HingeJoint::SetAnchorA( scene::Actor &self, const core::float3 &value ) -> void {
        RequireJoint<scene::HingeJointComponent>( self ).SetAnchorA( value );
    }

    auto HingeJoint::GetAnchorB( scene::Actor &self ) -> core::float3 {
        return RequireJoint<scene::HingeJointComponent>( self ).GetAnchorB();
    }

    auto HingeJoint::SetAnchorB( scene::Actor &self, const core::float3 &value ) -> void {
        RequireJoint<scene::HingeJointComponent>( self ).SetAnchorB( value );
    }

    auto HingeJoint::GetAngle( scene::Actor &self ) -> core::f32 {
        ( void )RequireJoint<scene::HingeJointComponent>( self );
        return glm::degrees( ReadPosition( self ) );
    }

    auto HingeJoint::GetMinAngle( scene::Actor &self ) -> core::f32 {
        return glm::degrees( RequireJoint<scene::HingeJointComponent>( self ).GetMinAngle() );
    }

    auto HingeJoint::SetMinAngle( scene::Actor &self, core::f32 value ) -> void {
        RequireJoint<scene::HingeJointComponent>( self ).SetMinAngle( glm::radians( glm::clamp( value, -kHalfTurn, kHalfTurn ) ) );
    }

    auto HingeJoint::GetMaxAngle( scene::Actor &self ) -> core::f32 {
        return glm::degrees( RequireJoint<scene::HingeJointComponent>( self ).GetMaxAngle() );
    }

    auto HingeJoint::SetMaxAngle( scene::Actor &self, core::f32 value ) -> void {
        RequireJoint<scene::HingeJointComponent>( self ).SetMaxAngle( glm::radians( glm::clamp( value, -kHalfTurn, kHalfTurn ) ) );
    }

    auto HingeJoint::GetMotorMode( scene::Actor &self ) -> JointMotorMode {
        return static_cast<JointMotorMode>( RequireJoint<scene::HingeJointComponent>( self ).GetMotor().mMode );
    }

    auto HingeJoint::SetMotorMode( scene::Actor &self, JointMotorMode value ) -> void {
        ModifyMotor<scene::HingeJointComponent>( self, [&]( auto &motor ) { motor.mMode = static_cast<scene::JointMotorMode>( value ); } );
    }

    auto HingeJoint::GetMotorSpeed( scene::Actor &self ) -> core::f32 {
        return glm::degrees( RequireJoint<scene::HingeJointComponent>( self ).GetMotor().mTargetVelocity );
    }

    auto HingeJoint::SetMotorSpeed( scene::Actor &self, core::f32 value ) -> void {
        ModifyMotor<scene::HingeJointComponent>( self, [&]( auto &motor ) { motor.mTargetVelocity = glm::radians( value ); } );
    }

    auto HingeJoint::GetTargetAngle( scene::Actor &self ) -> core::f32 {
        return glm::degrees( RequireJoint<scene::HingeJointComponent>( self ).GetMotor().mTargetPosition );
    }

    auto HingeJoint::SetTargetAngle( scene::Actor &self, core::f32 value ) -> void {
        ModifyMotor<scene::HingeJointComponent>( self, [&]( auto &motor ) { motor.mTargetPosition = glm::radians( value ); } );
    }

    auto HingeJoint::GetMaxMotorTorque( scene::Actor &self ) -> core::f32 {
        return RequireJoint<scene::HingeJointComponent>( self ).GetMotor().mMaxForceOrTorque;
    }

    auto HingeJoint::SetMaxMotorTorque( scene::Actor &self, core::f32 value ) -> void {
        ModifyMotor<scene::HingeJointComponent>( self, [&]( auto &motor ) { motor.mMaxForceOrTorque = AtLeastZero( value ); } );
    }

    auto HingeJoint::GetMotorFrequency( scene::Actor &self ) -> core::f32 {
        return RequireJoint<scene::HingeJointComponent>( self ).GetMotor().mSpring.mFrequency;
    }

    auto HingeJoint::SetMotorFrequency( scene::Actor &self, core::f32 value ) -> void {
        ModifyMotor<scene::HingeJointComponent>( self, [&]( auto &motor ) { motor.mSpring.mFrequency = AtLeastZero( value ); } );
    }

    auto HingeJoint::GetMotorDamping( scene::Actor &self ) -> core::f32 {
        return RequireJoint<scene::HingeJointComponent>( self ).GetMotor().mSpring.mDamping;
    }

    auto HingeJoint::SetMotorDamping( scene::Actor &self, core::f32 value ) -> void {
        ModifyMotor<scene::HingeJointComponent>( self, [&]( auto &motor ) { motor.mSpring.mDamping = AtLeastZero( value ); } );
    }

    auto SliderJoint::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::SliderJointComponent>();
    }

    auto SliderJoint::GetBreakForce( scene::Actor &self ) -> core::f32 {
        return RequireJoint<scene::SliderJointComponent>( self ).GetBreakForce();
    }

    auto SliderJoint::SetBreakForce( scene::Actor &self, core::f32 value ) -> void {
        RequireJoint<scene::SliderJointComponent>( self ).SetBreakForce( value );
    }

    auto SliderJoint::GetEnabled( scene::Actor &self ) -> bool {
        return RequireJoint<scene::SliderJointComponent>( self ).IsEnabled();
    }

    auto SliderJoint::SetEnabled( scene::Actor &self, bool value ) -> void {
        RequireJoint<scene::SliderJointComponent>( self ).SetEnabled( value );
    }

    auto SliderJoint::GetBodyA( scene::Actor &self ) -> scene::Actor * {
        return FindBodyActor( RequireJoint<scene::SliderJointComponent>( self ).GetBodyAEntityID() );
    }

    auto SliderJoint::SetBodyA( scene::Actor &self, scene::Actor *value ) -> void {
        RequireJoint<scene::SliderJointComponent>( self ).SetBodyAEntityID( GetBodyId( value ) );
    }

    auto SliderJoint::GetBodyB( scene::Actor &self ) -> scene::Actor * {
        return FindBodyActor( RequireJoint<scene::SliderJointComponent>( self ).GetBodyBEntityID() );
    }

    auto SliderJoint::SetBodyB( scene::Actor &self, scene::Actor *value ) -> void {
        RequireJoint<scene::SliderJointComponent>( self ).SetBodyBEntityID( GetBodyId( value ) );
    }

    auto SliderJoint::GetAnchorA( scene::Actor &self ) -> core::float3 {
        return RequireJoint<scene::SliderJointComponent>( self ).GetAnchorA();
    }

    auto SliderJoint::SetAnchorA( scene::Actor &self, const core::float3 &value ) -> void {
        RequireJoint<scene::SliderJointComponent>( self ).SetAnchorA( value );
    }

    auto SliderJoint::GetAnchorB( scene::Actor &self ) -> core::float3 {
        return RequireJoint<scene::SliderJointComponent>( self ).GetAnchorB();
    }

    auto SliderJoint::SetAnchorB( scene::Actor &self, const core::float3 &value ) -> void {
        RequireJoint<scene::SliderJointComponent>( self ).SetAnchorB( value );
    }

    auto SliderJoint::GetPosition( scene::Actor &self ) -> core::f32 {
        ( void )RequireJoint<scene::SliderJointComponent>( self );
        return ReadPosition( self );
    }

    auto SliderJoint::GetMinDistance( scene::Actor &self ) -> core::f32 {
        return RequireJoint<scene::SliderJointComponent>( self ).GetMinDistance();
    }

    auto SliderJoint::SetMinDistance( scene::Actor &self, core::f32 value ) -> void {
        RequireJoint<scene::SliderJointComponent>( self ).SetMinDistance( value );
    }

    auto SliderJoint::GetMaxDistance( scene::Actor &self ) -> core::f32 {
        return RequireJoint<scene::SliderJointComponent>( self ).GetMaxDistance();
    }

    auto SliderJoint::SetMaxDistance( scene::Actor &self, core::f32 value ) -> void {
        RequireJoint<scene::SliderJointComponent>( self ).SetMaxDistance( value );
    }

    auto SliderJoint::GetMotorMode( scene::Actor &self ) -> JointMotorMode {
        return static_cast<JointMotorMode>( RequireJoint<scene::SliderJointComponent>( self ).GetMotor().mMode );
    }

    auto SliderJoint::SetMotorMode( scene::Actor &self, JointMotorMode value ) -> void {
        ModifyMotor<scene::SliderJointComponent>( self, [&]( auto &motor ) { motor.mMode = static_cast<scene::JointMotorMode>( value ); } );
    }

    auto SliderJoint::GetMotorSpeed( scene::Actor &self ) -> core::f32 {
        return RequireJoint<scene::SliderJointComponent>( self ).GetMotor().mTargetVelocity;
    }

    auto SliderJoint::SetMotorSpeed( scene::Actor &self, core::f32 value ) -> void {
        ModifyMotor<scene::SliderJointComponent>( self, [&]( auto &motor ) { motor.mTargetVelocity = value; } );
    }

    auto SliderJoint::GetTargetPosition( scene::Actor &self ) -> core::f32 {
        return RequireJoint<scene::SliderJointComponent>( self ).GetMotor().mTargetPosition;
    }

    auto SliderJoint::SetTargetPosition( scene::Actor &self, core::f32 value ) -> void {
        ModifyMotor<scene::SliderJointComponent>( self, [&]( auto &motor ) { motor.mTargetPosition = value; } );
    }

    auto SliderJoint::GetMaxMotorForce( scene::Actor &self ) -> core::f32 {
        return RequireJoint<scene::SliderJointComponent>( self ).GetMotor().mMaxForceOrTorque;
    }

    auto SliderJoint::SetMaxMotorForce( scene::Actor &self, core::f32 value ) -> void {
        ModifyMotor<scene::SliderJointComponent>( self, [&]( auto &motor ) { motor.mMaxForceOrTorque = AtLeastZero( value ); } );
    }

    auto SliderJoint::GetMotorFrequency( scene::Actor &self ) -> core::f32 {
        return RequireJoint<scene::SliderJointComponent>( self ).GetMotor().mSpring.mFrequency;
    }

    auto SliderJoint::SetMotorFrequency( scene::Actor &self, core::f32 value ) -> void {
        ModifyMotor<scene::SliderJointComponent>( self, [&]( auto &motor ) { motor.mSpring.mFrequency = AtLeastZero( value ); } );
    }

    auto SliderJoint::GetMotorDamping( scene::Actor &self ) -> core::f32 {
        return RequireJoint<scene::SliderJointComponent>( self ).GetMotor().mSpring.mDamping;
    }

    auto SliderJoint::SetMotorDamping( scene::Actor &self, core::f32 value ) -> void {
        ModifyMotor<scene::SliderJointComponent>( self, [&]( auto &motor ) { motor.mSpring.mDamping = AtLeastZero( value ); } );
    }

    auto DistanceJoint::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::DistanceJointComponent>();
    }

    auto DistanceJoint::GetBreakForce( scene::Actor &self ) -> core::f32 {
        return RequireJoint<scene::DistanceJointComponent>( self ).GetBreakForce();
    }

    auto DistanceJoint::SetBreakForce( scene::Actor &self, core::f32 value ) -> void {
        RequireJoint<scene::DistanceJointComponent>( self ).SetBreakForce( value );
    }

    auto DistanceJoint::GetEnabled( scene::Actor &self ) -> bool {
        return RequireJoint<scene::DistanceJointComponent>( self ).IsEnabled();
    }

    auto DistanceJoint::SetEnabled( scene::Actor &self, bool value ) -> void {
        RequireJoint<scene::DistanceJointComponent>( self ).SetEnabled( value );
    }

    auto DistanceJoint::GetBodyA( scene::Actor &self ) -> scene::Actor * {
        return FindBodyActor( RequireJoint<scene::DistanceJointComponent>( self ).GetBodyAEntityID() );
    }

    auto DistanceJoint::SetBodyA( scene::Actor &self, scene::Actor *value ) -> void {
        RequireJoint<scene::DistanceJointComponent>( self ).SetBodyAEntityID( GetBodyId( value ) );
    }

    auto DistanceJoint::GetBodyB( scene::Actor &self ) -> scene::Actor * {
        return FindBodyActor( RequireJoint<scene::DistanceJointComponent>( self ).GetBodyBEntityID() );
    }

    auto DistanceJoint::SetBodyB( scene::Actor &self, scene::Actor *value ) -> void {
        RequireJoint<scene::DistanceJointComponent>( self ).SetBodyBEntityID( GetBodyId( value ) );
    }

    auto DistanceJoint::GetAnchorA( scene::Actor &self ) -> core::float3 {
        return RequireJoint<scene::DistanceJointComponent>( self ).GetAnchorA();
    }

    auto DistanceJoint::SetAnchorA( scene::Actor &self, const core::float3 &value ) -> void {
        RequireJoint<scene::DistanceJointComponent>( self ).SetAnchorA( value );
    }

    auto DistanceJoint::GetAnchorB( scene::Actor &self ) -> core::float3 {
        return RequireJoint<scene::DistanceJointComponent>( self ).GetAnchorB();
    }

    auto DistanceJoint::SetAnchorB( scene::Actor &self, const core::float3 &value ) -> void {
        RequireJoint<scene::DistanceJointComponent>( self ).SetAnchorB( value );
    }

    auto DistanceJoint::GetDistance( scene::Actor &self ) -> core::f32 {
        ( void )RequireJoint<scene::DistanceJointComponent>( self );
        return ReadPosition( self );
    }

    auto DistanceJoint::GetMinDistance( scene::Actor &self ) -> core::f32 {
        return RequireJoint<scene::DistanceJointComponent>( self ).GetMinDistance();
    }

    auto DistanceJoint::SetMinDistance( scene::Actor &self, core::f32 value ) -> void {
        RequireJoint<scene::DistanceJointComponent>( self ).SetMinDistance( AtLeastZero( value ) );
    }

    auto DistanceJoint::GetMaxDistance( scene::Actor &self ) -> core::f32 {
        return RequireJoint<scene::DistanceJointComponent>( self ).GetMaxDistance();
    }

    auto DistanceJoint::SetMaxDistance( scene::Actor &self, core::f32 value ) -> void {
        RequireJoint<scene::DistanceJointComponent>( self ).SetMaxDistance( AtLeastZero( value ) );
    }

    auto DistanceJoint::GetFrequency( scene::Actor &self ) -> core::f32 {
        return RequireJoint<scene::DistanceJointComponent>( self ).GetSpring().mFrequency;
    }

    auto DistanceJoint::SetFrequency( scene::Actor &self, core::f32 value ) -> void {
        ModifySpring( self, [&]( auto &spring ) { spring.mFrequency = AtLeastZero( value ); } );
    }

    auto DistanceJoint::GetDamping( scene::Actor &self ) -> core::f32 {
        return RequireJoint<scene::DistanceJointComponent>( self ).GetSpring().mDamping;
    }

    auto DistanceJoint::SetDamping( scene::Actor &self, core::f32 value ) -> void {
        ModifySpring( self, [&]( auto &spring ) { spring.mDamping = AtLeastZero( value ); } );
    }

}// namespace mikoto::scripting::api
