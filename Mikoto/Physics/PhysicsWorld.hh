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

#ifndef MIKOTO_PHYSICS_PHYSICS_WORLD_HH
#define MIKOTO_PHYSICS_PHYSICS_WORLD_HH

#include <set>

#include <ankerl/unordered_dense.h>

#include <EASTL/atomic.h>
#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <entt/entity/entity.hpp>

#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Character/Character.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Constraints/SixDOFConstraint.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/SoftBody/SoftBodyMotionProperties.h>
#include <Jolt/Physics/SoftBody/SoftBodySharedSettings.h>
#include <Jolt/Physics/Vehicle/VehicleConstraint.h>

#include <Core/Core.hh>
#include <Core/Service.hh>
#include <Core/Types.hh>

#include <Physics/CollisionLayers.hh>
#include <Physics/ContactEvents.hh>
#include <Physics/RayCast.hh>
#include <Physics/Shape.hh>

#include <Scene/Component.hh>

// The Jolt headers don't include Jolt.h. Always include Jolt.h before including any other Jolt header.
// You can use Jolt.h in your precompiled header to speed up compilation.

namespace JPH {
    class DebugRenderer;
}

namespace mikoto::scene {
    class World;
}

namespace mikoto::physics {

    struct SoftBodyHit {
        entt::entity mEntity{ entt::null };
        core::u32 mParticle{};
        core::float3 mPosition{};
    };

    struct SoftBodyParticle {
        core::float3 mPosition{};
        bool mPinned{};
    };

    struct PhysicsDebugDrawSettings {
        bool mEnabled{ false };
        bool mSelectedOnly{ false };
        core::u64 mSelectedEntity{};
        bool mShapes{ true };
        bool mBoundingBoxes{ false };
        bool mBodyAxes{ false };
        bool mCenterOfMass{ false };
        bool mVelocities{ false };
        bool mConstraints{ false };
        bool mConstraintLimits{ false };
        bool mConstraintFrames{ false };
        bool mShowThroughGeometry{ false };
        float mLineWidth{ 1.0f };
    };

    struct PhysicsWorldCreateInfo {
        scene::World *mScene{ nullptr };
        core::float3 mGravity{ 0.0f, -9.81f, 0.0f };
    };

    // Owns the simulation and reconciles its bodies with one scene. The world's physics
    // system (PhysicsWorldSystem) owns it, synchronizes it once per world update and
    // advances it in fixed steps.
    class PhysicsWorld final : public core::IService {
    public:
        explicit PhysicsWorld( const PhysicsWorldCreateInfo &scene );

        ~PhysicsWorld() override;

        auto Initialize() -> void override;
        auto Shutdown() -> void override;

        /** Advances the simulation by one fixed step and writes the poses back. Cloth takes
         * extra collision steps inside it. Call Synchronize first.
         */
        auto Step( core::f32 step ) -> void;

        auto Synchronize() -> void;

        /** Writes rigid body poses back to the scene, blended between the last two steps.
         * @param alpha Fraction of a step the world is past the latest step, in [0, 1].
         */
        auto Present( core::f32 alpha ) -> void;
        
        auto AddRigidBody( scene::Actor *entity ) -> void;
        auto AddCollider( scene::Actor *entity ) -> void;
        
        auto RemoveRigidBody( scene::Actor *entity ) -> void;
        auto RemoveColliderBody( scene::Actor *entity ) -> void;
        auto RemoveEntityBody( entt::entity entity ) -> void;

        auto ClearBodies() -> void;

        auto SetGravity( const core::float3& gravity ) -> void;
        auto SetGravityBody( GravityBody body ) -> void;

        auto SetSoftBodyGrabTarget( const core::float3& target ) -> void;

        auto EndSoftBodyGrab() -> void;
        auto RestartContactNotifications() -> void;
        auto DrawPhysics( JPH::DebugRenderer* renderer, const PhysicsDebugDrawSettings&settings ) -> void;
        
        auto ReadSoftBodyParticles( entt::entity entity, eastl::vector<SoftBodyParticle> &particles ) const -> void;
        
        MKT_NODISCARD auto BeginSoftBodyGrab( const SoftBodyHit &hit ) -> bool;

        MKT_NODISCARD auto GetScene() const -> scene::World *;
        MKT_NODISCARD auto GetBodyCount() const -> core::usize;
        MKT_NODISCARD auto GetGravityBody() const -> GravityBody;
        MKT_NODISCARD auto GetGravity() const -> const core::float3 &;
        MKT_NODISCARD auto GetContactEvents() -> eastl::vector<ContactEvent>;
        MKT_NODISCARD auto GetDroppedContactEventCount() const -> core::usize;
        MKT_NODISCARD auto GetColliderError( entt::entity entity ) const -> const char *;

        MKT_NODISCARD auto IsSoftBodyGrabActive() const -> bool;
        MKT_NODISCARD auto PickSoftBody( const RayCast &ray ) const -> SoftBodyHit;
        MKT_NODISCARD auto CastRay( const RayCast &ray, bool staticOnly = false ) const -> RayCastHit;

        MKT_NODISCARD static auto GetGravityFor( GravityBody body ) -> core::float3;
        MKT_NODISCARD static auto Create( const PhysicsWorldCreateInfo &spec ) -> eastl::unique_ptr<PhysicsWorld>;

    private:
        struct SimulationInfo;

        // Applies cloth aerodynamics before every internal Jolt step; registered once.
        class ClothWindListener;

    private:
        auto PostUpdate() -> void;

        auto ConnectObservers() -> void;
        auto DisconnectObservers() -> void;
        auto OnStructureChanged( entt::registry &registry, entt::entity entity ) -> void;
        auto PostUpdateCharacters() -> void;
        auto PostUpdateSoftBodies() -> void;

        auto ReportUpdateErrors( JPH::EPhysicsUpdateError errors ) -> void;

        auto SetEntityWorldPose( entt::entity entity, const core::float3 &position, const core::quat &rotation, const core::float3 &scale = core::float3{ 1 } ) -> void;

        auto ReadHeightField( entt::entity entity, ColliderShapeDescription &description ) -> void;
        auto ReadColliderDescription( entt::entity entity, bool &trigger, eastl::vector<entt::entity>* ancestors = nullptr ) -> ColliderShapeDescription;
        auto ReadCompound( entt::entity entity, ColliderShapeDescription &description, eastl::vector<entt::entity> &ancestors ) -> void;
        
        auto DisableBody( entt::entity entity, const char *message ) -> void;
        
        auto SynchronizeJoints() -> void;
        auto SynchronizeBridges() -> void;
        auto SynchronizeVehicles() -> void;
        auto SynchronizeRagdolls() -> void;
        auto SynchronizeSoftBodies() -> void;
        auto SynchronizeCharacters() -> void;
        auto RecordCharacterScenePoses( eastl::span<const entt::entity> entities ) -> void;
        auto SynchronizeEntity( entt::entity entity ) -> void;
        auto SynchronizeBodyProperties( entt::entity entity, const core::float3 &position, const core::quat &rotation, bool trigger, bool shapeChanged ) -> void;
        
        auto UpdateVehicleWheels() -> void;
        auto RemoveVehicle( entt::entity entity ) -> void;
        auto UpdateVehicleInputs( entt::entity entity, const scene::VehicleComponent &settings ) -> void;
        auto CreateSixDofVehicle( entt::entity entity, JPH::Body &chassis, const scene::VehicleComponent &settings ) -> void;

        auto RemoveJoints( entt::entity body ) -> void;
        auto RemoveJoint( entt::entity entity ) -> void;
        auto RemoveBridges( entt::entity entity ) -> void;
        auto RemoveSoftBody( entt::entity entity ) -> void;
        auto RemoveCharacter( entt::entity entity ) -> void;
        
        // Publishes each ragdoll's skeleton pose from its bodies, blended between the last
        // two steps like rigid bodies ( @p blend as in Present ).
        auto UpdateRagdollPoses( core::f32 blend ) -> void;
        auto UpdateCharacters( core::f32 timeStep ) -> void;
        auto UpdateSoftBodyGrab( core::f32 timeStep ) -> void;

        auto ApplyBuoyancy( core::f32 timeStep ) -> void;
        auto ApplyClothAerodynamics( core::f32 dt ) -> void;

        // Jolt body IDs are the identity: the component keeps the packed index and sequence.
        MKT_NODISCARD auto GetJoltBody( JPH::BodyID id ) const -> JPH::Body*;
        MKT_NODISCARD auto GetJoltBody( core::u64 handle ) const -> JPH::Body*;
        MKT_NODISCARD static auto ToBodyHandle( JPH::BodyID id ) -> core::u64;
        MKT_NODISCARD auto FindEntityBody( core::u64 guid ) -> JPH::Body*;

        static auto ApplyClothWind( JPH::SoftBodyMotionProperties &motion, eastl::vector<core::float4> &forces, const scene::WindField &field, const core::float4x4 &localToWorld, const core::float3 &authoredWind, core::f32 drag, core::f32 lift, core::f32 gust, core::f32 dt ) -> void;

    private:
        struct RagdollBinding {
            core::u64 mEntityID{};
            core::i32 mJoint{};
            core::float4x4 mBodyToJoint{ 1 };
        };

        struct RagdollState {
            core::u64 mRevision{}, mAnimatorID{};
            asset::AssetHandle<asset::Skeleton> mSkeleton{};
            eastl::vector<RagdollBinding> mBindings{};
            eastl::vector<core::float4x4> mAnimationPose{}, mPhysicsPose{};
            eastl::string mError{};
        };

        struct SoftBodyState {
            JPH::Body *mBody{};
            JPH::Ref<JPH::SoftBodySharedSettings> mSettings{};
            core::u64 mRevision{};
            bool mCloth{};
            asset::ModelHandle mModel{};
            renderer::MeshRenderDataHandle mSource{};
            core::Ref<renderer::MeshRenderData> mDeformed{};
            eastl::vector<core::u32> mVertexMap{};
            eastl::vector<core::float3> mPositions{};
            eastl::vector<core::float4> mWindForces{};
            core::float3 mScale{ 1 }, mPosition{};
            core::quat mRotation{ 1, 0, 0, 0 };
            eastl::string mError{};
        };

        struct SoftBodyGrab {
            JPH::BodyID mBody{};
            core::u32 mParticle{};
            core::f32 mInverseMass{};
            core::float3 mTarget{};
        } mSoftBodyGrab{};

        struct BodyPose {
            core::float3 mPosition{};
            core::quat mRotation{ 1, 0, 0, 0 };

            auto operator==( const BodyPose & ) const -> bool = default;
        };

        struct CharacterState {
            JPH::Ref<JPH::Character> mRigid{};
            JPH::Ref<JPH::CharacterVirtual> mVirtual{};
            eastl::vector<ContactEvent> mContacts{};
            core::u64 mRevision{};
            core::float3 mPosition{};// Pose last seen in or written to the scene.
            core::quat mRotation{ 1, 0, 0, 0 };
            // The scene transform as physics last left it. A different world revision means
            // someone else edited the transform since: a script, the editor or a moving parent.
            core::u64 mSceneRevision{};
            core::float3 mScenePosition{};
            BodyPose mPreviousPose{}, mSimulatedPose{};// The last two steps, for presentation.
            eastl::string mError{};
        };

        auto ApplyCharacterSceneEdit( CharacterState &state, const core::float3 &position, const core::quat &rotation ) -> void;

        struct JointState {
            JPH::Ref<JPH::TwoBodyConstraint> mConstraint{};
            JPH::Body *mBodyA{};
            JPH::Body *mBodyB{};
            core::u64 mRevision{};
            entt::id_type mType{};
            JPH::Ref<JPH::Constraint> mDependencyA{}, mDependencyB{};
            eastl::string mError{};
        };

        struct BridgeState {
            eastl::vector<entt::entity> mSegments{};
            eastl::vector<JPH::Ref<JPH::Constraint>> mConstraints{};
        };

        struct VehicleState {
            JPH::Body *mChassis{};
            JPH::Ref<JPH::VehicleConstraint> mConstraint{};
            eastl::vector<JPH::BodyID> mWheelBodies{};
            eastl::vector<JPH::Ref<JPH::SixDOFConstraint>> mWheelConstraints{};
            JPH::CollisionGroup mOriginalCollisionGroup{};
            scene::VehicleComponent mSettings{};
        };


        // Revisions of everything a primitive body is built from. Bodies whose inputs did not
        // change since the last synchronization are skipped.
        struct BodyInputs {
            core::u64 mTransform{};
            core::u64 mRigidBody{};
            core::u64 mCollider{};

            auto operator==( const BodyInputs & ) const -> bool = default;
        };

        MKT_NODISCARD auto ReadBodyInputs( entt::entity entity ) const -> eastl::optional<BodyInputs>;
        MKT_NODISCARD auto IsBodyCurrent( entt::entity entity ) const -> bool;

        struct BodyState {
            JPH::BodyID mBodyID{};
            ColliderShapeDescription mDescription{};
            ShapeHandle mShape{};
            asset::ModelHandle mModel{};// Keeps immutable CPU geometry alive while its mDescription description is cached.
            bool mShapeValid{};
            bool mCookingFailed{};
            bool mTrigger{};
            core::float3 mPosition{};// Pose last seen in or written to the scene.
            core::quat mRotation{ 1, 0, 0, 0 };
            BodyPose mPreviousPose{}, mSimulatedPose{};// The last two steps, for presentation.
            eastl::optional<BodyInputs> mInputs{};
            core::float3 mLinearVelocity{};
            core::float3 mAngularVelocity{};
            std::string mError{};
            core::u64 mHeightRevision{}, mLandscapeRevision{}, mHeightAssetID{};
            eastl::shared_ptr<const asset::Heightmap> mHeightmap{};
            eastl::shared_ptr<const eastl::vector<core::f32>> mHeightSamples{};
        };

    private:
        MKT_NODISCARD static auto GetQuatF( const JPH::Quat &jphQuat ) -> core::quat;
        MKT_NODISCARD static auto GetFloat3F( const JPH::Vec3 &jphVec3 ) -> core::float3;
        MKT_NODISCARD static auto GetFloat4x4F( const JPH::RMat44 &jphMat ) -> core::float4x4;

        MKT_NODISCARD static auto GetQuatF( const core::quat &q ) -> JPH::Quat;
        MKT_NODISCARD static auto GetFloat3F( const core::float3 &vec3GLM ) -> JPH::Vec3;
        MKT_NODISCARD static auto GetQuatF( const core::float3 &vec3EulerAnglesGLM ) -> JPH::Quat;

    private:
        scene::World *mScene{};
        eastl::unique_ptr<SimulationInfo> mSimulationInfo{};
        eastl::unique_ptr<ClothWindListener> mClothWindListener{};

        GravityBody mGravityBody{ GravityBody::eEarth };
        core::float3 mGravity{ GetGravityFor( GravityBody::eEarth ) };
        JPH::EPhysicsUpdateError mReportedUpdateErrors{ JPH::EPhysicsUpdateError::None };

        JPH::CharacterVsCharacterCollisionSimple mCharacterCollisions{};
        ankerl::unordered_dense::map<entt::entity, CharacterState> mCharacters{};

        scene::WindField mClothWindField{};
        ankerl::unordered_dense::map<entt::entity, JointState> mJoints{};
        ankerl::unordered_dense::map<entt::entity, BridgeState> mBridges{};
        ankerl::unordered_dense::map<entt::entity, RagdollState> mRagdolls{};
        ankerl::unordered_dense::map<entt::entity, VehicleState> mVehicles{};
        ankerl::unordered_dense::map<entt::entity, SoftBodyState> mSoftBodies{};

        ankerl::unordered_dense::map<entt::entity, BodyState> mEntityBodies{};
        std::set<entt::entity> mCompoundMembers{};

        // Entities that gained or lost a component bodies are built from since the last
        // synchronization; revisions alone cannot tell a replaced component from an edited one.
        ankerl::unordered_dense::set<entt::entity> mStructureChanges{};
    };
}// namespace mikoto::physics

#endif// MIKOTO_PHYSICS_PHYSICS_WORLD_HH
