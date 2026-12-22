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

    auto PhysicsSceneBridge::RemoveBridges( const entt::entity entity ) -> void {
        for ( auto it{ mBridges.begin() }; it != mBridges.end(); ) {
            auto &state{ it->second };

            if ( it->first != entity && eastl::find( state.mSegments.begin(), state.mSegments.end(), entity ) == state.mSegments.end() ) {
                ++it;
                continue;
            }

            // Links borrow the planks: remove them before any plank is destroyed or recooked.
            if ( mJointSimulation ) {
                mJointSimulation->DestroyChain( state.mChain );
            }

            it = mBridges.erase( it );
        }
    }

    auto PhysicsSceneBridge::SynchronizeBridges() -> void {
        auto &registry{ mScene.GetRegistry() };
        auto view{ registry.view<scene::BridgeSegmentComponent, scene::RelationComponent>() };

        if ( view.begin() == view.end() || !CheckSupported<scene::BridgeSegmentComponent>( "BridgeSegmentComponent" ) || !mJointSimulation ) {
            while ( !mBridges.empty() ) {
                RemoveBridges( mBridges.begin()->first );
            }

            return;
        }

        ankerl::unordered_dense::map<entt::entity, eastl::vector<entt::entity>> groups{};

        for ( const auto [entity, segment, relation]: view.each() ) {
            if ( !relation.HasParent() ) {
                continue;
            }

            auto *parent{ mScene.FindByID( *relation.GetParent() ) };
            const auto found{ mEntityBodies.find( entity ) };

            if ( !parent || found == mEntityBodies.end() || !found->second.mShapeValid || !found->second.mActor.IsValid() ||
                 found->second.mDescription.mKind != ColliderShapeKind::eBox ) {
                continue;
            }

            groups[parent->Get()].push_back( entity );
        }

        for ( auto &[parent, segments]: groups ) {
            eastl::sort( segments.begin(), segments.end(), [&]( const entt::entity a, const entt::entity b ) {
                return registry.get<scene::BridgeSegmentComponent>( a ).mIndex < registry.get<scene::BridgeSegmentComponent>( b ).mIndex;
            } );
        }

        eastl::vector<entt::entity> stale{};

        for ( const auto &[parent, state]: mBridges ) {
            const auto group{ groups.find( parent ) };

            if ( group == groups.end() || group->second != state.mSegments ) {
                stale.push_back( parent );
            }
        }

        for ( const auto parent: stale ) {
            RemoveBridges( parent );
        }

        for ( const auto &[parent, segments]: groups ) {
            if ( segments.size() < 2 || mBridges.contains( parent ) ) {
                continue;
            }

            bool contiguous{ true };

            for ( core::u32 index{}; index < segments.size(); ++index ) {
                contiguous &= registry.get<scene::BridgeSegmentComponent>( segments[index] ).mIndex == index;
            }

            if ( !contiguous ) {
                continue;
            }

            eastl::vector<PhysicsChainLink> links{};
            links.reserve( segments.size() );

            for ( const auto segment: segments ) {
                const auto &body{ mEntityBodies.at( segment ) };
                links.push_back( { .mActor = body.mActor, .mHalfExtents = body.mDescription.mDimensions * glm::abs( body.mDescription.mScale ) } );
            }

            mBridges.emplace( parent, BridgeState{ .mSegments = segments, .mChain = mJointSimulation->CreateChain( links, entt::to_integral( parent ) ) } );
        }
    }

    auto PhysicsSceneBridge::RemoveJoint( const entt::entity entity ) -> void {
        const auto found{ mJoints.find( entity ) };

        if ( found == mJoints.end() ) {
            return;
        }

        // Gears and racks borrow their hinges and sliders: detach dependants first.
        const auto joint{ found->second.mJoint };
        eastl::vector<entt::entity> dependants{};

        for ( const auto &[owner, state]: mJoints ) {
            if ( owner != entity && joint.IsValid() && ( state.mDependencyA == joint || state.mDependencyB == joint ) ) {
                dependants.push_back( owner );
            }
        }

        for ( const auto owner: dependants ) {
            RemoveJoint( owner );
        }

        if ( joint.IsValid() && mJointSimulation ) {
            mJointSimulation->DestroyJoint( joint );
        }

        mJoints.erase( entity );
    }

    auto PhysicsSceneBridge::RemoveJoints( const entt::entity body ) -> void {
        const auto found{ mEntityBodies.find( body ) };
        const auto actor{ found == mEntityBodies.end() ? PhysicsActorID{} : found->second.mActor };
        eastl::vector<entt::entity> removed{};

        for ( const auto &[owner, state]: mJoints ) {
            if ( owner == body || ( actor.IsValid() && ( state.mActorA == actor || state.mActorB == actor ) ) ) {
                removed.push_back( owner );
            }
        }

        for ( const auto owner: removed ) {
            RemoveJoint( owner );
        }
    }

    auto PhysicsSceneBridge::ReadJoint( const core::u64 guid, core::f32 &position ) const -> bool {
        const auto entity{ FindEntity( guid ) };
        const auto found{ entity == entt::null ? mJoints.end() : mJoints.find( entity ) };

        return found != mJoints.end() && mJointSimulation && mJointSimulation->ReadJoint( found->second.mJoint, position );
    }

    // A broken joint is disabled: the next Synchronize removes it from the simulation.
    auto PhysicsSceneBridge::BreakJoints( const core::f32 step ) -> void {
        if ( !mJointSimulation ) {
            return;
        }

        scene::ForEachJointComponent( [&]<typename T>( const char * ) {
            for ( auto [entity, joint, tag]: mScene.GetRegistry().view<T, scene::TagComponent>().each() ) {
                const auto found{ joint.IsEnabled() && joint.GetBreakForce() > 0.0f ? mJoints.find( entity ) : mJoints.end() };

                if ( found == mJoints.end() || found->second.mType != entt::type_hash<T>::value() ) {
                    continue;
                }

                if ( const auto force{ mJointSimulation->ReadJointForce( found->second.mJoint, step ) }; force > joint.GetBreakForce() ) {
                    joint.SetEnabled( false );
                    mBrokenJoints.push_back( { .mActor = tag.GetGuid(), .mForce = force } );
                }
            }
        } );
    }

    auto PhysicsSceneBridge::TakeBrokenJoints() -> eastl::vector<BrokenJoint> {
        return eastl::exchange( mBrokenJoints, {} );
    }

    auto PhysicsSceneBridge::SynchronizeJoints() -> void {
        auto &registry{ mScene.GetRegistry() };
        std::set<entt::entity> present{};
        std::set<std::pair<core::u64, core::u64>> disabledPairs{};

        const auto dependency = [&]( const core::u64 guid ) -> PhysicsJointID {
            const auto entity{ FindEntity( guid ) };
            const auto found{ entity == entt::null ? mJoints.end() : mJoints.find( entity ) };

            return found == mJoints.end() ? PhysicsJointID{} : found->second.mJoint;
        };

        const auto isDynamic = [&]( const PhysicsActorID actor ) {
            PhysicsActorState state{};
            return mWorld->ReadActor( actor, state ) && state.mMotion == PhysicsMotionType::eDynamic;
        };

        // Hinges and sliders are visited before their gear/rack dependants.
        scene::ForEachJointComponent( [&]<typename T>( const char *name ) {
            auto view{ registry.view<T>() };

            if ( view.begin() == view.end() || !CheckSupported<T>( name ) || !mJointSimulation ) {
                return;
            }

            for ( auto [entity, joint]: view.each() ) {
                present.insert( entity );

                // Body A must exist; body B left unset is the world.
                const auto a{ joint.GetBodyAEntityID() ? FindEntityActor( joint.GetBodyAEntityID() ) : PhysicsActorID{} };
                const bool bWorld{ joint.GetBodyBEntityID() == 0 };
                const auto b{ bWorld ? PhysicsActorID{} : FindEntityActor( joint.GetBodyBEntityID() ) };
                PhysicsJointID depA{}, depB{};

                if constexpr ( std::is_same_v<T, scene::GearJointComponent> ) {
                    depA = dependency( joint.GetHingeAEntityID() );
                    depB = dependency( joint.GetHingeBEntityID() );
                }

                if constexpr ( std::is_same_v<T, scene::RackAndPinionJointComponent> ) {
                    depA = dependency( joint.GetHingeEntityID() );
                    depB = dependency( joint.GetSliderEntityID() );
                }

                const JointAttachment attachment{
                    .mAnchorA = joint.GetAnchorA(),
                    .mAnchorB = joint.GetAnchorB(),
                    .mRotationA = joint.GetRotationA(),
                    .mRotationB = joint.GetRotationB(),
                    .mCollideConnected = joint.CanConnectedBodiesCollide(),
                };

                auto it{ mJoints.find( entity ) };

                if ( it != mJoints.end() ) {
                    auto &state{ it->second };
                    bool stale{ state.mType != entt::type_hash<T>::value() || state.mActorA != a || state.mActorB != b || state.mDependencyA != depA || state.mDependencyB != depB };

                    // Limits, springs and motors change in place: scripts drive motors every step.
                    if ( !stale && state.mRevision != joint.GetRevision() ) {
                        stale = state.mAttachment != attachment || !mJointSimulation->UpdateJoint( state.mJoint, static_cast<const T *>( &joint ) );
                        state.mRevision = joint.GetRevision();
                    }

                    if ( stale ) {
                        RemoveJoint( entity );
                        it = mJoints.end();
                    }
                }

                if ( !joint.IsEnabled() || !a.IsValid() || ( !bWorld && !b.IsValid() ) || a == b || ( !isDynamic( a ) && ( bWorld || !isDynamic( b ) ) ) ) {
                    RemoveJoint( entity );
                    continue;
                }

                if ( it == mJoints.end() ) {
                    JointState state{
                        .mAttachment = attachment,
                        .mActorA = a,
                        .mActorB = b,
                        .mDependencyA = depA,
                        .mDependencyB = depB,
                        .mRevision = joint.GetRevision(),
                        .mType = entt::type_hash<T>::value(),
                    };

                    const PhysicsJointDescription description{ .mSettings = static_cast<const T *>( &joint ), .mActorA = a, .mActorB = b, .mDependencyA = depA, .mDependencyB = depB };
                    state.mJoint = mJointSimulation->CreateJoint( description, state.mError );

                    if ( !state.mJoint.IsValid() ) {
                        MKT_CORE_LOGGER_WARN( "{} disabled: {}", name, state.mError.c_str() );
                    }

                    it = mJoints.emplace( entity, eastl::move( state ) ).first;
                }

                if ( it->second.mJoint.IsValid() && !joint.CanConnectedBodiesCollide() && joint.GetBodyBEntityID() ) {
                    disabledPairs.emplace( std::min( joint.GetBodyAEntityID(), joint.GetBodyBEntityID() ), std::max( joint.GetBodyAEntityID(), joint.GetBodyBEntityID() ) );
                }
            }
        } );

        eastl::vector<entt::entity> removed{};

        for ( const auto &[entity, state]: mJoints ) {
            if ( !present.contains( entity ) ) {
                removed.push_back( entity );
            }
        }

        for ( const auto entity: removed ) {
            RemoveJoint( entity );
        }

        mWorld->SetIgnoredContactPairs( std::move( disabledPairs ) );
    }
}// namespace mikoto::physics
