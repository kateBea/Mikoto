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

#ifndef MIKOTO_PHYSICS_PHYSICS_SCENE_BRIDGE_HH
#define MIKOTO_PHYSICS_PHYSICS_SCENE_BRIDGE_HH


#include <ankerl/unordered_dense.h>

#include <EASTL/atomic.h>
#include <EASTL/optional.h>
#include <EASTL/set.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <entt/entity/entity.hpp>
#include <entt/entity/fwd.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Physics/ContactEvents.hh>
#include <Physics/Destruction/FractureGraph.hh>
#include <Physics/Destruction/StressSolver.hh>
#include <Physics/Features/PhysicsRagdollSimulation.hh>
#include <Physics/Features/PhysicsRecording.hh>
#include <Physics/PhysicsCapabilities.hh>
#include <Physics/PhysicsComponentCapabilities.hh>
#include <Physics/PhysicsDebugRenderer.hh>
#include <Physics/PhysicsEngine.hh>
#include <Physics/PhysicsTypes.hh>
#include <Physics/PhysicsVehicleState.hh>
#include <Physics/PhysicsWorld.hh>
#include <Physics/PhysicsWorldDescription.hh>
#include <Physics/RayCast.hh>
#include <Physics/Shape.hh>

#include <Scene/Component.hh>
#include <Scene/TagsAndLayers.hh>

namespace mikoto::animation {
    class AnimationRig;
    class Animator;
}

namespace mikoto::scene {
    class Actor;
    class World;
}

namespace mikoto::physics {

    class PhysicsJointSimulation;
    class PhysicsCharacterSimulation;
    struct PhysicsCharacterState;
    class PhysicsVehicleSimulation;
    class PhysicsSoftBodySimulation;
    class PhysicsBuoyancy;
    class PhysicsDestruction;
    class PhysicsDebugDraw;

    /** A soft-body particle under the cursor, relative to the world's origin. */
    struct SoftBodyHit {
        entt::entity mEntity{ entt::null };
        core::u32 mParticle{};
        core::float3 mPosition{};
    };

    /** A joint that needed more than its break force. */
    struct BrokenJoint {
        core::u64 mActor{}; /**< the actor with the joint component */
        core::f32 mForce{}; /**< newtons */
    };

    /** Something breakable lost pieces, or only got marks. */
    struct DestructionEvent {
        core::u64 mActor{}; /**< the actor with the destructible component */

        // Where: the middle of what broke, or of the hit. Absolute.
        core::double3 mPoint{};
        core::float3 mNormal{ 0.0f, 1.0f, 0.0f }; /**< away from the actor */

        core::f32 mEnergy{};      /**< joules that the bonds took; 0 for weight alone */
        core::f32 mArea{};        /**< square metres of the bonds that broke */
        core::u32 mLoosePieces{}; /**< pieces that came off with it; 0 for a hit that only left marks */
    };

    /** Energy that is let loose at a point: an explosion, a shot, a tool. */
    struct DestructionBlast {
        core::u64 mActor{}; /**< the only one it reaches, or 0 for all of them */
        core::double3 mPoint{};
        core::f32 mRadius{};
        core::f32 mEnergy{}; /**< joules, for each actor it reaches */
        core::f32 mPush{};   /**< metres per second that loose pieces at the point take up, away from it */
    };

    /** A particle of a soft body, in the world. */
    struct SoftBodyParticle {
        core::float3 mPosition{};
        bool mPinned{};
    };

    /** A body that no force moves, as whoever looks for ways around it sees it. */
    struct StillBody {
        entt::entity mEntity{ entt::null };
        core::u64 mVersion{}; /**< another one when its shape changed */
        core::double3 mPosition{};
        core::quat mRotation{ 1, 0, 0, 0 };
        core::u32 mLayer{};
    };

    /** A shape of a still body: a collider, a part of a compound, or a piece of something breakable. */
    struct StillShape {
        ColliderShapeDescription mDescription{};
        core::double3 mPosition{};
        core::quat mRotation{ 1, 0, 0, 0 };

        // What the description points into.
        asset::ModelHandle mModel{};
        eastl::shared_ptr<const asset::Fracture> mFracture{};
    };

    /** Keeps one scene and its physics world in step. It reads the physics
     * components, turns them into actors, joints and features of the world, and writes the
     * simulated poses back. The world never sees the scene, so every backend shares this code.
     *
     * Coordinates: the scene's float matrices are relative to the world's origin;
     * the physics world is absolute, in double precision. Rays, hits and particles exchanged
     * with the editor stay relative, as before.
     */
    class PhysicsSceneBridge final {
    public:
        PhysicsSceneBridge( scene::World &scene, IPhysicsEngine &engine, eastl::unique_ptr<IPhysicsWorld> world );

        PhysicsSceneBridge( const PhysicsSceneBridge & ) = delete;

        auto operator=( const PhysicsSceneBridge & ) -> PhysicsSceneBridge & = delete;

        /** Builds and updates actors from the scene. World thread, between steps. */
        auto Synchronize() -> void;

        /** One fixed step: the scene side before the solver, the solver on the backend's jobs,
         * then the read-back. StartStep returns while the solver runs; FinishStep joins it.
         */
        auto StartStep( core::f32 step ) -> void;
        auto FinishStep() -> void;
        auto Step( core::f32 step ) -> void;

        /** Writes poses to the scene, blended between the last two steps.
         * @param alpha Fraction of a step the world is past the latest step, in [0, 1].
         */
        auto Present( core::f32 alpha ) -> void;

        auto ClearBodies() -> void;
        auto AddCollider( scene::Actor *entity ) -> void;
        auto AddRigidBody( scene::Actor *entity ) -> void;
        auto RemoveEntityBody( entt::entity entity ) -> void;

        auto SetGravityBody( GravityBody body ) -> void;
        auto SetGravity( const core::float3 &gravity ) -> void;

        /** Whether bodies on two layers collide in this world, until it is built again or the
         * project's table changes.
         */
        auto SetLayersCollide( core::u32 a, core::u32 b, bool collide ) -> void;
        MKT_NODISCARD auto DoLayersCollide( core::u32 a, core::u32 b ) const -> bool;

        auto RestartContactNotifications() -> void;

        auto EndSoftBodyGrab() -> void;
        auto SetSoftBodyGrabTarget( const core::float3 &target ) -> void;
        auto ReadSoftBodyParticles( entt::entity entity, eastl::vector<SoftBodyParticle> &particles ) const -> void;

        /** Records every step from now on, until StopRecording, or until the scene stops.
         * @return False where the engine can't record.
         */
        auto StartRecording( const filesystem::Path &file ) -> bool;
        auto StopRecording() -> void;

        /** Shown instead of the scene's own bodies until it is replaced or taken away with null. */
        auto SetReplay( eastl::unique_ptr<PhysicsReplay> replay ) -> void;

        /** @param camera Relative to the world's origin, like the scene's cameras. */
        auto DrawPhysics( IPhysicsDebugRenderer &renderer, const PhysicsDebugDrawSettings &settings, const core::float3 &camera ) -> void;

        /** Only the vehicles, which are drawn over everything else. */
        auto DrawVehicles( IPhysicsDebugRenderer &renderer, const PhysicsDebugDrawSettings &settings ) const -> void;

        /** Every actor that is a running vehicle. */
        MKT_NODISCARD auto GetVehicles() const -> eastl::vector<entt::entity>;

        /** What the last step made of a vehicle; nothing for any other actor. */
        MKT_NODISCARD auto ReadVehicle( entt::entity entity ) const -> eastl::optional<PhysicsVehicleState>;

        /** The vehicle that an actor is, or is a part of; null for neither. */
        MKT_NODISCARD auto FindVehicle( core::u64 actor ) const -> entt::entity;

        // A character by itself, for a game that corrects what it did in the last steps.

        /** Puts a character back into a state it had. */
        auto SetCharacterState( entt::entity entity, const PhysicsCharacterState &state ) -> void;

        /** Moves only this character by one step, as its component says. */
        auto StepCharacter( entt::entity entity, core::f32 step ) -> void;

        /** Shows a character off its place, coming back over @p seconds. */
        auto SetCharacterOffset( entt::entity entity, const core::float3 &offset, core::f32 seconds ) -> void;

        /** Nothing while the actor is no running character. */
        MKT_NODISCARD auto ReadCharacterState( entt::entity entity ) const -> eastl::optional<PhysicsCharacterState>;

        /** Where the last step has left a body or a character: the scene shows it a little before that. */
        MKT_NODISCARD auto FindSimulatedPose( entt::entity entity ) const -> eastl::optional<PhysicsPose>;

        MKT_NODISCARD auto IsRecording() const -> bool;

        /** Bytes recorded so far. */
        MKT_NODISCARD auto GetRecordingSize() const -> core::usize;

        MKT_NODISCARD auto OpenRecording( const filesystem::Path &file, eastl::string &error ) const -> eastl::unique_ptr<PhysicsReplay>;
        MKT_NODISCARD auto GetReplay() const -> PhysicsReplay *;
        MKT_NODISCARD auto GetReplayView() -> PhysicsReplayView &;

        MKT_NODISCARD auto IsStepping() const -> bool;

        MKT_NODISCARD auto GetGravity() const -> core::float3;
        MKT_NODISCARD auto GetGravityBody() const -> GravityBody;

        MKT_NODISCARD auto GetContactEvents() -> eastl::vector<ContactEvent>;
        MKT_NODISCARD auto GetDroppedContactEventCount() const -> core::usize;

        MKT_NODISCARD auto GetBodyCount() const -> core::usize;
        MKT_NODISCARD auto GetColliderError( entt::entity entity ) const -> const char *;

        MKT_NODISCARD auto CastRay( const RayCast &ray, bool staticOnly = false ) const -> RayCastHit;
        /** The same, with @p filter choosing the bodies it may hit. */
        MKT_NODISCARD auto CastRay( const RayCast &ray, const PhysicsQueryFilter &filter ) const -> RayCastHit;

        /** The body of the actor with @p guid ( its TagComponent id ), or an empty id. */
        MKT_NODISCARD auto FindActorBody( core::u64 guid ) const -> PhysicsActorID;

        /** Where the joint on the actor with @p guid is on its free axis: a hinge's angle in
         * radians, a slider's offset or a distance joint's length in metres.
         * @return False while the joint is not simulated, or for joints without such an axis.
         */
        MKT_NODISCARD auto ReadJoint( core::u64 guid, core::f32 &position ) const -> bool;

        /** The joints that broke since the last call. */
        MKT_NODISCARD auto TakeBrokenJoints() -> eastl::vector<BrokenJoint>;

        /** Hits breakable things with the end of the current step. */
        auto AddDestruction( const DestructionBlast &blast ) -> void;

        /** What broke since the last synchronization. */
        MKT_NODISCARD auto GetDestructionEvents() const -> eastl::span<const DestructionEvent>;

        /** The pieces and bonds of a breakable actor as they are now, or null. */
        MKT_NODISCARD auto FindFractureGraph( entt::entity entity ) const -> const FractureGraph *;

        MKT_NODISCARD auto GetLoosePieceCount() const -> core::usize;

        /** Every static and kinematic body that is no trigger, and what still stands of breakable actors. */
        auto VisitStillBodies( const eastl::function<void( const StillBody & )> &visit ) const -> void;
        MKT_NODISCARD auto ReadStillBody( entt::entity entity ) const -> eastl::vector<StillShape>;

        MKT_NODISCARD auto IsSoftBodyGrabActive() const -> bool;
        MKT_NODISCARD auto BeginSoftBodyGrab( const SoftBodyHit &hit ) -> bool;
        MKT_NODISCARD auto PickSoftBody( const RayCast &ray ) const -> SoftBodyHit;

        /** The capabilities of the scene's world; components needing others are skipped. */
        MKT_NODISCARD auto GetCapabilities() const -> PhysicsCapabilityFlags;

        /** Whether this bridge's world is the one @p settings ask for ( dimension, and backend when
         * set ). A scene being loaded stores its settings before the physics system rebuilds the
         * world on the next update; until then the old world must not take the new actors.
         */
        MKT_NODISCARD auto Serves( const PhysicsSceneSettings &settings ) const -> bool;
        MKT_NODISCARD auto GetEngine() const -> IPhysicsEngine &;
        MKT_NODISCARD auto GetWorld() const -> IPhysicsWorld &;
        MKT_NODISCARD auto GetScene() const -> scene::World &;

        template<typename T>
        MKT_NODISCARD auto IsSupported() const -> bool {
            return IsComponentSupported<T>( GetCapabilities() );
        }

        ~PhysicsSceneBridge();

    private:
        // [Internal types]

        // Revisions of everything a primitive body is built from. Bodies whose inputs did not
        // change since the last synchronization are skipped.
        struct BodyInputs {
            core::u64 mTransform{};
            core::u64 mRigidBody{};
            core::u64 mCollider{};

            MKT_NODISCARD auto operator==( const BodyInputs & ) const -> bool = default;
        };

        // A rectangle of a height field's samples, the end excluded.
        struct HeightEdit {
            core::uint2 mFirst{};
            core::uint2 mEnd{};

            // The samples before the change: the edit means nothing to a shape made from others.
            eastl::shared_ptr<const eastl::vector<core::f32>> mBefore{};
        };

        struct BodyState {
            PhysicsActorID mActor{};

            // The shape, and what it was cooked from.
            ColliderShapeDescription mDescription{};
            ShapeHandle mShape{};
            asset::ModelHandle mModel{};// keeps the CPU geometry alive while mDescription points into it

            bool mShapeValid{};
            bool mCookingFailed{};

            bool mTrigger{};

            // Waiting for a background batch; the token names the batch.
            core::u64 mPendingBatch{};

            // Pose.
            core::double3 mPosition{};// pose last seen in or written to the scene
            core::quat mRotation{ 1, 0, 0, 0 };
            PhysicsPose mPreviousPose{}, mSimulatedPose{};// the last two steps, for presentation

            eastl::optional<BodyInputs> mInputs{};

            core::float3 mLinearVelocity{};
            core::float3 mAngularVelocity{};

            eastl::string mError{};

            // A kinematic body the scene moved: the pose it reaches over the next step.
            eastl::optional<PhysicsPose> mKinematicTarget{};
            bool mKinematicMoving{};// in mKinematicMoves, until a step without a target stops it

            core::u64 mHeightRevision{}, mLandscapeRevision{}, mHeightAssetID{};
            eastl::shared_ptr<const asset::Heightmap> mHeightmap{};
            graphics::TerrainHoleMapHandle mHoleMap{};
            eastl::shared_ptr<const eastl::vector<core::f32>> mHeightSamples{};

            // What the last change of the samples changed, and in which ones.
            HeightEdit mHeightEdit{};
        };

        /** What a joint is built on; changing any of it takes a new joint, where limits and
         * motors change in place.
         */
        struct JointAttachment {
            core::float3 mAnchorA{};
            core::float3 mAnchorB{};
            core::quat mRotationA{};
            core::quat mRotationB{};
            bool mCollideConnected{};

            MKT_NODISCARD auto operator==( const JointAttachment & ) const -> bool = default;
        };

        struct JointState {
            PhysicsJointID mJoint{};
            JointAttachment mAttachment{};

            // The bodies and joints it connects.
            PhysicsActorID mActorA{};
            PhysicsActorID mActorB{};
            PhysicsJointID mDependencyA{}, mDependencyB{};

            core::u64 mRevision{};
            entt::id_type mType{};
            eastl::string mError{};
        };

        struct BridgeState {
            eastl::vector<entt::entity> mSegments{};
            PhysicsChainID mChain{};
        };

        struct VehicleState {
            PhysicsActorID mChassis{};
            PhysicsVehicleID mVehicle{};
            scene::VehicleComponent mSettings{};
        };

        struct CharacterState {
            PhysicsCharacterID mCharacter{};
            core::u64 mRevision{};
            core::double3 mPosition{};// pose last seen in or written to the scene
            core::quat mRotation{ 1, 0, 0, 0 };

            // The scene transform as physics last left it. A different world revision means
            // someone else edited the transform since: a script, the editor or a moving parent.
            core::u64 mSceneRevision{};
            core::double3 mScenePosition{};
            PhysicsPose mPreviousPose{}, mSimulatedPose{};

            // Shown this far off its place, less and less.
            core::float3 mOffset{};
            core::f32 mOffsetSeconds{};
            core::f32 mOffsetLeft{};

            eastl::string mError{};
        };

        struct RagdollState {
            /** What it was made from; another one makes it again. */
            eastl::shared_ptr<const animation::AnimationRig> mRig{};
            core::u64 mAnimatorID{};
            core::f32 mScale{};

            // By part.
            eastl::vector<core::i32> mJoints{};
            eastl::vector<PhysicsRagdollPart> mParts{};
            eastl::vector<core::f32> mStrengths{};
            eastl::vector<core::f32> mRecoveries{};// per second
            /** Where the animation has the parts, now and a frame ago. */
            eastl::vector<PhysicsPose> mAnimated{};
            eastl::vector<PhysicsPose> mLastAnimated{};
            eastl::vector<PhysicsPose> mPreviousPoses{};
            eastl::vector<PhysicsPose> mSimulatedPoses{};

            /** Only while it is powered or limp. */
            PhysicsRagdollID mRagdoll{};
            /** The way it faces, in the first part's space. */
            core::float3 mFacing{};

            // Leaving the simulated pose for the animation.
            core::f32 mFade{};
            core::f32 mFadeSeconds{};

            eastl::string mError{};
        };

        struct SoftBodyState {
            PhysicsActorID mBody{};
            core::u64 mRevision{};
            bool mCloth{};

            // The simulated mesh.
            asset::ModelHandle mModel{};
            graphics::MeshRenderDataHandle mSource{};
            eastl::vector<core::u32> mVertexMap{};// render vertex -> simulated particle

            // Where the scene last placed it.
            core::float3 mScale{ 1 };
            core::double3 mPosition{};
            core::quat mRotation{ 1, 0, 0, 0 };

            eastl::string mError{};
        };

        /** The body of the pieces that hold together. */
        struct DestructibleBody {
            PhysicsActorID mActor{};
            PhysicsPose mPreviousPose{}, mSimulatedPose{};// of the actor's origin
            core::float3 mCenter{};                       // of mass, from there

            core::u32 mRevision{};// of the island it was made from
            bool mIsStatic{ true };

            // Loose pieces.
            core::u64 mNumber{};// rising with their age; 0 for the main part
            core::f32 mRest{};  // seconds they have been lying still
            core::f32 mSize{ 1.0f };
            bool mIsVanishing{};
        };

        /** What presses on a breakable actor, by what does. */
        struct DestructibleLoad {
            eastl::vector<FractureLoad> mLoads{};
            PhysicsActorID mSource{};
            bool mIsFresh{};
        };

        struct DestructibleBodies {
            // What it was made from; another one makes it again.
            eastl::shared_ptr<const asset::Fracture> mFracture{};
            FractureStrength mStrength{};
            core::float3 mScale{ 1.0f };
            scene::DestructibleAnchors mAnchors{};

            eastl::unique_ptr<FractureGraph> mGraph{};
            eastl::unique_ptr<StressSolver> mSolver{};
            eastl::vector<DestructibleBody> mBodies{};// by island
            core::u32 mMain{};                        // the island that the actor itself goes with

            // The actor's pose last seen in or written to the scene.
            core::double3 mPosition{};
            core::quat mRotation{ 1, 0, 0, 0 };

            bool mIsAnchored{};// whether what holds it was looked for
            ankerl::unordered_dense::set<core::u64> mHolders{};// breakable actors it stands on
            ankerl::unordered_dense::map<core::u64, DestructibleLoad> mLoads{};

            core::u32 mStateRevision{};// of the component's state that this is
            eastl::string mError{};
        };

        /** The collision shapes of pieces, shared by the actors with the same pieces in the same size. */
        struct FractureShapes {
            eastl::shared_ptr<const asset::Fracture> mFracture{};
            core::float3 mScale{ 1.0f };
            eastl::vector<ShapeHandle> mHulls{};
        };

        struct TerrainTiles {
            ColliderShapeDescription mDescription{};// the samples the tiles were cut from
            core::double3 mPosition{};
            core::quat mRotation{ 1, 0, 0, 0 };
            bool mTrigger{};
            bool mDirty{};// pose or source changed: rebuild the body at the next stream pass
            ankerl::unordered_dense::map<core::u32, ShapeHandle> mShapes{};// loaded tiles, null = no collision samples

            // The quads of a tile and the tiles along a side, when they were cut.
            core::u32 mQuads{};
            core::u32 mSide{};
        };

        /** New bodies cooked, created and prepared on a loader job, committed later
         * between steps. The job only touches this record and the thread-safe world calls.
         */
        struct BackgroundBatch {
            core::u64 mToken{};

            // What to add: one entry per entity.
            eastl::vector<entt::entity> mEntities{};
            eastl::vector<ColliderShapeDescription> mShapes{};
            eastl::vector<asset::ModelHandle> mModels{};
            eastl::vector<PhysicsActorDescription> mActors{};

            // What came out of it.
            eastl::vector<eastl::string> mErrors{};
            eastl::vector<PhysicsActorID> mIDs{};
            PhysicsActorBatch mBatch{};
            eastl::atomic<bool> mDone{};
        };

    private:
        // [Internal usage]
        auto ConnectObservers() -> void;
        auto DisconnectObservers() -> void;
        auto OnStructureChanged( entt::registry &registry, entt::entity entity ) -> void;

        auto ReadHeightField( entt::entity entity, ColliderShapeDescription &description ) -> void;

        /** The samples of a height field: a square of @p count, with none that collide past the source
         * and in its holes. */
        MKT_NODISCARD static auto ReadHeightSamples( const asset::Heightmap *heights, const graphics::TerrainHoleMap *holes, core::uint2 size, core::u32 count )
            -> eastl::vector<core::f32>;

        /** What differs between two sets of samples of the same count. */
        MKT_NODISCARD static auto FindHeightEdit( const eastl::shared_ptr<const eastl::vector<core::f32>> &before, const eastl::vector<core::f32> &after, core::u32 count ) -> HeightEdit;
        auto ReadColliderDescription( entt::entity entity, bool &trigger, eastl::vector<entt::entity> *ancestors = nullptr ) -> ColliderShapeDescription;

        /** The entity's 2D collider, if it has one; throws when the world is 3D. */
        auto ReadCollider2DDescription( entt::entity entity, ColliderShapeDescription &description, bool &trigger ) -> bool;
        auto ReadCompound( entt::entity entity, ColliderShapeDescription &description, eastl::vector<entt::entity> &ancestors ) -> void;
        auto ReadActorDescription( entt::entity entity, const core::double3 &position, const core::quat &rotation, bool trigger ) const -> PhysicsActorDescription;
        auto SynchronizeEntity( entt::entity entity, bool background ) -> void;
        auto SynchronizeBodyProperties( entt::entity entity, const core::double3 &position, const core::quat &rotation, bool trigger, bool shapeChanged ) -> void;
        auto DisableBody( entt::entity entity, const char *message ) -> void;
        auto ReleaseActor( PhysicsActorID actor ) -> void;
        auto ReadStillShapes( entt::entity entity, core::u32 depth, eastl::vector<StillShape> &shapes ) const -> void;
        auto AddPendingBodies() -> void;
        auto StartBackgroundBatch() -> void;
        auto FinishBackgroundBatches() -> void;
        auto WaitForBackgroundBatches() -> void;
        auto ApplyBuoyancy( core::f32 step ) -> void;
        auto ReadBodyPoses() -> void;

        // Joints and bridges ( PhysicsSceneBridgeJoints.cc ).
        auto SynchronizeJoints() -> void;
        auto SynchronizeLayers() -> void;
        auto BreakJoints( core::f32 step ) -> void;
        auto SynchronizeBridges() -> void;
        auto RemoveJoints( entt::entity body ) -> void;
        auto RemoveJoint( entt::entity entity ) -> void;
        auto RemoveBridges( entt::entity entity ) -> void;

        // Characters ( PhysicsSceneBridgeCharacters.cc ).
        auto SynchronizeCharacters() -> void;
        auto RemoveCharacter( entt::entity entity ) -> void;
        auto ApplyCharacterSceneEdit( CharacterState &state, const scene::TransformComponent &transform ) -> void;
        auto ApplyCharacterSceneEdits() -> void;
        auto RecordCharacterScenePoses( eastl::span<const entt::entity> entities ) -> void;
        auto MoveCharacters( core::f32 step ) -> void;
        auto MoveCharacter( entt::entity entity, CharacterState &state, core::f32 step ) -> void;
        auto ReadCharacter( entt::entity entity, CharacterState &state ) -> void;

        // Before each step: scene-moved kinematic bodies travel to their targets ( PhysicsSceneBridgeBodies.cc ).
        auto MoveKinematicBodies( core::f32 step ) -> void;
        auto ReadCharacters() -> void;

        // Vehicles ( PhysicsSceneBridgeVehicles.cc ).
        auto SynchronizeVehicles() -> void;
        auto RemoveVehicle( entt::entity entity ) -> void;
        auto UpdateVehicleWheels() -> void;

        // Soft bodies and cloth ( PhysicsSceneBridgeSoftBodies.cc ).
        auto SynchronizeSoftBodies() -> void;
        auto RemoveSoftBody( entt::entity entity ) -> void;
        auto PrepareSoftBodies() -> void;
        auto ReadSoftBodies() -> void;

        // Things that break ( PhysicsSceneBridgeDestruction.cc ).
        auto SynchronizeDestructibles() -> void;
        auto RemoveDestructible( entt::entity entity ) -> void;
        auto CreateDestructible( entt::entity entity, const scene::DestructibleComponent &component, const PhysicsPose &pose, const core::float3 &scale ) -> void;
        auto AnchorDestructibles() -> void;
        auto BreakDestructibles( core::f32 step ) -> void;
        auto StressDestructible( DestructibleBodies &state, core::f32 step ) -> void;
        auto SplitDestructible( entt::entity entity, DestructibleBodies &state, core::u32 island ) -> core::u32;
        auto UpdateDestructibleBody( entt::entity entity, DestructibleBodies &state, core::u32 island, const PhysicsActorState &before ) -> void;
        auto ReleaseDestructibleBody( DestructibleBody &body ) -> void;
        auto UpdateDebris( core::f32 step ) -> void;
        auto ReadDestructibles() -> void;
        auto PublishDestructible( entt::entity entity, DestructibleBodies &state ) -> void;
        auto PresentDestructibles( core::f32 blend, ankerl::unordered_dense::map<entt::entity, scene::TransformPose> &poses ) -> void;
        MKT_NODISCARD auto CookIsland( const DestructibleBodies &state, core::u32 island ) -> ShapeHandle;
        MKT_NODISCARD auto GetFractureShapes( const DestructibleBodies &state ) -> const FractureShapes &;

        // Ragdolls ( PhysicsSceneBridgeRagdolls.cc ).
        auto SynchronizeRagdolls() -> void;
        auto RemoveRagdoll( entt::entity entity ) -> void;
        auto DriveRagdolls( core::f32 step ) -> void;
        auto ReadRagdolls() -> void;
        auto UpdateRagdollPoses( core::f32 blend ) -> void;
        auto ReadAnimatedParts( entt::entity entity, RagdollState &state ) -> void;
        auto StartRagdoll( entt::entity entity, RagdollState &state ) -> void;
        auto StandUp( entt::entity entity, RagdollState &state, scene::RagdollComponent &component, core::f32 seconds ) -> void;
        MKT_NODISCARD auto CreateRagdollState( entt::entity entity, animation::Animator &animator ) const -> RagdollState;

        auto StreamTerrainTiles() -> void;
        auto FlagTerrainModeChanges() -> void;
        auto SynchronizeTerrainTiles( entt::entity entity, const ColliderShapeDescription &description,
            const core::double3 &position, const core::quat &rotation, bool trigger ) -> void;

        /** Logs, once per component type, a component the world cannot simulate. */
        auto ReportUnsupported( const char *component, PhysicsCapabilityFlags needed ) -> void;

        template<typename T>
        auto CheckSupported( const char *component ) -> bool {
            if ( IsSupported<T>() ) {
                return true;
            }

            ReportUnsupported( component, GetComponentCapability<T>() );

            return false;
        }

        auto SetEntityWorldPose( entt::entity entity, const core::double3 &position, const core::quat &rotation, const core::float3 &scale = core::float3{ 1 } ) -> void;

        // Bodies ( PhysicsSceneBridgeBodies.cc ).
        MKT_NODISCARD auto ReadBodyInputs( entt::entity entity ) const -> eastl::optional<BodyInputs>;
        MKT_NODISCARD auto IsBodyCurrent( entt::entity entity ) const -> bool;

        // Terrain tiles ( PhysicsSceneBridgeTerrain.cc ).
        MKT_NODISCARD auto IsTerrainStreaming() const -> bool;

        MKT_NODISCARD auto FindEntity( core::u64 guid ) const -> entt::entity;
        MKT_NODISCARD auto FindEntityActor( core::u64 guid ) const -> PhysicsActorID;

        // Positions relative to the world's origin <-> absolute.
        MKT_NODISCARD auto ToRelative( const core::double3 &position ) const -> core::float3;
        MKT_NODISCARD auto ToAbsolute( const core::float3 &position ) const -> core::double3;
        MKT_NODISCARD auto ToRelativeMatrix( const PhysicsPose &pose ) const -> core::float4x4;

    private:
        scene::World &mScene;
        IPhysicsEngine &mEngine;
        eastl::unique_ptr<IPhysicsWorld> mWorld{};

        PhysicsJointSimulation *mJointSimulation{};
        PhysicsCharacterSimulation *mCharacterSimulation{};
        PhysicsRagdollSimulation *mRagdollSimulation{};
        PhysicsVehicleSimulation *mVehicleSimulation{};
        PhysicsSoftBodySimulation *mSoftBodySimulation{};
        PhysicsBuoyancy *mBuoyancy{};
        PhysicsDestruction *mDestruction{};
        PhysicsDebugDraw *mDebugDraw{};
        PhysicsRecording *mRecording{};

        // What is being recorded, and what is played back.
        filesystem::Path mRecordingFile{};
        eastl::unique_ptr<PhysicsReplay> mReplay{};
        PhysicsReplayView mReplayView{};

        GravityBody mGravityBody{ GravityBody::eEarth };
        // Which layers collide: the project's table when it was last looked at, and this world's.
        scene::LayerCollisions mProjectCollisions{};
        scene::LayerCollisions mCollisions{};
        core::u64 mContactListenersRevision{}; /**< World::GetContactListenersRevision as the simulation knows them */

        core::f32 mStepDelta{};// the step between StartStep and FinishStep

        // Bodies.
        ankerl::unordered_dense::map<entt::entity, BodyState> mEntityBodies{};
        eastl::vector<entt::entity> mKinematicMoves{};

        // Everything else the bridge keeps in the simulation, by entity.
        ankerl::unordered_dense::map<entt::entity, JointState> mJoints{};
        eastl::vector<BrokenJoint> mBrokenJoints{};
        ankerl::unordered_dense::map<entt::entity, BridgeState> mBridges{};
        ankerl::unordered_dense::map<entt::entity, CharacterState> mCharacters{};
        ankerl::unordered_dense::map<entt::entity, RagdollState> mRagdolls{};
        ankerl::unordered_dense::map<entt::entity, VehicleState> mVehicles{};
        ankerl::unordered_dense::map<entt::entity, SoftBodyState> mSoftBodies{};
        ankerl::unordered_dense::map<entt::entity, TerrainTiles> mTerrainTiles{};

        // Things that break.
        ankerl::unordered_dense::map<entt::entity, DestructibleBodies> mDestructibles{};
        ankerl::unordered_dense::map<core::u64, entt::entity> mDestructibleActors{};// by body
        eastl::vector<FractureShapes> mFractureShapes{};
        eastl::vector<DestructionBlast> mBlasts{};
        eastl::vector<DestructionEvent> mDestructionEvents{};
        core::u64 mNextLooseNumber{ 1 };

        eastl::set<entt::entity> mCompoundMembers{};

        // Entities that gained or lost a component bodies are built from since the last
        // synchronization; revisions alone cannot tell a replaced component from an edited one.
        ankerl::unordered_dense::set<entt::entity> mStructureChanges{};

        // After one full pass, only entities whose physics components were added or removed,
        // entities that already have a body and entities leaving a compound are examined.
        bool mFullSynchronize{ true };

        // Bodies created by this synchronization, by activation: inserted together.
        eastl::vector<PhysicsActorID> mPendingMovingBodies{};
        eastl::vector<PhysicsActorID> mPendingStaticBodies{};

        // New bodies gathered for a loader job, and the jobs in flight.
        eastl::shared_ptr<BackgroundBatch> mStagingBatch{};
        eastl::vector<eastl::shared_ptr<BackgroundBatch>> mBackgroundBatches{};
        core::u64 mNextBatchToken{ 1 };

        // Component types already reported as unsupported.
        eastl::set<eastl::string> mReportedUnsupported{};
    };
}// namespace mikoto::physics

#endif// MIKOTO_PHYSICS_PHYSICS_SCENE_BRIDGE_HH
