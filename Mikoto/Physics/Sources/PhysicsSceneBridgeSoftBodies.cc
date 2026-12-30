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

#include <EASTL/map.h>
#include <EASTL/tuple.h>

#include <Physics/PhysicsSceneBridgeInternal.hh>

namespace mikoto::physics {

    using namespace mikoto::core;

    // A soft body's pose changes when it moves more than 1 mm ( squared metres ) or turns.
    static constexpr core::f64 kSoftBodyMoveEpsilonSquared{ 0.000001 };
    static constexpr core::f32 kSoftBodyTurnEpsilonDot{ 0.99999f };

    // Scale changes smaller than this per axis keep the cooked particles.
    static constexpr core::f32 kSoftBodyScaleEpsilon{ 0.0001f };

    // Below this per axis, a scale is degenerate.
    static constexpr core::f32 kMinimumSoftBodyScale{ 0.00001f };

    static constexpr core::f32 kShearEpsilonSquared{ 0.000001f };

    auto PhysicsSceneBridge::RemoveSoftBody( const entt::entity entity ) -> void {
        const auto found{ mSoftBodies.find( entity ) };

        if ( found == mSoftBodies.end() ) {
            return;
        }

        if ( found->second.mBody.IsValid() && mSoftBodySimulation ) {
            mSoftBodySimulation->DestroySoftBody( found->second.mBody );
        }

        auto &registry{ mScene.GetRegistry() };

        if ( registry.valid( entity ) ) {
            registry.remove<scene::DeformedMeshComponent>( entity );
        }

        mSoftBodies.erase( found );
    }

    auto PhysicsSceneBridge::SynchronizeSoftBodies() -> void {
        auto &registry{ mScene.GetRegistry() };
        eastl::vector<entt::entity> removed{};
        const bool softSupported{ registry.view<scene::SoftBodyComponent>().empty() ||
                                  ( CheckSupported<scene::SoftBodyComponent>( "SoftBodyComponent" ) && mSoftBodySimulation ) };
        const bool clothSupported{ registry.view<scene::ClothComponent>().empty() ||
                                   ( CheckSupported<scene::ClothComponent>( "ClothComponent" ) && mSoftBodySimulation ) };

        for ( const auto &[entity, state]: mSoftBodies ) {
            if ( !registry.valid( entity ) || !registry.all_of<scene::TransformComponent>( entity ) || !registry.any_of<scene::SoftBodyComponent, scene::ClothComponent>( entity ) ||
                 !( state.mCloth ? clothSupported : softSupported ) ) {
                removed.push_back( entity );
            }
        }

        for ( const auto entity: removed ) {
            RemoveSoftBody( entity );
        }

        if ( !mSoftBodySimulation ) {
            return;
        }

        const auto synchronize = [&]<typename T>() {
            constexpr bool isCloth{ std::is_same_v<T, scene::ClothComponent> };

            if ( !( isCloth ? clothSupported : softSupported ) ) {
                return;
            }

            for ( auto [entity, component, transform, tag]: registry.view<T, scene::TransformComponent, scene::TagComponent>().each() ) {
                if constexpr ( !isCloth ) {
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

                if ( it != mSoftBodies.end() && ( it->second.mRevision != component.GetRevision() || it->second.mCloth != isCloth || sourceChanged ||
                                                  glm::any( glm::greaterThan( glm::abs( it->second.mScale - scale ), core::float3{ kSoftBodyScaleEpsilon } ) ) ) ) {
                    RemoveSoftBody( entity );
                    it = mSoftBodies.end();
                }

                if ( it == mSoftBodies.end() ) {
                    SoftBodyState state{};
                    state.mRevision = component.GetRevision();
                    state.mCloth = isCloth;
                    state.mPosition = position;
                    state.mRotation = rotation;
                    state.mScale = scale;

                    try {
                        if ( !decomposed || glm::length2( skew ) > kShearEpsilonSquared || glm::any( glm::lessThanEqual( scale, core::float3{ kMinimumSoftBodyScale } ) ) ) {
                            MKT_THROW_RUNTIME_ERROR( "Soft bodies require positive scale and no shear." );
                        }

                        if ( component.GetVertexMass() <= 0 || component.GetGravityFactor() < 0 || component.GetLinearDamping() < 0 || component.GetPressure() < 0 ||
                             component.GetEdgeCompliance() < 0 ) {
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

                        PhysicsSoftBodyDescription description{
                            .mPose = { position, rotation },
                            .mUserData = tag.GetGuid(),
                            .mLayer = tag.GetLayer(),
                            .mEdgeCompliance = component.GetEdgeCompliance(),
                            .mPressure = component.GetPressure(),
                            .mGravityFactor = component.GetGravityFactor(),
                            .mLinearDamping = component.GetLinearDamping(),
                            .mSolverIterations = component.GetSolverIterations(),
                            .mCloth = isCloth,
                            .mUpdatePosition = component.GetPinnedVertices().empty(),
                        };

                        if constexpr ( isCloth ) {
                            description.mBendCompliance = component.GetBendCompliance();
                        }

                        // Weld render seams so duplicated visual vertices share one simulated particle.
                        eastl::map<eastl::tuple<float, float, float>, core::u32> welded{};

                        for ( const auto &vertex: vertices ) {
                            const auto point{ vertex * scale };
                            const auto [found, inserted]{ welded.emplace( eastl::make_tuple( point.x, point.y, point.z ), static_cast<core::u32>( description.mParticles.size() ) ) };

                            if ( inserted ) {
                                description.mParticles.push_back( point );
                                description.mInverseMasses.push_back( 1.0f / component.GetVertexMass() );
                            }

                            state.mVertexMap.push_back( found->second );
                        }

                        // Pinned vertices keep their authored position; all others retain their vertex mass.
                        for ( const auto index: component.GetPinnedVertices() ) {
                            if ( index >= state.mVertexMap.size() ) {
                                MKT_THROW_RUNTIME_ERROR( "Pinned vertex is outside the source mesh." );
                            }

                            description.mInverseMasses[state.mVertexMap[index]] = 0.0f;
                        }

                        description.mTriangles.reserve( indices.size() );

                        for ( const auto index: indices ) {
                            description.mTriangles.push_back( state.mVertexMap[index] );
                        }

                        eastl::string error{};
                        state.mBody = mSoftBodySimulation->CreateSoftBody( description, error );

                        if ( !state.mBody.IsValid() ) {
                            MKT_THROW_RUNTIME_ERROR( error.c_str() );
                        }

                        // The renderer keeps drawing the rest mesh until the first pose is published.
                        registry.emplace_or_replace<scene::DeformedMeshComponent>( entity );
                    } catch ( const std::exception &error ) {
                        state.mError = error.what();
                        MKT_CORE_LOGGER_WARN( "Soft body disabled: {}", error.what() );
                    }

                    it = mSoftBodies.emplace( entity, eastl::move( state ) ).first;
                }

                auto &state{ it->second };

                if ( state.mBody.IsValid() && ( glm::length2( state.mPosition - position ) > kSoftBodyMoveEpsilonSquared ||
                                                glm::abs( glm::dot( state.mRotation, rotation ) ) < kSoftBodyTurnEpsilonDot ) ) {
                    mSoftBodySimulation->SetSoftBodyPose( state.mBody, PhysicsPose{ position, rotation } );
                    state.mPosition = position;
                    state.mRotation = rotation;
                }
            }
        };

        synchronize.template operator()<scene::SoftBodyComponent>();
        synchronize.template operator()<scene::ClothComponent>();
    }

    auto PhysicsSceneBridge::PrepareSoftBodies() -> void {
        if ( !mSoftBodySimulation ) {
            return;
        }

        const auto &registry{ mScene.GetRegistry() };
        bool cloth{};

        for ( const auto &[entity, state]: mSoftBodies ) {
            const auto *component{ state.mCloth && state.mBody.IsValid() && registry.valid( entity ) ? registry.try_get<scene::ClothComponent>( entity ) : nullptr };

            if ( !component ) {
                continue;
            }

            cloth = true;
            mSoftBodySimulation->SetClothWind( state.mBody, PhysicsClothWind{
                .mVelocity = component->GetWindVelocity(),
                .mDrag = component->GetDrag(),
                .mLift = component->GetLift(),
                .mGust = component->GetWindGustStrength(),
                .mEnabled = true,
            } );
        }

        // Copied: cloth sub-steps advance their own clock.
        if ( cloth ) {
            mSoftBodySimulation->SetWindField( mScene.GetWindField(), mScene.GetOrigin() );
        }
    }

    auto PhysicsSceneBridge::ReadSoftBodies() -> void {
        if ( !mSoftBodySimulation || mSoftBodies.empty() ) {
            return;
        }

        auto &registry{ mScene.GetRegistry() };
        PhysicsSoftBodyState body{};

        for ( auto &[entity, state]: mSoftBodies ) {
            auto *surface{ state.mBody.IsValid() && registry.valid( entity ) ? registry.try_get<scene::DeformedMeshComponent>( entity ) : nullptr };

            if ( !surface || !mSoftBodySimulation->ReadSoftBody( state.mBody, body ) ) {
                continue;
            }

            // Only positions cross to the renderer: normals and the deformation cache are
            // rebuilt on the GPU from the shared rest mesh's topology.
            const auto count{ state.mVertexMap.size() };
            bool changed{ surface->mRevision == 0 || surface->mPositions.size() != count };

            surface->mPositions.resize( count );

            auto minimum{ core::float3{ eastl::numeric_limits<core::f32>::max() } };
            auto maximum{ -minimum };

            for ( core::usize i{}; i < count; ++i ) {
                const core::float4 position{ body.mParticles[state.mVertexMap[i]] / state.mScale, 1.0f };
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

            state.mRotation = body.mPose.mRotation;
            state.mPosition = body.mPose.mPosition;

            SetEntityWorldPose( entity, state.mPosition, state.mRotation, state.mScale );
        }

        mScene.UpdateWorldTransformations();
    }

    auto PhysicsSceneBridge::PickSoftBody( const RayCast &ray ) const -> SoftBodyHit {
        if ( !mSoftBodySimulation ) {
            return {};
        }

        const auto hit{ mSoftBodySimulation->Pick( PhysicsRay{ .mOrigin = ToAbsolute( ray.GetOrigin() ), .mDirection = ray.GetDirection() } ) };
        const auto entity{ hit.mHit ? FindEntity( hit.mUserData ) : entt::entity{ entt::null } };

        if ( entity == entt::null ) {
            return {};
        }

        return SoftBodyHit{ .mEntity = entity, .mParticle = hit.mParticle, .mPosition = ToRelative( hit.mPosition ) };
    }

    // Adapted from Jolt's interactive soft-body grab: only while the scene simulates.
    auto PhysicsSceneBridge::BeginSoftBodyGrab( const SoftBodyHit &hit ) -> bool {
        if ( !mSoftBodySimulation || IsSoftBodyGrabActive() || ( !mScene.IsPlaying() && !mScene.IsSimulating() ) ) {
            return false;
        }

        const auto found{ mSoftBodies.find( hit.mEntity ) };

        if ( found == mSoftBodies.end() || !found->second.mBody.IsValid() ) {
            return false;
        }

        FinishStep();

        return mSoftBodySimulation->BeginGrab( PhysicsSoftBodyHit{
            .mActor = found->second.mBody,
            .mParticle = hit.mParticle,
            .mPosition = ToAbsolute( hit.mPosition ),
            .mHit = true,
        } );
    }

    auto PhysicsSceneBridge::SetSoftBodyGrabTarget( const core::float3 &target ) -> void {
        if ( mSoftBodySimulation ) {
            mSoftBodySimulation->SetGrabTarget( ToAbsolute( target ) );
        }
    }

    auto PhysicsSceneBridge::EndSoftBodyGrab() -> void {
        if ( mSoftBodySimulation ) {
            FinishStep();
            mSoftBodySimulation->EndGrab();
        }
    }

    auto PhysicsSceneBridge::IsSoftBodyGrabActive() const -> bool {
        return mSoftBodySimulation && mSoftBodySimulation->IsGrabActive();
    }

    auto PhysicsSceneBridge::ReadSoftBodyParticles( const entt::entity entity, eastl::vector<SoftBodyParticle> &particles ) const -> void {
        particles.clear();

        const auto found{ mSoftBodies.find( entity ) };
        PhysicsSoftBodyState body{};

        if ( !mSoftBodySimulation || mWorld->IsStepping() || found == mSoftBodies.end() || !mSoftBodySimulation->ReadSoftBody( found->second.mBody, body ) ) {
            return;
        }

        particles.reserve( body.mParticles.size() );

        // Particles are relative to the centre of mass; the editor draws relative to the origin.
        for ( core::usize index{}; index < body.mParticles.size(); ++index ) {
            const auto world{ body.mCenterOfMass.mPosition + core::double3{ body.mCenterOfMass.mRotation * body.mParticles[index] } };
            particles.push_back( { .mPosition = ToRelative( world ), .mPinned = body.mInverseMasses[index] == 0.0f } );
        }
    }
}// namespace mikoto::physics
