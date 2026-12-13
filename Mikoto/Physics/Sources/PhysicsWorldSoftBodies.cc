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

#include <Physics/PhysicsWorldInternal.hh>

namespace mikoto::physics {

    using namespace mikoto::core;
    using namespace mikoto::scene;

    // Adapted from Jolt's interactive soft-body grab. Save and restore the original pin state.
    // https://github.com/jrouwe/JoltPhysics/blob/v5.6.0/Samples/SamplesApp.cpp#L1864-L1978
    auto PhysicsWorld::BeginSoftBodyGrab( const SoftBodyHit &hit ) -> bool {
        if ( IsSoftBodyGrabActive() || ( !mScene->IsPlaying() && !mScene->IsSimulating() ) ) {
            return false;
        }

        const auto found{ mSoftBodies.find( hit.mEntity ) };

        if ( found == mSoftBodies.end() || !found->second.mBody ) {
            return false;
        }

        const JPH::BodyLockWrite lock{ mSimulationInfo->mPhysicsSystem.GetBodyLockInterface(), found->second.mBody->GetID() };

        if ( !lock.Succeeded() ) {
            return false;
        }

        auto &body{ lock.GetBody() };
        auto &motion{ static_cast<JPH::SoftBodyMotionProperties &>( *body.GetMotionProperties() ) };

        if ( hit.mParticle >= motion.GetVertices().size() ) {
            return false;
        }

        auto &vertex{ motion.GetVertex( hit.mParticle ) };
        mSoftBodyGrab = {
            .mBody = body.GetID(),
            .mParticle = hit.mParticle,
            .mInverseMass = vertex.mInvMass,
            .mTarget = hit.mPosition
        };
        vertex.mInvMass = 0.0f;

        return true;
    }

    auto PhysicsWorld::SetSoftBodyGrabTarget( const core::float3 &target ) -> void {
        mSoftBodyGrab.mTarget = target;
    }

    auto PhysicsWorld::EndSoftBodyGrab() -> void {
        if ( !IsSoftBodyGrabActive() ) {
            return;
        }

        const JPH::BodyLockWrite lock{ mSimulationInfo->mPhysicsSystem.GetBodyLockInterface(), mSoftBodyGrab.mBody };

        if ( lock.Succeeded() ) {
            auto &motion{ static_cast<JPH::SoftBodyMotionProperties &>( *lock.GetBody().GetMotionProperties() ) };
            auto &vertex{ motion.GetVertex( mSoftBodyGrab.mParticle ) };
            vertex.mInvMass = mSoftBodyGrab.mInverseMass;

            if ( vertex.mInvMass == 0.0f ) {
                vertex.mVelocity = JPH::Vec3::sZero();
            }
        }

        mSoftBodyGrab = {};
    }

    auto PhysicsWorld::IsSoftBodyGrabActive() const -> bool {
        return !mSoftBodyGrab.mBody.IsInvalid();
    }

    auto PhysicsWorld::PickSoftBody( const RayCast &ray ) const -> SoftBodyHit {
        const JPH::RRayCast query{ FromRelative( ray.GetOrigin() ), GetFloat3F( ray.GetDirection() ) };
        JPH::RayCastResult hit{};

        if ( !mSimulationInfo->mPhysicsSystem.GetNarrowPhaseQuery().CastRay( query, hit, {}, {}, SoftBodyPickFilter{} ) ) {
            return {};
        }

        const JPH::BodyLockRead lock{ mSimulationInfo->mPhysicsSystem.GetBodyLockInterface(), hit.mBodyID };

        if ( !lock.Succeeded() || !lock.GetBody().IsSoftBody() ) {
            return {};
        }

        const auto &body{ lock.GetBody() };
        const auto *entity{ mScene->FindByID( body.GetUserData() ) };

        if ( !entity ) {
            return {};
        }

        const auto &motion{ static_cast<const JPH::SoftBodyMotionProperties &>( *body.GetMotionProperties() ) };
        const auto &shape{ static_cast<const JPH::SoftBodyShape &>( *body.GetShape() ) };
        const auto &face{ motion.GetSettings()->mFaces[shape.GetFaceIndex( hit.mSubShapeID2 )] };
        const JPH::Vec3 localHit{ body.GetInverseCenterOfMassTransform() * query.GetPointOnRay( hit.mFraction ) };

        // Restrict the grab to the hit triangle so overlapping cloth layers stay distinct.
        auto nearest{ face.mVertex[0] };
        auto distance{ ( motion.GetVertex( nearest ).mPosition - localHit ).LengthSq() };

        for ( const auto index: face.mVertex ) {
            const auto candidate{ ( motion.GetVertex( index ).mPosition - localHit ).LengthSq() };
            if ( candidate < distance ) {
                nearest = index;
                distance = candidate;
            }
        }

        return {
            .mEntity = entity->Get(),
            .mParticle = nearest,
            .mPosition = ToRelative( body.GetCenterOfMassTransform() * motion.GetVertex( nearest ).mPosition )
        };
    }

    auto PhysicsWorld::ReadSoftBodyParticles( entt::entity entity, eastl::vector<SoftBodyParticle> &particles ) const -> void {
        particles.clear();

        const auto found{ mSoftBodies.find( entity ) };

        if ( found == mSoftBodies.end() || !found->second.mBody ) {
            return;
        }

        const JPH::BodyLockRead lock{ mSimulationInfo->mPhysicsSystem.GetBodyLockInterface(), found->second.mBody->GetID() };

        if ( !lock.Succeeded() ) {
            return;
        }

        const auto &body{ lock.GetBody() };
        const auto &motion{ static_cast<const JPH::SoftBodyMotionProperties &>( *body.GetMotionProperties() ) };
        const auto world{ body.GetCenterOfMassTransform() };

        particles.reserve( motion.GetVertices().size() );

        for ( const auto &vertex: motion.GetVertices() ) {
            particles.push_back( { .mPosition = ToRelative( world * vertex.mPosition ),
                .mPinned = vertex.mInvMass == 0.0f } );
        }
    }

    auto PhysicsWorld::UpdateSoftBodyGrab( core::f32 timeStep ) -> void {
        if ( !IsSoftBodyGrabActive() ) {
            return;
        }

        const auto id{ mSoftBodyGrab.mBody };

        {
            const JPH::BodyLockWrite lock{ mSimulationInfo->mPhysicsSystem.GetBodyLockInterface(), id };

            if ( !lock.Succeeded() ) {
                mSoftBodyGrab = {};
                return;
            }

            auto &body{ lock.GetBody() };
            auto &motion{ static_cast<JPH::SoftBodyMotionProperties &>( *body.GetMotionProperties() ) };
            auto &vertex{ motion.GetVertex( mSoftBodyGrab.mParticle ) };

            // Advance through the solver so connected particles react during the step.
            const JPH::Vec3 localTarget{ body.GetInverseCenterOfMassTransform() * FromRelative( mSoftBodyGrab.mTarget ) };
            vertex.mVelocity = ( localTarget - vertex.mPosition ) / timeStep;
        }

        mSimulationInfo->mBodyInterface->ActivateBody( id );
    }

    auto PhysicsWorld::RemoveSoftBody( entt::entity entity ) -> void {
        const auto found{ mSoftBodies.find( entity ) };

        if ( found == mSoftBodies.end() ) {
            return;
        }

        if ( auto *body{ found->second.mBody } ) {
            if ( mSoftBodyGrab.mBody == body->GetID() ) {
                mSoftBodyGrab = {};
            }

            mSimulationInfo->mBodyInterface->RemoveBody( body->GetID() );
            mSimulationInfo->mBodyInterface->DestroyBody( body->GetID() );
        }

        auto &registry{ mScene->GetRegistry() };

        if ( registry.valid( entity ) ) {
            registry.remove<scene::DeformedMeshComponent>( entity );
        }

        mSoftBodies.erase( entity );
    }

    auto PhysicsWorld::SynchronizeSoftBodies() -> void {
        auto &registry{ mScene->GetRegistry() };
        eastl::vector<entt::entity> removed{};

        for ( const auto &[entity, state]: mSoftBodies ) {
            if ( !registry.valid( entity ) || !registry.all_of<scene::TransformComponent>( entity ) || !registry.any_of<scene::SoftBodyComponent, scene::ClothComponent>( entity ) ) {
                removed.push_back( entity );
            }
        }

        for ( auto entity: removed ) {
            RemoveSoftBody( entity );
        }

        const auto synchronize = [&]<typename T>() {
            constexpr bool hasClothComponent{ std::is_same_v<T, scene::ClothComponent> };

            for ( auto [entity, component, transform, tag]: registry.view<T, scene::TransformComponent, scene::TagComponent>().each() ) {
                if constexpr ( !hasClothComponent ) {
                    if ( registry.all_of<scene::ClothComponent>( entity ) ) {
                        continue;
                    }
                }

                if ( !component.IsEnabled() ) {
                    RemoveSoftBody( entity );
                    continue;
                }

                core::float3 skew{};
                core::float3 scale{};
                core::float3 relativePosition{};
                core::float4 perspective{};
                
                core::quat rotation{};

                // Rotation and scale from the float matrix; the position from the double pose.
                const bool decomposed{ glm::decompose( transform.GetWorldTransform(), scale, rotation, relativePosition, skew, perspective ) };
                const auto position{ transform.GetWorldPosition() };
                auto *mesh{ registry.try_get<scene::MeshComponent>( entity ) };
                auto it{ mSoftBodies.find( entity ) };
                const bool sourceChanged{ mesh && mesh->GetMesh() && it != mSoftBodies.end() && mesh->GetMesh()->GetRenderData() != it->second.mSource };

                if ( it != mSoftBodies.end() && ( it->second.mRevision != component.GetRevision() || it->second.mCloth != hasClothComponent || sourceChanged || glm::any( glm::greaterThan( glm::abs( it->second.mScale - scale ), core::float3{ .0001f } ) ) ) ) {
                    RemoveSoftBody( entity );
                    it = mSoftBodies.end();
                }

                if ( it == mSoftBodies.end() ) {
                    SoftBodyState state{};
                    state.mRevision = component.GetRevision();
                    state.mCloth = hasClothComponent;
                    state.mPosition = position;
                    state.mRotation = rotation;
                    state.mScale = scale;

                    try {
                        if ( !decomposed || glm::length2( skew ) > .000001f || glm::any( glm::lessThanEqual( scale, core::float3{ .00001f } ) ) ) {
                            MKT_THROW_RUNTIME_ERROR( "Soft bodies require positive scale and no shear." );
                        }

                        if ( component.GetVertexMass() <= 0 || component.GetGravityFactor() < 0 || component.GetLinearDamping() < 0 || component.GetPressure() < 0 || component.GetEdgeCompliance() < 0 ) {
                            MKT_THROW_RUNTIME_ERROR( "Invalid soft-body mass, damping, pressure or compliance." );
                        }

                        if ( !component.GetModel().GetPath().IsEmpty() ) {
                            state.mModel = asset::AssetRegistryService::Get()->LoadNow<asset::Model>( component.GetModel().GetPath() ).Get();

                            if ( !state.mModel || component.GetMeshIndex() >= state.mModel->GetMeshNodeCount() ) {
                                MKT_THROW_RUNTIME_ERROR( "Soft-body source mesh is missing." );
                            }

                            registry.emplace_or_replace<scene::MeshComponent>( entity, state.mModel, static_cast<core::i32>( component.GetMeshIndex() ) );
                            mesh = registry.try_get<scene::MeshComponent>( entity );
                        }
                        else if ( mesh ) {
                            state.mModel = mesh->GetModel();
                        }

                        if ( !mesh || !mesh->GetMesh() ) {
                            MKT_THROW_RUNTIME_ERROR( "Soft body needs an indexed mesh." );
                        }

                        const auto &node{ *mesh->GetMesh() };
                        state.mSource = node.GetRenderData();

                        if ( !state.mSource || state.mSource->IsSkinned() ) {
                            MKT_THROW_RUNTIME_ERROR( "Soft-body source must be an unskinned mesh." );
                        }

                        const auto &vertices{ node.GetCollisionVertices() };
                        const auto indices{ state.mSource->GetIndices() };

                        if ( vertices.empty() || vertices.size() != state.mSource->GetVertexCount() || indices.size() % 3 != 0 ) {
                            MKT_THROW_RUNTIME_ERROR( "Soft-body CPU geometry is unavailable." );
                        }

                        state.mSettings = new JPH::SoftBodySharedSettings{};
                        auto &settings{ *state.mSettings };

                        // Weld render seams so duplicated visual vertices share one simulated particle.
                        std::map<std::tuple<float, float, float>, core::u32> welded{};

                        for ( const auto &vertex: vertices ) {
                            const auto point{ vertex * scale };
                            const auto [found, inserted]{ welded.emplace( std::tuple{ point.x, point.y, point.z }, static_cast<core::u32>( settings.mVertices.size() ) ) };

                            if ( inserted ) {
                                settings.mVertices.emplace_back( JPH::Float3{ point.x, point.y, point.z }, JPH::Float3{ 0, 0, 0 }, 1.0f / component.GetVertexMass() );
                            }

                            state.mVertexMap.push_back( found->second );
                        }

                        // Pinned vertices keep their authored position; all others retain their vertex mass.
                        for ( auto index: component.GetPinnedVertices() ) {
                            if ( index >= state.mVertexMap.size() ) {
                                MKT_THROW_RUNTIME_ERROR( "Pinned vertex is outside the source mesh." );
                            }

                            settings.mVertices[state.mVertexMap[index]].mInvMass = 0;
                        }

                        for ( core::usize i{}; i < indices.size(); i += 3 ) {
                            JPH::SoftBodySharedSettings::Face face{ state.mVertexMap[indices[i]], state.mVertexMap[indices[i + 1]], state.mVertexMap[indices[i + 2]] };

                            if ( !face.IsDegenerate() ) {
                                settings.AddFace( face );
                            }
                        }

                        if ( settings.mFaces.empty() ) {
                            MKT_THROW_RUNTIME_ERROR( "Soft body has no nondegenerate triangles." );
                        }

                        // Jolt Samples/Utils/SoftBodyCreator.cpp: build edge/bend constraints, then optimize.
                        JPH::SoftBodySharedSettings::VertexAttributes attributes{};
                        attributes.mCompliance = attributes.mShearCompliance = component.GetEdgeCompliance();

                        if constexpr ( hasClothComponent ) {
                            attributes.mBendCompliance = component.GetBendCompliance();
                        }

                        // Distance bending is robust for light, densely tessellated
                        // fabric. Closed soft bodies retain their angle constraints.
                        // Jolt's cloth helper exposes selectable bend-constraint modes:
                        // https://github.com/jrouwe/JoltPhysics/blob/master/Samples/Utils/SoftBodyCreator.cpp
                        settings.CreateConstraints( &attributes, 1, hasClothComponent ? JPH::SoftBodySharedSettings::EBendType::Distance : JPH::SoftBodySharedSettings::EBendType::Dihedral );
                        settings.Optimize();

                        // The native body owns simulation; the private mesh publishes deformation to rendering.
                        JPH::SoftBodyCreationSettings bodySettings{ &settings, ToJolt( position ), GetQuatF( rotation ), kMovingLayer };
                        bodySettings.mPressure = component.GetPressure();
                        bodySettings.mGravityFactor = component.GetGravityFactor();
                        bodySettings.mLinearDamping = component.GetLinearDamping();
                        bodySettings.mMakeRotationIdentity = false;
                        bodySettings.mUpdatePosition = component.GetPinnedVertices().empty();
                        bodySettings.mUserData = tag.GetGuid();
                        bodySettings.mFacesDoubleSided = hasClothComponent;

                        if constexpr ( hasClothComponent ) {
                            // Fine fabric grids need enough constraint iterations to
                            // drape without stretching around collision edges.
                            bodySettings.mNumIterations = 20;
                            bodySettings.mVertexRadius = .008f;
                        }

                        state.mBody = mSimulationInfo->mBodyInterface->CreateSoftBody( bodySettings );
                        if ( !state.mBody ) {
                            MKT_THROW_RUNTIME_ERROR( "Soft-body capacity exceeded." );
                        }

                        mSimulationInfo->mBodyInterface->AddBody( state.mBody->GetID(), JPH::EActivation::Activate );

                        // The renderer keeps drawing the rest mesh until the first pose is published.
                        registry.emplace_or_replace<scene::DeformedMeshComponent>( entity );
                    } catch ( const std::exception &error ) {
                        state.mError = error.what();
                        MKT_CORE_LOGGER_WARN( "Soft body disabled: {}", error.what() );

                        if ( state.mBody ) {
                            mSimulationInfo->mBodyInterface->RemoveBody( state.mBody->GetID() );
                            mSimulationInfo->mBodyInterface->DestroyBody( state.mBody->GetID() );
                            state.mBody = nullptr;
                        }
                    }

                    it = mSoftBodies.emplace( entity, eastl::move( state ) ).first;
                }

                auto &state{ it->second };

                if ( state.mBody && ( glm::length2( state.mPosition - position ) > .000001f || glm::abs( glm::dot( state.mRotation, rotation ) ) < .99999f ) ) {
                    mSimulationInfo->mBodyInterface->SetPositionAndRotation( state.mBody->GetID(), ToJolt( position ), GetQuatF( rotation ), JPH::EActivation::Activate );
                    state.mPosition = position;
                    state.mRotation = rotation;
                }
            }
        };

        synchronize.template operator()<scene::SoftBodyComponent>();
        synchronize.template operator()<scene::ClothComponent>();
    }

    auto PhysicsWorld::ApplyClothWind( JPH::SoftBodyMotionProperties &motion, eastl::vector<core::float4> &forces,
        const scene::WindField &field, const core::float4x4 &localToWorld, const core::float3 &authoredWind,
        core::f32 drag, core::f32 lift, core::f32 gust, core::f32 dt ) -> void {
        auto &vertices{ motion.GetVertices() };
        forces.assign( vertices.size(), core::float4{ 0 } );
        
        const auto worldToLocal{ glm::inverse( glm::mat3{ localToWorld } ) };
        constexpr float airDensity{ 1.225f };// kg/m^3 at sea level; engine lengths are metres.

        drag = glm::clamp( drag, 0.0f, 4.0f );
        lift = glm::clamp( lift, 0.0f, 4.0f );
        gust = glm::clamp( gust, 0.0f, 1.0f );

        // Feed air forces into velocity before Jolt solves stretch, bend and contacts.
        // Never overwrite solved positions with a visual sine-wave deformation.
        for ( const auto &face: motion.GetFaces() ) {
            const auto &a{ vertices[face.mVertex[0]] };
            const auto &b{ vertices[face.mVertex[1]] };
            const auto &c{ vertices[face.mVertex[2]] };

            const auto point{ []( JPH::Vec3Arg value ) {
                return core::float3{ value.GetX(), value.GetY(), value.GetZ() };
            } };

            const auto cross{ glm::cross( point( b.mPosition - a.mPosition ), point( c.mPosition - a.mPosition ) ) };
            const float twiceArea{ glm::length( cross ) };
            
            if ( twiceArea < 1e-8f ) {
                continue;
            }

            const auto normal{ cross / twiceArea };
            const auto localCenter{ point( ( a.mPosition + b.mPosition + c.mPosition ) / 3.0f ) };
            const core::float3 worldCenter{ localToWorld * core::float4{ localCenter, 1.0f } };
            const float localGust{ 1.0f + gust * std::sin( field.GetTime() * 1.7f + worldCenter.x * .4f + worldCenter.z * .6f ) };
            const auto air{ worldToLocal * ( field.Sample( worldCenter ) + authoredWind * localGust ) };
            const auto relative{ air - point( ( a.mVelocity + b.mVelocity + c.mVelocity ) / 3.0f ) };
            const float speed{ glm::length( relative ) };

            if ( speed < 1e-5f || !std::isfinite( speed ) ) {
                continue;
            }

            const float normalSpeed{ glm::dot( relative, normal ) };
            const float pressure{ .5f * airDensity * twiceArea * .5f };
            // Two-sided pressure is invariant to triangle winding. A small skin
            // term keeps cloth coupled to a wind flowing along its surface.
            const auto dragForce{ drag * ( normal * normalSpeed * glm::abs( normalSpeed ) + relative * speed * .04f ) };
            const auto liftForce{ lift * normalSpeed * glm::cross( glm::cross( relative, normal ), relative ) / speed };
            const auto force{ pressure * ( dragForce + liftForce ) / 3.0f };
            const float resistance{ pressure * ( drag * ( glm::abs( normalSpeed ) + speed * .04f ) + lift * glm::abs( normalSpeed ) ) / 3.0f };
            
            for ( const auto index: face.mVertex ) {
                forces[index] += core::float4{ force, resistance };
            }
        }
        for ( core::usize index{}; index < vertices.size(); ++index ) {
            auto &vertex{ vertices[index] };

            if ( vertex.mInvMass == 0.0f ) {
                continue;
            }

            const auto &force{ forces[index] };

            // Semi-implicit drag avoids reversing velocity during a short hitch
            // or on a very light vertex. Pinned particles remain untouched.
            const float factor{ dt * vertex.mInvMass / ( 1.0f + dt * vertex.mInvMass * force.w ) };
            vertex.mVelocity += JPH::Vec3{ force.x, force.y, force.z } * factor;
        }
    }

    auto PhysicsWorld::ApplyClothAerodynamics( core::f32 dt ) -> void {
        // Jolt holds every body mutex during its step-listener callback. These
        // cloth particles are exclusively ours here; taking another lock deadlocks.
        // https://github.com/jrouwe/JoltPhysics/blob/master/Jolt/Physics/PhysicsStepListener.h
        const auto &registry{ mScene->GetRegistry() };
        for ( auto &[entity, state]: mSoftBodies ) {
            if ( !state.mCloth || !state.mBody || !state.mBody->IsActive() || !registry.valid( entity ) || !registry.all_of<scene::ClothComponent>( entity ) ) {
                continue;
            }

            const auto &cloth{ registry.get<scene::ClothComponent>( entity ) };
            const auto wind{ cloth.GetWindVelocity() };
            
            auto &body{ *state.mBody };
            auto &motion{ *static_cast<JPH::SoftBodyMotionProperties *>( body.GetMotionProperties() ) };

            ApplyClothWind( motion, state.mWindForces, mClothWindField, ToRelativeMatrix( body.GetCenterOfMassTransform() ), wind, cloth.GetDrag(), cloth.GetLift(), cloth.GetWindGustStrength(), dt );
        }

        mClothWindField.Advance( mClothWindField.GetTime() + dt, dt );
    }

    auto PhysicsWorld::PostUpdateSoftBodies() -> void {
        auto &registry{ mScene->GetRegistry() };

        for ( auto &[entity, state]: mSoftBodies ) {
            auto *surface{ state.mBody && registry.valid( entity ) ? registry.try_get<scene::DeformedMeshComponent>( entity ) : nullptr };

            if ( !surface ) {
                continue;
            }

            // Only positions cross to the renderer: normals and the deformation cache are
            // rebuilt on the GPU from the shared rest mesh's topology.
            const auto *motion{ static_cast<const JPH::SoftBodyMotionProperties *>( state.mBody->GetMotionProperties() ) };
            const auto &vertices{ motion->GetVertices() };
            const auto count{ state.mVertexMap.size() };
            bool changed{ surface->mRevision == 0 || surface->mPositions.size() != count };

            surface->mPositions.resize( count );

            auto minimum{ core::float3{ eastl::numeric_limits<core::f32>::max() } };
            auto maximum{ -minimum };

            for ( core::usize i{}; i < count; ++i ) {
                const core::float4 position{ GetFloat3F( vertices[state.mVertexMap[i]].mPosition ) / state.mScale, 1.0f };
                changed |= surface->mPositions[i] != position;
                surface->mPositions[i] = position;

                minimum = glm::min( minimum, core::float3{ position } );
                maximum = glm::max( maximum, core::float3{ position } );
            }

            // Publish the last simulated pose even when this step puts the body to sleep.
            if ( changed && count != 0 ) {
                surface->mBoundsCenter = ( minimum + maximum ) * .5f;
                surface->mBoundsExtent = ( maximum - minimum ) * .5f;
                ++surface->mRevision;
            }

            state.mRotation = GetQuatF( state.mBody->GetRotation() );
            state.mPosition = ToDouble3( state.mBody->GetPosition() );

            SetEntityWorldPose( entity, state.mPosition, state.mRotation, state.mScale );
        }

        mScene->UpdateWorldTransformations();
    }
}// namespace mikoto::physics
