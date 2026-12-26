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


#include <EASTL/numeric_limits.h>
#include <EASTL/sort.h>
#include <EASTL/utility.h>

#include <Physics/PhysicsSceneBridgeInternal.hh>

namespace mikoto::physics {

    using namespace mikoto::core;

    // Things that break. A breakable actor has no body of its own kind: each group of pieces that hold together ( an
    // island of its FractureGraph ) is one body made of their hulls, so a wall of 200 pieces costs what any prop costs
    // until it is hit. Every body keeps the actor's origin as its own, which makes the pose of a body the pose of its pieces.

    // Pieces hold on to static things closer than this, in metres; their hulls are a bit smaller than they look.
    static constexpr f32 kAnchorDistance{ 0.02f };

    // The lowest pieces are those that begin within this share of the height.
    static constexpr f32 kBottomShare{ 0.02f };

    // What nothing can stop, such as a moving platform, hits like something this heavy, in kilograms.
    static constexpr f32 kUnstoppableMass{ 2'000.0f };

    // How long pieces that go away take to shrink.
    static constexpr f32 kVanishSeconds{ 0.8f };

    // Pieces lighter than this fall through nothing anybody would notice: no sweeping, in cubic metres.
    static constexpr f32 kSweptVolume{ 0.02f };

    // What moves less than this per second lies still.
    static constexpr f32 kRestSpeedSquared{ 0.0025f };

    // A hit that takes less than this share of what the nearest bond bears leaves no mark.
    static constexpr f32 kMarkShare{ 0.1f };

    static auto ToLocal( const PhysicsPose &pose, const double3 &point ) -> float3 {
        return glm::inverse( pose.mRotation ) * float3{ point - pose.mPosition };
    }

    static auto ToWorld( const PhysicsPose &pose, const float3 &point ) -> double3 {
        return pose.mPosition + double3{ pose.mRotation * point };
    }

    // ---------------------------------------------------------------- Making bodies

    auto PhysicsSceneBridge::GetFractureShapes( const DestructibleBodies &state ) -> const FractureShapes & {
        const auto found{ eastl::find_if( mFractureShapes.begin(), mFractureShapes.end(), [&state]( const FractureShapes &shapes ) {
            return shapes.mFracture == state.mFracture && shapes.mScale == state.mScale;
        } ) };

        if ( found != mFractureShapes.end() ) {
            return *found;
        }

        MKT_BEGIN_PROFILER();

        auto &shapes{ mFractureShapes.push_back() };
        shapes.mFracture = state.mFracture;
        shapes.mScale = state.mScale;
        shapes.mHulls.reserve( state.mFracture->mHulls.size() );

        for ( const auto &hull: state.mFracture->mHulls ) {
            const ColliderShapeDescription description{
                .mKind = ColliderShapeKind::eMesh,
                .mScale = state.mScale,
                .mVertices = { state.mFracture->mPoints.data() + hull.mFirstPoint, hull.mPointCount },
            };

            // A splinter without a volume has no shape; the piece it belongs to may have others.
            eastl::string error{};
            shapes.mHulls.push_back( mEngine.CookShape( description, error ) );
        }

        return shapes;
    }

    auto PhysicsSceneBridge::CookIsland( const DestructibleBodies &state, const u32 island ) -> ShapeHandle {
        const auto &shapes{ GetFractureShapes( state ) };
        ColliderShapeDescription description{ .mKind = ColliderShapeKind::eCompound };

        for ( const auto index: state.mGraph->GetIslands()[island].mPieces ) {
            const auto &piece{ state.mFracture->mPieces[index] };

            for ( u32 hull{}; hull < piece.mHullCount; ++hull ) {
                if ( const auto &shape{ shapes.mHulls[piece.mFirstHull + hull] } ) {
                    description.mParts.push_back( { .mShape = shape } );
                }
            }
        }

        eastl::string error{};
        return description.mParts.empty() ? ShapeHandle{} : mEngine.CookShape( description, error );
    }

    auto PhysicsSceneBridge::ReleaseDestructibleBody( DestructibleBody &body ) -> void {
        if ( !body.mActor.IsValid() ) {
            return;
        }

        mDestruction->Unwatch( body.mActor );
        mDestructibleActors.erase( body.mActor.mValue );
        ReleaseActor( body.mActor );
        body.mActor = {};
    }

    // Gives an island the body it needs now. What it did before says how a body that is new or has changed moves on.
    auto PhysicsSceneBridge::UpdateDestructibleBody( const entt::entity entity, DestructibleBodies &state, const u32 island, const PhysicsActorState &before ) -> void {
        const auto &registry{ mScene.GetRegistry() };
        const auto &component{ registry.get<scene::DestructibleComponent>( entity ) };
        const auto &tag{ registry.get<scene::TagComponent>( entity ) };
        const auto &group{ state.mGraph->GetIslands()[island] };
        auto &body{ state.mBodies[island] };
        body.mRevision = group.mRevision;

        if ( group.IsEmpty() || body.mIsVanishing ) {
            ReleaseDestructibleBody( body );
            return;
        }

        const auto shape{ CookIsland( state, island ) };

        // Loose pieces that can't have a body don't hang in the air.
        if ( !shape ) {
            body.mIsVanishing = body.mNumber != 0;
            ReleaseDestructibleBody( body );
            return;
        }

        // Until what holds it is known, it stays where it is.
        const bool isStatic{ !state.mIsAnchored || group.mIsAnchored };
        const auto shift{ body.mSimulatedPose.mRotation * ( group.mCenter - body.mCenter ) };
        const auto speed{ before.mLinearVelocity + glm::cross( before.mAngularVelocity, shift ) };
        body.mCenter = group.mCenter;

        // A static body and a moving one are not the same body.
        if ( body.mActor.IsValid() && body.mIsStatic != isStatic ) {
            ReleaseDestructibleBody( body );
        }

        body.mIsStatic = isStatic;
        const auto activation{ isStatic ? PhysicsActivation::eLeaveAsleep : PhysicsActivation::eActivate };

        if ( body.mActor.IsValid() ) {
            mWorld->SetActorShape( body.mActor, shape, !isStatic, activation );

            if ( !isStatic ) {
                mWorld->SetActorMass( body.mActor, group.mMass );
                mWorld->SetActorVelocity( body.mActor, speed, before.mAngularVelocity );
            }

            return;
        }

        const PhysicsActorDescription description{
            .mShape = shape,
            .mPose = body.mSimulatedPose,
            .mLinearVelocity = isStatic ? float3{} : speed,
            .mAngularVelocity = isStatic ? float3{} : before.mAngularVelocity,
            .mMotion = isStatic ? PhysicsMotionType::eStatic : PhysicsMotionType::eDynamic,
            .mMass = group.mMass,
            .mFriction = component.mFriction,
            .mRestitution = component.mRestitution,
            .mUserData = tag.GetGuid(),
            .mLayer = tag.GetLayer(),
            .mIsSwept = group.mVolume >= kSweptVolume,
        };

        mWorld->CreateActors( { &description, 1 }, { &body.mActor, 1 } );

        if ( !body.mActor.IsValid() ) {
            state.mError = "Physics body capacity exceeded.";
            body.mIsVanishing = body.mNumber != 0;
            return;
        }

        mDestructibleActors[body.mActor.mValue] = entity;
        mDestruction->Watch( body.mActor );
        ( isStatic ? mPendingStaticBodies : mPendingMovingBodies ).push_back( body.mActor );
    }

    auto PhysicsSceneBridge::CreateDestructible( const entt::entity entity, const scene::DestructibleComponent &component, const PhysicsPose &pose, const float3 &scale ) -> void {
        MKT_BEGIN_PROFILER();

        auto &state{ mDestructibles[entity] };
        state.mFracture = component.GetFracture();
        state.mStrength = { .mDensity = component.mDensity, .mStrength = component.mStrength, .mInner = component.mInnerStrength };
        state.mScale = scale;
        state.mAnchors = component.mAnchors;
        state.mPosition = pose.mPosition;
        state.mRotation = pose.mRotation;
        state.mStateRevision = component.mState.mRevision;
        state.mGraph = eastl::make_unique<FractureGraph>( state.mFracture, scale, state.mStrength );
        state.mSolver = eastl::make_unique<StressSolver>( *state.mGraph );
        auto &graph{ *state.mGraph };

        // What was saved broken comes back broken.
        const auto &saved{ component.mState };
        eastl::vector<const scene::DestructibleIsland *> places( graph.GetPieces().size() );

        if ( saved.mIsBroken ) {
            for ( const auto bond: saved.mBrokenBonds ) {
                if ( bond < graph.GetBonds().size() ) {
                    graph.BreakBond( bond );
                }
            }

            for ( const auto &island: saved.mIslands ) {
                for ( const auto piece: island.mPieces ) {
                    if ( piece < places.size() ) {
                        places[piece] = &island;
                    }
                }
            }

            for ( u32 piece{}; piece < places.size(); ++piece ) {
                if ( !places[piece] ) {
                    graph.RemovePiece( piece );
                }
            }

            static_cast<void>( graph.Split( 0 ) );
            static_cast<void>( graph.TakeBroken() );

            // The main part was saved first, however small it is by now.
            if ( !saved.mIslands.empty() && !saved.mIslands.front().mPieces.empty() && saved.mIslands.front().mPieces.front() < places.size() ) {
                state.mMain = graph.GetPieces()[saved.mIslands.front().mPieces.front()].mIsland;
            }
        }

        state.mBodies.resize( graph.GetIslands().size() );

        for ( u32 island{}; island < state.mBodies.size(); ++island ) {
            auto &body{ state.mBodies[island] };
            const auto &pieces{ graph.GetIslands()[island].mPieces };
            const auto *place{ pieces.empty() ? nullptr : places[pieces.front()] };
            body.mSimulatedPose = place ? PhysicsPose{ place->mPosition, place->mRotation } : pose;
            body.mPreviousPose = body.mSimulatedPose;
            body.mCenter = graph.GetIslands()[island].mCenter;
            body.mNumber = island == state.mMain ? 0 : mNextLooseNumber++;
            UpdateDestructibleBody( entity, state, island, {} );
        }
    }

    auto PhysicsSceneBridge::RemoveDestructible( const entt::entity entity ) -> void {
        const auto found{ mDestructibles.find( entity ) };

        if ( found == mDestructibles.end() ) {
            return;
        }

        for ( auto &body: found->second.mBodies ) {
            ReleaseDestructibleBody( body );
        }

        mDestructibles.erase( found );
    }

    auto PhysicsSceneBridge::SynchronizeDestructibles() -> void {
        MKT_BEGIN_PROFILER();

        auto &registry{ mScene.GetRegistry() };
        const auto view{ registry.view<scene::DestructibleComponent, scene::TransformComponent, scene::TagComponent>() };
        const bool isWanted{ view.begin() != view.end() && CheckSupported<scene::DestructibleComponent>( "DestructibleComponent" ) && mDestruction };
        mDestructionEvents.clear();
        eastl::vector<entt::entity> removed{};

        for ( const auto &[entity, state]: mDestructibles ) {
            if ( !isWanted || !registry.valid( entity ) || !view.contains( entity ) || !view.get<scene::TagComponent>( entity ).IsActive() ) {
                removed.push_back( entity );
            }
        }

        for ( const auto entity: removed ) {
            RemoveDestructible( entity );
        }

        if ( !isWanted ) {
            mFractureShapes.clear();
            return;
        }

        for ( const auto [entity, component, transform, tag]: view.each() ) {
            if ( !tag.IsActive() || !component.GetFracture() ) {
                RemoveDestructible( entity );
                continue;
            }

            float3 scale{};
            float3 skew{};
            float3 relativePosition{};
            float4 perspective{};
            quat rotation{};

            // Rotation and scale from the float matrix; the position from the double pose.
            if ( !glm::decompose( transform.GetWorldTransform(), scale, rotation, relativePosition, skew, perspective ) ) {
                RemoveDestructible( entity );
                continue;
            }

            const PhysicsPose pose{ transform.GetWorldPosition(), glm::normalize( rotation ) };
            const FractureStrength strength{ .mDensity = component.mDensity, .mStrength = component.mStrength, .mInner = component.mInnerStrength };
            auto found{ mDestructibles.find( entity ) };

            if ( found != mDestructibles.end() ) {
                const auto &state{ found->second };
                constexpr f32 kScaleEpsilon{ 1.0e-4f };

                if ( state.mFracture != component.GetFracture() || state.mStrength != strength || state.mAnchors != component.mAnchors ||
                     state.mStateRevision != component.mState.mRevision || glm::any( glm::greaterThan( glm::abs( state.mScale - scale ), float3{ kScaleEpsilon } ) ) ) {
                    RemoveDestructible( entity );
                    found = mDestructibles.end();
                }
            }

            if ( found == mDestructibles.end() ) {
                CreateDestructible( entity, component, pose, scale );
                continue;
            }

            auto &state{ found->second };
            const auto offset{ pose.mPosition - state.mPosition };

            if ( glm::dot( offset, offset ) <= kPoseEpsilonSquared && glm::abs( glm::dot( pose.mRotation, state.mRotation ) ) >= kRotationEpsilonDot ) {
                continue;
            }

            // The editor or a script moved the actor: its pieces go along, wherever they are.
            const auto turn{ pose.mRotation * glm::inverse( state.mRotation ) };

            for ( auto &body: state.mBodies ) {
                body.mSimulatedPose.mPosition = pose.mPosition + double3{ turn * float3{ body.mSimulatedPose.mPosition - state.mPosition } };
                body.mSimulatedPose.mRotation = glm::normalize( turn * body.mSimulatedPose.mRotation );
                body.mPreviousPose = body.mSimulatedPose;

                if ( body.mActor.IsValid() ) {
                    mWorld->SetActorPose( body.mActor, body.mSimulatedPose, body.mIsStatic ? PhysicsActivation::eLeaveAsleep : PhysicsActivation::eActivate );
                }
            }

            state.mPosition = pose.mPosition;
            state.mRotation = pose.mRotation;
            state.mIsAnchored = false;
        }

        AddPendingBodies();

        // Shapes nobody uses any more.
        mFractureShapes.erase( eastl::remove_if( mFractureShapes.begin(), mFractureShapes.end(), [this]( const FractureShapes &shapes ) {
            return eastl::none_of( mDestructibles.begin(), mDestructibles.end(), [&shapes]( const auto &entry ) {
                return entry.second.mFracture == shapes.mFracture && entry.second.mScale == shapes.mScale;
            } );
        } ), mFractureShapes.end() );
    }

    // ---------------------------------------------------------------- What holds them

    // Before a step, once everything static is there. Breakable things may stand on each other: one that is held holds the next.
    auto PhysicsSceneBridge::AnchorDestructibles() -> void {
        const bool isNeeded{ eastl::any_of( mDestructibles.begin(), mDestructibles.end(), []( const auto &entry ) { return !entry.second.mIsAnchored; } ) };

        if ( !isNeeded || !mBackgroundBatches.empty() || mStagingBatch ) {
            return;
        }

        MKT_BEGIN_PROFILER();

        struct Touch {
            entt::entity mEntity{};
            u32 mPiece{};
            eastl::vector<entt::entity> mHolders{};
        };

        eastl::vector<Touch> open{};
        eastl::vector<entt::entity> changed{};

        for ( auto &[entity, state]: mDestructibles ) {
            if ( state.mIsAnchored ) {
                continue;
            }

            auto &graph{ *state.mGraph };
            const auto pieces{ graph.GetIslands()[state.mMain].mPieces };
            const auto &pose{ state.mBodies[state.mMain].mSimulatedPose };
            changed.push_back( entity );
            state.mHolders.clear();

            for ( u32 piece{}; piece < graph.GetPieces().size(); ++piece ) {
                if ( graph.GetPieces()[piece].mIsAnchored ) {
                    graph.SetAnchored( piece, false );
                }
            }

            if ( state.mAnchors == scene::DestructibleAnchors::eBottom ) {
                const auto getHeights{ [&]( const u32 piece ) {
                    f32 lowest{ eastl::numeric_limits<f32>::max() };
                    f32 highest{ eastl::numeric_limits<f32>::lowest() };
                    const auto &source{ state.mFracture->mPieces[piece] };

                    for ( u32 hull{ source.mFirstHull }; hull < source.mFirstHull + source.mHullCount; ++hull ) {
                        const auto &range{ state.mFracture->mHulls[hull] };

                        for ( u32 point{ range.mFirstPoint }; point < range.mFirstPoint + range.mPointCount; ++point ) {
                            const auto height{ ( pose.mRotation * ( state.mFracture->mPoints[point] * state.mScale ) ).y };
                            lowest = glm::min( lowest, height );
                            highest = glm::max( highest, height );
                        }
                    }

                    return float2{ lowest, highest };
                } };

                float2 whole{ eastl::numeric_limits<f32>::max(), eastl::numeric_limits<f32>::lowest() };

                for ( u32 piece{}; piece < graph.GetPieces().size(); ++piece ) {
                    const auto heights{ getHeights( piece ) };
                    whole = { glm::min( whole.x, heights.x ), glm::max( whole.y, heights.y ) };
                }

                for ( const auto piece: pieces ) {
                    if ( getHeights( piece ).x <= whole.x + ( whole.y - whole.x ) * kBottomShare + kAnchorDistance ) {
                        graph.SetAnchored( piece, true );
                    }
                }
            }
            else if ( state.mAnchors == scene::DestructibleAnchors::eStaticContact ) {
                const auto self{ mScene.GetRegistry().get<scene::TagComponent>( entity ).GetGuid() };
                const auto &shapes{ GetFractureShapes( state ) };

                for ( const auto piece: pieces ) {
                    const auto &source{ state.mFracture->mPieces[piece] };
                    Touch touch{ .mEntity = entity, .mPiece = piece };
                    bool isHeld{};

                    for ( u32 hull{ source.mFirstHull }; hull < source.mFirstHull + source.mHullCount && !isHeld; ++hull ) {
                        for ( const auto guid: mDestruction->FindStatic( shapes.mHulls[hull], pose, kAnchorDistance ) ) {
                            const auto other{ guid == self ? entity : FindEntity( guid ) };

                            if ( other != entity && other != entt::null ) {
                                isHeld = isHeld || !mDestructibles.contains( other );
                                touch.mHolders.push_back( other );
                            }
                        }
                    }

                    if ( isHeld ) {
                        graph.SetAnchored( piece, true );
                    }
                    else if ( !touch.mHolders.empty() ) {
                        open.push_back( eastl::move( touch ) );
                    }
                }
            }
        }

        for ( bool goesOn{ true }; goesOn; ) {
            goesOn = false;

            for ( auto touch{ open.begin() }; touch != open.end(); ) {
                const auto holder{ eastl::find_if( touch->mHolders.begin(), touch->mHolders.end(), [this]( const entt::entity entity ) {
                    const auto &state{ mDestructibles.at( entity ) };
                    return state.mGraph->GetIslands()[state.mMain].mIsAnchored;
                } ) };

                if ( holder == touch->mHolders.end() ) {
                    ++touch;
                    continue;
                }

                auto &state{ mDestructibles.at( touch->mEntity ) };
                state.mGraph->SetAnchored( touch->mPiece, true );
                state.mHolders.insert( mScene.GetRegistry().get<scene::TagComponent>( *holder ).GetGuid() );
                touch = open.erase( touch );
                goesOn = true;
            }
        }

        for ( const auto entity: changed ) {
            auto &state{ mDestructibles.at( entity ) };
            state.mIsAnchored = true;

            // Parts that no bond connects fall apart now; the rest gets the body it needs.
            if ( SplitDestructible( entity, state, state.mMain ) > 0 ) {
                PublishDestructible( entity, state );
            }

            for ( u32 island{}; island < state.mBodies.size(); ++island ) {
                if ( island != state.mMain && state.mBodies[island].mIsStatic ) {
                    UpdateDestructibleBody( entity, state, island, {} );
                }
            }
        }

        AddPendingBodies();
    }

    // ---------------------------------------------------------------- Breaking

    auto PhysicsSceneBridge::AddDestruction( const DestructionBlast &blast ) -> void {
        mBlasts.push_back( blast );
    }

    auto PhysicsSceneBridge::GetDestructionEvents() const -> eastl::span<const DestructionEvent> {
        return mDestructionEvents;
    }

    auto PhysicsSceneBridge::FindFractureGraph( const entt::entity entity ) const -> const FractureGraph * {
        const auto found{ mDestructibles.find( entity ) };
        return found == mDestructibles.end() ? nullptr : found->second.mGraph.get();
    }

    auto PhysicsSceneBridge::GetLoosePieceCount() const -> usize {
        usize count{};

        for ( const auto &[entity, state]: mDestructibles ) {
            count += static_cast<usize>( eastl::count_if( state.mBodies.begin(), state.mBodies.end(), []( const DestructibleBody &body ) {
                return body.mNumber != 0 && body.mActor.IsValid();
            } ) );
        }

        return count;
    }

    // Gives every part an island fell into a body of its own. Returns how many pieces came off.
    auto PhysicsSceneBridge::SplitDestructible( const entt::entity entity, DestructibleBodies &state, const u32 island ) -> u32 {
        const auto &component{ mScene.GetRegistry().get<scene::DestructibleComponent>( entity ) };
        auto &graph{ *state.mGraph };
        PhysicsActorState before{};

        if ( state.mBodies[island].mActor.IsValid() ) {
            static_cast<void>( mWorld->ReadActor( state.mBodies[island].mActor, before ) );
        }

        const auto added{ graph.Split( island ) };
        const auto origin{ state.mBodies[island] };
        state.mBodies.resize( graph.GetIslands().size() );
        u32 loose{};

        for ( const auto number: added ) {
            const auto pieces{ graph.GetIslands()[number].mPieces };
            loose += static_cast<u32>( pieces.size() );

            // Crumbs are dust.
            if ( graph.GetIslands()[number].mVolume < component.mDebris.mSmallestBody ) {
                for ( const auto piece: pieces ) {
                    graph.RemovePiece( piece );
                }

                static_cast<void>( graph.TakeBroken() );
                continue;
            }

            auto &body{ state.mBodies[number] };
            body.mPreviousPose = origin.mPreviousPose;
            body.mSimulatedPose = origin.mSimulatedPose;
            body.mCenter = origin.mCenter;
            body.mNumber = mNextLooseNumber++;
            UpdateDestructibleBody( entity, state, number, before );
        }

        UpdateDestructibleBody( entity, state, island, before );
        return loose;
    }

    auto PhysicsSceneBridge::StressDestructible( DestructibleBodies &state, const f32 step ) -> void {
        auto &graph{ *state.mGraph };

        // What presses on it: what touched it in this step, and what went to sleep on it.
        eastl::vector<FractureLoad> loads{};

        for ( auto load{ state.mLoads.begin() }; load != state.mLoads.end(); ) {
            PhysicsActorState source{};

            if ( !load->second.mIsFresh && ( !mWorld->ReadActor( load->second.mSource, source ) || source.mActive || source.mMotion == PhysicsMotionType::eStatic ) ) {
                load = state.mLoads.erase( load );
                continue;
            }

            load->second.mIsFresh = false;
            loads.insert( loads.end(), load->second.mLoads.begin(), load->second.mLoads.end() );
            ++load;
        }

        const auto gravity{ mWorld->GetGravity() };

        for ( u32 island{}; island < state.mBodies.size(); ++island ) {
            const auto &body{ state.mBodies[island] };
            const auto &group{ graph.GetIslands()[island] };

            if ( !body.mActor.IsValid() || group.mPieces.size() < 2 ) {
                continue;
            }

            // In free fall nothing bears anything.
            const bool isPressed{ eastl::any_of( loads.begin(), loads.end(), [&]( const FractureLoad &load ) { return graph.GetPieces()[load.mPiece].mIsland == island; } ) };

            if ( !body.mIsStatic && !isPressed ) {
                continue;
            }

            // Halfway there the load may still sit on a few bonds.
            if ( state.mSolver->Solve( island, glm::inverse( body.mSimulatedPose.mRotation ) * gravity, loads, step ) ) {
                state.mSolver->BreakOverloaded( island );
            }
        }
    }

    auto PhysicsSceneBridge::BreakDestructibles( const f32 step ) -> void {
        if ( !mDestruction ) {
            return;
        }

        auto impacts{ mDestruction->TakeImpacts() };
        const auto blasts{ eastl::exchange( mBlasts, {} ) };

        if ( mDestructibles.empty() || step <= 0.0f ) {
            return;
        }

        MKT_BEGIN_PROFILER();

        /** What hit an actor in this step. */
        struct Strike {
            entt::entity mEntity{};
            eastl::vector<u32> mPieces{}; // the fastest first
            double3 mPoint{};
            float3 mNormal{};
            f32 mSpent{};

            // What hit, as it was before; it goes on if it broke through.
            PhysicsActorID mOther{};
            float3 mLinearVelocity{};
            float3 mAngularVelocity{};
            f32 mEnergy{};
            u32 mIsland{};
        };

        const auto &registry{ mScene.GetRegistry() };
        eastl::vector<Strike> strikes{};

        // Surfaces of the same two bodies follow each other, the fastest first.
        eastl::sort( impacts.begin(), impacts.end(), []( const PhysicsImpact &a, const PhysicsImpact &b ) {
            return a.mActor.mValue != b.mActor.mValue ? a.mActor.mValue < b.mActor.mValue :
                   a.mOther.mValue != b.mOther.mValue ? a.mOther.mValue < b.mOther.mValue : a.mSpeed > b.mSpeed;
        } );

        for ( auto first{ impacts.begin() }; first != impacts.end(); ) {
            const auto last{ eastl::find_if( first, impacts.end(), [first]( const PhysicsImpact &impact ) {
                return impact.mActor != first->mActor || impact.mOther != first->mOther;
            } ) };
            const auto surfaces{ eastl::span<const PhysicsImpact>{ first, static_cast<usize>( last - first ) } };
            const auto &impact{ surfaces.front() };
            first = last;

            const auto found{ mDestructibleActors.find( impact.mActor.mValue ) };

            if ( found == mDestructibleActors.end() ) {
                continue;
            }

            const auto entity{ found->second };
            const auto &component{ registry.get<scene::DestructibleComponent>( entity ) };
            auto &state{ mDestructibles.at( entity ) };
            const auto body{ eastl::find_if( state.mBodies.begin(), state.mBodies.end(), [&impact]( const DestructibleBody &candidate ) { return candidate.mActor == impact.mActor; } ) };
            const auto island{ static_cast<u32>( body - state.mBodies.begin() ) };
            const auto inverseMass{ impact.mInverseMass + impact.mOtherInverseMass };
            const auto mass{ inverseMass > 0.0f ? 1.0f / inverseMass : kUnstoppableMass };
            const auto other{ mDestructibleActors.find( impact.mOther.mValue ) };
            const bool isOwnPiece{ other != mDestructibleActors.end() && other->second == entity };

            // Rubble grinding on what it fell from doesn't break it further.
            if ( impact.mSpeed >= component.mHitSpeed && !isOwnPiece ) {
                const auto energy{ 0.5f * mass * impact.mSpeed * impact.mSpeed };
                eastl::vector<u32> pieces{};
                f32 spent{};

                // Something large touches several pieces at once, and each takes its toll.
                for ( const auto &surface: surfaces ) {
                    const auto point{ ToLocal( body->mSimulatedPose, surface.mPoint ) };
                    const auto piece{ state.mGraph->FindNearestPiece( island, point ) };

                    if ( surface.mSpeed < component.mHitSpeed || eastl::find( pieces.begin(), pieces.end(), piece ) != pieces.end() ) {
                        continue;
                    }

                    pieces.push_back( piece );
                    spent += state.mGraph->Hit( island, point, component.mHitRadius, energy - spent ).mSpent;
                }

                strikes.push_back( {
                    .mEntity = entity,
                    .mPieces = eastl::move( pieces ),
                    .mPoint = impact.mPoint,
                    .mNormal = -impact.mNormal,
                    .mSpent = spent,
                    .mOther = impact.mOtherInverseMass > 0.0f ? impact.mOther : PhysicsActorID{},
                    .mLinearVelocity = impact.mLinearVelocity,
                    .mAngularVelocity = impact.mAngularVelocity,
                    .mEnergy = energy,
                    .mIsland = island,
                } );
            }
            else if ( component.mUsesStress ) {
                // Together the surfaces take the push that stops the other one, each its share.
                const auto toLocal{ glm::inverse( body->mSimulatedPose.mRotation ) };
                auto &load{ state.mLoads[impact.mOther.mValue] };
                load = { .mSource = impact.mOther, .mIsFresh = true };

                for ( const auto &surface: surfaces ) {
                    const auto point{ ToLocal( body->mSimulatedPose, surface.mPoint ) };
                    const auto impulse{ surface.mImpulse > 0.0f ? surface.mImpulse : mass * surface.mSpeed / static_cast<f32>( surfaces.size() ) };

                    if ( const auto piece{ state.mGraph->FindNearestPiece( island, point ) }; piece != FractureGraph::kNone ) {
                        load.mLoads.push_back( {
                            .mPiece = piece,
                            .mPoint = point,
                            .mImpulse = toLocal * surface.mNormal * impulse,
                        } );
                    }
                }
            }
        }

        // What scripts let loose.
        for ( const auto &blast: blasts ) {
            for ( auto &[entity, state]: mDestructibles ) {
                if ( blast.mActor != 0 && registry.get<scene::TagComponent>( entity ).GetGuid() != blast.mActor ) {
                    continue;
                }

                for ( u32 island{}; island < state.mBodies.size(); ++island ) {
                    const auto &body{ state.mBodies[island] };

                    if ( !body.mActor.IsValid() ) {
                        continue;
                    }

                    const auto bounds{ mWorld->GetActorBounds( body.mActor ) };
                    const auto nearest{ glm::clamp( blast.mPoint, bounds.mCenter - double3{ bounds.mExtent }, bounds.mCenter + double3{ bounds.mExtent } ) };

                    if ( glm::distance( nearest, blast.mPoint ) > f64{ blast.mRadius } ) {
                        continue;
                    }

                    const auto point{ ToLocal( body.mSimulatedPose, blast.mPoint ) };
                    const auto hit{ state.mGraph->Hit( island, point, blast.mRadius, blast.mEnergy ) };
                    const auto outward{ blast.mPoint - bounds.mCenter };
                    const auto length{ glm::length( outward ) };
                    strikes.push_back( {
                        .mEntity = entity,
                        .mPieces = { state.mGraph->FindNearestPiece( island, point ) },
                        .mPoint = nearest,
                        .mNormal = length > 0.0 ? float3{ outward / length } : float3{ 0.0f, 1.0f, 0.0f },
                        .mSpent = hit.mSpent,
                        .mIsland = island,
                    } );
                }
            }
        }

        for ( auto &[entity, state]: mDestructibles ) {
            if ( state.mIsAnchored && registry.get<scene::DestructibleComponent>( entity ).mUsesStress ) {
                StressDestructible( state, step );
            }
        }

        // What broke gets new bodies.
        for ( auto &[entity, state]: mDestructibles ) {
            const auto broken{ state.mGraph->TakeBroken() };
            const auto strike{ eastl::find_if( strikes.begin(), strikes.end(), [&]( const Strike &candidate ) { return candidate.mEntity == entity; } ) };
            const auto guid{ registry.get<scene::TagComponent>( entity ).GetGuid() };

            if ( broken.empty() ) {
                // Not even a crack: say where it was hit if it was hit hard.
                if ( strike != strikes.end() && strike->mPieces.front() != FractureGraph::kNone ) {
                    const auto bonds{ state.mGraph->GetBondsOf( strike->mPieces.front() ) };
                    const auto toughness{ bonds.empty() ? 0.0f : state.mGraph->GetBonds()[bonds.front()].GetToughness() };

                    if ( strike->mSpent > toughness * kMarkShare ) {
                        mDestructionEvents.push_back( { .mActor = guid, .mPoint = strike->mPoint, .mNormal = strike->mNormal, .mEnergy = strike->mSpent } );
                    }
                }

                continue;
            }

            const auto &main{ state.mBodies[state.mMain] };
            DestructionEvent event{ .mActor = guid };
            double3 middle{};

            for ( const auto index: broken ) {
                const auto &bond{ state.mGraph->GetBonds()[index] };
                const auto island{ state.mGraph->GetPieces()[bond.mPieces.x].mIsland };
                const auto &pose{ island < state.mBodies.size() ? state.mBodies[island].mSimulatedPose : main.mSimulatedPose };
                middle += ToWorld( pose, bond.mCenter ) * f64{ bond.mArea };
                event.mArea += bond.mArea;
            }

            event.mPoint = strike != strikes.end() ? strike->mPoint : middle / f64{ event.mArea };
            event.mNormal = strike != strikes.end() ? strike->mNormal : event.mNormal;
            event.mEnergy = strike != strikes.end() ? strike->mSpent : 0.0f;

            // Bodies that lay on it have to notice.
            for ( u32 island{}, count{ static_cast<u32>( state.mBodies.size() ) }; island < count; ++island ) {
                const auto actor{ state.mBodies[island].mActor };

                if ( actor.IsValid() && state.mBodies[island].mRevision != state.mGraph->GetIslands()[island].mRevision ) {
                    const auto bounds{ mWorld->GetActorBounds( actor ) };
                    event.mLoosePieces += SplitDestructible( entity, state, island );
                    mDestruction->Wake( { .mCenter = bounds.mCenter, .mExtent = bounds.mExtent + kAnchorDistance } );
                }
            }

            state.mLoads.clear();
            mDestructionEvents.push_back( event );
            PublishDestructible( entity, state );

            // What stood on it may have lost its hold.
            for ( auto &[dependent, held]: mDestructibles ) {
                held.mIsAnchored = held.mIsAnchored && !held.mHolders.contains( guid );
            }
        }

        AddPendingBodies();

        // What broke through goes on with the energy it has left.
        for ( const auto &strike: strikes ) {
            const auto &graph{ *mDestructibles.at( strike.mEntity ).mGraph };

            if ( !strike.mOther.IsValid() || strike.mEnergy <= 0.0f ) {
                continue;
            }

            const bool isThrough{ eastl::all_of( strike.mPieces.begin(), strike.mPieces.end(), [&]( const u32 piece ) {
                return piece != FractureGraph::kNone && ( graph.GetPieces()[piece].mIsRemoved || graph.GetPieces()[piece].mIsland != strike.mIsland );
            } ) };

            if ( isThrough ) {
                const auto left{ glm::sqrt( glm::max( 1.0f - strike.mSpent / strike.mEnergy, 0.0f ) ) };
                mWorld->SetActorVelocity( strike.mOther, strike.mLinearVelocity * left, strike.mAngularVelocity * left );
            }
        }

        for ( const auto &blast: blasts ) {
            if ( blast.mPush <= 0.0f ) {
                continue;
            }

            for ( auto &[entity, state]: mDestructibles ) {
                if ( blast.mActor != 0 && registry.get<scene::TagComponent>( entity ).GetGuid() != blast.mActor ) {
                    continue;
                }

                for ( const auto &body: state.mBodies ) {
                    PhysicsActorState current{};

                    if ( body.mIsStatic || !body.mActor.IsValid() || !mWorld->ReadActor( body.mActor, current ) ) {
                        continue;
                    }

                    const float3 away{ ToWorld( body.mSimulatedPose, body.mCenter ) - blast.mPoint };
                    const auto distance{ glm::length( away ) };

                    if ( distance < blast.mRadius ) {
                        const auto direction{ distance > 0.0f ? away / distance : float3{ 0.0f, 1.0f, 0.0f } };
                        mWorld->SetActorVelocity( body.mActor, current.mLinearVelocity + direction * blast.mPush * ( 1.0f - distance / blast.mRadius ), current.mAngularVelocity );
                    }
                }
            }
        }

        UpdateDebris( step );
    }

    // Loose pieces go away after they have lain still for a while, or when there are too many.
    auto PhysicsSceneBridge::UpdateDebris( const f32 step ) -> void {
        const auto &registry{ mScene.GetRegistry() };
        const auto most{ mScene.GetPhysicsSettings().mMostDebris };

        struct Loose {
            u64 mNumber{};
            DestructibleBodies *mState{};
            u32 mIsland{};
        };

        eastl::vector<Loose> loose{};

        for ( auto &[entity, state]: mDestructibles ) {
            const auto lifetime{ registry.get<scene::DestructibleComponent>( entity ).mDebris.mLifetime };
            bool isGone{};

            for ( u32 island{}; island < state.mBodies.size(); ++island ) {
                auto &body{ state.mBodies[island] };

                if ( body.mNumber == 0 ) {
                    continue;
                }

                if ( body.mIsVanishing ) {
                    if ( body.mSize <= 0.0f ) {
                        continue;
                    }

                    body.mSize -= step / kVanishSeconds;

                    if ( body.mSize <= 0.0f ) {
                        for ( const auto pieces{ state.mGraph->GetIslands()[island].mPieces }; const auto piece: pieces ) {
                            state.mGraph->RemovePiece( piece );
                        }

                        static_cast<void>( state.mGraph->TakeBroken() );
                        isGone = true;
                    }

                    continue;
                }

                PhysicsActorState current{};

                if ( !body.mActor.IsValid() || body.mIsStatic || !mWorld->ReadActor( body.mActor, current ) ) {
                    continue;
                }

                const bool isStill{ !current.mActive || ( glm::length2( current.mLinearVelocity ) < kRestSpeedSquared && glm::length2( current.mAngularVelocity ) < kRestSpeedSquared ) };
                body.mRest = isStill ? body.mRest + step : 0.0f;

                if ( lifetime > 0.0f && body.mRest >= lifetime ) {
                    body.mIsVanishing = true;
                    ReleaseDestructibleBody( body );
                    continue;
                }

                loose.push_back( { .mNumber = body.mNumber, .mState = &state, .mIsland = island } );
            }

            if ( isGone ) {
                PublishDestructible( entity, state );
            }
        }

        if ( loose.size() <= most ) {
            return;
        }

        const auto surplus{ loose.size() - most };
        eastl::partial_sort( loose.begin(), loose.begin() + static_cast<std::ptrdiff_t>( surplus ), loose.end(), []( const Loose &a, const Loose &b ) { return a.mNumber < b.mNumber; } );

        for ( usize index{}; index < surplus; ++index ) {
            auto &body{ loose[index].mState->mBodies[loose[index].mIsland] };
            body.mIsVanishing = true;
            ReleaseDestructibleBody( body );
        }
    }

    // ---------------------------------------------------------------- Showing it

    auto PhysicsSceneBridge::ReadDestructibles() -> void {
        for ( auto &[entity, state]: mDestructibles ) {
            for ( auto &body: state.mBodies ) {
                PhysicsActorState current{};
                body.mPreviousPose = body.mSimulatedPose;

                if ( !body.mIsStatic && body.mActor.IsValid() && mWorld->ReadActor( body.mActor, current ) ) {
                    body.mSimulatedPose = current.mPose;
                }
            }
        }
    }

    // Writes what is left into the component: which bonds are broken and which pieces go together.
    auto PhysicsSceneBridge::PublishDestructible( const entt::entity entity, DestructibleBodies &state ) -> void {
        auto &shown{ mScene.GetRegistry().get<scene::DestructibleComponent>( entity ).mState };
        const auto bonds{ state.mGraph->GetBonds() };
        shown.mIsBroken = true;
        shown.mBrokenBonds.clear();
        shown.mIslands.clear();

        for ( u32 bond{}; bond < bonds.size(); ++bond ) {
            if ( bonds[bond].IsBroken() ) {
                shown.mBrokenBonds.push_back( bond );
            }
        }

        for ( u32 island{}; island < state.mBodies.size(); ++island ) {
            // The main part comes first: whoever loads it knows it by that.
            const auto number{ island == 0 ? state.mMain : island == state.mMain ? 0 : island };
            const auto &body{ state.mBodies[number] };
            shown.mIslands.push_back( {
                .mPosition = body.mSimulatedPose.mPosition,
                .mRotation = body.mSimulatedPose.mRotation,
                .mSize = glm::max( body.mSize, 0.0f ),
                .mPieces = state.mGraph->GetIslands()[number].mPieces,
            } );
        }

        state.mStateRevision = ++shown.mRevision;
    }

    auto PhysicsSceneBridge::PresentDestructibles( const f32 blend, ankerl::unordered_dense::map<entt::entity, scene::TransformPose> &poses ) -> void {
        auto &registry{ mScene.GetRegistry() };

        for ( auto &[entity, state]: mDestructibles ) {
            auto *component{ registry.valid( entity ) ? registry.try_get<scene::DestructibleComponent>( entity ) : nullptr };

            if ( !component ) {
                continue;
            }

            const auto getPose{ [blend]( const DestructibleBody &body ) {
                return body.mPreviousPose == body.mSimulatedPose ? body.mSimulatedPose : PhysicsPose{
                    glm::mix( body.mPreviousPose.mPosition, body.mSimulatedPose.mPosition, f64{ blend } ),
                    glm::slerp( body.mPreviousPose.mRotation, body.mSimulatedPose.mRotation, blend ),
                };
            } };

            if ( component->mState.mIsBroken ) {
                for ( u32 island{}; island < state.mBodies.size() && island < component->mState.mIslands.size(); ++island ) {
                    const auto &body{ state.mBodies[island == 0 ? state.mMain : island == state.mMain ? 0 : island] };
                    const auto pose{ getPose( body ) };
                    auto &shown{ component->mState.mIslands[island] };
                    shown.mPosition = pose.mPosition;
                    shown.mRotation = pose.mRotation;
                    shown.mSize = glm::max( body.mSize, 0.0f );
                }
            }

            // The actor goes with its main part.
            const auto pose{ getPose( state.mBodies[state.mMain] ) };

            if ( state.mBodies[state.mMain].mIsStatic || pose == PhysicsPose{ state.mPosition, state.mRotation } ) {
                continue;
            }

            state.mPosition = pose.mPosition;
            state.mRotation = pose.mRotation;
            auto basis{ float3x3{ glm::mat3_cast( pose.mRotation ) } };
            basis[0] *= state.mScale.x;
            basis[1] *= state.mScale.y;
            basis[2] *= state.mScale.z;
            poses.emplace( entity, scene::TransformPose{ .mPosition = pose.mPosition, .mBasis = basis } );
        }
    }
}// namespace mikoto::physics
