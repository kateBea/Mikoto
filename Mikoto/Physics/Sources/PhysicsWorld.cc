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

    // Collision rules come from kCollisionLayers; Jolt only asks through these filters.
    auto ObjectLayerPairFilterImpl::ShouldCollide( const JPH::ObjectLayer inObject1, const JPH::ObjectLayer inObject2 ) const -> bool {
        JPH_ASSERT( inObject1 < kCollisionLayerCount && inObject2 < kCollisionLayerCount );

        return ( kCollisionLayers[inObject1].mCollidesWith & LayerBit( static_cast<CollisionLayer>( inObject2 ) ) ) != 0;
    }

    auto ObjectVsBroadPhaseLayerFilterImpl::ShouldCollide( const JPH::ObjectLayer inLayer1, const JPH::BroadPhaseLayer inLayer2 ) const -> bool {
        JPH_ASSERT( inLayer1 < kCollisionLayerCount );

        // A layer may meet a tree when it collides with any layer stored in it.
        for ( core::usize layer{}; layer < kCollisionLayerCount; ++layer ) {
            const bool inGroup{ ToBroadPhaseLayer( kCollisionLayers[layer].mGroup ) == inLayer2 };

            if ( inGroup && ( kCollisionLayers[inLayer1].mCollidesWith & LayerBit( static_cast<CollisionLayer>( layer ) ) ) != 0 ) {
                return true;
            }
        }

        return false;
    }

    auto BPLayerInterfaceImpl::GetNumBroadPhaseLayers() const -> core::u32 {
        return static_cast<core::u32>( kBroadPhaseGroupCount );
    }

    auto BPLayerInterfaceImpl::GetBroadPhaseLayer( const JPH::ObjectLayer inLayer ) const -> JPH::BroadPhaseLayer {
        JPH_ASSERT( inLayer < kCollisionLayerCount );

        return ToBroadPhaseLayer( kCollisionLayers[inLayer].mGroup );
    }

    auto DebugBodyActivationListener::OnBodyActivated( const JPH::BodyID &inBodyID, JPH::uint64 inBodyUserData ) -> void {
        MKT_CORE_LOGGER_DEBUG( "A body got activated" );
    }

    auto DebugBodyActivationListener::OnBodyDeactivated( const JPH::BodyID &inBodyID, JPH::uint64 inBodyUserData ) -> void {
        MKT_CORE_LOGGER_DEBUG( "A body got deactivated" );
    }


#if defined( JPH_EXTERNAL_PROFILE ) || defined( JPH_PROFILE_ENABLED )
    auto BPLayerInterfaceImpl::GetBroadPhaseLayerName( const JPH::BroadPhaseLayer inLayer ) const -> const char * {
        const auto group{ static_cast<core::usize>( static_cast<JPH::BroadPhaseLayer::Type>( inLayer ) ) };
        JPH_ASSERT( group < kBroadPhaseGroupCount );

        return kBroadPhaseGroupNames[group];
    }
#endif

    auto ContactEventListener::OnContactValidate( const JPH::Body &a, const JPH::Body &b, JPH::RVec3Arg, const JPH::CollideShapeResult & ) -> JPH::ValidateResult {
        const std::lock_guard lock{ mMutex };

        return mDisabledPairs.contains( { std::min( a.GetUserData(), b.GetUserData() ), std::max( a.GetUserData(), b.GetUserData() ) } )
                   ? JPH::ValidateResult::RejectAllContactsForThisBodyPair
                   : JPH::ValidateResult::AcceptAllContactsForThisBodyPair;
    }

    auto ContactEventListener::SetDisabledPairs( std::set<std::pair<core::u64, core::u64>> pairs ) -> bool {
        const std::lock_guard lock{ mMutex };

        if ( pairs == mDisabledPairs ) {
            return false;
        }

        mDisabledPairs = std::move( pairs );

        return true;
    }


    auto ContactEventListener::OnContactAdded( const JPH::Body &a, const JPH::Body &b, const JPH::ContactManifold &contact, JPH::ContactSettings &settings ) -> void {
        MKT_BEGIN_PROFILER();
        std::lock_guard lock{ mMutex };
        ContactEvent event{ ContactEvent::Type::eEnter, a.GetUserData(), b.GetUserData(), settings.mIsSensor };
        const auto [entry, inserted]{ mContacts.try_emplace(
            JPH::SubShapeIDPair{ a.GetID(), contact.mSubShapeID1, b.GetID(), contact.mSubShapeID2 }, event ) };
        if ( inserted ) {
            mBuffer.AddContact( event.mEntityA, event.mEntityB, event.mIsTrigger );
        }
    }

    auto ContactEventListener::OnContactRemoved( const JPH::SubShapeIDPair &pair ) -> void {
        MKT_BEGIN_PROFILER();
        std::lock_guard lock{ mMutex };

        if ( auto it = mContacts.find( pair ); it != mContacts.end() ) {
            auto event = it->second;
            mBuffer.RemoveContact( event.mEntityA, event.mEntityB, event.mIsTrigger );
            mContacts.erase( it );
        }
    }

    auto ContactEventListener::UpdateCharacterContacts( const eastl::vector<ContactEvent> &previous, const eastl::vector<ContactEvent> &current ) -> void {
        std::lock_guard lock{ mMutex };
        const auto contains{ []( const auto &contacts, const ContactEvent &event ) {
            return eastl::any_of( contacts.begin(), contacts.end(), [&]( const ContactEvent &candidate ) {
                return candidate.mEntityB == event.mEntityB && candidate.mIsTrigger == event.mIsTrigger;
            } );
        } };
        for ( const auto &event: current ) {
            if ( !contains( previous, event ) ) {
                mBuffer.AddContact( event.mEntityA, event.mEntityB, event.mIsTrigger );
            }
        }
        for ( const auto &event: previous ) {
            if ( !contains( current, event ) ) {
                mBuffer.RemoveContact( event.mEntityA, event.mEntityB, event.mIsTrigger );
            }
        }
    }

    auto ContactEventListener::FinishStep() -> void {
        std::lock_guard lock{ mMutex };
        mBuffer.FinishStep();
    }

    auto ContactEventListener::RestartNotifications() -> void {
        std::lock_guard lock{ mMutex };
        mBuffer.RestartNotifications();
    }

    auto ContactEventListener::GetEvents() -> eastl::vector<ContactEvent> {
        std::lock_guard lock{ mMutex };
        return mBuffer.GetEvents();
    }

    auto ContactEventListener::GetDroppedEventCount() const -> usize {
        std::lock_guard lock{ mMutex };
        return mBuffer.GetDroppedEventCount();
    }

    auto ContactEventListener::Clear() -> void {
        std::lock_guard lock{ mMutex };
        mBuffer.Clear();
        mContacts.clear();
    }

    PhysicsWorld::PhysicsWorld( const PhysicsWorldCreateInfo &spec )
        : mScene{ spec.mScene },
          mSimulationInfo{ eastl::make_unique<SimulationInfo>() },
          mGravity{ spec.mGravity } {
    }

    PhysicsWorld::~PhysicsWorld() {
        // Constraints retain raw chassis pointers; detach them while the world
        // and body interface still exist, even if explicit shutdown was omitted.
        Shutdown();
    }

    auto PhysicsWorld::Initialize() -> void {
        MKT_BEGIN_PROFILER();

        if ( mIsInitialized ) {
            return;
        }

        MKT_CORE_LOGGER_INFO( "Initializing PhysicsWorld..." );

        // Reserve scratch space once per world; solver steps reuse it.
        mSimulationInfo->mTempAllocator = eastl::make_unique<JPH::TempAllocatorImpl>( 10 * 1024 * 1024 );

        constexpr core::u32 kMaxBodies{ 1024 };
        constexpr core::u32 kNumBodyMutexes{ 0 };// Autodetect
        // A pile has several contacts per body, and even more nearby candidate pairs.
        // Exhausting either cache makes Jolt discard collisions during the step.
        constexpr core::u32 kMaxBodyPairs{ 16 * kMaxBodies };
        constexpr core::u32 kMaxContactConstraints{ 8 * kMaxBodies };

        // Broadphase filters are members because Jolt borrows them for the world's lifetime.
        mSimulationInfo->mPhysicsSystem.Init(
            kMaxBodies,
            kNumBodyMutexes,
            kMaxBodyPairs,
            kMaxContactConstraints,

            // These need to be alive for as long as the physics world needs them
            mSimulationInfo->mBroadPhaseLayerInterface,
            mSimulationInfo->mObjectVsBroadPhaseLayerFilter,
            mSimulationInfo->mObjectLayerPairFilter );

        mSimulationInfo->mBodyInterface = MKT_ADDRESSOF( mSimulationInfo->mPhysicsSystem.GetBodyInterface() );

        mSimulationInfo->mPhysicsSystem.SetGravity( JPH::Vec3( mGravity.x, mGravity.y, mGravity.z ) );

#if !defined( NDEBUG )
        // A body activation listener gets notified when bodies activate and go to sleep
        // Note that this is called from a job so whatever you do here needs to be thread safe.
        // Registering one is entirely optional.
        mSimulationInfo->mPhysicsSystem.SetBodyActivationListener( MKT_ADDRESSOF( mSimulationInfo->mBodyActivationListener ) );
#endif

        // A contact listener gets notified when bodies (are about to) collide, and when they separate again.
        // Note that this is called from a job so whatever you do here needs to be thread safe.
        // Registering one is entirely optional.
        mSimulationInfo->mPhysicsSystem.SetContactListener( MKT_ADDRESSOF( mSimulationInfo->mContactListener ) );
        mSimulationInfo->mPhysicsSystem.OptimizeBroadPhase();

        mClothWindListener = eastl::make_unique<ClothWindListener>( *this );
        mSimulationInfo->mPhysicsSystem.AddStepListener( mClothWindListener.get() );

        ConnectObservers();

        mIsInitialized = true;
    }

    auto PhysicsWorld::Shutdown() -> void {
        MKT_BEGIN_PROFILER();

        if ( !mIsInitialized ) {
            return;
        }

        MKT_CORE_LOGGER_INFO( "Shutting down PhysicsWorld..." );

        DisconnectObservers();
        ClearBodies();
        mSimulationInfo->mPhysicsSystem.RemoveStepListener( mClothWindListener.get() );
        mClothWindListener.reset();
        mSimulationInfo->mBodyInterface = nullptr;

        mSimulationInfo->mTempAllocator.reset();

        mIsInitialized = false;
    }

    auto PhysicsWorld::Step( core::f32 step ) -> void {
        BeginStep( step );
        Simulate();
        EndStep();
    }

    auto PhysicsWorld::BeginStep( core::f32 step ) -> void {
        MKT_BEGIN_PROFILER();
        MKT_ASSERT( mSimulationInfo->mBodyInterface, "BodyInterface is NULL forgot to call PhysicsWorld::Init()" );
        MKT_ASSERT( mSimulationInfo->mTempAllocator, "TempAllocator is NULL forgot to call PhysicsWorld::Init()" );

        mStepDelta = glm::max( step, 0.0f );
        mStepErrors = JPH::EPhysicsUpdateError::None;

        if ( mStepDelta == 0.0f ) {
            return;
        }

        const bool hasCloth{ eastl::any_of( mSoftBodies.begin(), mSoftBodies.end(), []( const auto &entry ) {
            return entry.second.mCloth && entry.second.mBody;
        } ) };

        UpdateCharacters( step );
        ApplyBuoyancy( step );
        UpdateSoftBodyGrab( step );

        if ( hasCloth ) {
            mClothWindField = mScene->GetWindField();// Copied: cloth substeps advance their own clock.

            for ( const auto &[entity, state]: mSoftBodies ) {
                const auto *cloth{ mScene->GetRegistry().try_get<scene::ClothComponent>( entity ) };

                if ( cloth && state.mBody && ( !mClothWindField.IsCalm() || glm::length2( cloth->GetWindVelocity() ) > 0 ) ) {
                    mSimulationInfo->mBodyInterface->ActivateBody( state.mBody->GetID() );
                }
            }
        }

        mClothWindListener->SetEnabled( hasCloth );
        mStepHasCloth = hasCloth;
    }

    auto PhysicsWorld::Simulate() -> void {
        MKT_BEGIN_PROFILER();

        if ( mStepDelta == 0.0f ) {
            return;
        }

        const auto &engine{ PhysicSystem::Get()->GetJoltEngine() };
        mStepErrors = mSimulationInfo->mPhysicsSystem.Update( mStepDelta, mStepHasCloth ? kClothCollisionSteps : kRigidCollisionSteps,
            mSimulationInfo->mTempAllocator.get(), engine.GetJobSystem() );
    }

    auto PhysicsWorld::EndStep() -> void {
        MKT_BEGIN_PROFILER();

        if ( mStepDelta == 0.0f ) {
            return;
        }

        mStepDelta = 0.0f;
        ReportUpdateErrors( mStepErrors );

        PostUpdate();
        UpdateVehicleWheels();
        PostUpdateCharacters();
        PostUpdateSoftBodies();

        mSimulationInfo->mContactListener.FinishStep();
    }

    auto PhysicsWorld::ReportUpdateErrors( JPH::EPhysicsUpdateError errors ) -> void {
        using Error = JPH::EPhysicsUpdateError;

        // Report each exhausted buffer once per world reset, not on every failing frame.
        const auto report = [&]( Error flag, const char *message ) {
            if ( ( errors & flag ) != Error::None && ( mReportedUpdateErrors & flag ) == Error::None ) {
                MKT_CORE_LOGGER_ERROR( "Physics collisions dropped: {}", message );
            }
        };

        report( Error::BodyPairCacheFull, "body-pair cache exhausted; increase kMaxBodyPairs." );
        report( Error::ManifoldCacheFull, "manifold cache exhausted; increase kMaxContactConstraints." );
        report( Error::ContactConstraintsFull, "contact constraint buffer exhausted; increase kMaxContactConstraints." );
        
        mReportedUpdateErrors |= errors;
    }

    auto PhysicsWorld::Synchronize() -> void {
        MKT_BEGIN_PROFILER();

        if ( !mIsInitialized || !mScene ) {
            return;
        }

        auto &registry{ mScene->GetRegistry() };
        mScene->UpdateWorldTransformations();

        // Cooking a compound also caches its child shapes; keep references stable during that traversal.
        mEntityBodies.reserve( mEntityBodies.size() + registry.view<scene::TransformComponent>().size() );
        auto previousCompoundMembers{ eastl::move( mCompoundMembers ) };
        mCompoundMembers.clear();

        for ( auto [owner, compound]: registry.view<scene::CompoundColliderComponent>().each() ) {
            for ( auto id: compound.GetColliderEntities() ) {
                if ( auto *child{ mScene->FindByID( id ) }; child && child->Get() != owner ) {
                    mCompoundMembers.insert( child->Get() );
                }
            }
        }

        eastl::vector<entt::entity> removed{};

        for ( const auto &[entity, state]: mEntityBodies ) {
            if ( !registry.valid( entity ) || !registry.all_of<scene::TransformComponent>( entity ) ||
                 !scene::HasCollider( registry, entity ) || registry.any_of<scene::CharacterControllerComponent, scene::SoftBodyComponent, scene::ClothComponent>( entity ) || ( mCompoundMembers.contains( entity ) && !state.mBodyID.IsInvalid() ) ) {
                removed.push_back( entity );
            }
        }

        for ( auto entity: removed ) {
            RemoveEntityBody( entity );
        }

        FlagTerrainModeChanges();

        // The entities that may need a body built or rebuilt: every transform once, then only
        // what changed structure, what has a body ( its revisions say whether it changed ) and
        // what just left a compound.
        ankerl::unordered_dense::set<entt::entity> candidates{};

        if ( mFullSynchronize ) {
            for ( auto entity: registry.view<scene::TransformComponent>() ) {
                candidates.insert( entity );
            }

            mFullSynchronize = false;
        }
        else {
            candidates.insert( mStructureChanges.begin(), mStructureChanges.end() );

            for ( const auto &[entity, state]: mEntityBodies ) {
                candidates.insert( entity );
            }

            for ( const auto entity: previousCompoundMembers ) {
                if ( !mCompoundMembers.contains( entity ) ) {
                    candidates.insert( entity );
                }
            }
        }

        for ( const auto entity: candidates ) {
            if ( !registry.valid( entity ) || !registry.all_of<scene::TransformComponent>( entity ) ) {
                continue;
            }

            if ( scene::HasCollider( registry, entity ) && !registry.any_of<scene::CharacterControllerComponent, scene::SoftBodyComponent, scene::ClothComponent>( entity ) && !mCompoundMembers.contains( entity ) ) {
                if ( IsBodyCurrent( entity ) ) {
                    continue;
                }

                SynchronizeEntity( entity );

                auto &state{ mEntityBodies.at( entity ) };
                state.mInputs = state.mShapeValid ? ReadBodyInputs( entity ) : eastl::nullopt;
            }
        }

        // Tile collision follows the streaming sources, whether or not its entity changed.
        StreamTerrainTiles();

        // Before joints and vehicles, which constrain these bodies.
        AddPendingBodies();
        mStructureChanges.clear();

        SynchronizeVehicles();
        SynchronizeBridges();
        SynchronizeJoints();
        SynchronizeCharacters();
        SynchronizeSoftBodies();
        SynchronizeRagdolls();
    }

    auto PhysicsWorld::PostUpdate() -> void {
        MKT_BEGIN_PROFILER();
        auto &registry{ mScene->GetRegistry() };

        for ( auto [entity, rb]: registry.view<scene::RigidBodyComponent>().each() ) {
            if ( rb.IsBodyType( scene::RigidBodyComponent::BodyType::eStatic ) ) {
                continue;
            }

            const auto found{ mEntityBodies.find( entity ) };
            const auto *body{ found == mEntityBodies.end() ? nullptr : GetJoltBody( found->second.mBodyID ) };

            if ( !body ) {
                continue;
            }

            auto &state{ found->second };
            const BodyPose pose{ ToDouble3( body->GetPosition() ), GetQuatF( body->GetRotation() ) };// Entity origin, never center of mass.

            // Kinematic bodies follow the scene, so only dynamic ones blend between steps.
            state.mPreviousPose = rb.IsDynamic() ? state.mSimulatedPose : pose;
            state.mSimulatedPose = pose;

            if ( body->IsActive() ) {
                state.mLinearVelocity = GetFloat3F( body->GetLinearVelocity() );
                state.mAngularVelocity = GetFloat3F( body->GetAngularVelocity() );
            }
            else {
                state.mLinearVelocity = {};
                state.mAngularVelocity = {};
            }

            rb.SetLinearVelocity( state.mLinearVelocity );
            rb.SetAngularVelocity( state.mAngularVelocity );
        }
    }

    auto PhysicsWorld::Present( const core::f32 alpha ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mIsInitialized || !mScene ) {
            return;
        }

        auto &registry{ mScene->GetRegistry() };
        const auto blend{ glm::clamp( alpha, 0.0f, 1.0f ) };

        UpdateRagdollPoses( blend );

        // Set all simulated world poses before converting children back to local space.
        ankerl::unordered_dense::map<entt::entity, scene::TransformPose> poses{};

        for ( auto &[entity, state]: mEntityBodies ) {
            if ( state.mBodyID.IsInvalid() || !registry.all_of<scene::RigidBodyComponent, scene::TransformComponent>( entity ) ) {
                continue;
            }

            const BodyPose pose{
                glm::mix( state.mPreviousPose.mPosition, state.mSimulatedPose.mPosition, blend ),
                glm::slerp( state.mPreviousPose.mRotation, state.mSimulatedPose.mRotation, blend ),
            };

            // Settled bodies keep their scene pose, so their transforms stay unchanged.
            if ( pose == BodyPose{ state.mPosition, state.mRotation } ) {
                continue;
            }

            state.mPosition = pose.mPosition;
            state.mRotation = pose.mRotation;

            auto basis{ core::float3x3{ glm::mat3_cast( pose.mRotation ) } };
            basis[0] *= state.mDescription.mScale.x;
            basis[1] *= state.mDescription.mScale.y;
            basis[2] *= state.mDescription.mScale.z;
            poses.emplace( entity, scene::TransformPose{ .mPosition = pose.mPosition, .mBasis = basis } );
        }

        // Characters place themselves; their blended poses go through the same write-back.
        eastl::vector<entt::entity> movedCharacters{};

        for ( auto &[entity, state]: mCharacters ) {
            const BodyPose pose{
                glm::mix( state.mPreviousPose.mPosition, state.mSimulatedPose.mPosition, blend ),
                glm::slerp( state.mPreviousPose.mRotation, state.mSimulatedPose.mRotation, blend ),
            };

            if ( ( !state.mRigid && !state.mVirtual ) || pose == BodyPose{ state.mPosition, state.mRotation } ) {
                continue;
            }

            state.mPosition = pose.mPosition;
            state.mRotation = pose.mRotation;
            SetEntityWorldPose( entity, pose.mPosition, pose.mRotation );
            movedCharacters.push_back( entity );
        }

        if ( poses.empty() ) {
            if ( !movedCharacters.empty() ) {
                mScene->UpdateWorldTransformations();
                RecordCharacterScenePoses( movedCharacters );
            }

            return;
        }

        // Resolve the new world pose of intermediate (nonphysical) parents too.
        auto worldPose = [&]( auto &&self, scene::Actor *entity ) -> scene::TransformPose {
            if ( auto it = poses.find( entity->Get() ); it != poses.end() ) {
                return it->second;
            }

            const auto local{ entity->GetComponent<scene::TransformComponent>().GetLocalPose() };
            const auto &relation = entity->GetComponent<scene::RelationComponent>();

            if ( relation.HasParent() ) {
                if ( auto *parent = mScene->FindByID( *relation.GetParent() ) ) {
                    return self( self, parent ).Compose( local );
                }
            }

            return local;
        };

        for ( const auto &[entity, pose]: poses ) {
            auto local = pose;

            if ( auto *relation = registry.try_get<scene::RelationComponent>( entity ); relation && relation->HasParent() ) {
                if ( auto *parent = mScene->FindByID( *relation->GetParent() ) ) {
                    local = worldPose( worldPose, parent ).ToLocal( pose );
                }
            }

            registry.get<scene::TransformComponent>( entity ).SetLocalPose( local.mPosition, local.mBasis );
        }

        mScene->UpdateWorldTransformations();
        RecordCharacterScenePoses( movedCharacters );
    }

    // Components a primitive body is built from; their revisions say when it must be rebuilt.
    template<typename Visitor>
    static auto ForEachBodyInput( Visitor &&visitor ) -> void {
        visitor.template operator()<scene::TransformComponent>();
        visitor.template operator()<scene::RigidBodyComponent>();
        scene::ForEachColliderComponent( visitor );

        // A character, soft body or cloth replaces the entity's body; removing one brings it back.
        visitor.template operator()<scene::CharacterControllerComponent>();
        visitor.template operator()<scene::SoftBodyComponent>();
        visitor.template operator()<scene::ClothComponent>();
    }

    auto PhysicsWorld::ConnectObservers() -> void {
        if ( !mScene ) {
            return;
        }

        auto &registry{ mScene->GetRegistry() };

        ForEachBodyInput( [&]<typename T>() {
            registry.on_construct<T>().template connect<&PhysicsWorld::OnStructureChanged>( *this );
            registry.on_destroy<T>().template connect<&PhysicsWorld::OnStructureChanged>( *this );
        } );
    }

    auto PhysicsWorld::DisconnectObservers() -> void {
        if ( !mScene ) {
            return;
        }

        auto &registry{ mScene->GetRegistry() };

        ForEachBodyInput( [&]<typename T>() {
            registry.on_construct<T>().template disconnect<&PhysicsWorld::OnStructureChanged>( *this );
            registry.on_destroy<T>().template disconnect<&PhysicsWorld::OnStructureChanged>( *this );
        } );

        mStructureChanges.clear();
    }

    auto PhysicsWorld::OnStructureChanged( entt::registry &registry, const entt::entity entity ) -> void {
        ( void )registry;
        mStructureChanges.insert( entity );
    }

    auto PhysicsWorld::ReadBodyInputs( const entt::entity entity ) const -> eastl::optional<BodyInputs> {
        const auto &registry{ mScene->GetRegistry() };

        // Mesh, height field and compound shapes also depend on assets, terrain or other
        // entities, which carry no revision here; those bodies synchronize every update.
        if ( registry.any_of<scene::MeshColliderComponent, scene::HeightFieldColliderComponent, scene::CompoundColliderComponent>( entity ) ) {
            return eastl::nullopt;
        }

        BodyInputs inputs{ .mTransform = registry.get<scene::TransformComponent>( entity ).GetWorldRevision() };

        if ( const auto *rb{ registry.try_get<scene::RigidBodyComponent>( entity ) } ) {
            inputs.mRigidBody = rb->GetRevision();
        }

        scene::ForEachColliderComponent( [&]<typename T>() {
            if constexpr ( eastl::is_base_of_v<core::RevisionTracked, T> ) {
                if ( const auto *collider{ registry.try_get<T>( entity ) } ) {
                    inputs.mCollider += collider->GetRevision();
                }
            }
        } );

        return inputs;
    }

    auto PhysicsWorld::IsBodyCurrent( const entt::entity entity ) const -> bool {
        if ( mStructureChanges.contains( entity ) ) {
            return false;
        }

        const auto found{ mEntityBodies.find( entity ) };

        if ( found == mEntityBodies.end() || !found->second.mShapeValid || !found->second.mInputs || found->second.mBodyID.IsInvalid() ) {
            return false;
        }

        return found->second.mInputs == ReadBodyInputs( entity );
    }

    auto PhysicsWorld::ClearBodies() -> void {
        MKT_BEGIN_PROFILER();

        while ( !mJoints.empty() ) {
            RemoveJoint( mJoints.begin()->first );
        }

        while ( !mCharacters.empty() ) {
            RemoveCharacter( mCharacters.begin()->first );
        }

        while ( !mSoftBodies.empty() ) {
            RemoveSoftBody( mSoftBodies.begin()->first );
        }

        mRagdolls.clear();

        while ( !mEntityBodies.empty() ) {
            RemoveEntityBody( mEntityBodies.begin()->first );
        }

        mSimulationInfo->mContactListener.Clear();
        mReportedUpdateErrors = JPH::EPhysicsUpdateError::None;

        // Nothing has a body now: the next synchronization looks at every transform again.
        mFullSynchronize = true;
    }

    auto PhysicsWorld::SetGravity( const core::float3 &gravity ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mGravity == gravity ) {
            return;
        }

        mGravity = gravity;
        mSimulationInfo->mPhysicsSystem.SetGravity( JPH::Vec3( mGravity.x, mGravity.y, mGravity.z ) );

        for ( const auto &[entity, state]: mEntityBodies ) {
            if ( const auto *body{ GetJoltBody( state.mBodyID ) }; body && body->IsDynamic() ) {
                mSimulationInfo->mBodyInterface->ActivateBody( body->GetID() );
            }
        }
    }

    auto PhysicsWorld::SetGravityBody( GravityBody body ) -> void {
        MKT_BEGIN_PROFILER();
        mGravityBody = body;
        SetGravity( GetGravityFor( body ) );
    }

    auto PhysicsWorld::GetScene() const -> scene::World * {
        MKT_BEGIN_PROFILER();

        return mScene;
    }

    auto PhysicsWorld::RestartContactNotifications() -> void {
        mSimulationInfo->mContactListener.RestartNotifications();
    }

    auto PhysicsWorld::GetContactEvents() -> eastl::vector<ContactEvent> {
        MKT_BEGIN_PROFILER();

        return mSimulationInfo->mContactListener.GetEvents();
    }

    auto PhysicsWorld::GetDroppedContactEventCount() const -> core::usize {
        MKT_BEGIN_PROFILER();

        return mSimulationInfo->mContactListener.GetDroppedEventCount();
    }

    auto PhysicsWorld::GetGravity() const -> const core::float3 & {
        return mGravity;
    }

    auto PhysicsWorld::GetGravityBody() const -> GravityBody {
        MKT_BEGIN_PROFILER();

        return mGravityBody;
    }

    auto PhysicsWorld::GetGravityFor( const GravityBody body ) -> core::float3 {
        MKT_BEGIN_PROFILER();

        // https://en.wikipedia.org/wiki/List_of_gravitationally_rounded_objects_of_the_Solar_System
        switch ( body ) {
            case GravityBody::eEarth:
                return { 0.0f, -9.80665f, 0.0f };
            case GravityBody::eMoon:
                return { 0.0f, -1.62f, 0.0f };
            case GravityBody::eMars:
                return { 0.0f, -3.721f, 0.0f };
            case GravityBody::eJupiter:
                return { 0.0f, -24.79f, 0.0f };

            default:
                return { 0.0f, -9.80665f, 0.0f };// fallback: Earth
        }
    }

    auto PhysicsWorld::Create( const PhysicsWorldCreateInfo &spec ) -> eastl::unique_ptr<PhysicsWorld> {
        MKT_BEGIN_PROFILER();

        return eastl::make_unique<PhysicsWorld>( spec );
    }

    auto PhysicsWorld::ToRelativeMatrix( const JPH::RMat44 &matrix ) const -> core::float4x4 {
        core::float4x4 out{ 1.0f };

        // The basis columns are float in Jolt too; only the translation is double.
        for ( core::i32 column{}; column < 3; ++column ) {
            out[column] = core::float4{ GetFloat3F( matrix.GetColumn3( column ) ), 0.0f };
        }

        out[3] = core::float4{ ToRelative( matrix.GetTranslation() ), 1.0f };
        return out;
    }

    auto PhysicsWorld::ToJolt( const core::double3 &position ) -> JPH::RVec3 {
        return JPH::RVec3{ position.x, position.y, position.z };
    }

    auto PhysicsWorld::ToDouble3( JPH::RVec3Arg position ) -> core::double3 {
        return core::double3{ position.GetX(), position.GetY(), position.GetZ() };
    }

    auto PhysicsWorld::ToRelative( JPH::RVec3Arg position ) const -> core::float3 {
        // Subtract in double, then narrow: small near the origin, so precise.
        return core::float3{ ToDouble3( position ) - mScene->GetOrigin() };
    }

    auto PhysicsWorld::FromRelative( const core::float3 &position ) const -> JPH::RVec3 {
        return ToJolt( mScene->GetOrigin() + core::double3{ position } );
    }

    auto PhysicsWorld::GetFloat3F( const JPH::Vec3 &v ) -> core::float3 {
        return core::float3{ v.GetX(), v.GetY(), v.GetZ() };
    }

    auto PhysicsWorld::GetQuatF( const JPH::Quat &q ) -> core::quat {
        return core::quat{ q.GetW(), q.GetX(), q.GetY(), q.GetZ() };
    }

    auto PhysicsWorld::GetFloat3F( const core::float3 &v ) -> JPH::Vec3 {
        return JPH::Vec3{ v.x, v.y, v.z };
    }

    auto PhysicsWorld::GetQuatF( const core::float3 &vec3EulerAnglesGLM ) -> JPH::Quat {
        core::quat gq{ core::quat{ vec3EulerAnglesGLM } };// requires GLM_FORCE_RADIANS
        return GetQuatF( gq );
    }

    auto PhysicsWorld::GetQuatF( const core::quat &q ) -> JPH::Quat {
        // glm stores (w, x, y, z)
        return JPH::Quat{ q.x, q.y, q.z, q.w };
    }
}// namespace mikoto::physics
