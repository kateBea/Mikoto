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

#include <Physics/PhysicsSceneBridgeInternal.hh>

namespace mikoto::physics {

    using namespace mikoto::core;

    // A chassis needs unit world scale ( within this tolerance per axis ) and no mirroring.
    static constexpr core::f32 kChassisScaleTolerance{ 0.001f };

    auto PhysicsSceneBridge::RemoveVehicle( const entt::entity entity ) -> void {
        const auto found{ mVehicles.find( entity ) };

        if ( found == mVehicles.end() ) {
            return;
        }

        // The vehicle reaches its chassis: detach before any collider replacement, scene
        // teardown or rigid-body destruction.
        if ( found->second.mVehicle.IsValid() && mVehicleSimulation ) {
            mVehicleSimulation->DestroyVehicle( found->second.mVehicle );
        }

        mVehicles.erase( found );
    }

    auto PhysicsSceneBridge::SynchronizeVehicles() -> void {
        auto &registry{ mScene.GetRegistry() };
        eastl::vector<entt::entity> removed{};
        const bool supported{ registry.view<scene::VehicleComponent>().empty() ||
                              ( CheckSupported<scene::VehicleComponent>( "VehicleComponent" ) && mVehicleSimulation ) };

        for ( const auto &[entity, state]: mVehicles ) {
            if ( !supported || !registry.valid( entity ) || !registry.all_of<scene::VehicleComponent, scene::RigidBodyComponent>( entity ) ) {
                removed.push_back( entity );
            }
        }

        for ( const auto entity: removed ) {
            RemoveVehicle( entity );
        }

        if ( !supported || !mVehicleSimulation ) {
            return;
        }

        for ( auto [entity, vehicle, rigidBody, transform]: registry.view<scene::VehicleComponent, scene::RigidBodyComponent, scene::TransformComponent>().each() ) {
            const auto found{ mEntityBodies.find( entity ) };
            const auto chassis{ found == mEntityBodies.end() ? PhysicsActorID{} : found->second.mActor };
            const auto &world{ transform.GetWorldTransform() };
            PhysicsActorState body{};

            bool unitScale{ glm::determinant( world ) > 0.0f };

            for ( core::i32 axis{}; axis < 3; ++axis ) {
                unitScale &= glm::abs( glm::length( core::float3{ world[axis] } ) - 1.0f ) < kChassisScaleTolerance;
            }

            if ( !mWorld->ReadActor( chassis, body ) || body.mMotion != PhysicsMotionType::eDynamic || body.mTrigger || !unitScale || !vehicle.IsValid() ) {
                RemoveVehicle( entity );
                continue;
            }

            auto it{ mVehicles.find( entity ) };

            if ( it != mVehicles.end() && ( it->second.mChassis != chassis || !vehicle.HasSameSettings( it->second.mSettings ) ) ) {
                RemoveVehicle( entity );
                it = mVehicles.end();
            }

            if ( it == mVehicles.end() ) {
                eastl::string error{};
                const auto created{ mVehicleSimulation->CreateVehicle( chassis, vehicle, error ) };

                if ( !created.IsValid() ) {
                    MKT_CORE_LOGGER_WARN( "Vehicle disabled: {}", error.c_str() );
                    continue;
                }

                it = mVehicles.emplace( entity, VehicleState{ .mChassis = chassis, .mVehicle = created, .mSettings = vehicle } ).first;
            }

            mVehicleSimulation->SetVehicleInput( it->second.mVehicle, vehicle );
        }
    }

    auto PhysicsSceneBridge::UpdateVehicleWheels() -> void {
        if ( mVehicles.empty() || !mVehicleSimulation ) {
            return;
        }

        auto &registry{ mScene.GetRegistry() };

        for ( auto [entity, wheel, relation, transform]: registry.view<scene::VehicleWheelComponent, scene::RelationComponent, scene::TransformComponent>().each() ) {
            if ( !relation.HasParent() ) {
                continue;
            }

            const auto *parent{ mScene.FindByID( *relation.GetParent() ) };
            const auto found{ parent ? mVehicles.find( parent->Get() ) : mVehicles.end() };
            core::float4x4 local{};

            if ( found == mVehicles.end() || !mVehicleSimulation->ReadWheelLocalTransform( found->second.mVehicle, wheel.mIndex, wheel.mFollowSpin, local ) ) {
                continue;
            }

            // The parent is the chassis, whose scene pose is its actor's ( unit scale, checked in
            // SynchronizeVehicles ). Relative to the chassis at the same step, the wheel follows
            // the chassis's interpolated pose in Present instead of the previous displayed one,
            // which lagged a full step behind ( 28 cm at 60 km/h and 60 Hz ).
            transform.SetTransform( local * wheel.mVisualCorrection );
        }

        // The wheels moved: update the hierarchy.
        mScene.UpdateWorldTransformations();
    }

    auto PhysicsSceneBridge::GetVehicles() const -> eastl::vector<entt::entity> {
        eastl::vector<entt::entity> vehicles{};

        for ( const auto &[entity, state]: mVehicles ) {
            vehicles.push_back( entity );
        }

        return vehicles;
    }

    auto PhysicsSceneBridge::ReadVehicle( const entt::entity entity ) const -> eastl::optional<PhysicsVehicleState> {
        const auto found{ mVehicles.find( entity ) };
        PhysicsVehicleState state{};

        if ( found == mVehicles.end() || !mVehicleSimulation || mWorld->IsStepping() || !mVehicleSimulation->ReadVehicleState( found->second.mVehicle, state ) ) {
            return {};
        }

        const auto &vehicle{ mScene.GetRegistry().get<scene::VehicleComponent>( entity ) };
        state.mThrottle = vehicle.mThrottle;
        state.mSteer = vehicle.mSteer;
        state.mBrake = vehicle.mBrake;
        state.mHandBrake = vehicle.mHandBrake;
        return state;
    }

    auto PhysicsSceneBridge::FindVehicle( const core::u64 actor ) const -> entt::entity {
        for ( const auto *part{ mScene.FindByID( actor ) }; part; ) {
            if ( mVehicles.contains( part->Get() ) ) {
                return part->Get();
            }

            const auto &relation{ part->GetComponent<scene::RelationComponent>() };
            part = relation.HasParent() ? mScene.FindByID( *relation.GetParent() ) : nullptr;
        }

        return entt::null;
    }

    auto PhysicsSceneBridge::DrawVehicles( IPhysicsDebugRenderer &renderer, const PhysicsDebugDrawSettings &settings ) const -> void {
        // A recording has no vehicles, only bodies.
        if ( !settings.mVehicles.mEnabled || mReplay ) {
            return;
        }

        const auto selected{ settings.mSelectedOnly ? FindVehicle( settings.mSelectedEntity ) : entt::entity{ entt::null } };

        for ( const auto entity: GetVehicles() ) {
            if ( settings.mSelectedOnly && entity != selected ) {
                continue;
            }

            if ( const auto vehicle{ ReadVehicle( entity ) } ) {
                DrawVehicle( renderer, *vehicle, settings.mVehicles );
            }
        }
    }
}// namespace mikoto::physics
