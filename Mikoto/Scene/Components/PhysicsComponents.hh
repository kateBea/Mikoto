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

#ifndef MIKOTO_SCENE_COMPONENTS_PHYSICS_COMPONENTS_HH
#define MIKOTO_SCENE_COMPONENTS_PHYSICS_COMPONENTS_HH

#include <array>
#include <string>

#include <EASTL/optional.h>
#include <EASTL/array.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/compatibility.hpp>
#include <glm/gtx/quaternion.hpp>

#include <Assets/AssetSkeleton.hh>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Physics/Shape.hh>

namespace mikoto::scene {
    class World;

    /** What a vehicle drives on. */
    enum class VehicleType {
        eWheeled,
        eMotorcycle,
        eTracked,
        eSixDof
    };

    /** Chassis-local wheel and suspension settings, in metres and radians. */
    struct VehicleWheelDescription {
        core::float3 mPosition{};
        core::float3 mSuspensionDirection{ 0.0f, -1.0f, 0.0f };

        core::f32 mRadius{ 0.35f };
        core::f32 mWidth{ 0.22f };

        // Suspension.
        core::f32 mSuspensionMin{ 0.15f };
        core::f32 mSuspensionMax{ 0.45f };
        core::f32 mSuspensionFrequency{ 2.0f };
        core::f32 mSuspensionDamping{ 0.7f };

        core::f32 mMaxSteerAngle{ 0.5235988f };
        core::f32 mMaxBrakeTorque{ 1500.0f };
        core::f32 mMaxHandBrakeTorque{ 4000.0f };

        bool mDriven{ true };
        bool mSteered{};
        auto operator==( const VehicleWheelDescription & ) const -> bool = default;
    };

    /** Vehicle chassis configuration in meters, with +Y up and +Z forward.
     * Attach beside a dynamic rigid body and a non-trigger collider. Keep the
     * chassis at unit world scale; scale imported body visuals as children.
     */
    struct VehicleComponent {
    public:
        explicit VehicleComponent() = default;

        VehicleComponent( const VehicleComponent &other ) = default;
        VehicleComponent( VehicleComponent &&other ) = default;

        auto operator=( const VehicleComponent &other ) -> VehicleComponent & = default;
        auto operator=( VehicleComponent &&other ) -> VehicleComponent & = default;

        /** An empty wheel list selects the corresponding Jolt sample's wheel layout. */
        auto SetVehicleType( VehicleType type ) -> void;
        auto SetWheelDescriptions( const eastl::vector<VehicleWheelDescription> &wheels ) -> void;

        /** Reject invalid authoring data before it reaches the physics solver. */
        MKT_NODISCARD auto IsValid() const -> bool;

        /** Runtime controls do not require recreating the constraint. */
        MKT_NODISCARD auto HasSameSettings( const VehicleComponent &other ) const -> bool;
        MKT_NODISCARD auto GetVehicleType() const -> VehicleType;
        MKT_NODISCARD auto GetWheelDescriptions() const -> const eastl::vector<VehicleWheelDescription> &;

        ~VehicleComponent() = default;

    public:
        // Chassis and wheels.
        core::f32 mHalfTrack{ 0.85f };
        core::f32 mHalfWheelbase{ 1.35f };
        core::f32 mWheelRadius{ 0.35f };
        core::f32 mWheelWidth{ 0.22f };

        // Suspension.
        core::f32 mSuspensionMin{ 0.15f };
        core::f32 mSuspensionMax{ 0.45f };

        core::f32 mMaxSteerDegrees{ 30.0f };
        core::f32 mEngineTorque{ 500.0f };
        /** Suspension attachment and mass offsets are relative to the chassis origin. */
        core::f32 mWheelAnchorHeight{};
        core::f32 mCenterOfMassOffsetY{};
        core::f32 mSuspensionFrequency{ 2.0f };
        core::f32 mSuspensionDamping{ 0.7f };
        core::f32 mMaxPitchRollDegrees{ 180.0f };
        /** Tire grip multiplier; Jolt's sample uses 10 to preserve its original tuning. */
        core::f32 mLongitudinalImpulseScale{ 1.0f };
        bool mFourWheelDrive{ true };
        bool mCylinderWheelCast{};

        /** Transient inputs; throttle/steer are [-1, 1], brakes are [0, 1]. */
        core::f32 mThrottle{};
        core::f32 mSteer{};
        core::f32 mBrake{};
        core::f32 mHandBrake{};

    private:
        VehicleType mVehicleType{ VehicleType::eWheeled };
        eastl::vector<VehicleWheelDescription> mWheelDescriptions{};
    };

    /** Ordered box plank in a suspension bridge. Siblings under the same parent
     * are joined at both deck edges; end planks should have static rigid bodies.
     */
    struct BridgeSegmentComponent {
        core::u32 mIndex{};
    };

    /** Bind a direct child of a vehicle to a simulated wheel. No second body is
     * needed. Indices follow the vehicle's authored wheel list or sample layout. Visual correction
     * holds mesh normalization, rotation and scale independently of suspension.
     */
    struct VehicleWheelComponent {
        core::u32 mIndex{};
        core::float4x4 mVisualCorrection{ 1.0f };
        /** Calipers follow suspension and steering without rotating with the tire. */
        bool mFollowSpin{ true };
    };

    /** Lets physics move the actor, or lets the actor push others. */
    class RigidBodyComponent : public core::RevisionTracked {
    public:
        /** Whether a body stays, is moved by code, or moves by forces. */
        enum class BodyType {
            eStatic,
            eKinematic,
            eDynamic
        };

        explicit RigidBodyComponent() = default;

        explicit RigidBodyComponent( const core::u64 bodyID );

        RigidBodyComponent( const RigidBodyComponent &other );
        RigidBodyComponent( RigidBodyComponent && ) noexcept = default;

        auto operator=( const RigidBodyComponent &other ) -> RigidBodyComponent &;

        auto operator=( RigidBodyComponent && ) noexcept -> RigidBodyComponent & = default;

        auto SetMass( const float mass ) -> void;

        auto SetBodyType( const BodyType type ) -> void;
        auto SetFriction( const float friction ) -> void;
        auto SetUseGravity( const bool enabled ) -> void;

        /** Keeps the body from turning ( Unity's Rigidbody2D.freezeRotation ): characters stay
         * upright. Box2D honours it; 3D backends do not yet ( pending.md ).
         */
        auto SetFreezeRotation( bool value ) -> void;

        auto SetLinearVelocity( float x, float y, float z ) -> void;

        auto SetLinearVelocity( const core::float3 &velocity ) -> void;

        auto SetAngularVelocity( float x, float y, float z ) -> void;

        auto SetAngularVelocity( const core::float3 &velocity ) -> void;

        auto SetBodyID( const core::u64 bodyID ) -> void;

        auto SetRestitution( float value ) -> void;

        auto RemoveBodyID() -> void;

        MKT_NODISCARD auto GetMass() const -> float;

        MKT_NODISCARD auto IsRotationFrozen() const -> bool;

        MKT_NODISCARD auto GetFriction() const -> float;

        MKT_NODISCARD auto UseGravity() const -> bool;

        MKT_NODISCARD auto IsDynamic() const -> bool;
        MKT_NODISCARD auto GetBodyType() const -> BodyType;
        MKT_NODISCARD auto IsBodyType( const BodyType type ) const -> bool;

        MKT_NODISCARD auto IsValidBodyID() const -> bool;
        MKT_NODISCARD auto GetBodyID() const -> core::u64;

        MKT_NODISCARD auto GetLinearVelocity() const -> core::float3;
        MKT_NODISCARD auto GetAngularVelocity() const -> core::float3;

        MKT_NODISCARD auto GetRestitution() const -> float;

        /** In kilograms. */
        MKT_NODISCARD auto static GetMinBodyMass() -> float;
        MKT_NODISCARD auto static GetMaxBodyMass() -> float;

        ~RigidBodyComponent() = default;

    private:
        float mMass{ 1.0f };
        float mRestitution{ 0.01f };
        float mFriction{ 1.0f };
        bool mUseGravity{ true };
        bool mFreezeRotation{};
        BodyType mBodyType{ BodyType::eKinematic };

        core::float3 mLinearVelocity{};
        core::float3 mAngularVelocity{ 0.0f, 0.0f, 0.0f };

        core::u64 mBodyID{};
        bool mIsValidBody{ false };
    };

    /** Collides with the actor's own mesh, or with its convex hull. */
    class MeshColliderComponent {
    public:
        explicit MeshColliderComponent() = default;

        MeshColliderComponent( const MeshColliderComponent &other ) = default;
        MeshColliderComponent( MeshColliderComponent &&other ) = default;

        auto operator=( const MeshColliderComponent &other ) -> MeshColliderComponent & = default;
        auto operator=( MeshColliderComponent &&other ) -> MeshColliderComponent & = default;

        auto SetConvex( bool value ) -> void;

        /**
         * Updates the local collider offset.
         * @param offset Offset from the entity origin. */
        auto SetOffset( const core::float3 &offset ) -> void;

        /**
         * Updates trigger behaviour.
         * @param value True to make the collider a trigger. */
        auto SetTrigger( const bool value ) -> void;

        /** Convex hulls support moving bodies. Triangle meshes are static only. */
        MKT_NODISCARD auto IsConvex() const -> bool;

        /**
         * Returns the local collider offset.
         * @returns Offset from the entity origin. */
        MKT_NODISCARD auto GetOffset() const -> const core::float3 &;

        /**
         * Returns whether the shape emits overlap events without physical response.
         * @returns Trigger state. */
        MKT_NODISCARD auto IsTrigger() const -> bool;

        /**
         * Returns the concrete collider kind.
         * @returns Mesh collider type. */
        MKT_NODISCARD static auto GetColliderType() -> physics::ColliderType;

        ~MeshColliderComponent() = default;

    private:
        core::float3 mOffset{};
        bool mIsTrigger{ false };
        bool mConvex{ true };
    };

    /** A capsule to collide with. */
    class CapsuleColliderComponent : public core::RevisionTracked {
    public:
        explicit CapsuleColliderComponent() = default;

        CapsuleColliderComponent( const CapsuleColliderComponent &other ) = default;
        CapsuleColliderComponent( CapsuleColliderComponent &&other ) = default;

        auto operator=( const CapsuleColliderComponent &other ) -> CapsuleColliderComponent & = default;
        auto operator=( CapsuleColliderComponent &&other ) -> CapsuleColliderComponent & = default;

        /** Sets the radius of the capsule hemispheres. @param radius New non-negative radius. */
        auto SetRadius( const core::f32 radius ) -> void;
        /** Sets half the height of the cylindrical capsule section. @param height New non-negative half-height. */
        auto SetHalfHeight( const core::f32 height ) -> void;
        /** Updates the local collider offset. @param offset Offset from the entity origin. */
        auto SetOffset( const core::float3 &offset ) -> void;
        /** Updates trigger behaviour. @param value True to make the collider a trigger. */
        auto SetTrigger( const bool value ) -> void;

        /** Returns the radius of the capsule hemispheres. @returns Non-negative radius. */
        MKT_NODISCARD auto GetRadius() const -> core::f32;
        /** Returns half the height of the cylindrical capsule section. @returns Half-height. */
        MKT_NODISCARD auto GetHalfHeight() const -> core::f32;
        /** Returns the local collider offset. @returns Offset from the entity origin. */
        MKT_NODISCARD auto GetOffset() const -> const core::float3 &;
        /** Returns whether the shape is a trigger. @returns Trigger state. */
        MKT_NODISCARD auto IsTrigger() const -> bool;

        /** Returns the concrete collider kind. @returns Capsule collider type. */
        MKT_NODISCARD static auto GetColliderType() -> physics::ColliderType;

        ~CapsuleColliderComponent() = default;

    private:
        core::f32 mRadius{ 0.5f };
        core::f32 mHalfHeight{ 0.5f };
        core::float3 mOffset{};
        bool mIsTrigger{};
    };

    /** A sphere to collide with. */
    class SphereColliderComponent : public core::RevisionTracked {
    public:
        explicit SphereColliderComponent() = default;

        SphereColliderComponent( const SphereColliderComponent &other ) = default;
        SphereColliderComponent( SphereColliderComponent &&other ) = default;

        auto operator=( const SphereColliderComponent &other ) -> SphereColliderComponent & = default;
        auto operator=( SphereColliderComponent &&other ) -> SphereColliderComponent & = default;

        /** Sets the sphere radius. @param radius New non-negative radius. */
        auto SetRadius( const core::f32 radius ) -> void;
        /** Updates the local collider offset. @param offset Offset from the entity origin. */
        auto SetOffset( const core::float3 &offset ) -> void;
        /** Updates trigger behaviour. @param value True to make the collider a trigger. */
        auto SetTrigger( const bool value ) -> void;

        /** Returns the sphere radius. @returns Non-negative radius. */
        MKT_NODISCARD auto GetRadius() const -> core::f32;
        /** Returns the local collider offset. @returns Offset from the entity origin. */
        MKT_NODISCARD auto GetOffset() const -> const core::float3 &;
        /** Returns whether the shape is a trigger. @returns Trigger state. */
        MKT_NODISCARD auto IsTrigger() const -> bool;

        /** Returns the concrete collider kind. @returns Sphere collider type. */
        MKT_NODISCARD static auto GetColliderType() -> physics::ColliderType;

        ~SphereColliderComponent() = default;

    private:
        core::f32 mRadius{ 0.5f };
        core::float3 mOffset{};
        bool mIsTrigger{};
    };

    /** A box to collide with. */
    class BoxColliderComponent : public core::RevisionTracked {
    public:
        explicit BoxColliderComponent() = default;

        BoxColliderComponent( const BoxColliderComponent &other ) = default;
        BoxColliderComponent( BoxColliderComponent &&other ) = default;

        auto operator=( const BoxColliderComponent &other ) -> BoxColliderComponent & = default;
        auto operator=( BoxColliderComponent &&other ) -> BoxColliderComponent & = default;

        /** Sets box half extents in local space. @param extents Positive half extents. */
        auto SetHalfExtents( const core::float3 &extents ) -> void;
        /** Updates the local collider offset. @param offset Offset from the entity origin. */
        auto SetOffset( const core::float3 &offset ) -> void;
        /** Updates trigger behaviour. @param value True to make the collider a trigger. */
        auto SetTrigger( const bool value ) -> void;

        /** Returns box half extents in local space. @returns Positive half extents. */
        MKT_NODISCARD auto GetHalfExtents() const -> const core::float3 &;
        /** Returns the local collider offset. @returns Offset from the entity origin. */
        MKT_NODISCARD auto GetOffset() const -> const core::float3 &;
        /** Returns whether the shape is a trigger. @returns Trigger state. */
        MKT_NODISCARD auto IsTrigger() const -> bool;

        /** Returns the concrete collider kind. @returns Box collider type. */
        MKT_NODISCARD static auto GetColliderType() -> physics::ColliderType;

        ~BoxColliderComponent() = default;

    private:
        core::float3 mHalfExtents{ 0.5f };
        core::float3 mOffset{};
        bool mIsTrigger{};
    };

    /**
     * Physics authoring sketches: settings/accessors only. Jolt integration, editor UI and
     * scene serialization remain pending. Setters store authored values without cooking or validation.
     * Distances use meters, angles use radians, and entity IDs are scene GUIDs (0 means unassigned unless noted).
     */
    enum class CompoundColliderMode {
        eStatic, /**< Immutable shape collection; the owning rigid body may still be dynamic. */
        eMutable
    };

    /** Whether a character is a body in the simulation or only collides with it. */
    enum class CharacterControllerType {
        eVirtual,
        eRigidBody
    };

    /** What an axis of a joint may do. */
    enum class JointAxisMotion {
        eFixed,
        eFree,
        eLimited
    };

    /** What a joint's motor holds. */
    enum class JointMotorMode {
        eOff,
        eVelocity,
        ePosition
    };

    /** Spring authoring data; frequency is in Hz and damping is a dimensionless ratio. */
    struct JointSpringSettings {
        core::f32 mFrequency{};
        core::f32 mDamping{ 0.7f };
    };

    /** Scalar joint drive. Targets use meters/radians and their per-second velocities.
     * The force limit is in newtons for linear drives and newton-meters for angular drives.
     */
    struct JointMotorSettings {
        JointMotorMode mMode{ JointMotorMode::eOff };
        core::f32 mTargetVelocity{};
        core::f32 mTargetPosition{};
        core::f32 mMaxForceOrTorque{ 1000.0f };
        JointSpringSettings mSpring{};
    };

    /** One Hermite spline point; positions/tangents are in the owning path frame. */
    struct JointPathPoint {
        core::float3 mPosition{};
        core::float3 mTangent{ 1.0f, 0.0f, 0.0f };
        core::float3 mNormal{ 0.0f, 1.0f, 0.0f };
    };

    /** Describes landscape collision from a landscape entity or a heightmap asset. No height data is loaded here. */
    class HeightFieldColliderComponent final : public core::RevisionTracked {
    public:
        explicit HeightFieldColliderComponent() = default;

        HeightFieldColliderComponent( const HeightFieldColliderComponent &other ) = default;
        HeightFieldColliderComponent( HeightFieldColliderComponent &&other ) = default;

        auto operator=( const HeightFieldColliderComponent &other ) -> HeightFieldColliderComponent & = default;
        auto operator=( HeightFieldColliderComponent &&other ) -> HeightFieldColliderComponent & = default;

        auto SetLandscapeEntityID( core::u64 value ) -> void;

        auto SetHeightmap( const asset::AssetRef<asset::Texture> &value ) -> void;

        auto SetSampleSpacing( const core::float2 &value ) -> void;

        auto SetHeightScale( core::f32 value ) -> void;

        auto SetBaseElevation( core::f32 value ) -> void;

        auto SetOffset( const core::float3 &value ) -> void;

        auto SetTrigger( bool value ) -> void;

        MKT_NODISCARD auto IsTrigger() const -> bool;
        MKT_NODISCARD auto GetHeightScale() const -> core::f32;
        MKT_NODISCARD auto GetBaseElevation() const -> core::f32;
        MKT_NODISCARD auto GetLandscapeEntityID() const -> core::u64;
        MKT_NODISCARD auto GetOffset() const -> const core::float3 &;
        MKT_NODISCARD auto GetSampleSpacing() const -> const core::float2 &;
        MKT_NODISCARD auto GetHeightmap() const -> const asset::AssetRef<asset::Texture> &;

        MKT_NODISCARD static auto GetColliderType() -> physics::ColliderType;

        ~HeightFieldColliderComponent() = default;

    private:
        core::u64 mLandscapeEntityID{};
        asset::AssetRef<asset::Texture> mHeightmap{};

        // How texels become metres.
        core::float2 mSampleSpacing{ 1.0f };
        core::f32 mHeightScale{ 64.0f };
        core::f32 mBaseElevation{ 0.0f };

        core::float3 mOffset{ 0.0f };
        bool mTrigger{ false };
    };

    /** Groups referenced collider entities into one body's shape; child transforms supply local shape placement. */
    class CompoundColliderComponent final : public core::RevisionTracked {
    public:
        explicit CompoundColliderComponent() = default;

        CompoundColliderComponent( const CompoundColliderComponent &other ) = default;
        CompoundColliderComponent( CompoundColliderComponent &&other ) = default;

        auto operator=( const CompoundColliderComponent &other ) -> CompoundColliderComponent & = default;
        auto operator=( CompoundColliderComponent &&other ) -> CompoundColliderComponent & = default;

        auto SetColliderEntities( const eastl::vector<core::u64> &value ) -> void;

        auto SetMode( CompoundColliderMode value ) -> void;

        auto SetOffset( const core::float3 &value ) -> void;

        auto SetTrigger( bool value ) -> void;

        MKT_NODISCARD auto IsTrigger() const -> bool;
        MKT_NODISCARD auto GetMode() const -> CompoundColliderMode;
        MKT_NODISCARD auto GetOffset() const -> const core::float3 &;
        MKT_NODISCARD auto GetColliderEntities() const -> const eastl::vector<core::u64> &;

        MKT_NODISCARD static auto GetColliderType() -> physics::ColliderType;

        ~CompoundColliderComponent() = default;

    private:
        eastl::vector<core::u64> mColliderEntities{};
        CompoundColliderMode mMode{ CompoundColliderMode::eStatic };
        core::float3 mOffset{ 0.0f };
        bool mTrigger{ false };
    };

    /** Describes a solid cylinder along local Y. Half-height excludes no additional caps. */
    class CylinderColliderComponent final : public core::RevisionTracked {
    public:
        explicit CylinderColliderComponent() = default;

        CylinderColliderComponent( const CylinderColliderComponent &other ) = default;
        CylinderColliderComponent( CylinderColliderComponent &&other ) = default;

        auto operator=( const CylinderColliderComponent &other ) -> CylinderColliderComponent & = default;
        auto operator=( CylinderColliderComponent &&other ) -> CylinderColliderComponent & = default;

        auto SetRadius( core::f32 value ) -> void;

        auto SetHalfHeight( core::f32 value ) -> void;

        auto SetOffset( const core::float3 &value ) -> void;

        auto SetTrigger( bool value ) -> void;

        MKT_NODISCARD auto IsTrigger() const -> bool;
        MKT_NODISCARD auto GetRadius() const -> core::f32;
        MKT_NODISCARD auto GetHalfHeight() const -> core::f32;
        MKT_NODISCARD auto GetOffset() const -> const core::float3 &;

        MKT_NODISCARD static auto GetColliderType() -> physics::ColliderType;

        ~CylinderColliderComponent() = default;

    private:
        core::f32 mRadius{ 0.5f };
        core::f32 mHalfHeight{ 0.5f };
        core::float3 mOffset{ 0.0f };
        bool mTrigger{ false };
    };

    /** Describes a capsule with different upper and lower radii; half-height separates the hemisphere centers. */
    class TaperedCapsuleColliderComponent final : public core::RevisionTracked {
    public:
        explicit TaperedCapsuleColliderComponent() = default;

        TaperedCapsuleColliderComponent( const TaperedCapsuleColliderComponent &other ) = default;
        TaperedCapsuleColliderComponent( TaperedCapsuleColliderComponent &&other ) = default;

        auto operator=( const TaperedCapsuleColliderComponent &other ) -> TaperedCapsuleColliderComponent & = default;
        auto operator=( TaperedCapsuleColliderComponent &&other ) -> TaperedCapsuleColliderComponent & = default;

        auto SetTopRadius( core::f32 value ) -> void;

        auto SetBottomRadius( core::f32 value ) -> void;

        auto SetHalfHeight( core::f32 value ) -> void;

        auto SetOffset( const core::float3 &value ) -> void;

        auto SetTrigger( bool value ) -> void;

        MKT_NODISCARD auto IsTrigger() const -> bool;
        MKT_NODISCARD auto GetTopRadius() const -> core::f32;
        MKT_NODISCARD auto GetHalfHeight() const -> core::f32;
        MKT_NODISCARD auto GetBottomRadius() const -> core::f32;
        MKT_NODISCARD auto GetOffset() const -> const core::float3 &;

        MKT_NODISCARD static auto GetColliderType() -> physics::ColliderType;

        ~TaperedCapsuleColliderComponent() = default;

    private:
        core::f32 mTopRadius{ 0.35f };
        core::f32 mBottomRadius{ 0.5f };
        core::f32 mHalfHeight{ 0.5f };
        core::float3 mOffset{ 0.0f };
        bool mTrigger{ false };
    };

    /** Describes a cylinder with different radii at its upper and lower ends, along local Y. */
    class TaperedCylinderColliderComponent final : public core::RevisionTracked {
    public:
        explicit TaperedCylinderColliderComponent() = default;

        TaperedCylinderColliderComponent( const TaperedCylinderColliderComponent &other ) = default;
        TaperedCylinderColliderComponent( TaperedCylinderColliderComponent &&other ) = default;

        auto operator=( const TaperedCylinderColliderComponent &other ) -> TaperedCylinderColliderComponent & = default;
        auto operator=( TaperedCylinderColliderComponent &&other ) -> TaperedCylinderColliderComponent & = default;

        auto SetTopRadius( core::f32 value ) -> void;

        auto SetBottomRadius( core::f32 value ) -> void;

        auto SetHalfHeight( core::f32 value ) -> void;

        auto SetOffset( const core::float3 &value ) -> void;

        auto SetTrigger( bool value ) -> void;

        MKT_NODISCARD auto IsTrigger() const -> bool;
        MKT_NODISCARD auto GetTopRadius() const -> core::f32;
        MKT_NODISCARD auto GetHalfHeight() const -> core::f32;
        MKT_NODISCARD auto GetBottomRadius() const -> core::f32;
        MKT_NODISCARD auto GetOffset() const -> const core::float3 &;

        MKT_NODISCARD static auto GetColliderType() -> physics::ColliderType;

        ~TaperedCylinderColliderComponent() = default;

    private:
        core::f32 mTopRadius{ 0.35f };
        core::f32 mBottomRadius{ 0.5f };
        core::f32 mHalfHeight{ 0.5f };
        core::float3 mOffset{ 0.0f };
        bool mTrigger{ false };
    };

    /** Describes an infinite static collision plane: dot(normal, localPosition) = distance; the normal must be unit length. */
    class PlaneColliderComponent final : public core::RevisionTracked {
    public:
        explicit PlaneColliderComponent() = default;

        PlaneColliderComponent( const PlaneColliderComponent &other ) = default;
        PlaneColliderComponent( PlaneColliderComponent &&other ) = default;

        auto operator=( const PlaneColliderComponent &other ) -> PlaneColliderComponent & = default;
        auto operator=( PlaneColliderComponent &&other ) -> PlaneColliderComponent & = default;

        auto SetNormal( const core::float3 &value ) -> void;

        auto SetDistance( core::f32 value ) -> void;

        auto SetOffset( const core::float3 &value ) -> void;

        auto SetTrigger( bool value ) -> void;

        MKT_NODISCARD auto IsTrigger() const -> bool;
        MKT_NODISCARD auto GetDistance() const -> core::f32;
        MKT_NODISCARD auto GetNormal() const -> const core::float3 &;
        MKT_NODISCARD auto GetOffset() const -> const core::float3 &;

        MKT_NODISCARD static auto GetColliderType() -> physics::ColliderType;

        ~PlaneColliderComponent() = default;

    private:
        core::float3 mNormal{ 0.0f, 1.0f, 0.0f };
        core::f32 mDistance{ 0.0f };
        core::float3 mOffset{ 0.0f };
        bool mTrigger{ false };
    };

    /** Shared joint authoring data. Store each joint on its own entity; body IDs reference scene entities, not Jolt bodies.
     * Body A must be assigned; body B == 0 anchors to the world. Anchors/rotations define local frames (world space for body B == 0).
     * The local X axis is the primary hinge/slider axis. All angular settings and angular motor targets use radians. */
    class JointComponent : public core::RevisionTracked {
    public:
        explicit JointComponent() = default;

        JointComponent( const JointComponent &other ) = default;
        JointComponent( JointComponent &&other ) = default;

        auto operator=( const JointComponent &other ) -> JointComponent & = default;
        auto operator=( JointComponent &&other ) -> JointComponent & = default;

        auto SetBodyAEntityID( core::u64 value ) -> void;

        auto SetBodyBEntityID( core::u64 value ) -> void;

        auto SetAnchorA( const core::float3 &value ) -> void;

        auto SetAnchorB( const core::float3 &value ) -> void;

        auto SetRotationA( const core::quat &value ) -> void;

        auto SetRotationB( const core::quat &value ) -> void;

        auto SetCollideConnected( bool value ) -> void;

        auto SetEnabled( bool value ) -> void;

        /** The force in newtons that breaks the joint, which then disables it; 0 never breaks. */
        auto SetBreakForce( core::f32 value ) -> void;

        MKT_NODISCARD auto IsEnabled() const -> bool;
        MKT_NODISCARD auto GetBreakForce() const -> core::f32;
        MKT_NODISCARD auto GetBodyAEntityID() const -> core::u64;
        MKT_NODISCARD auto GetBodyBEntityID() const -> core::u64;
        MKT_NODISCARD auto CanConnectedBodiesCollide() const -> bool;
        MKT_NODISCARD auto GetAnchorA() const -> const core::float3 &;
        MKT_NODISCARD auto GetAnchorB() const -> const core::float3 &;
        MKT_NODISCARD auto GetRotationA() const -> const core::quat &;
        MKT_NODISCARD auto GetRotationB() const -> const core::quat &;

        ~JointComponent() = default;

    private:
        // Bodies.
        core::u64 mBodyAEntityID{};
        core::u64 mBodyBEntityID{};

        // Where it holds each of them.
        core::float3 mAnchorA{ 0.0f };
        core::float3 mAnchorB{ 0.0f };
        core::quat mRotationA{ 1.0f, 0.0f, 0.0f, 0.0f };
        core::quat mRotationB{ 1.0f, 0.0f, 0.0f, 0.0f };

        core::f32 mBreakForce{};
        bool mCollideConnected{ false };
        bool mEnabled{ true };
    };

    /** Keeps two anchors within a distance range; spring settings allow a soft link such as a suspension or rope limit. */
    class DistanceJointComponent final : public JointComponent {
    public:
        explicit DistanceJointComponent() = default;

        DistanceJointComponent( const DistanceJointComponent &other ) = default;
        DistanceJointComponent( DistanceJointComponent &&other ) = default;

        auto operator=( const DistanceJointComponent &other ) -> DistanceJointComponent & = default;
        auto operator=( DistanceJointComponent &&other ) -> DistanceJointComponent & = default;

        auto SetMinDistance( core::f32 value ) -> void;

        auto SetMaxDistance( core::f32 value ) -> void;

        auto SetSpring( const JointSpringSettings &value ) -> void;

        MKT_NODISCARD auto GetMinDistance() const -> core::f32;
        MKT_NODISCARD auto GetMaxDistance() const -> core::f32;
        MKT_NODISCARD auto GetSpring() const -> const JointSpringSettings &;

        ~DistanceJointComponent() = default;

    private:
        core::f32 mMinDistance{ 0.0f };
        core::f32 mMaxDistance{ 1.0f };
        JointSpringSettings mSpring{};
    };

    /** Locks the connected bodies' relative position and orientation, using the shared joint frames. */
    class FixedJointComponent final : public JointComponent {
    public:
        explicit FixedJointComponent() = default;

        FixedJointComponent( const FixedJointComponent &other ) = default;
        FixedJointComponent( FixedJointComponent &&other ) = default;

        auto operator=( const FixedJointComponent &other ) -> FixedJointComponent & = default;
        auto operator=( FixedJointComponent &&other ) -> FixedJointComponent & = default;

        ~FixedJointComponent() = default;
    };

    /** Keeps two anchors together while allowing the bodies to rotate freely around that point. */
    class PointJointComponent final : public JointComponent {
    public:
        explicit PointJointComponent() = default;

        PointJointComponent( const PointJointComponent &other ) = default;
        PointJointComponent( PointJointComponent &&other ) = default;

        auto operator=( const PointJointComponent &other ) -> PointJointComponent & = default;
        auto operator=( PointJointComponent &&other ) -> PointJointComponent & = default;

        ~PointJointComponent() = default;
    };

    /** Allows rotation around the joint frame's X axis, with angular limits and an optional motor. */
    class HingeJointComponent final : public JointComponent {
    public:
        explicit HingeJointComponent() = default;

        HingeJointComponent( const HingeJointComponent &other ) = default;
        HingeJointComponent( HingeJointComponent &&other ) = default;

        auto operator=( const HingeJointComponent &other ) -> HingeJointComponent & = default;
        auto operator=( HingeJointComponent &&other ) -> HingeJointComponent & = default;

        auto SetMinAngle( core::f32 value ) -> void;

        auto SetMaxAngle( core::f32 value ) -> void;

        auto SetLimitSpring( const JointSpringSettings &value ) -> void;

        auto SetMotor( const JointMotorSettings &value ) -> void;

        MKT_NODISCARD auto GetMinAngle() const -> core::f32;
        MKT_NODISCARD auto GetMaxAngle() const -> core::f32;
        MKT_NODISCARD auto GetMotor() const -> const JointMotorSettings &;
        MKT_NODISCARD auto GetLimitSpring() const -> const JointSpringSettings &;

        ~HingeJointComponent() = default;

    private:
        core::f32 mMinAngle{ -1.5707963f };
        core::f32 mMaxAngle{ 1.5707963f };
        JointSpringSettings mLimitSpring{};
        JointMotorSettings mMotor{};
    };

    /** Allows translation along the joint frame's X axis, with distance limits and an optional motor. */
    class SliderJointComponent final : public JointComponent {
    public:
        explicit SliderJointComponent() = default;

        SliderJointComponent( const SliderJointComponent &other ) = default;
        SliderJointComponent( SliderJointComponent &&other ) = default;

        auto operator=( const SliderJointComponent &other ) -> SliderJointComponent & = default;
        auto operator=( SliderJointComponent &&other ) -> SliderJointComponent & = default;

        auto SetMinDistance( core::f32 value ) -> void;

        auto SetMaxDistance( core::f32 value ) -> void;

        auto SetLimitSpring( const JointSpringSettings &value ) -> void;

        auto SetMotor( const JointMotorSettings &value ) -> void;

        MKT_NODISCARD auto GetMinDistance() const -> core::f32;
        MKT_NODISCARD auto GetMaxDistance() const -> core::f32;
        MKT_NODISCARD auto GetMotor() const -> const JointMotorSettings &;
        MKT_NODISCARD auto GetLimitSpring() const -> const JointSpringSettings &;

        ~SliderJointComponent() = default;

    private:
        core::f32 mMinDistance{ -1.0f };
        core::f32 mMaxDistance{ 1.0f };
        JointSpringSettings mLimitSpring{};
        JointMotorSettings mMotor{};
    };

    /** Keeps anchors together and limits the angle between their primary axes to a cone. */
    class ConeJointComponent final : public JointComponent {
    public:
        explicit ConeJointComponent() = default;

        ConeJointComponent( const ConeJointComponent &other ) = default;
        ConeJointComponent( ConeJointComponent &&other ) = default;

        auto operator=( const ConeJointComponent &other ) -> ConeJointComponent & = default;
        auto operator=( ConeJointComponent &&other ) -> ConeJointComponent & = default;

        auto SetHalfConeAngle( core::f32 value ) -> void;

        MKT_NODISCARD auto GetHalfConeAngle() const -> core::f32;

        ~ConeJointComponent() = default;

    private:
        core::f32 mHalfConeAngle{ 0.7853982f };
    };

    /** Limits two swing angles and twist around the primary axis, for joints such as a shoulder. */
    class SwingTwistJointComponent final : public JointComponent {
    public:
        explicit SwingTwistJointComponent() = default;

        SwingTwistJointComponent( const SwingTwistJointComponent &other ) = default;
        SwingTwistJointComponent( SwingTwistJointComponent &&other ) = default;

        auto operator=( const SwingTwistJointComponent &other ) -> SwingTwistJointComponent & = default;
        auto operator=( SwingTwistJointComponent &&other ) -> SwingTwistJointComponent & = default;

        auto SetNormalHalfConeAngle( core::f32 value ) -> void;

        auto SetPlaneHalfConeAngle( core::f32 value ) -> void;

        auto SetMinTwistAngle( core::f32 value ) -> void;

        auto SetMaxTwistAngle( core::f32 value ) -> void;

        auto SetMotors( const eastl::array<JointMotorSettings, 3> &value ) -> void;

        MKT_NODISCARD auto GetMinTwistAngle() const -> core::f32;
        MKT_NODISCARD auto GetMaxTwistAngle() const -> core::f32;
        MKT_NODISCARD auto GetPlaneHalfConeAngle() const -> core::f32;
        MKT_NODISCARD auto GetNormalHalfConeAngle() const -> core::f32;
        MKT_NODISCARD auto GetMotors() const -> const eastl::array<JointMotorSettings, 3> &;

        ~SwingTwistJointComponent() = default;

    private:
        core::f32 mNormalHalfConeAngle{ 0.7853982f };
        core::f32 mPlaneHalfConeAngle{ 0.7853982f };
        core::f32 mMinTwistAngle{ -0.7853982f };
        core::f32 mMaxTwistAngle{ 0.7853982f };
        eastl::array<JointMotorSettings, 3> mMotors{};
    };

    /** Controls each translation and rotation axis independently: free, fixed or limited, with optional motors.
     * Motor entries are translation X/Y/Z followed by rotation X/Y/Z; zero-initialized motion arrays lock every axis. */
    class SixDofJointComponent final : public JointComponent {
    public:
        explicit SixDofJointComponent() = default;

        SixDofJointComponent( const SixDofJointComponent &other ) = default;
        SixDofJointComponent( SixDofJointComponent &&other ) = default;

        auto operator=( const SixDofJointComponent &other ) -> SixDofJointComponent & = default;
        auto operator=( SixDofJointComponent &&other ) -> SixDofJointComponent & = default;

        auto SetTranslationMotion( const eastl::array<JointAxisMotion, 3> &value ) -> void;

        auto SetRotationMotion( const eastl::array<JointAxisMotion, 3> &value ) -> void;

        auto SetMinTranslation( const core::float3 &value ) -> void;

        auto SetMaxTranslation( const core::float3 &value ) -> void;

        auto SetMinRotation( const core::float3 &value ) -> void;

        auto SetMaxRotation( const core::float3 &value ) -> void;

        auto SetMotors( const eastl::array<JointMotorSettings, 6> &value ) -> void;

        MKT_NODISCARD auto GetMinRotation() const -> const core::float3 &;
        MKT_NODISCARD auto GetMaxRotation() const -> const core::float3 &;
        MKT_NODISCARD auto GetMinTranslation() const -> const core::float3 &;
        MKT_NODISCARD auto GetMaxTranslation() const -> const core::float3 &;
        MKT_NODISCARD auto GetMotors() const -> const eastl::array<JointMotorSettings, 6> &;
        MKT_NODISCARD auto GetRotationMotion() const -> const eastl::array<JointAxisMotion, 3> &;
        MKT_NODISCARD auto GetTranslationMotion() const -> const eastl::array<JointAxisMotion, 3> &;

        ~SixDofJointComponent() = default;

    private:
        // Which axes are free, limited or locked.
        eastl::array<JointAxisMotion, 3> mTranslationMotion{};
        eastl::array<JointAxisMotion, 3> mRotationMotion{};

        // Limits.
        core::float3 mMinTranslation{ 0.0f };
        core::float3 mMaxTranslation{ 0.0f };
        core::float3 mMinRotation{ 0.0f };
        core::float3 mMaxRotation{ 0.0f };

        eastl::array<JointMotorSettings, 6> mMotors{};
    };

    /** Constrains a body to a Hermite spline authored in body A's local joint frame, with optional drive along the path. */
    class PathJointComponent final : public JointComponent {
    public:
        explicit PathJointComponent() = default;

        PathJointComponent( const PathJointComponent &other ) = default;
        PathJointComponent( PathJointComponent &&other ) = default;

        auto operator=( const PathJointComponent &other ) -> PathJointComponent & = default;
        auto operator=( PathJointComponent &&other ) -> PathJointComponent & = default;

        auto SetControlPoints( const eastl::vector<JointPathPoint> &value ) -> void;

        auto SetLooping( bool value ) -> void;

        auto SetInitialFraction( core::f32 value ) -> void;

        auto SetMaxFrictionForce( core::f32 value ) -> void;

        auto SetMotor( const JointMotorSettings &value ) -> void;

        MKT_NODISCARD auto IsLooping() const -> bool;
        MKT_NODISCARD auto GetInitialFraction() const -> core::f32;
        MKT_NODISCARD auto GetMaxFrictionForce() const -> core::f32;
        MKT_NODISCARD auto GetMotor() const -> const JointMotorSettings &;
        MKT_NODISCARD auto GetControlPoints() const -> const eastl::vector<JointPathPoint> &;

        ~PathJointComponent() = default;

    private:
        eastl::vector<JointPathPoint> mControlPoints{};
        bool mLooping{ false };
        core::f32 mInitialFraction{ 0.0f };
        core::f32 mMaxFrictionForce{ 0.0f };
        JointMotorSettings mMotor{};
    };

    /** Couples two existing hinge joints by a rotation ratio; joint IDs reference the entities that own those hinges. */
    class GearJointComponent final : public JointComponent {
    public:
        explicit GearJointComponent() = default;

        GearJointComponent( const GearJointComponent &other ) = default;
        GearJointComponent( GearJointComponent &&other ) = default;

        auto operator=( const GearJointComponent &other ) -> GearJointComponent & = default;
        auto operator=( GearJointComponent &&other ) -> GearJointComponent & = default;

        auto SetHingeAEntityID( core::u64 value ) -> void;

        auto SetHingeBEntityID( core::u64 value ) -> void;

        auto SetRatio( core::f32 value ) -> void;

        MKT_NODISCARD auto GetRatio() const -> core::f32;
        MKT_NODISCARD auto GetHingeAEntityID() const -> core::u64;
        MKT_NODISCARD auto GetHingeBEntityID() const -> core::u64;

        ~GearJointComponent() = default;

    private:
        core::u64 mHingeAEntityID{};
        core::u64 mHingeBEntityID{};
        core::f32 mRatio{ 1.0f };
    };

    /** Couples an existing hinge and slider so rotational motion drives linear motion through a configured ratio. */
    class RackAndPinionJointComponent final : public JointComponent {
    public:
        explicit RackAndPinionJointComponent() = default;

        RackAndPinionJointComponent( const RackAndPinionJointComponent &other ) = default;
        RackAndPinionJointComponent( RackAndPinionJointComponent &&other ) = default;

        auto operator=( const RackAndPinionJointComponent &other ) -> RackAndPinionJointComponent & = default;
        auto operator=( RackAndPinionJointComponent &&other ) -> RackAndPinionJointComponent & = default;

        auto SetHingeEntityID( core::u64 value ) -> void;

        auto SetSliderEntityID( core::u64 value ) -> void;

        auto SetRatio( core::f32 value ) -> void;

        MKT_NODISCARD auto GetRatio() const -> core::f32;
        MKT_NODISCARD auto GetHingeEntityID() const -> core::u64;
        MKT_NODISCARD auto GetSliderEntityID() const -> core::u64;

        ~RackAndPinionJointComponent() = default;

    private:
        core::u64 mHingeEntityID{};
        core::u64 mSliderEntityID{};
        core::f32 mRatio{ 1.0f };
    };

    /** Links two body anchors through fixed world-space points, constraining the weighted total rope length. */
    class PulleyJointComponent final : public JointComponent {
    public:
        explicit PulleyJointComponent() = default;

        PulleyJointComponent( const PulleyJointComponent &other ) = default;
        PulleyJointComponent( PulleyJointComponent &&other ) = default;

        auto operator=( const PulleyJointComponent &other ) -> PulleyJointComponent & = default;
        auto operator=( PulleyJointComponent &&other ) -> PulleyJointComponent & = default;

        auto SetFixedPointA( const core::float3 &value ) -> void;

        auto SetFixedPointB( const core::float3 &value ) -> void;

        auto SetRatio( core::f32 value ) -> void;

        auto SetMinLength( core::f32 value ) -> void;

        auto SetMaxLength( core::f32 value ) -> void;

        MKT_NODISCARD auto GetRatio() const -> core::f32;
        MKT_NODISCARD auto GetMinLength() const -> core::f32;
        MKT_NODISCARD auto GetMaxLength() const -> core::f32;
        MKT_NODISCARD auto GetFixedPointA() const -> const core::float3 &;
        MKT_NODISCARD auto GetFixedPointB() const -> const core::float3 &;

        ~PulleyJointComponent() = default;

    private:
        core::float3 mFixedPointA{ 0.0f, 5.0f, 0.0f };
        core::float3 mFixedPointB{ 2.0f, 5.0f, 0.0f };
        core::f32 mRatio{ 1.0f };
        core::f32 mMinLength{ 0.0f };
        core::f32 mMaxLength{ 10.0f };
    };

    /** Describes a controllable capsule with slope, stair and pushing settings. Gameplay supplies movement and jump intent.
     * Half-height describes the cylindrical capsule section. PhysicsWorld owns the selected Jolt character and its lifetime. */
    class CharacterControllerComponent final : public core::RevisionTracked {
    public:
        explicit CharacterControllerComponent() = default;

        CharacterControllerComponent( const CharacterControllerComponent &other ) = default;
        CharacterControllerComponent( CharacterControllerComponent &&other ) = default;

        auto operator=( const CharacterControllerComponent &other ) -> CharacterControllerComponent & = default;
        auto operator=( CharacterControllerComponent &&other ) -> CharacterControllerComponent & = default;

        auto SetControllerType( CharacterControllerType value ) -> void;

        auto SetRadius( core::f32 value ) -> void;

        auto SetHalfHeight( core::f32 value ) -> void;

        auto SetMaxSlopeAngle( core::f32 value ) -> void;

        auto SetMaxStepHeight( core::f32 value ) -> void;

        auto SetMaxStrength( core::f32 value ) -> void;

        auto SetGravityFactor( core::f32 value ) -> void;

        auto SetStickToFloor( bool value ) -> void;

        auto SetEnabled( bool value ) -> void;

        // Gameplay intent. Not part of the revision: changing it never rebuilds the character.

        /** World-space movement velocity; physics uses its horizontal part until it changes. */
        auto SetMoveVelocity( const core::float3 &velocity ) -> void;

        /** Asks for a jump at this upward speed. The request is held until a physics step reads it,
         * so a frame without a step cannot drop it; the strongest pending request wins. */
        auto RequestJump( core::f32 speed ) -> void;

        /** Physics: the ground state of the last step. */
        auto SetGrounded( bool grounded ) -> void;

        /** Forgets movement, any pending jump and the ground state ( copies start at rest ). */
        auto ResetInputs() -> void;

        /** Physics: the pending jump speed, cleared by the call. Zero when none is pending. */
        MKT_NODISCARD auto ConsumeJump() -> core::f32;

        MKT_NODISCARD auto IsEnabled() const -> bool;
        MKT_NODISCARD auto IsGrounded() const -> bool;
        MKT_NODISCARD auto GetRadius() const -> core::f32;
        MKT_NODISCARD auto DoesStickToFloor() const -> bool;
        MKT_NODISCARD auto GetHalfHeight() const -> core::f32;
        MKT_NODISCARD auto GetMaxStrength() const -> core::f32;
        MKT_NODISCARD auto GetMaxSlopeAngle() const -> core::f32;
        MKT_NODISCARD auto GetMaxStepHeight() const -> core::f32;
        MKT_NODISCARD auto GetGravityFactor() const -> core::f32;
        MKT_NODISCARD auto GetMoveVelocity() const -> const core::float3 &;
        MKT_NODISCARD auto GetControllerType() const -> CharacterControllerType;

        ~CharacterControllerComponent() = default;

    private:
        CharacterControllerType mControllerType{ CharacterControllerType::eVirtual };

        // Capsule.
        core::f32 mRadius{ 0.3f };
        core::f32 mHalfHeight{ 0.6f };

        // Movement.
        core::f32 mMaxSlopeAngle{ 0.7853982f };
        core::f32 mMaxStepHeight{ 0.4f };
        core::f32 mMaxStrength{ 100.0f };
        core::f32 mGravityFactor{ 1.0f };

        bool mStickToFloor{ true };
        bool mEnabled{ true };

        core::float3 mMoveVelocity{};
        core::f32 mPendingJump{};
        bool mGrounded{};
    };

    /** What moves a character with a ragdoll. */
    enum class RagdollMode {
        eAnimated, /**< the animation alone */
        ePowered, /**< the bodies, pulled toward the animation as strongly as each part is set to */
        eLimp     /**< the bodies, falling */
    };

    /** A push at a point, in newton seconds. */
    struct RagdollPush {
        core::double3 mPoint{};
        core::float3 mImpulse{};
    };

    /** The strength of the joints in one of the rig's masks, from now on, and the seconds it takes them
     * to be at full strength again; none keeps them so. */
    struct RagdollStrength {
        eastl::string mMask{};
        core::f32 mStrength{ 1.0f };
        core::f32 mRecovery{};
    };

    /** Lets the character of this actor's Animator give way and fall. The bodies come from its rig, and
     * are in the world only while they are needed. */
    class RagdollComponent final : public core::RevisionTracked {
    public:
        explicit RagdollComponent() = default;

        RagdollComponent( const RagdollComponent &other ) = default;
        RagdollComponent( RagdollComponent &&other ) = default;

        auto operator=( const RagdollComponent &other ) -> RagdollComponent & = default;
        auto operator=( RagdollComponent &&other ) -> RagdollComponent & = default;

        auto SetMode( RagdollMode value ) -> void;
        /** How closely all parts follow the animation while powered: 1 leaves no give. */
        auto SetStrength( core::f32 value ) -> void;
        /** Clips that begin lying down; getting up plays the one that begins most like the body lies. */
        auto SetGetUpClips( const eastl::vector<eastl::string> &value ) -> void;
        auto SetEnabled( bool value ) -> void;

        /** Requests, held until physics takes them. */
        auto Push( const RagdollPush &push ) -> void;
        auto SetPartStrength( const RagdollStrength &strength ) -> void;
        /** Back to the animation where the body lies, over @p seconds. */
        auto GetUp( core::f32 seconds ) -> void;

        /** Physics: how the body lies. */
        auto SetLying( bool resting, bool faceDown ) -> void;

        MKT_NODISCARD auto TakePushes() -> eastl::vector<RagdollPush>;
        MKT_NODISCARD auto TakePartStrengths() -> eastl::vector<RagdollStrength>;
        /** Nothing when no one asked to get up since the last call. */
        MKT_NODISCARD auto TakeGetUp() -> eastl::optional<core::f32>;

        MKT_NODISCARD auto GetMode() const -> RagdollMode;
        MKT_NODISCARD auto GetStrength() const -> core::f32;
        MKT_NODISCARD auto GetGetUpClips() const -> const eastl::vector<eastl::string> &;
        MKT_NODISCARD auto IsEnabled() const -> bool;
        /** Whether it is limp and has come to rest. */
        MKT_NODISCARD auto IsResting() const -> bool;
        MKT_NODISCARD auto IsFaceDown() const -> bool;

        ~RagdollComponent() = default;

    private:
        RagdollMode mMode{ RagdollMode::eAnimated };
        core::f32 mStrength{ 1.0f };
        eastl::vector<eastl::string> mGetUpClips{};
        bool mEnabled{ true };

        eastl::vector<RagdollPush> mPushes{};
        eastl::vector<RagdollStrength> mPartStrengths{};
        eastl::optional<core::f32> mGetUp{};
        bool mResting{};
        bool mFaceDown{};
    };

    /**
     * Solver iterations: constraint passes per collision step. More keep stiff fabric from
     * stretching; each one costs a pass over every particle. Soft bodies start at Jolt's own
     * default, cloth higher, since light fabric stretches sooner.
     */
    inline constexpr core::u32 kDefaultSoftBodySolverIterations{ 5 };
    inline constexpr core::u32 kDefaultClothSolverIterations{ 10 };
    inline constexpr core::u32 kMinSoftBodySolverIterations{ 1 };
    inline constexpr core::u32 kMaxSoftBodySolverIterations{ 100 };

    /** Describes a deformable mesh, vertex masses, pinned vertices and optional internal pressure.
     * PhysicsWorld creates Jolt vertex constraints and publishes instance-local deformation to the renderer. */
    class SoftBodyComponent : public core::RevisionTracked {
    public:
        explicit SoftBodyComponent() = default;

        SoftBodyComponent( const SoftBodyComponent &other ) = default;
        SoftBodyComponent( SoftBodyComponent &&other ) = default;

        auto operator=( const SoftBodyComponent &other ) -> SoftBodyComponent & = default;
        auto operator=( SoftBodyComponent &&other ) -> SoftBodyComponent & = default;

        auto SetModel( const asset::AssetRef<asset::Model> &value ) -> void;

        auto SetMeshIndex( core::u32 value ) -> void;

        auto SetVertexMass( core::f32 value ) -> void;

        auto SetGravityFactor( core::f32 value ) -> void;

        auto SetLinearDamping( core::f32 value ) -> void;

        auto SetPressure( core::f32 value ) -> void;

        auto SetEdgeCompliance( core::f32 value ) -> void;

        auto SetPinnedVertices( const eastl::vector<core::u32> &value ) -> void;

        /** Clamped to [kMinSoftBodySolverIterations, kMaxSoftBodySolverIterations]. */
        auto SetSolverIterations( core::u32 value ) -> void;

        auto SetEnabled( bool value ) -> void;

        MKT_NODISCARD auto IsEnabled() const -> bool;
        MKT_NODISCARD auto GetPressure() const -> core::f32;
        MKT_NODISCARD auto GetMeshIndex() const -> core::u32;
        MKT_NODISCARD auto GetVertexMass() const -> core::f32;
        MKT_NODISCARD auto GetGravityFactor() const -> core::f32;
        MKT_NODISCARD auto GetLinearDamping() const -> core::f32;
        MKT_NODISCARD auto GetEdgeCompliance() const -> core::f32;
        MKT_NODISCARD auto GetSolverIterations() const -> core::u32;
        MKT_NODISCARD auto GetModel() const -> const asset::AssetRef<asset::Model> &;
        MKT_NODISCARD auto GetPinnedVertices() const -> const eastl::vector<core::u32> &;

        ~SoftBodyComponent() = default;

    protected:
        explicit SoftBodyComponent( core::u32 solverIterations );

    private:
        asset::AssetRef<asset::Model> mModel{};
        core::u32 mMeshIndex{};

        core::f32 mVertexMass{ 1.0f };
        core::f32 mGravityFactor{ 1.0f };
        core::f32 mLinearDamping{ 0.05f };
        core::f32 mPressure{ 0.0f };

        // Constraints.
        core::f32 mEdgeCompliance{ 0.0f };
        eastl::vector<core::u32> mPinnedVertices{};
        core::u32 mSolverIterations{ kDefaultSoftBodySolverIterations };

        bool mEnabled{ true };
    };

    /** Simulated surface of one deformable instance ( soft body, cloth ). Never serialized or copied.
     *
     * Positions are mesh-local, one per render vertex of the MeshComponent's mesh, which stays the
     * shared rest mesh: the renderer uploads only these positions and rebuilds normals on the GPU
     * ( GeometryDeform_Comp ). Revision 0 means no pose has been published yet ( rest mesh ).
     */
    struct DeformedMeshComponent {
        eastl::vector<core::float4> mPositions{};
        core::float3 mBoundsCenter{};
        core::float3 mBoundsExtent{};
        core::u64 mRevision{};
    };

    /** Specializes soft-body authoring for fabric: bending compliance, and air drag and lift
     * against its own wind velocity and the world's wind field. Pinned vertex indices and source
     * mesh settings are inherited from SoftBodyComponent. */
    class ClothComponent final : public SoftBodyComponent {
    public:
        explicit ClothComponent();

        ClothComponent( const ClothComponent &other ) = default;
        ClothComponent( ClothComponent &&other ) = default;

        auto operator=( const ClothComponent &other ) -> ClothComponent & = default;
        auto operator=( ClothComponent &&other ) -> ClothComponent & = default;

        auto SetBendCompliance( core::f32 value ) -> void;
        auto SetDrag( core::f32 value ) -> void;
        auto SetLift( core::f32 value ) -> void;
        /** Sets world-space air velocity in metres per second without restarting cloth. */
        auto SetWindVelocity( const core::float3 &velocity ) -> void;
        auto SetWindGustStrength( core::f32 strength ) -> void;

        MKT_NODISCARD auto GetDrag() const -> core::f32;
        MKT_NODISCARD auto GetLift() const -> core::f32;
        MKT_NODISCARD auto GetBendCompliance() const -> core::f32;
        MKT_NODISCARD auto GetWindGustStrength() const -> core::f32;
        MKT_NODISCARD auto GetWindVelocity() const -> const core::float3 &;

        ~ClothComponent() = default;

    private:
        core::f32 mBendCompliance{ 0.00001f };
        core::f32 mDrag{ 0.1f };
        core::f32 mLift{ 0.1f };
        core::float3 mWindVelocity{};
        core::f32 mWindGustStrength{ .25f };
    };

    /** Describes how a rigid body responds to a referenced water volume through buoyancy and linear/angular drag. */
    class BuoyancyComponent final : public core::RevisionTracked {
    public:
        explicit BuoyancyComponent() = default;

        BuoyancyComponent( const BuoyancyComponent &other ) = default;
        BuoyancyComponent( BuoyancyComponent &&other ) = default;

        auto operator=( const BuoyancyComponent &other ) -> BuoyancyComponent & = default;
        auto operator=( BuoyancyComponent &&other ) -> BuoyancyComponent & = default;

        auto SetWaterVolumeEntityID( core::u64 value ) -> void;

        auto SetBuoyancyFactor( core::f32 value ) -> void;

        auto SetLinearDrag( core::f32 value ) -> void;

        auto SetAngularDrag( core::f32 value ) -> void;

        auto SetEnabled( bool value ) -> void;

        MKT_NODISCARD auto IsEnabled() const -> bool;
        MKT_NODISCARD auto GetLinearDrag() const -> core::f32;
        MKT_NODISCARD auto GetAngularDrag() const -> core::f32;
        MKT_NODISCARD auto GetBuoyancyFactor() const -> core::f32;
        MKT_NODISCARD auto GetWaterVolumeEntityID() const -> core::u64;

        ~BuoyancyComponent() = default;

    private:
        core::u64 mWaterVolumeEntityID{};
        core::f32 mBuoyancyFactor{ 1.0f };
        core::f32 mLinearDrag{ 0.1f };
        core::f32 mAngularDrag{ 0.05f };
        bool mEnabled{ true };
    };

    /** Describes a water region, density, flow and optional water-surface entity for Jolt buoyancy queries.
     * The entity transform places the volume; SurfaceOffset is its local water level when no surface entity is assigned. */
    class WaterVolumeComponent final : public core::RevisionTracked {
    public:
        explicit WaterVolumeComponent() = default;

        WaterVolumeComponent( const WaterVolumeComponent &other ) = default;
        WaterVolumeComponent( WaterVolumeComponent &&other ) = default;

        auto operator=( const WaterVolumeComponent &other ) -> WaterVolumeComponent & = default;
        auto operator=( WaterVolumeComponent &&other ) -> WaterVolumeComponent & = default;

        auto SetHalfExtents( const core::float3 &value ) -> void;

        auto SetSurfaceOffset( core::f32 value ) -> void;

        auto SetDensity( core::f32 value ) -> void;

        auto SetFlowVelocity( const core::float3 &value ) -> void;

        auto SetWaterSurfaceEntityID( core::u64 value ) -> void;

        auto SetEnabled( bool value ) -> void;

        MKT_NODISCARD auto IsEnabled() const -> bool;
        MKT_NODISCARD auto GetDensity() const -> core::f32;
        MKT_NODISCARD auto GetSurfaceOffset() const -> core::f32;
        MKT_NODISCARD auto GetWaterSurfaceEntityID() const -> core::u64;
        MKT_NODISCARD auto GetHalfExtents() const -> const core::float3 &;
        MKT_NODISCARD auto GetFlowVelocity() const -> const core::float3 &;

        ~WaterVolumeComponent() = default;

    private:
        core::float3 mHalfExtents{ 50.0f, 5.0f, 50.0f };
        core::f32 mSurfaceOffset{ 0.0f };
        core::f32 mDensity{ 1000.0f };
        core::float3 mFlowVelocity{ 0.0f };
        core::u64 mWaterSurfaceEntityID{};
        bool mEnabled{ true };
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_PHYSICS_COMPONENTS_HH
