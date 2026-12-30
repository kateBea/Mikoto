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

#include <bit>

#include <EASTL/algorithm.h>
#include <EASTL/atomic.h>
#include <EASTL/iterator.h>
#include <EASTL/sort.h>

#include <Core/Profiler.hh>

#include <Logging/Assert.hh>
#include <Logging/Logger.hh>

#include <Physics/Jolt/JoltPhysicsWorldInternal.hh>

namespace mikoto::physics::jolt {

    using namespace mikoto::core;

    // Room for contacts grows with what a scene needs, up to a memory of 2 GB per step.
    static constexpr core::u32 kLeastContactRoom{ 4096 };
    static constexpr core::u32 kMostContactRoom{ 2097152 };

    // In a pile, a body touches several others, and is close to even more.
    static constexpr core::u32 kContactsPerBody{ 4 };
    static constexpr core::u32 kPairsPerContact{ 4 };

    // Collision rules come from kCollisionLayers; Jolt only asks through these filters.
    auto ObjectLayerPairFilterImpl::ShouldCollide( const JPH::ObjectLayer inObject1, const JPH::ObjectLayer inObject2 ) const -> bool {
        const auto &info{ kCollisionLayers[static_cast<core::usize>( GetCollisionLayer( inObject1 ) )] };

        return ( info.mCollidesWith & LayerBit( GetCollisionLayer( inObject2 ) ) ) != 0 &&
               ( mActorLayers[GetActorLayer( inObject1 )] & ( 1u << GetActorLayer( inObject2 ) ) ) != 0;
    }

    auto ObjectLayerPairFilterImpl::SetActorLayers( const eastl::span<const core::u32> collisions ) -> void {
        eastl::copy_n( collisions.begin(), eastl::min( collisions.size(), mActorLayers.size() ), mActorLayers.begin() );
    }

    auto ObjectVsBroadPhaseLayerFilterImpl::ShouldCollide( const JPH::ObjectLayer inLayer1, const JPH::BroadPhaseLayer inLayer2 ) const -> bool {
        const auto collidesWith{ kCollisionLayers[static_cast<core::usize>( GetCollisionLayer( inLayer1 ) )].mCollidesWith };

        // A layer may meet a tree when it collides with any layer stored in it.
        for ( core::usize layer{}; layer < kCollisionLayerCount; ++layer ) {
            const bool inGroup{ ToBroadPhaseLayer( kCollisionLayers[layer].mGroup ) == inLayer2 };

            if ( inGroup && ( collidesWith & LayerBit( static_cast<CollisionLayer>( layer ) ) ) != 0 ) {
                return true;
            }
        }

        return false;
    }

    auto BPLayerInterfaceImpl::GetNumBroadPhaseLayers() const -> core::u32 {
        return static_cast<core::u32>( kBroadPhaseGroupCount );
    }

    auto BPLayerInterfaceImpl::GetBroadPhaseLayer( const JPH::ObjectLayer inLayer ) const -> JPH::BroadPhaseLayer {
        return ToBroadPhaseLayer( kCollisionLayers[static_cast<core::usize>( GetCollisionLayer( inLayer ) )].mGroup );
    }

#if defined( JPH_EXTERNAL_PROFILE ) || defined( JPH_PROFILE_ENABLED )
    auto BPLayerInterfaceImpl::GetBroadPhaseLayerName( const JPH::BroadPhaseLayer inLayer ) const -> const char * {
        const auto group{ static_cast<core::usize>( static_cast<JPH::BroadPhaseLayer::Type>( inLayer ) ) };
        JPH_ASSERT( group < kBroadPhaseGroupCount );

        return kBroadPhaseGroupNames[group];
    }
#endif

    auto ContactEventListener::OnContactValidate( const JPH::Body &a, const JPH::Body &b, JPH::RVec3Arg, const JPH::CollideShapeResult & ) -> JPH::ValidateResult {
        const bool isDisabled{ !mDisabledPairs.empty() &&
                               mDisabledPairs.contains( { eastl::min( a.GetUserData(), b.GetUserData() ), eastl::max( a.GetUserData(), b.GetUserData() ) } ) };

        return isDisabled ? JPH::ValidateResult::RejectAllContactsForThisBodyPair : JPH::ValidateResult::AcceptAllContactsForThisBodyPair;
    }

    auto ContactEventListener::SetListeners( ContactListeners listeners ) -> void {
        mBuffer.SetListeners( eastl::move( listeners ) );
    }

    auto ContactEventListener::SetDisabledPairs( BodyPairs pairs ) -> bool {
        if ( pairs == mDisabledPairs ) {
            return false;
        }

        mDisabledPairs = eastl::move( pairs );

        return true;
    }

    // The manifold's first point and its normal ( Jolt's points from body 1 toward body 2 ),
    // and how fast b moves relative to a there.
    static auto DescribeContact( const JPH::Body &a, const JPH::Body &b, const JPH::ContactManifold &contact, bool trigger ) -> ContactEvent {
        ContactEvent event{ ContactEvent::Type::eEnter, a.GetUserData(), b.GetUserData(), trigger };

        if ( contact.mRelativeContactPointsOn1.empty() ) {
            return event;
        }

        const auto point{ contact.GetWorldSpaceContactPointOn1( 0 ) };
        event.mPoint = ToDouble3( point );
        event.mNormal = ToFloat3( contact.mWorldSpaceNormal );
        event.mRelativeVelocity = ToFloat3( b.GetPointVelocity( point ) - a.GetPointVelocity( point ) );
        return event;
    }

    // A thread keeps its lane, so two of them rarely meet at one.
    auto ContactEventListener::GetLane() -> Lane & {
        static eastl::atomic<core::usize> sNextLane{};
        thread_local const core::usize lane{ sNextLane.fetch_add( 1, eastl::memory_order_relaxed ) % kLaneCount };

        return mLanes[lane];
    }

    auto ContactEventListener::Report( const JPH::Body &a, const JPH::Body &b, const JPH::ContactManifold &contact, const bool isTrigger ) -> void {
        if ( mDestruction && !isTrigger ) {
            mDestruction->Report( a, b, contact );
        }

        // Pieces of the same actor are no news to it.
        if ( a.GetUserData() == b.GetUserData() || !mBuffer.HasListener( a.GetUserData(), b.GetUserData() ) ) {
            return;
        }

        const Touch touch{
            .mPair = { a.GetID(), contact.mSubShapeID1, b.GetID(), contact.mSubShapeID2 },
            .mEvent = DescribeContact( a, b, contact, isTrigger ),
        };
        auto &lane{ GetLane() };
        const std::lock_guard lock{ lane.mMutex };
        lane.mTouches.push_back( touch );
    }

    auto ContactEventListener::AddCarrier( const JPH::BodyID body ) -> void {
        if ( eastl::find( mCarriers.begin(), mCarriers.end(), body ) == mCarriers.end() ) {
            mCarriers.push_back( body );
        }
    }

    // Whether one of them carries a character and lies on the other. The normal points from a to b.
    auto ContactEventListener::PressesDown( const JPH::Body &a, const JPH::Body &b, const JPH::ContactManifold &contact ) const -> bool {
        const auto &upper{ contact.mWorldSpaceNormal.GetY() < 0.0f ? a : b };

        return eastl::find( mCarriers.begin(), mCarriers.end(), upper.GetID() ) != mCarriers.end();
    }

    // Jolt adds a character's weight to the speed of what carries it, before the step. On something light that is
    // several meters per second, which restitution would throw back.
    auto ContactEventListener::OnContactAdded( const JPH::Body &a, const JPH::Body &b, const JPH::ContactManifold &contact, JPH::ContactSettings &settings ) -> void {
        if ( PressesDown( a, b, contact ) ) {
            settings.mCombinedRestitution = 0.0f;
        }

        Report( a, b, contact, settings.mIsSensor );
    }

    // Stay reports the newest contact of the pair.
    auto ContactEventListener::OnContactPersisted( const JPH::Body &a, const JPH::Body &b, const JPH::ContactManifold &contact, JPH::ContactSettings &settings ) -> void {
        OnContactAdded( a, b, contact, settings );
    }

    auto ContactEventListener::OnContactRemoved( const JPH::SubShapeIDPair &pair ) -> void {
        if ( mContacts.empty() ) {
            return;
        }

        auto &lane{ GetLane() };
        const std::lock_guard lock{ lane.mMutex };
        lane.mRemoved.push_back( pair );
    }

    auto ContactEventListener::UpdateCharacterContacts( const eastl::vector<ContactEvent> &previous, const eastl::vector<ContactEvent> &current ) -> void {
        const auto contains{ []( const auto &contacts, const ContactEvent &event ) {
            return eastl::any_of( contacts.begin(), contacts.end(), [&]( const ContactEvent &candidate ) {
                return candidate.mEntityB == event.mEntityB && candidate.mIsTrigger == event.mIsTrigger;
            } );
        } };

        for ( const auto &event: current ) {
            if ( !contains( previous, event ) ) {
                mBuffer.AddContact( event.mEntityA, event.mEntityB, event.mIsTrigger, event );
            }
            else {
                mBuffer.UpdateContact( event.mEntityA, event.mEntityB, event.mIsTrigger, event );
            }
        }

        for ( const auto &event: previous ) {
            if ( !contains( current, event ) ) {
                mBuffer.RemoveContact( event.mEntityA, event.mEntityB, event.mIsTrigger );
            }
        }
    }

    auto ContactEventListener::FinishStep() -> void {
        eastl::vector<const Touch *> added{};
        eastl::vector<JPH::SubShapeIDPair> removed{};

        for ( const auto &lane: mLanes ) {
            for ( const auto &touch: lane.mTouches ) {
                if ( mContacts.contains( touch.mPair ) ) {
                    mBuffer.UpdateContact( touch.mEvent.mEntityA, touch.mEvent.mEntityB, touch.mEvent.mIsTrigger, touch.mEvent );
                }
                else {
                    added.push_back( &touch );
                }
            }

            eastl::copy_if( lane.mRemoved.begin(), lane.mRemoved.end(), eastl::back_inserter( removed ), [this]( const JPH::SubShapeIDPair &pair ) { return mContacts.contains( pair ); } );
        }

        // Which thread heard of a contact changes from run to run; the order of the events doesn't.
        eastl::sort( added.begin(), added.end(), []( const Touch *left, const Touch *right ) { return left->mPair < right->mPair; } );
        eastl::sort( removed.begin(), removed.end() );

        for ( const auto *touch: added ) {
            if ( mContacts.try_emplace( touch->mPair, touch->mEvent ).second ) {
                mBuffer.AddContact( touch->mEvent.mEntityA, touch->mEvent.mEntityB, touch->mEvent.mIsTrigger, touch->mEvent );
            }
        }

        // After the new ones: a pair that touches elsewhere now hasn't come apart.
        for ( const auto &pair: removed ) {
            const auto event{ mContacts.at( pair ) };
            mBuffer.RemoveContact( event.mEntityA, event.mEntityB, event.mIsTrigger );
            mContacts.erase( pair );
        }

        for ( auto &lane: mLanes ) {
            lane.mTouches.clear();
            lane.mRemoved.clear();
        }

        mCarriers.clear();
        mBuffer.FinishStep();
    }

    auto ContactEventListener::RestartNotifications() -> void {
        mBuffer.RestartNotifications();
    }

    auto ContactEventListener::GetEvents() -> eastl::vector<ContactEvent> {
        return mBuffer.GetEvents();
    }

    auto ContactEventListener::GetDroppedEventCount() const -> core::usize {
        return mBuffer.GetDroppedEventCount();
    }

    auto ContactEventListener::Clear() -> void {
        for ( auto &lane: mLanes ) {
            lane.mTouches.clear();
            lane.mRemoved.clear();
        }

        mCarriers.clear();
        mBuffer.Clear();
        mContacts.clear();
    }

    // The memory of a step: about half a kilobyte per contact, the islands and the bodies.
    MKT_NODISCARD static auto MakeTempAllocator( const core::u32 contactRoom ) -> eastl::unique_ptr<JPH::TempAllocatorImplWithMallocFallback> {
        constexpr core::u32 kBytesPerContact{ 1024 };
        return eastl::make_unique<JPH::TempAllocatorImplWithMallocFallback>( contactRoom * kBytesPerContact );
    }

    JoltPhysicsWorld::JoltPhysicsWorld( JoltPhysicsEngine &engine, const PhysicsWorldDescription &description, const PhysicsCapabilityFlags capabilities )
        : mEngine{ engine },
          mCapabilities{ capabilities },
          mGravity{ description.GetGravity() },
          mSimulation{ eastl::make_unique<SimulationInfo>() } {
        MKT_BEGIN_PROFILER();

        mSimulation->mTempAllocator = MakeTempAllocator( kLeastContactRoom );

        // Zero body mutexes lets Jolt pick a count. The filters are members because Jolt
        // borrows them for the world's lifetime.
        constexpr core::u32 kAutomaticBodyMutexes{ 0 };
        mSimulation->mPhysicsSystem.Init( description.GetBodyLimit(), kAutomaticBodyMutexes, kLeastContactRoom * kPairsPerContact, kLeastContactRoom,
            mSimulation->mBroadPhaseLayerInterface, mSimulation->mObjectVsBroadPhaseLayerFilter, mSimulation->mObjectLayerPairFilter );

        mSimulation->mPhysicsSystem.SetGravity( ToJolt( mGravity ) );

        auto settings{ mSimulation->mPhysicsSystem.GetPhysicsSettings() };
        settings.mStepListenersBatchSize = kStepListenersPerJob;
        mSimulation->mPhysicsSystem.SetPhysicsSettings( settings );

        // Called from jobs: the listener only collects.
        mSimulation->mPhysicsSystem.SetContactListener( &mSimulation->mContactListener );

        // The empty system's trees are optimized once; streamed batches keep them balanced
        // ( no full rebuild while streaming ).
        mSimulation->mPhysicsSystem.OptimizeBroadPhase();

        using Bits = PhysicsCapabilityFlagsBits;

        if ( HasCapabilities( mCapabilities, Bits::Joints ) ) {
            mJoints = eastl::make_unique<JoltJointSimulation>( *this );
        }

        if ( HasCapabilities( mCapabilities, Bits::CharacterControllers ) ) {
            mCharacters = eastl::make_unique<JoltCharacterSimulation>( *this );
        }

        if ( HasCapabilities( mCapabilities, Bits::Vehicles ) ) {
            mVehicles = eastl::make_unique<JoltVehicleSimulation>( *this );
        }

        if ( HasCapabilities( mCapabilities, Bits::Ragdolls ) ) {
            mRagdolls = eastl::make_unique<JoltRagdollSimulation>( *this );
        }

        if ( HasCapabilities( mCapabilities, Bits::SoftBodies ) ) {
            mSoftBodies = eastl::make_unique<JoltSoftBodySimulation>( *this );
        }

        if ( HasCapabilities( mCapabilities, Bits::Buoyancy ) ) {
            mBuoyancy = eastl::make_unique<JoltBuoyancy>( *this );
        }

        if ( HasCapabilities( mCapabilities, Bits::Destruction ) ) {
            mDestruction = eastl::make_unique<JoltDestruction>( *this );
            mSimulation->mContactListener.SetDestruction( mDestruction.get() );
        }

        if ( HasCapabilities( mCapabilities, Bits::DebugDraw ) && mEngine.GetDebugRenderer() ) {
            mDebugDraw = eastl::make_unique<JoltDebugDraw>( *this );
        }
    }

    JoltPhysicsWorld::~JoltPhysicsWorld() {
        MKT_BEGIN_PROFILER();

        // Never destroy bodies under a running solver.
        FinishStep();

        // Constraints and characters borrow bodies: release them before the system goes.
        mDebugDraw.reset();
        mSimulation->mContactListener.SetDestruction( nullptr );
        mDestruction.reset();
        mBuoyancy.reset();
        mVehicles.reset();
        mRagdolls.reset();
        mJoints.reset();
        mCharacters.reset();
        mSoftBodies.reset();

        JPH::BodyIDVector bodies{};
        mSimulation->mPhysicsSystem.GetBodies( bodies );

        for ( const auto &id: bodies ) {
            auto &bodyInterface{ GetBodyInterface() };

            if ( bodyInterface.IsAdded( id ) ) {
                bodyInterface.RemoveBody( id );
            }

            bodyInterface.DestroyBody( id );
        }
    }

    auto JoltPhysicsWorld::GetCapabilities() const -> PhysicsCapabilityFlags {
        return mCapabilities;
    }

    auto JoltPhysicsWorld::StartStep( const core::f32 step ) -> void {
        MKT_BEGIN_PROFILER();

        FinishStep();
        mStepDelta = glm::max( step, 0.0f );
        mStepErrors = JPH::EPhysicsUpdateError::None;

        if ( mStepDelta == 0.0f ) {
            return;
        }

        if ( mSoftBodies ) {
            mSoftBodies->PrepareStep( mStepDelta );
        }

        GrowContactRoom();

        auto *jobs{ mEngine.GetJobSystem() };

        // PhysicsSystem::Update on Jolt's job system; the waiting thread helps
        // execute jobs, so FinishStep costs no idle worker.
        mStepBarrier = jobs->CreateBarrier();
        mStepBarrier->AddJob( jobs->CreateJob( "Mikoto.PhysicsStep", JPH::Color::sGreen, [this, jobs] {
            mStepErrors = mSimulation->mPhysicsSystem.Update( mStepDelta, kCollisionSteps, mSimulation->mTempAllocator.get(), jobs );
        } ) );
    }

    auto JoltPhysicsWorld::FinishStep() -> void {
        if ( !mStepBarrier ) {
            return;
        }

        MKT_BEGIN_PROFILER();

        auto *jobs{ mEngine.GetJobSystem() };
        jobs->WaitForJobs( mStepBarrier );
        jobs->DestroyBarrier( mStepBarrier );
        mStepBarrier = nullptr;
        mLastStep = mStepDelta;
        mStepDelta = 0.0f;

        ReportUpdateErrors( mStepErrors );

        if ( mCharacters ) {
            mCharacters->FinishStep();
        }

        mSimulation->mContactListener.FinishStep();
    }

    auto JoltPhysicsWorld::GetLastStep() const -> core::f32 {
        return mLastStep;
    }

    auto JoltPhysicsWorld::IsStepping() const -> bool {
        return mStepBarrier != nullptr;
    }

    auto JoltPhysicsWorld::GrowContactRoom() -> void {
        auto &system{ mSimulation->mPhysicsSystem };
        const auto active{ system.GetNumActiveBodies( JPH::EBodyType::RigidBody ) };

        // The last step may fill half of the room. Bodies that come or wake up all at once have no contacts yet.
        const auto wanted{ eastl::max( eastl::max( active * kContactsPerBody, system.GetNumContactManifolds() * 2 ),
            system.GetNumBodyPairs() * 2 / kPairsPerContact ) };

        if ( wanted <= system.GetMaxContactConstraints() || system.GetMaxContactConstraints() == kMostContactRoom ) {
            return;
        }

        const auto room{ eastl::min( std::bit_ceil( wanted ), kMostContactRoom ) };
        system.GrowContactLimits( room * kPairsPerContact, room );

        // The old memory goes first, so that both are never there at once.
        mSimulation->mTempAllocator.reset();
        mSimulation->mTempAllocator = MakeTempAllocator( room );
    }

    auto JoltPhysicsWorld::ReportUpdateErrors( const JPH::EPhysicsUpdateError errors ) -> void {
        const auto &system{ mSimulation->mPhysicsSystem };

        // Until then, the next step has more room.
        if ( errors == JPH::EPhysicsUpdateError::None || mReportedContacts || system.GetMaxContactConstraints() < kMostContactRoom ) {
            return;
        }

        MKT_CORE_LOGGER_ERROR( "Physics: more than {} contacts at once, the rest are ignored.", kMostContactRoom );
        mReportedContacts = true;
    }

    auto JoltPhysicsWorld::SetIgnoredContactPairs( BodyPairs pairs ) -> bool {
        if ( !mSimulation->mContactListener.SetDisabledPairs( eastl::move( pairs ) ) ) {
            return false;
        }

        // Cached contacts would skip validation; recompute them under the new pairs.
        JPH::BodyIDVector bodies{};
        mSimulation->mPhysicsSystem.GetBodies( bodies );

        for ( const auto &id: bodies ) {
            GetBodyInterface().InvalidateContactCache( id );
        }

        return true;
    }

    auto JoltPhysicsWorld::GetContactEvents() -> eastl::vector<ContactEvent> {
        return mSimulation->mContactListener.GetEvents();
    }

    auto JoltPhysicsWorld::GetDroppedContactEventCount() const -> core::usize {
        return mSimulation->mContactListener.GetDroppedEventCount();
    }

    auto JoltPhysicsWorld::SetContactListeners( ContactListeners listeners ) -> void {
        mSimulation->mContactListener.SetListeners( eastl::move( listeners ) );
    }

    auto JoltPhysicsWorld::RestartContactNotifications() -> void {
        mSimulation->mContactListener.RestartNotifications();
    }

    auto JoltPhysicsWorld::ResetContacts() -> void {
        mSimulation->mContactListener.Clear();
        mReportedContacts = false;
        mReportedFull = false;
    }

    auto JoltPhysicsWorld::SetGravity( const core::float3 &gravity ) -> void {
        if ( mGravity == gravity ) {
            return;
        }

        mGravity = gravity;
        mSimulation->mPhysicsSystem.SetGravity( ToJolt( mGravity ) );

        // Sleeping bodies would ignore the new gravity until something touched them.
        JPH::BodyIDVector bodies{};
        mSimulation->mPhysicsSystem.GetBodies( bodies );

        for ( const auto &id: bodies ) {
            if ( const auto *body{ GetBody( ToActorID( id ) ) }; body && body->IsDynamic() ) {
                GetBodyInterface().ActivateBody( id );
            }
        }
    }

    auto JoltPhysicsWorld::GetGravity() const -> core::float3 {
        return mGravity;
    }

    auto JoltPhysicsWorld::GetEngine() const -> JoltPhysicsEngine & {
        return mEngine;
    }

    auto JoltPhysicsWorld::GetSystem() -> JPH::PhysicsSystem & {
        return mSimulation->mPhysicsSystem;
    }

    auto JoltPhysicsWorld::GetSystem() const -> const JPH::PhysicsSystem & {
        return mSimulation->mPhysicsSystem;
    }

    auto JoltPhysicsWorld::GetBodyInterface() -> JPH::BodyInterface & {
        return mSimulation->mPhysicsSystem.GetBodyInterface();
    }

    auto JoltPhysicsWorld::GetTempAllocator() -> JPH::TempAllocator & {
        return *mSimulation->mTempAllocator;
    }

    auto JoltPhysicsWorld::GetContactListener() -> ContactEventListener & {
        return mSimulation->mContactListener;
    }

    auto JoltPhysicsWorld::GetBody( const PhysicsActorID actor ) const -> JPH::Body * {
        if ( !actor.IsValid() ) {
            return nullptr;
        }

        return mSimulation->mPhysicsSystem.GetBodyLockInterfaceNoLock().TryGetBody( ToBodyID( actor ) );
    }

    auto JoltPhysicsWorld::ToActorID( const JPH::BodyID &id ) -> PhysicsActorID {
        return id.IsInvalid() ? PhysicsActorID{} : PhysicsActorID{ id.GetIndexAndSequenceNumber() };
    }

    auto JoltPhysicsWorld::ToBodyID( const PhysicsActorID actor ) -> JPH::BodyID {
        return actor.IsValid() ? JPH::BodyID{ static_cast<JPH::uint32>( actor.mValue ) } : JPH::BodyID{};
    }

    auto JoltPhysicsWorld::FindFeature( const PhysicsCapabilityFlags capability ) -> PhysicsFeature * {
        using Bits = PhysicsCapabilityFlagsBits;

        if ( capability == Bits::Joints ) {
            return mJoints.get();
        }

        if ( capability == Bits::CharacterControllers ) {
            return mCharacters.get();
        }

        if ( capability == Bits::Vehicles ) {
            return mVehicles.get();
        }

        if ( capability == Bits::Ragdolls ) {
            return mRagdolls.get();
        }

        if ( capability == Bits::SoftBodies ) {
            return mSoftBodies.get();
        }

        if ( capability == Bits::Buoyancy ) {
            return mBuoyancy.get();
        }

        if ( capability == Bits::Destruction ) {
            return mDestruction.get();
        }

        if ( capability == Bits::DebugDraw ) {
            return mDebugDraw.get();
        }

        return nullptr;
    }
}// namespace mikoto::physics::jolt
