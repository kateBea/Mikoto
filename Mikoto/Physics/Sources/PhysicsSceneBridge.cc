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

#include <thread>

#include <Physics/PhysicsSceneBridgeInternal.hh>

namespace mikoto::physics {

    using namespace mikoto::core;

    PhysicsSceneBridge::PhysicsSceneBridge( scene::World &scene, IPhysicsEngine &engine, eastl::unique_ptr<IPhysicsWorld> world )
        : mScene{ scene },
          mEngine{ engine },
          mWorld{ eastl::move( world ) },
          mGravityBody{ scene.GetPhysicsSettings().mGravityBody } {
        MKT_BEGIN_PROFILER();

        // Null where the world lacks the capability; the matching components are skipped.
        mJointSimulation = mWorld->GetFeature<PhysicsJointSimulation>();
        mCharacterSimulation = mWorld->GetFeature<PhysicsCharacterSimulation>();
        mRagdollSimulation = mWorld->GetFeature<PhysicsRagdollSimulation>();
        mVehicleSimulation = mWorld->GetFeature<PhysicsVehicleSimulation>();
        mSoftBodySimulation = mWorld->GetFeature<PhysicsSoftBodySimulation>();
        mBuoyancy = mWorld->GetFeature<PhysicsBuoyancy>();
        mDestruction = mWorld->GetFeature<PhysicsDestruction>();
        mDebugDraw = mWorld->GetFeature<PhysicsDebugDraw>();
        mRecording = mWorld->GetFeature<PhysicsRecording>();

        mWorld->SetGravity( GetGravityFor( mGravityBody ) );
        SynchronizeLayers();

        MKT_CORE_LOGGER_INFO( "Physics: scene '{}' simulates on {}.", scene.GetName().data(), mEngine.GetName().data() );

        ConnectObservers();
    }

    PhysicsSceneBridge::~PhysicsSceneBridge() {
        MKT_BEGIN_PROFILER();

        FinishStep();
        StopRecording();
        DisconnectObservers();
        ClearBodies();
    }

    // Scripts change this world's table, the project's settings replace it.
    auto PhysicsSceneBridge::SynchronizeLayers() -> void {
        if ( const auto &project{ scene::ProjectTagsAndLayers::Get().mCollisions }; mProjectCollisions != project ) {
            mProjectCollisions = project;
            mCollisions = project;
            mWorld->SetLayerCollisions( mCollisions );
        }
    }

    auto PhysicsSceneBridge::SetLayersCollide( const core::u32 a, const core::u32 b, const bool collide ) -> void {
        SynchronizeLayers();
        scene::SetLayersCollide( mCollisions, a, b, collide );
        mWorld->SetLayerCollisions( mCollisions );
    }

    auto PhysicsSceneBridge::DoLayersCollide( const core::u32 a, const core::u32 b ) const -> bool {
        return scene::DoLayersCollide( mCollisions, a, b );
    }

    auto PhysicsSceneBridge::Synchronize() -> void {
        MKT_BEGIN_PROFILER();

        auto &registry{ mScene.GetRegistry() };
        mScene.UpdateWorldTransformations();

        SynchronizeLayers();

        if ( mContactListenersRevision != mScene.GetContactListenersRevision() ) {
            mContactListenersRevision = mScene.GetContactListenersRevision();
            mWorld->SetContactListeners( mScene.GetContactListeners() );
        }

        // Loader jobs that finished are committed here, between steps.
        FinishBackgroundBatches();

        // Cooking a compound also caches its child shapes; keep references stable during that traversal.
        mEntityBodies.reserve( mEntityBodies.size() + registry.view<scene::TransformComponent>().size() );
        auto previousCompoundMembers{ eastl::move( mCompoundMembers ) };
        mCompoundMembers.clear();

        for ( auto [owner, compound]: registry.view<scene::CompoundColliderComponent>().each() ) {
            for ( const auto id: compound.GetColliderEntities() ) {
                if ( auto *child{ mScene.FindByID( id ) }; child && child->Get() != owner ) {
                    mCompoundMembers.insert( child->Get() );
                }
            }
        }

        eastl::vector<entt::entity> removed{};

        for ( const auto &[entity, state]: mEntityBodies ) {
            if ( !registry.valid( entity ) || !registry.all_of<scene::TransformComponent>( entity ) || !scene::HasCollider( registry, entity ) ||
                 registry.any_of<scene::CharacterControllerComponent, scene::SoftBodyComponent, scene::ClothComponent, scene::DestructibleComponent>( entity ) ||
                 ( mCompoundMembers.contains( entity ) && state.mActor.IsValid() ) ) {
                removed.push_back( entity );
            }
        }

        for ( const auto entity: removed ) {
            RemoveEntityBody( entity );
        }

        FlagTerrainModeChanges();

        // The entities that may need a body built or rebuilt: every transform once, then only
        // what changed structure, what has a body ( its revisions say whether it changed ) and
        // what just left a compound.
        ankerl::unordered_dense::set<entt::entity> candidates{};

        if ( mFullSynchronize ) {
            for ( const auto entity: registry.view<scene::TransformComponent>() ) {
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

        eastl::vector<entt::entity> outdated{};
        core::usize newBodies{};

        for ( const auto entity: candidates ) {
            if ( !registry.valid( entity ) || !registry.all_of<scene::TransformComponent>( entity ) || !scene::HasCollider( registry, entity ) ||
                 registry.any_of<scene::CharacterControllerComponent, scene::SoftBodyComponent, scene::ClothComponent, scene::DestructibleComponent>( entity ) ||
                 mCompoundMembers.contains( entity ) || IsBodyCurrent( entity ) ) {
                continue;
            }

            const auto found{ mEntityBodies.find( entity ) };
            newBodies += found == mEntityBodies.end() || !found->second.mActor.IsValid() ? 1 : 0;
            outdated.push_back( entity );
        }

        // A large set of new bodies ( a scene load, a streamed cell ) goes to a loader job.
        const bool background{ newBodies >= kBackgroundBatchThreshold &&
                               HasCapabilities( mWorld->GetCapabilities(), PhysicsCapabilityFlagsBits::BackgroundBatchInsert ) };

        for ( const auto entity: outdated ) {
            SynchronizeEntity( entity, background );

            auto &state{ mEntityBodies.at( entity ) };
            state.mInputs = state.mShapeValid && state.mPendingBatch == 0 ? ReadBodyInputs( entity ) : eastl::nullopt;
        }

        // Tile collision follows the streaming sources, whether or not its entity changed.
        StreamTerrainTiles();

        // Before joints and vehicles, which constrain these bodies.
        AddPendingBodies();
        StartBackgroundBatch();
        mStructureChanges.clear();

        SynchronizeDestructibles();
        SynchronizeVehicles();
        SynchronizeBridges();
        SynchronizeJoints();
        SynchronizeCharacters();
        SynchronizeSoftBodies();
        SynchronizeRagdolls();
    }

    auto PhysicsSceneBridge::StartStep( const core::f32 step ) -> void {
        MKT_BEGIN_PROFILER();

        FinishStep();
        mStepDelta = glm::max( step, 0.0f );

        if ( mStepDelta == 0.0f ) {
            return;
        }

        // The scene's side of the step, before the solver locks every body. Platforms move
        // first, so characters standing on them inherit this step's ground velocity.
        AnchorDestructibles();
        MoveKinematicBodies( mStepDelta );
        ApplyCharacterSceneEdits();
        MoveCharacters( mStepDelta );
        ApplyBuoyancy( mStepDelta );
        PrepareSoftBodies();
        DriveRagdolls( mStepDelta );

        mWorld->StartStep( mStepDelta );
    }

    auto PhysicsSceneBridge::FinishStep() -> void {
        if ( !mWorld->IsStepping() ) {
            return;
        }

        MKT_BEGIN_PROFILER();

        mWorld->FinishStep();
        BreakJoints( mStepDelta );
        ReadDestructibles();
        BreakDestructibles( mStepDelta );
        mStepDelta = 0.0f;

        ReadBodyPoses();
        UpdateVehicleWheels();
        ReadCharacters();
        ReadSoftBodies();
        ReadRagdolls();
    }

    auto PhysicsSceneBridge::Step( const core::f32 step ) -> void {
        StartStep( step );
        FinishStep();
    }

    auto PhysicsSceneBridge::IsStepping() const -> bool {
        return mWorld->IsStepping();
    }

    auto PhysicsSceneBridge::Present( const core::f32 alpha ) -> void {
        MKT_BEGIN_PROFILER();

        auto &registry{ mScene.GetRegistry() };
        const auto blend{ glm::clamp( alpha, 0.0f, 1.0f ) };

        UpdateRagdollPoses( blend );

        // Set all simulated world poses before converting children back to local space.
        ankerl::unordered_dense::map<entt::entity, scene::TransformPose> poses{};

        // Bodies whose scene pose nobody else changed: what is written here is no edit for the next synchronization.
        eastl::vector<entt::entity> presented{};

        for ( auto &[entity, state]: mEntityBodies ) {
            // A kinematic body the scene is moving trails it by up to a step; the scene keeps its pose.
            if ( !state.mActor.IsValid() || state.mKinematicMoving || !registry.all_of<scene::RigidBodyComponent, scene::TransformComponent>( entity ) ) {
                continue;
            }

            const PhysicsPose pose{
                glm::mix( state.mPreviousPose.mPosition, state.mSimulatedPose.mPosition, core::f64{ blend } ),
                glm::slerp( state.mPreviousPose.mRotation, state.mSimulatedPose.mRotation, blend ),
            };

            // Settled bodies keep their scene pose, so their transforms stay unchanged.
            if ( pose == PhysicsPose{ state.mPosition, state.mRotation } ) {
                continue;
            }

            state.mPosition = pose.mPosition;
            state.mRotation = pose.mRotation;

            auto basis{ core::float3x3{ glm::mat3_cast( pose.mRotation ) } };
            basis[0] *= state.mDescription.mScale.x;
            basis[1] *= state.mDescription.mScale.y;
            basis[2] *= state.mDescription.mScale.z;
            poses.emplace( entity, scene::TransformPose{ .mPosition = pose.mPosition, .mBasis = basis } );

            if ( state.mInputs && state.mInputs->mTransform == registry.get<scene::TransformComponent>( entity ).GetWorldRevision() ) {
                presented.push_back( entity );
            }
        }

        PresentDestructibles( blend, poses );

        // Characters place themselves; their blended poses go through the same write-back.
        eastl::vector<entt::entity> movedCharacters{};

        for ( auto &[entity, state]: mCharacters ) {
            state.mOffsetLeft = glm::max( state.mOffsetLeft - mScene.GetTime().mUnscaledDelta, 0.0f );
            const auto offset{ state.mOffsetLeft > 0.0f ? state.mOffset * ( state.mOffsetLeft / state.mOffsetSeconds ) : core::float3{} };

            const PhysicsPose pose{
                glm::mix( state.mPreviousPose.mPosition, state.mSimulatedPose.mPosition, core::f64{ blend } ) + core::double3{ offset },
                glm::slerp( state.mPreviousPose.mRotation, state.mSimulatedPose.mRotation, blend ),
            };

            if ( !state.mCharacter.IsValid() || pose == PhysicsPose{ state.mPosition, state.mRotation } ) {
                continue;
            }

            state.mPosition = pose.mPosition;
            state.mRotation = pose.mRotation;
            SetEntityWorldPose( entity, pose.mPosition, pose.mRotation );
            movedCharacters.push_back( entity );
        }

        if ( poses.empty() ) {
            if ( !movedCharacters.empty() ) {
                mScene.UpdateWorldTransformations();
                RecordCharacterScenePoses( movedCharacters );
            }

            return;
        }

        // Resolve the new world pose of intermediate ( nonphysical ) parents too.
        auto worldPose = [&]( auto &&self, scene::Actor *entity ) -> scene::TransformPose {
            if ( const auto found{ poses.find( entity->Get() ) }; found != poses.end() ) {
                return found->second;
            }

            const auto local{ entity->GetComponent<scene::TransformComponent>().GetLocalPose() };
            const auto &relation{ entity->GetComponent<scene::RelationComponent>() };

            if ( relation.HasParent() ) {
                if ( auto *parent{ mScene.FindByID( *relation.GetParent() ) } ) {
                    return self( self, parent ).Compose( local );
                }
            }

            return local;
        };

        for ( const auto &[entity, pose]: poses ) {
            auto local{ pose };

            if ( auto *relation{ registry.try_get<scene::RelationComponent>( entity ) }; relation && relation->HasParent() ) {
                if ( auto *parent{ mScene.FindByID( *relation->GetParent() ) } ) {
                    local = worldPose( worldPose, parent ).ToLocal( pose );
                }
            }

            registry.get<scene::TransformComponent>( entity ).SetLocalPose( local.mPosition, local.mBasis );
        }

        mScene.UpdateWorldTransformations();
        RecordCharacterScenePoses( movedCharacters );

        for ( const auto entity: presented ) {
            mEntityBodies.at( entity ).mInputs->mTransform = registry.get<scene::TransformComponent>( entity ).GetWorldRevision();
        }
    }

    // Components a primitive body is built from; their revisions say when it must be rebuilt.
    template<typename Visitor>
    static auto ForEachBodyInput( Visitor &&visitor ) -> void {
        visitor.template operator()<scene::TransformComponent>();
        visitor.template operator()<scene::RigidBodyComponent>();
        scene::ForEachColliderComponent( visitor );

        // A character, soft body, cloth or breakable thing replaces the entity's body; removing one brings it back.
        visitor.template operator()<scene::CharacterControllerComponent>();
        visitor.template operator()<scene::SoftBodyComponent>();
        visitor.template operator()<scene::ClothComponent>();
        visitor.template operator()<scene::DestructibleComponent>();
    }

    auto PhysicsSceneBridge::ConnectObservers() -> void {
        auto &registry{ mScene.GetRegistry() };

        ForEachBodyInput( [&]<typename T>() {
            registry.on_construct<T>().template connect<&PhysicsSceneBridge::OnStructureChanged>( *this );
            registry.on_destroy<T>().template connect<&PhysicsSceneBridge::OnStructureChanged>( *this );
        } );
    }

    auto PhysicsSceneBridge::DisconnectObservers() -> void {
        auto &registry{ mScene.GetRegistry() };

        ForEachBodyInput( [&]<typename T>() {
            registry.on_construct<T>().template disconnect<&PhysicsSceneBridge::OnStructureChanged>( *this );
            registry.on_destroy<T>().template disconnect<&PhysicsSceneBridge::OnStructureChanged>( *this );
        } );

        mStructureChanges.clear();
    }

    auto PhysicsSceneBridge::OnStructureChanged( entt::registry &registry, const entt::entity entity ) -> void {
        ( void )registry;
        mStructureChanges.insert( entity );
    }

    auto PhysicsSceneBridge::ClearBodies() -> void {
        MKT_BEGIN_PROFILER();

        FinishStep();
        WaitForBackgroundBatches();

        while ( !mJoints.empty() ) {
            RemoveJoint( mJoints.begin()->first );
        }

        while ( !mBridges.empty() ) {
            RemoveBridges( mBridges.begin()->first );
        }

        while ( !mVehicles.empty() ) {
            RemoveVehicle( mVehicles.begin()->first );
        }

        while ( !mCharacters.empty() ) {
            RemoveCharacter( mCharacters.begin()->first );
        }

        while ( !mSoftBodies.empty() ) {
            RemoveSoftBody( mSoftBodies.begin()->first );
        }

        while ( !mDestructibles.empty() ) {
            RemoveDestructible( mDestructibles.begin()->first );
        }

        mFractureShapes.clear();
        mBlasts.clear();
        mDestructionEvents.clear();

        while ( !mRagdolls.empty() ) {
            RemoveRagdoll( mRagdolls.begin()->first );
        }

        while ( !mEntityBodies.empty() ) {
            RemoveEntityBody( mEntityBodies.begin()->first );
        }

        mWorld->ResetContacts();

        // Nothing has a body now: the next synchronization looks at every transform again.
        mFullSynchronize = true;
    }

    auto PhysicsSceneBridge::SetGravityBody( const GravityBody body ) -> void {
        mGravityBody = body;
        SetGravity( GetGravityFor( body ) );
    }

    auto PhysicsSceneBridge::GetGravityBody() const -> GravityBody {
        return mGravityBody;
    }

    auto PhysicsSceneBridge::SetGravity( const core::float3 &gravity ) -> void {
        FinishStep();
        mWorld->SetGravity( gravity );
    }

    auto PhysicsSceneBridge::GetGravity() const -> core::float3 {
        return mWorld->GetGravity();
    }

    auto PhysicsSceneBridge::RestartContactNotifications() -> void {
        mWorld->RestartContactNotifications();
    }

    auto PhysicsSceneBridge::GetContactEvents() -> eastl::vector<ContactEvent> {
        return mWorld->GetContactEvents();
    }

    auto PhysicsSceneBridge::GetDroppedContactEventCount() const -> core::usize {
        return mWorld->GetDroppedContactEventCount();
    }

    auto PhysicsSceneBridge::GetBodyCount() const -> core::usize {
        return mWorld->GetActorCount();
    }

    auto PhysicsSceneBridge::CastRay( const RayCast &ray, const bool staticOnly ) const -> RayCastHit {
        return CastRay( ray, PhysicsQueryFilter{ .mStaticOnly = staticOnly } );
    }

    auto PhysicsSceneBridge::CastRay( const RayCast &ray, const PhysicsQueryFilter &filter ) const -> RayCastHit {
        MKT_BEGIN_PROFILER();

        // Rays and hits are relative to the world's origin, like the scene's float matrices.
        const auto hit{ mWorld->CastRay( PhysicsRay{ .mOrigin = ToAbsolute( ray.GetOrigin() ), .mDirection = ray.GetDirection() }, filter ) };

        if ( !hit.mHit ) {
            return {};
        }

        RayCastHit result{};
        result.SetPosition( ToRelative( hit.mPosition ) );
        result.SetNormal( hit.mNormal );
        result.SetFraction( hit.mFraction );
        result.SetHit( true );

        return result;
    }

    auto PhysicsSceneBridge::DrawPhysics( IPhysicsDebugRenderer &renderer, const PhysicsDebugDrawSettings &settings, const core::float3 &camera ) -> void {
        if ( mReplay ) {
            mReplay->Draw( renderer, mReplayView, ToAbsolute( camera ) );
            return;
        }

        if ( mDebugDraw && !mWorld->IsStepping() ) {
            mDebugDraw->Draw( renderer, settings, ToAbsolute( camera ) );
        }
    }

    auto PhysicsSceneBridge::StartRecording( const filesystem::Path &file ) -> bool {
        // Half a minute of a small scene; it grows from there.
        static constexpr core::usize kCapacity{ 4 * 1024 * 1024 };

        if ( !mRecording ) {
            return false;
        }

        FinishStep();
        mRecordingFile = file;
        mRecording->Start( kCapacity );
        return true;
    }

    auto PhysicsSceneBridge::StopRecording() -> void {
        if ( !IsRecording() ) {
            return;
        }

        FinishStep();

        if ( !mRecording->Stop( mRecordingFile ) ) {
            MKT_CORE_LOGGER_ERROR( "Physics: the recording could not be written to '{}'.", mRecordingFile.GetC_Str() );
        }
    }

    auto PhysicsSceneBridge::IsRecording() const -> bool {
        return mRecording && mRecording->IsRunning();
    }

    auto PhysicsSceneBridge::GetRecordingSize() const -> core::usize {
        return mRecording && !mWorld->IsStepping() ? mRecording->GetSize() : 0;
    }

    auto PhysicsSceneBridge::OpenRecording( const filesystem::Path &file, eastl::string &error ) const -> eastl::unique_ptr<PhysicsReplay> {
        if ( !mRecording ) {
            error = "This scene's physics engine can't play recordings.";
            return {};
        }

        return mRecording->Open( file, error );
    }

    auto PhysicsSceneBridge::SetReplay( eastl::unique_ptr<PhysicsReplay> replay ) -> void {
        mReplay = eastl::move( replay );
    }

    auto PhysicsSceneBridge::GetReplay() const -> PhysicsReplay * {
        return mReplay.get();
    }

    auto PhysicsSceneBridge::GetReplayView() -> PhysicsReplayView & {
        return mReplayView;
    }

    auto PhysicsSceneBridge::GetCapabilities() const -> PhysicsCapabilityFlags {
        return mWorld->GetCapabilities();
    }

    auto PhysicsSceneBridge::Serves( const PhysicsSceneSettings &settings ) const -> bool {
        const auto dimension{ settings.mDimension == PhysicsDimension::e2D ? PhysicsCapabilityFlagsBits::Simulation2D : PhysicsCapabilityFlagsBits::Simulation3D };
        return HasCapabilities( GetCapabilities(), dimension ) && ( !settings.mBackend || *settings.mBackend == mEngine.GetBackend() );
    }

    auto PhysicsSceneBridge::GetEngine() const -> IPhysicsEngine & {
        return mEngine;
    }

    auto PhysicsSceneBridge::GetWorld() const -> IPhysicsWorld & {
        return *mWorld;
    }

    auto PhysicsSceneBridge::GetScene() const -> scene::World & {
        return mScene;
    }

    auto PhysicsSceneBridge::ReportUnsupported( const char *component, const PhysicsCapabilityFlags needed ) -> void {
        if ( !mReportedUnsupported.insert( component ).second ) {
            return;
        }

        // Name the first missing capability; one is enough to act on.
        const auto missing{ needed & ~GetCapabilities() };

        for ( const auto &entry: kPhysicsCapabilityNames ) {
            if ( ( missing & entry.mCapability ) == entry.mCapability && entry.mCapability != PhysicsCapabilityFlagsBits::None ) {
                MKT_CORE_LOGGER_INFO( "Physics: {} needs {}, which {} does not offer in this scene; it is skipped.",
                    component, entry.mName, mEngine.GetName().data() );
                return;
            }
        }
    }

    auto PhysicsSceneBridge::SetEntityWorldPose( const entt::entity entity, const core::double3 &position, const core::quat &rotation, const core::float3 &scale ) -> void {
        mScene.SetActorWorldPose( entity, position, rotation, scale );
    }

    auto PhysicsSceneBridge::FindEntity( const core::u64 guid ) const -> entt::entity {
        auto *entity{ guid ? mScene.FindByID( guid ) : nullptr };

        return entity ? entity->Get() : entt::entity{ entt::null };
    }

    auto PhysicsSceneBridge::FindActorBody( const core::u64 guid ) const -> PhysicsActorID {
        return FindEntityActor( guid );
    }

    auto PhysicsSceneBridge::FindEntityActor( const core::u64 guid ) const -> PhysicsActorID {
        const auto entity{ FindEntity( guid ) };

        if ( const auto broken{ entity == entt::null ? mDestructibles.end() : mDestructibles.find( entity ) }; broken != mDestructibles.end() ) {
            return broken->second.mBodies[broken->second.mMain].mActor;
        }

        const auto found{ entity == entt::null ? mEntityBodies.end() : mEntityBodies.find( entity ) };

        return found == mEntityBodies.end() ? PhysicsActorID{} : found->second.mActor;
    }

    auto PhysicsSceneBridge::ToRelative( const core::double3 &position ) const -> core::float3 {
        // Subtract in double, then narrow: small near the origin, so precise.
        return core::float3{ position - mScene.GetOrigin() };
    }

    auto PhysicsSceneBridge::ToAbsolute( const core::float3 &position ) const -> core::double3 {
        return mScene.GetOrigin() + core::double3{ position };
    }

    auto PhysicsSceneBridge::ToRelativeMatrix( const PhysicsPose &pose ) const -> core::float4x4 {
        return glm::translate( core::float4x4{ 1.0f }, ToRelative( pose.mPosition ) ) * glm::mat4_cast( pose.mRotation );
    }
}// namespace mikoto::physics
