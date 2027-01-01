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

    // As deep as compounds may nest ( ReadCompound ).
    static constexpr u32 kDeepestCompound{ 32 };

    static auto MixVersion( const u64 version, const u64 value ) -> u64 {
        static constexpr u64 kSpread{ 0x9E3779B97F4A7C15ull };
        return ( version ^ value ) * kSpread + ( version >> 32 );
    }

    auto PhysicsSceneBridge::VisitStillBodies( const eastl::function<void( const StillBody & )> &visit ) const -> void {
        MKT_BEGIN_PROFILER();

        const auto &registry{ mScene.GetRegistry() };

        for ( const auto &[entity, state]: mEntityBodies ) {
            if ( !state.mShapeValid || state.mTrigger || state.mPendingBatch != 0 || !registry.valid( entity ) ||
                 GetMotionType( registry.try_get<scene::RigidBodyComponent>( entity ) ) == PhysicsMotionType::eDynamic ) {
                continue;
            }

            // Every change of a shape makes another one; ground that is dug keeps it and gets other heights.
            const auto shape{ reinterpret_cast<std::uintptr_t>( state.mShape.GetPtr() ) };
            const auto heights{ reinterpret_cast<std::uintptr_t>( state.mDescription.mHeights.get() ) };

            visit( {
                .mEntity = entity,
                .mVersion = MixVersion( shape, heights ),
                .mPosition = state.mPosition,
                .mRotation = state.mRotation,
                .mLayer = registry.get<scene::TagComponent>( entity ).GetLayer(),
            } );
        }

        for ( const auto &[entity, state]: mDestructibles ) {
            if ( !state.mGraph || !registry.valid( entity ) ) {
                continue;
            }

            u64 version{ 1 };
            bool stands{};

            for ( u32 island{}; island < state.mBodies.size(); ++island ) {
                if ( const auto &body{ state.mBodies[island] }; body.mIsStatic && body.mActor.IsValid() ) {
                    version = MixVersion( version, u64{ island } << 32 | body.mRevision );
                    stands = true;
                }
            }

            if ( stands ) {
                visit( {
                    .mEntity = entity,
                    .mVersion = version,
                    .mPosition = state.mPosition,
                    .mRotation = state.mRotation,
                    .mLayer = registry.get<scene::TagComponent>( entity ).GetLayer(),
                } );
            }
        }
    }

    auto PhysicsSceneBridge::ReadStillBody( const entt::entity entity ) const -> eastl::vector<StillShape> {
        MKT_BEGIN_PROFILER();

        eastl::vector<StillShape> shapes{};
        const auto broken{ mDestructibles.find( entity ) };

        if ( broken == mDestructibles.end() || !broken->second.mGraph ) {
            ReadStillShapes( entity, 0, shapes );
            return shapes;
        }

        const auto &state{ broken->second };
        const auto islands{ state.mGraph->GetIslands() };

        for ( u32 island{}; island < state.mBodies.size(); ++island ) {
            const auto &body{ state.mBodies[island] };

            if ( !body.mIsStatic || !body.mActor.IsValid() ) {
                continue;
            }

            for ( const auto index: islands[island].mPieces ) {
                const auto &piece{ state.mFracture->mPieces[index] };

                for ( u32 number{}; number < piece.mHullCount; ++number ) {
                    const auto &hull{ state.mFracture->mHulls[piece.mFirstHull + number] };

                    shapes.push_back( {
                        .mDescription = {
                            .mKind = ColliderShapeKind::eMesh,
                            .mScale = state.mScale,
                            .mVertices = { state.mFracture->mPoints.data() + hull.mFirstPoint, hull.mPointCount },
                        },
                        .mPosition = body.mSimulatedPose.mPosition,
                        .mRotation = body.mSimulatedPose.mRotation,
                        .mFracture = state.mFracture,
                    } );
                }
            }
        }

        return shapes;
    }

    auto PhysicsSceneBridge::ReadStillShapes( const entt::entity entity, const u32 depth, eastl::vector<StillShape> &shapes ) const -> void {
        const auto found{ mEntityBodies.find( entity ) };

        if ( found == mEntityBodies.end() || depth > kDeepestCompound ) {
            return;
        }

        const auto &registry{ mScene.GetRegistry() };
        const auto &state{ found->second };

        if ( const auto *compound{ registry.try_get<scene::CompoundColliderComponent>( entity ) } ) {
            for ( const auto id: compound->GetColliderEntities() ) {
                if ( const auto *child{ mScene.FindByID( id ) } ) {
                    ReadStillShapes( child->Get(), depth + 1, shapes );
                }
            }

            return;
        }

        StillShape shape{
            .mDescription = state.mDescription,
            .mPosition = state.mPosition,
            .mRotation = state.mRotation,
            .mModel = state.mModel,
        };

        // A part of a compound has no body of its own: the scene says where it is.
        if ( depth > 0 ) {
            const auto &transform{ registry.get<scene::TransformComponent>( entity ) };
            float3 position{};
            float3 skew{};
            float4 perspective{};

            if ( !glm::decompose( transform.GetWorldTransform(), shape.mDescription.mScale, shape.mRotation, position, skew, perspective ) ) {
                return;
            }

            shape.mRotation = glm::normalize( shape.mRotation );
            shape.mPosition = transform.GetWorldPosition();
        }

        shapes.push_back( eastl::move( shape ) );
    }
}// namespace mikoto::physics
