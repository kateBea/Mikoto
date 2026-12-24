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

#include <glm/glm.hpp>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Math/Math.hh>

#include <Scene/Components/PhysicsComponents.hh>
#include <Scene/Actor.hh>
#include <Scene/World.hh>

namespace mikoto::scene {

    auto RigidBodyComponent::operator=( const RigidBodyComponent &other ) -> RigidBodyComponent & {
        MKT_BEGIN_PROFILER();

        if ( this != &other ) {
            mMass = other.mMass;
            mRestitution = other.mRestitution;
            mFriction = other.mFriction;
            mUseGravity = other.mUseGravity;
            mFreezeRotation = other.mFreezeRotation;
            mBodyType = other.mBodyType;
            mLinearVelocity = other.mLinearVelocity;
            mAngularVelocity = other.mAngularVelocity;
            RevisionTracked::operator=( other );

            // A copied component never owns the source entity's Jolt body.
            mBodyID = 0;
            mIsValidBody = false;
        }

        return *this;
    }

    auto MeshColliderComponent::GetColliderType() -> physics::ColliderType {
        return physics::ColliderType::eMesh;
    }

    auto CapsuleColliderComponent::GetColliderType() -> physics::ColliderType {
        return physics::ColliderType::eCapsule;
    }

    auto SphereColliderComponent::GetColliderType() -> physics::ColliderType {
        return physics::ColliderType::eSphere;
    }

    auto BoxColliderComponent::GetColliderType() -> physics::ColliderType {
        return physics::ColliderType::eBox;
    }

    auto VehicleComponent::SetVehicleType( VehicleType type ) -> void {
        MKT_BEGIN_PROFILER();
        mVehicleType = type;
    }

    auto VehicleComponent::GetVehicleType() const -> VehicleType {
        MKT_BEGIN_PROFILER();
        return mVehicleType;
    }

    auto VehicleComponent::SetWheelDescriptions( const eastl::vector<VehicleWheelDescription> &wheels ) -> void {
        MKT_BEGIN_PROFILER();
        mWheelDescriptions = wheels;
    }

    auto VehicleComponent::GetWheelDescriptions() const -> const eastl::vector<VehicleWheelDescription> & {
        MKT_BEGIN_PROFILER();
        return mWheelDescriptions;
    }

    auto VehicleComponent::IsValid() const -> bool {
        bool left{}, right{}, driven{};

        for ( const auto &wheel: mWheelDescriptions ) {
            if ( wheel.mRadius <= 0 || wheel.mWidth <= 0 || wheel.mSuspensionMin < 0 ||
                 wheel.mSuspensionMax < wheel.mSuspensionMin || wheel.mSuspensionFrequency <= 0 ||
                 glm::length2( wheel.mSuspensionDirection ) < 0.0001f || wheel.mSuspensionDamping < 0 ||
                 wheel.mMaxSteerAngle < 0 || wheel.mMaxSteerAngle >= glm::half_pi<float>() ||
                 wheel.mMaxBrakeTorque < 0 || wheel.mMaxHandBrakeTorque < 0 ) {
                return false;
            }

            left |= wheel.mPosition.x >= 0;
            right |= wheel.mPosition.x < 0;
            driven |= wheel.mDriven;
        }

        if ( !mWheelDescriptions.empty() && ( mVehicleType == VehicleType::eTracked ? !( left && right ) : !driven ) ) {
            return false;
        }

        if ( !mWheelDescriptions.empty() &&
             ( ( mVehicleType == VehicleType::eMotorcycle && mWheelDescriptions.size() != 2 ) ||
                 ( mVehicleType == VehicleType::eSixDof && mWheelDescriptions.size() != 4 ) ||
                 ( mVehicleType == VehicleType::eWheeled && mWheelDescriptions.size() % 2 != 0 ) ||
                 ( mVehicleType == VehicleType::eTracked && mWheelDescriptions.size() < 2 ) ) ) {
            return false;
        }

        const core::f32 values[]{ mHalfTrack, mHalfWheelbase, mWheelRadius, mWheelWidth,
            mSuspensionMin, mSuspensionMax, mMaxSteerDegrees, mEngineTorque,
            mSuspensionFrequency, mMaxPitchRollDegrees, mLongitudinalImpulseScale };

        for ( const auto value: values ) {
            if ( value <= 0.0f ) {
                return false;
            }
        }

        return mSuspensionMax >= mSuspensionMin && mMaxSteerDegrees < 90.0f &&
               mMaxPitchRollDegrees <= 180.0f && mSuspensionDamping >= 0.0f;
    }

    auto VehicleComponent::HasSameSettings( const VehicleComponent &other ) const -> bool {
        return mVehicleType == other.mVehicleType && mWheelDescriptions == other.mWheelDescriptions &&
               mHalfTrack == other.mHalfTrack && mHalfWheelbase == other.mHalfWheelbase &&
               mWheelRadius == other.mWheelRadius && mWheelWidth == other.mWheelWidth &&
               mSuspensionMin == other.mSuspensionMin && mSuspensionMax == other.mSuspensionMax &&
               mMaxSteerDegrees == other.mMaxSteerDegrees && mEngineTorque == other.mEngineTorque &&
               mWheelAnchorHeight == other.mWheelAnchorHeight && mCenterOfMassOffsetY == other.mCenterOfMassOffsetY &&
               mSuspensionFrequency == other.mSuspensionFrequency && mSuspensionDamping == other.mSuspensionDamping &&
               mMaxPitchRollDegrees == other.mMaxPitchRollDegrees && mLongitudinalImpulseScale == other.mLongitudinalImpulseScale &&
               mFourWheelDrive == other.mFourWheelDrive && mCylinderWheelCast == other.mCylinderWheelCast;
    }

    // Smallest radius or half extent a collider shape accepts.
    static constexpr core::f32 kMinimumColliderExtent{ 0.001f };

    // Stores the value and reports whether it differed, so setters bump revisions only on edits.
    template<typename T>
    static auto AssignChanged( T &field, const T &value ) -> bool {
        if ( field == value ) {
            return false;
        }

        field = value;

        return true;
    }

    RigidBodyComponent::RigidBodyComponent( const core::u64 bodyID )
        : mBodyID{ bodyID }, mIsValidBody{ true } {
    }

    RigidBodyComponent::RigidBodyComponent( const RigidBodyComponent &other ) {
        MKT_BEGIN_PROFILER();
        *this = other;
    }

    auto RigidBodyComponent::GetMass() const -> float {
        MKT_BEGIN_PROFILER();
        return mMass;
    }

    auto RigidBodyComponent::SetMass( const float mass ) -> void {
        MKT_BEGIN_PROFILER();

        if ( AssignChanged( mMass, math::Clamp( mass, 1.0f, GetMaxBodyMass() ) ) ) {
            BumpRevision();
        }
    }

    auto RigidBodyComponent::GetMaxBodyMass() -> float {
        MKT_BEGIN_PROFILER();
        return 300000.0f;
    }

    auto RigidBodyComponent::GetFriction() const -> float {
        MKT_BEGIN_PROFILER();
        return mFriction;
    }

    auto RigidBodyComponent::SetFriction( const float friction ) -> void {
        MKT_BEGIN_PROFILER();

        if ( AssignChanged( mFriction, math::Clamp( friction, 0.0f, 1.0f ) ) ) {
            BumpRevision();
        }
    }

    auto RigidBodyComponent::UseGravity() const -> bool {
        MKT_BEGIN_PROFILER();
        return mUseGravity;
    }

    auto RigidBodyComponent::SetUseGravity( const bool enabled ) -> void {
        MKT_BEGIN_PROFILER();

        if ( AssignChanged( mUseGravity, enabled ) ) {
            BumpRevision();
        }
    }

    auto RigidBodyComponent::SetFreezeRotation( const bool value ) -> void {
        if ( AssignChanged( mFreezeRotation, value ) ) {
            BumpRevision();
        }
    }

    auto RigidBodyComponent::IsRotationFrozen() const -> bool {
        return mFreezeRotation;
    }

    auto RigidBodyComponent::GetBodyType() const -> BodyType {
        MKT_BEGIN_PROFILER();
        return mBodyType;
    }

    auto RigidBodyComponent::IsBodyType( const BodyType type ) const -> bool {
        MKT_BEGIN_PROFILER();
        return mBodyType == type;
    }

    auto RigidBodyComponent::IsDynamic() const -> bool {
        MKT_BEGIN_PROFILER();
        return mBodyType == BodyType::eDynamic;
    }

    auto RigidBodyComponent::SetBodyType( const BodyType type ) -> void {
        MKT_BEGIN_PROFILER();

        if ( AssignChanged( mBodyType, type ) ) {
            BumpRevision();
        }
    }

    auto RigidBodyComponent::GetBodyID() const -> core::u64 {
        MKT_BEGIN_PROFILER();
        return mBodyID;
    }

    auto RigidBodyComponent::IsValidBodyID() const -> bool {
        MKT_BEGIN_PROFILER();
        return mIsValidBody;
    }

    auto RigidBodyComponent::SetLinearVelocity( float x, float y, float z ) -> void {
        MKT_BEGIN_PROFILER();

        if ( AssignChanged( mLinearVelocity, core::float3{ x, y, z } ) ) {
            BumpRevision();
        }
    }

    auto RigidBodyComponent::SetLinearVelocity( const core::float3 &velocity ) -> void {
        MKT_BEGIN_PROFILER();

        if ( AssignChanged( mLinearVelocity, velocity ) ) {
            BumpRevision();
        }
    }

    auto RigidBodyComponent::SetAngularVelocity( float x, float y, float z ) -> void {
        MKT_BEGIN_PROFILER();

        if ( AssignChanged( mAngularVelocity, core::float3{ x, y, z } ) ) {
            BumpRevision();
        }
    }

    auto RigidBodyComponent::SetAngularVelocity( const core::float3 &velocity ) -> void {
        MKT_BEGIN_PROFILER();

        if ( AssignChanged( mAngularVelocity, velocity ) ) {
            BumpRevision();
        }
    }

    auto RigidBodyComponent::GetLinearVelocity() const -> core::float3 {
        MKT_BEGIN_PROFILER();
        return mLinearVelocity;
    }

    auto RigidBodyComponent::GetAngularVelocity() const -> core::float3 {
        MKT_BEGIN_PROFILER();
        return mAngularVelocity;
    }

    auto RigidBodyComponent::SetBodyID( const core::u64 bodyID ) -> void {
        MKT_BEGIN_PROFILER();
        mBodyID = bodyID;
        mIsValidBody = true;
    }

    auto RigidBodyComponent::RemoveBodyID() -> void {
        MKT_BEGIN_PROFILER();
        mBodyID = 0;
        mIsValidBody = false;
    }

    auto RigidBodyComponent::SetRestitution( float value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( AssignChanged( mRestitution, math::Clamp( value, 0.0f, 1.0f ) ) ) {
            BumpRevision();
        }
    }

    auto RigidBodyComponent::GetRestitution() const -> float {
        MKT_BEGIN_PROFILER();
        return mRestitution;
    }

    auto MeshColliderComponent::IsConvex() const -> bool {
        MKT_BEGIN_PROFILER();
        return mConvex;
    }

    auto MeshColliderComponent::SetConvex( bool value ) -> void {
        MKT_BEGIN_PROFILER();
        mConvex = value;
    }

    auto MeshColliderComponent::GetOffset() const -> const core::float3 & {
        MKT_BEGIN_PROFILER();
        return mOffset;
    }

    auto MeshColliderComponent::SetOffset( const core::float3 &offset ) -> void {
        MKT_BEGIN_PROFILER();
        mOffset = offset;
    }

    auto MeshColliderComponent::IsTrigger() const -> bool {
        MKT_BEGIN_PROFILER();
        return mIsTrigger;
    }

    auto MeshColliderComponent::SetTrigger( const bool value ) -> void {
        MKT_BEGIN_PROFILER();
        mIsTrigger = value;
    }

    auto CapsuleColliderComponent::GetRadius() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mRadius;
    }

    auto CapsuleColliderComponent::SetRadius( const core::f32 radius ) -> void {
        MKT_BEGIN_PROFILER();

        if ( AssignChanged( mRadius, glm::max( radius, kMinimumColliderExtent ) ) ) {
            BumpRevision();
        }
    }

    auto CapsuleColliderComponent::GetHalfHeight() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mHalfHeight;
    }

    auto CapsuleColliderComponent::SetHalfHeight( const core::f32 height ) -> void {
        MKT_BEGIN_PROFILER();

        if ( AssignChanged( mHalfHeight, glm::max( height, 0.0f ) ) ) {
            BumpRevision();
        }
    }

    auto CapsuleColliderComponent::GetOffset() const -> const core::float3 & {
        MKT_BEGIN_PROFILER();
        return mOffset;
    }

    auto CapsuleColliderComponent::SetOffset( const core::float3 &offset ) -> void {
        MKT_BEGIN_PROFILER();

        if ( AssignChanged( mOffset, offset ) ) {
            BumpRevision();
        }
    }

    auto CapsuleColliderComponent::IsTrigger() const -> bool {
        MKT_BEGIN_PROFILER();
        return mIsTrigger;
    }

    auto CapsuleColliderComponent::SetTrigger( const bool value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( AssignChanged( mIsTrigger, value ) ) {
            BumpRevision();
        }
    }

    auto SphereColliderComponent::GetRadius() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mRadius;
    }

    auto SphereColliderComponent::SetRadius( const core::f32 radius ) -> void {
        MKT_BEGIN_PROFILER();

        if ( AssignChanged( mRadius, glm::max( radius, kMinimumColliderExtent ) ) ) {
            BumpRevision();
        }
    }

    auto SphereColliderComponent::GetOffset() const -> const core::float3 & {
        MKT_BEGIN_PROFILER();
        return mOffset;
    }

    auto SphereColliderComponent::SetOffset( const core::float3 &offset ) -> void {
        MKT_BEGIN_PROFILER();

        if ( AssignChanged( mOffset, offset ) ) {
            BumpRevision();
        }
    }

    auto SphereColliderComponent::IsTrigger() const -> bool {
        MKT_BEGIN_PROFILER();
        return mIsTrigger;
    }

    auto SphereColliderComponent::SetTrigger( const bool value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( AssignChanged( mIsTrigger, value ) ) {
            BumpRevision();
        }
    }

    auto BoxColliderComponent::GetHalfExtents() const -> const core::float3 & {
        MKT_BEGIN_PROFILER();
        return mHalfExtents;
    }

    auto BoxColliderComponent::SetHalfExtents( const core::float3 &extents ) -> void {
        MKT_BEGIN_PROFILER();

        if ( AssignChanged( mHalfExtents, glm::max( extents, core::float3{ kMinimumColliderExtent } ) ) ) {
            BumpRevision();
        }
    }

    auto BoxColliderComponent::GetOffset() const -> const core::float3 & {
        MKT_BEGIN_PROFILER();
        return mOffset;
    }

    auto BoxColliderComponent::SetOffset( const core::float3 &offset ) -> void {
        MKT_BEGIN_PROFILER();

        if ( AssignChanged( mOffset, offset ) ) {
            BumpRevision();
        }
    }

    auto BoxColliderComponent::IsTrigger() const -> bool {
        MKT_BEGIN_PROFILER();
        return mIsTrigger;
    }

    auto BoxColliderComponent::SetTrigger( const bool value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( AssignChanged( mIsTrigger, value ) ) {
            BumpRevision();
        }
    }

    // Authoring-only physics component accessors. No native bodies or constraints are owned here.
    auto HeightFieldColliderComponent::SetLandscapeEntityID( core::u64 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mLandscapeEntityID != value ) {
            mLandscapeEntityID = value;
            BumpRevision();
        }
    }

    auto HeightFieldColliderComponent::GetLandscapeEntityID() const -> core::u64 {
        MKT_BEGIN_PROFILER();
        return mLandscapeEntityID;
    }

    auto HeightFieldColliderComponent::SetHeightmap( const asset::AssetRef<asset::Texture> &value ) -> void {
        MKT_BEGIN_PROFILER();
        mHeightmap = value;
        BumpRevision();
    }

    auto HeightFieldColliderComponent::GetHeightmap() const -> const asset::AssetRef<asset::Texture> & {
        MKT_BEGIN_PROFILER();
        return mHeightmap;
    }

    auto HeightFieldColliderComponent::SetSampleSpacing( const core::float2 &value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mSampleSpacing != value ) {
            mSampleSpacing = value;
            BumpRevision();
        }
    }

    auto HeightFieldColliderComponent::GetSampleSpacing() const -> const core::float2 & {
        MKT_BEGIN_PROFILER();
        return mSampleSpacing;
    }

    auto HeightFieldColliderComponent::SetHeightScale( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mHeightScale != value ) {
            mHeightScale = value;
            BumpRevision();
        }
    }

    auto HeightFieldColliderComponent::GetHeightScale() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mHeightScale;
    }

    auto HeightFieldColliderComponent::SetBaseElevation( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mBaseElevation != value ) {
            mBaseElevation = value;
            BumpRevision();
        }
    }

    auto HeightFieldColliderComponent::GetBaseElevation() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mBaseElevation;
    }

    auto HeightFieldColliderComponent::SetOffset( const core::float3 &value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mOffset != value ) {
            mOffset = value;
            BumpRevision();
        }
    }

    auto HeightFieldColliderComponent::GetOffset() const -> const core::float3 & {
        MKT_BEGIN_PROFILER();
        return mOffset;
    }

    auto HeightFieldColliderComponent::SetTrigger( bool value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mTrigger != value ) {
            mTrigger = value;
            BumpRevision();
        }
    }

    auto HeightFieldColliderComponent::IsTrigger() const -> bool {
        MKT_BEGIN_PROFILER();
        return mTrigger;
    }

    auto HeightFieldColliderComponent::GetColliderType() -> physics::ColliderType {
        return physics::ColliderType::eHeightField;
    }

    auto CompoundColliderComponent::SetColliderEntities( const eastl::vector<core::u64> &value ) -> void {
        MKT_BEGIN_PROFILER();
        mColliderEntities = value;
        BumpRevision();
    }

    auto CompoundColliderComponent::GetColliderEntities() const -> const eastl::vector<core::u64> & {
        MKT_BEGIN_PROFILER();
        return mColliderEntities;
    }

    auto CompoundColliderComponent::SetMode( CompoundColliderMode value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mMode != value ) {
            mMode = value;
            BumpRevision();
        }
    }

    auto CompoundColliderComponent::GetMode() const -> CompoundColliderMode {
        MKT_BEGIN_PROFILER();
        return mMode;
    }

    auto CompoundColliderComponent::SetOffset( const core::float3 &value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mOffset != value ) {
            mOffset = value;
            BumpRevision();
        }
    }

    auto CompoundColliderComponent::GetOffset() const -> const core::float3 & {
        MKT_BEGIN_PROFILER();
        return mOffset;
    }

    auto CompoundColliderComponent::SetTrigger( bool value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mTrigger != value ) {
            mTrigger = value;
            BumpRevision();
        }
    }

    auto CompoundColliderComponent::IsTrigger() const -> bool {
        MKT_BEGIN_PROFILER();
        return mTrigger;
    }

    auto CompoundColliderComponent::GetColliderType() -> physics::ColliderType {
        return physics::ColliderType::eCompound;
    }

    auto CylinderColliderComponent::SetRadius( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mRadius != value ) {
            mRadius = value;
            BumpRevision();
        }
    }

    auto CylinderColliderComponent::GetRadius() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mRadius;
    }

    auto CylinderColliderComponent::SetHalfHeight( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mHalfHeight != value ) {
            mHalfHeight = value;
            BumpRevision();
        }
    }

    auto CylinderColliderComponent::GetHalfHeight() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mHalfHeight;
    }

    auto CylinderColliderComponent::SetOffset( const core::float3 &value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mOffset != value ) {
            mOffset = value;
            BumpRevision();
        }
    }

    auto CylinderColliderComponent::GetOffset() const -> const core::float3 & {
        MKT_BEGIN_PROFILER();
        return mOffset;
    }

    auto CylinderColliderComponent::SetTrigger( bool value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mTrigger != value ) {
            mTrigger = value;
            BumpRevision();
        }
    }

    auto CylinderColliderComponent::IsTrigger() const -> bool {
        MKT_BEGIN_PROFILER();
        return mTrigger;
    }

    auto CylinderColliderComponent::GetColliderType() -> physics::ColliderType {
        return physics::ColliderType::eCylinder;
    }

    auto TaperedCapsuleColliderComponent::SetTopRadius( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mTopRadius != value ) {
            mTopRadius = value;
            BumpRevision();
        }
    }

    auto TaperedCapsuleColliderComponent::GetTopRadius() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mTopRadius;
    }

    auto TaperedCapsuleColliderComponent::SetBottomRadius( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mBottomRadius != value ) {
            mBottomRadius = value;
            BumpRevision();
        }
    }

    auto TaperedCapsuleColliderComponent::GetBottomRadius() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mBottomRadius;
    }

    auto TaperedCapsuleColliderComponent::SetHalfHeight( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mHalfHeight != value ) {
            mHalfHeight = value;
            BumpRevision();
        }
    }

    auto TaperedCapsuleColliderComponent::GetHalfHeight() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mHalfHeight;
    }

    auto TaperedCapsuleColliderComponent::SetOffset( const core::float3 &value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mOffset != value ) {
            mOffset = value;
            BumpRevision();
        }
    }

    auto TaperedCapsuleColliderComponent::GetOffset() const -> const core::float3 & {
        MKT_BEGIN_PROFILER();
        return mOffset;
    }

    auto TaperedCapsuleColliderComponent::SetTrigger( bool value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mTrigger != value ) {
            mTrigger = value;
            BumpRevision();
        }
    }

    auto TaperedCapsuleColliderComponent::IsTrigger() const -> bool {
        MKT_BEGIN_PROFILER();
        return mTrigger;
    }

    auto TaperedCapsuleColliderComponent::GetColliderType() -> physics::ColliderType {
        return physics::ColliderType::eTaperedCapsule;
    }

    auto TaperedCylinderColliderComponent::SetTopRadius( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mTopRadius != value ) {
            mTopRadius = value;
            BumpRevision();
        }
    }

    auto TaperedCylinderColliderComponent::GetTopRadius() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mTopRadius;
    }

    auto TaperedCylinderColliderComponent::SetBottomRadius( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mBottomRadius != value ) {
            mBottomRadius = value;
            BumpRevision();
        }
    }

    auto TaperedCylinderColliderComponent::GetBottomRadius() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mBottomRadius;
    }

    auto TaperedCylinderColliderComponent::SetHalfHeight( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mHalfHeight != value ) {
            mHalfHeight = value;
            BumpRevision();
        }
    }

    auto TaperedCylinderColliderComponent::GetHalfHeight() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mHalfHeight;
    }

    auto TaperedCylinderColliderComponent::SetOffset( const core::float3 &value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mOffset != value ) {
            mOffset = value;
            BumpRevision();
        }
    }

    auto TaperedCylinderColliderComponent::GetOffset() const -> const core::float3 & {
        MKT_BEGIN_PROFILER();
        return mOffset;
    }

    auto TaperedCylinderColliderComponent::SetTrigger( bool value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mTrigger != value ) {
            mTrigger = value;
            BumpRevision();
        }
    }

    auto TaperedCylinderColliderComponent::IsTrigger() const -> bool {
        MKT_BEGIN_PROFILER();
        return mTrigger;
    }

    auto TaperedCylinderColliderComponent::GetColliderType() -> physics::ColliderType {
        return physics::ColliderType::eTaperedCylinder;
    }

    auto PlaneColliderComponent::SetNormal( const core::float3 &value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mNormal != value ) {
            mNormal = value;
            BumpRevision();
        }
    }

    auto PlaneColliderComponent::GetNormal() const -> const core::float3 & {
        MKT_BEGIN_PROFILER();
        return mNormal;
    }

    auto PlaneColliderComponent::SetDistance( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mDistance != value ) {
            mDistance = value;
            BumpRevision();
        }
    }

    auto PlaneColliderComponent::GetDistance() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mDistance;
    }

    auto PlaneColliderComponent::SetOffset( const core::float3 &value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mOffset != value ) {
            mOffset = value;
            BumpRevision();
        }
    }

    auto PlaneColliderComponent::GetOffset() const -> const core::float3 & {
        MKT_BEGIN_PROFILER();
        return mOffset;
    }

    auto PlaneColliderComponent::SetTrigger( bool value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mTrigger != value ) {
            mTrigger = value;
            BumpRevision();
        }
    }

    auto PlaneColliderComponent::IsTrigger() const -> bool {
        MKT_BEGIN_PROFILER();
        return mTrigger;
    }

    auto PlaneColliderComponent::GetColliderType() -> physics::ColliderType {
        return physics::ColliderType::ePlane;
    }

    auto JointComponent::SetBodyAEntityID( core::u64 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mBodyAEntityID != value ) {
            mBodyAEntityID = value;
            BumpRevision();
        }
    }

    auto JointComponent::GetBodyAEntityID() const -> core::u64 {
        MKT_BEGIN_PROFILER();
        return mBodyAEntityID;
    }

    auto JointComponent::SetBodyBEntityID( core::u64 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mBodyBEntityID != value ) {
            mBodyBEntityID = value;
            BumpRevision();
        }
    }

    auto JointComponent::GetBodyBEntityID() const -> core::u64 {
        MKT_BEGIN_PROFILER();
        return mBodyBEntityID;
    }

    auto JointComponent::SetAnchorA( const core::float3 &value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mAnchorA != value ) {
            mAnchorA = value;
            BumpRevision();
        }
    }

    auto JointComponent::GetAnchorA() const -> const core::float3 & {
        MKT_BEGIN_PROFILER();
        return mAnchorA;
    }

    auto JointComponent::SetAnchorB( const core::float3 &value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mAnchorB != value ) {
            mAnchorB = value;
            BumpRevision();
        }
    }

    auto JointComponent::GetAnchorB() const -> const core::float3 & {
        MKT_BEGIN_PROFILER();
        return mAnchorB;
    }

    auto JointComponent::SetRotationA( const core::quat &value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mRotationA != value ) {
            mRotationA = value;
            BumpRevision();
        }
    }

    auto JointComponent::GetRotationA() const -> const core::quat & {
        MKT_BEGIN_PROFILER();
        return mRotationA;
    }

    auto JointComponent::SetRotationB( const core::quat &value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mRotationB != value ) {
            mRotationB = value;
            BumpRevision();
        }
    }

    auto JointComponent::GetRotationB() const -> const core::quat & {
        MKT_BEGIN_PROFILER();
        return mRotationB;
    }

    auto JointComponent::SetCollideConnected( bool value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mCollideConnected != value ) {
            mCollideConnected = value;
            BumpRevision();
        }
    }

    auto JointComponent::CanConnectedBodiesCollide() const -> bool {
        MKT_BEGIN_PROFILER();
        return mCollideConnected;
    }

    auto JointComponent::SetEnabled( bool value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mEnabled != value ) {
            mEnabled = value;
            BumpRevision();
        }
    }

    // The running joint does not change, so its revision does not either.
    auto JointComponent::SetBreakForce( const core::f32 value ) -> void {
        mBreakForce = eastl::max( value, 0.0f );
    }

    auto JointComponent::GetBreakForce() const -> core::f32 {
        return mBreakForce;
    }

    auto JointComponent::IsEnabled() const -> bool {
        MKT_BEGIN_PROFILER();
        return mEnabled;
    }

    auto DistanceJointComponent::SetMinDistance( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mMinDistance != value ) {
            mMinDistance = value;
            BumpRevision();
        }
    }

    auto DistanceJointComponent::GetMinDistance() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mMinDistance;
    }

    auto DistanceJointComponent::SetMaxDistance( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mMaxDistance != value ) {
            mMaxDistance = value;
            BumpRevision();
        }
    }

    auto DistanceJointComponent::GetMaxDistance() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mMaxDistance;
    }

    auto DistanceJointComponent::SetSpring( const JointSpringSettings &value ) -> void {
        MKT_BEGIN_PROFILER();
        mSpring = value;
        BumpRevision();
    }

    auto DistanceJointComponent::GetSpring() const -> const JointSpringSettings & {
        MKT_BEGIN_PROFILER();
        return mSpring;
    }

    auto HingeJointComponent::SetMinAngle( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mMinAngle != value ) {
            mMinAngle = value;
            BumpRevision();
        }
    }

    auto HingeJointComponent::GetMinAngle() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mMinAngle;
    }

    auto HingeJointComponent::SetMaxAngle( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mMaxAngle != value ) {
            mMaxAngle = value;
            BumpRevision();
        }
    }

    auto HingeJointComponent::GetMaxAngle() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mMaxAngle;
    }

    auto HingeJointComponent::SetLimitSpring( const JointSpringSettings &value ) -> void {
        MKT_BEGIN_PROFILER();
        mLimitSpring = value;
        BumpRevision();
    }

    auto HingeJointComponent::GetLimitSpring() const -> const JointSpringSettings & {
        MKT_BEGIN_PROFILER();
        return mLimitSpring;
    }

    auto HingeJointComponent::SetMotor( const JointMotorSettings &value ) -> void {
        MKT_BEGIN_PROFILER();
        mMotor = value;
        BumpRevision();
    }

    auto HingeJointComponent::GetMotor() const -> const JointMotorSettings & {
        MKT_BEGIN_PROFILER();
        return mMotor;
    }

    auto SliderJointComponent::SetMinDistance( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mMinDistance != value ) {
            mMinDistance = value;
            BumpRevision();
        }
    }

    auto SliderJointComponent::GetMinDistance() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mMinDistance;
    }

    auto SliderJointComponent::SetMaxDistance( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mMaxDistance != value ) {
            mMaxDistance = value;
            BumpRevision();
        }
    }

    auto SliderJointComponent::GetMaxDistance() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mMaxDistance;
    }

    auto SliderJointComponent::SetLimitSpring( const JointSpringSettings &value ) -> void {
        MKT_BEGIN_PROFILER();
        mLimitSpring = value;
        BumpRevision();
    }

    auto SliderJointComponent::GetLimitSpring() const -> const JointSpringSettings & {
        MKT_BEGIN_PROFILER();
        return mLimitSpring;
    }

    auto SliderJointComponent::SetMotor( const JointMotorSettings &value ) -> void {
        MKT_BEGIN_PROFILER();
        mMotor = value;
        BumpRevision();
    }

    auto SliderJointComponent::GetMotor() const -> const JointMotorSettings & {
        MKT_BEGIN_PROFILER();
        return mMotor;
    }

    auto ConeJointComponent::SetHalfConeAngle( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mHalfConeAngle != value ) {
            mHalfConeAngle = value;
            BumpRevision();
        }
    }

    auto ConeJointComponent::GetHalfConeAngle() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mHalfConeAngle;
    }

    auto SwingTwistJointComponent::SetNormalHalfConeAngle( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mNormalHalfConeAngle != value ) {
            mNormalHalfConeAngle = value;
            BumpRevision();
        }
    }

    auto SwingTwistJointComponent::GetNormalHalfConeAngle() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mNormalHalfConeAngle;
    }

    auto SwingTwistJointComponent::SetPlaneHalfConeAngle( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mPlaneHalfConeAngle != value ) {
            mPlaneHalfConeAngle = value;
            BumpRevision();
        }
    }

    auto SwingTwistJointComponent::GetPlaneHalfConeAngle() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mPlaneHalfConeAngle;
    }

    auto SwingTwistJointComponent::SetMinTwistAngle( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mMinTwistAngle != value ) {
            mMinTwistAngle = value;
            BumpRevision();
        }
    }

    auto SwingTwistJointComponent::GetMinTwistAngle() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mMinTwistAngle;
    }

    auto SwingTwistJointComponent::SetMaxTwistAngle( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mMaxTwistAngle != value ) {
            mMaxTwistAngle = value;
            BumpRevision();
        }
    }

    auto SwingTwistJointComponent::GetMaxTwistAngle() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mMaxTwistAngle;
    }

    auto SwingTwistJointComponent::SetMotors( const eastl::array<JointMotorSettings, 3> &value ) -> void {
        MKT_BEGIN_PROFILER();
        mMotors = value;
        BumpRevision();
    }

    auto SwingTwistJointComponent::GetMotors() const -> const eastl::array<JointMotorSettings, 3> & {
        MKT_BEGIN_PROFILER();
        return mMotors;
    }

    auto SixDofJointComponent::SetTranslationMotion( const eastl::array<JointAxisMotion, 3> &value ) -> void {
        MKT_BEGIN_PROFILER();
        mTranslationMotion = value;
        BumpRevision();
    }

    auto SixDofJointComponent::GetTranslationMotion() const -> const eastl::array<JointAxisMotion, 3> & {
        MKT_BEGIN_PROFILER();
        return mTranslationMotion;
    }

    auto SixDofJointComponent::SetRotationMotion( const eastl::array<JointAxisMotion, 3> &value ) -> void {
        MKT_BEGIN_PROFILER();
        mRotationMotion = value;
        BumpRevision();
    }

    auto SixDofJointComponent::GetRotationMotion() const -> const eastl::array<JointAxisMotion, 3> & {
        MKT_BEGIN_PROFILER();
        return mRotationMotion;
    }

    auto SixDofJointComponent::SetMinTranslation( const core::float3 &value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mMinTranslation != value ) {
            mMinTranslation = value;
            BumpRevision();
        }
    }

    auto SixDofJointComponent::GetMinTranslation() const -> const core::float3 & {
        MKT_BEGIN_PROFILER();
        return mMinTranslation;
    }

    auto SixDofJointComponent::SetMaxTranslation( const core::float3 &value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mMaxTranslation != value ) {
            mMaxTranslation = value;
            BumpRevision();
        }
    }

    auto SixDofJointComponent::GetMaxTranslation() const -> const core::float3 & {
        MKT_BEGIN_PROFILER();
        return mMaxTranslation;
    }

    auto SixDofJointComponent::SetMinRotation( const core::float3 &value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mMinRotation != value ) {
            mMinRotation = value;
            BumpRevision();
        }
    }

    auto SixDofJointComponent::GetMinRotation() const -> const core::float3 & {
        MKT_BEGIN_PROFILER();
        return mMinRotation;
    }

    auto SixDofJointComponent::SetMaxRotation( const core::float3 &value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mMaxRotation != value ) {
            mMaxRotation = value;
            BumpRevision();
        }
    }

    auto SixDofJointComponent::GetMaxRotation() const -> const core::float3 & {
        MKT_BEGIN_PROFILER();
        return mMaxRotation;
    }

    auto SixDofJointComponent::SetMotors( const eastl::array<JointMotorSettings, 6> &value ) -> void {
        MKT_BEGIN_PROFILER();
        mMotors = value;
        BumpRevision();
    }

    auto SixDofJointComponent::GetMotors() const -> const eastl::array<JointMotorSettings, 6> & {
        MKT_BEGIN_PROFILER();
        return mMotors;
    }

    auto PathJointComponent::SetControlPoints( const eastl::vector<JointPathPoint> &value ) -> void {
        MKT_BEGIN_PROFILER();
        mControlPoints = value;
        BumpRevision();
    }

    auto PathJointComponent::GetControlPoints() const -> const eastl::vector<JointPathPoint> & {
        MKT_BEGIN_PROFILER();
        return mControlPoints;
    }

    auto PathJointComponent::SetLooping( bool value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mLooping != value ) {
            mLooping = value;
            BumpRevision();
        }
    }

    auto PathJointComponent::IsLooping() const -> bool {
        MKT_BEGIN_PROFILER();
        return mLooping;
    }

    auto PathJointComponent::SetInitialFraction( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mInitialFraction != value ) {
            mInitialFraction = value;
            BumpRevision();
        }
    }

    auto PathJointComponent::GetInitialFraction() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mInitialFraction;
    }

    auto PathJointComponent::SetMaxFrictionForce( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mMaxFrictionForce != value ) {
            mMaxFrictionForce = value;
            BumpRevision();
        }
    }

    auto PathJointComponent::GetMaxFrictionForce() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mMaxFrictionForce;
    }

    auto PathJointComponent::SetMotor( const JointMotorSettings &value ) -> void {
        MKT_BEGIN_PROFILER();
        mMotor = value;
        BumpRevision();
    }

    auto PathJointComponent::GetMotor() const -> const JointMotorSettings & {
        MKT_BEGIN_PROFILER();
        return mMotor;
    }

    auto GearJointComponent::SetHingeAEntityID( core::u64 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mHingeAEntityID != value ) {
            mHingeAEntityID = value;
            BumpRevision();
        }
    }

    auto GearJointComponent::GetHingeAEntityID() const -> core::u64 {
        MKT_BEGIN_PROFILER();
        return mHingeAEntityID;
    }

    auto GearJointComponent::SetHingeBEntityID( core::u64 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mHingeBEntityID != value ) {
            mHingeBEntityID = value;
            BumpRevision();
        }
    }

    auto GearJointComponent::GetHingeBEntityID() const -> core::u64 {
        MKT_BEGIN_PROFILER();
        return mHingeBEntityID;
    }

    auto GearJointComponent::SetRatio( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mRatio != value ) {
            mRatio = value;
            BumpRevision();
        }
    }

    auto GearJointComponent::GetRatio() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mRatio;
    }

    auto RackAndPinionJointComponent::SetHingeEntityID( core::u64 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mHingeEntityID != value ) {
            mHingeEntityID = value;
            BumpRevision();
        }
    }

    auto RackAndPinionJointComponent::GetHingeEntityID() const -> core::u64 {
        MKT_BEGIN_PROFILER();
        return mHingeEntityID;
    }

    auto RackAndPinionJointComponent::SetSliderEntityID( core::u64 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mSliderEntityID != value ) {
            mSliderEntityID = value;
            BumpRevision();
        }
    }

    auto RackAndPinionJointComponent::GetSliderEntityID() const -> core::u64 {
        MKT_BEGIN_PROFILER();
        return mSliderEntityID;
    }

    auto RackAndPinionJointComponent::SetRatio( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mRatio != value ) {
            mRatio = value;
            BumpRevision();
        }
    }

    auto RackAndPinionJointComponent::GetRatio() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mRatio;
    }

    auto PulleyJointComponent::SetFixedPointA( const core::float3 &value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mFixedPointA != value ) {
            mFixedPointA = value;
            BumpRevision();
        }
    }

    auto PulleyJointComponent::GetFixedPointA() const -> const core::float3 & {
        MKT_BEGIN_PROFILER();
        return mFixedPointA;
    }

    auto PulleyJointComponent::SetFixedPointB( const core::float3 &value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mFixedPointB != value ) {
            mFixedPointB = value;
            BumpRevision();
        }
    }

    auto PulleyJointComponent::GetFixedPointB() const -> const core::float3 & {
        MKT_BEGIN_PROFILER();
        return mFixedPointB;
    }

    auto PulleyJointComponent::SetRatio( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mRatio != value ) {
            mRatio = value;
            BumpRevision();
        }
    }

    auto PulleyJointComponent::GetRatio() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mRatio;
    }

    auto PulleyJointComponent::SetMinLength( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mMinLength != value ) {
            mMinLength = value;
            BumpRevision();
        }
    }

    auto PulleyJointComponent::GetMinLength() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mMinLength;
    }

    auto PulleyJointComponent::SetMaxLength( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mMaxLength != value ) {
            mMaxLength = value;
            BumpRevision();
        }
    }

    auto PulleyJointComponent::GetMaxLength() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mMaxLength;
    }

    auto CharacterControllerComponent::SetControllerType( CharacterControllerType value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mControllerType != value ) {
            mControllerType = value;
            BumpRevision();
        }
    }

    auto CharacterControllerComponent::SetMoveVelocity( const core::float3 &velocity ) -> void {
        mMoveVelocity = velocity;
    }

    auto CharacterControllerComponent::RequestJump( const core::f32 speed ) -> void {
        mPendingJump = glm::max( mPendingJump, speed );
    }

    auto CharacterControllerComponent::ConsumeJump() -> core::f32 {
        const auto jump{ mPendingJump };
        mPendingJump = 0.0f;
        return jump;
    }

    auto CharacterControllerComponent::SetGrounded( const bool grounded ) -> void {
        mGrounded = grounded;
    }

    auto CharacterControllerComponent::ResetInputs() -> void {
        mMoveVelocity = {};
        mPendingJump = 0.0f;
        mGrounded = false;
    }

    auto CharacterControllerComponent::GetMoveVelocity() const -> const core::float3 & {
        return mMoveVelocity;
    }

    auto CharacterControllerComponent::IsGrounded() const -> bool {
        return mGrounded;
    }

    auto CharacterControllerComponent::GetControllerType() const -> CharacterControllerType {
        MKT_BEGIN_PROFILER();
        return mControllerType;
    }

    auto CharacterControllerComponent::SetRadius( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mRadius != value ) {
            mRadius = value;
            BumpRevision();
        }
    }

    auto CharacterControllerComponent::GetRadius() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mRadius;
    }

    auto CharacterControllerComponent::SetHalfHeight( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mHalfHeight != value ) {
            mHalfHeight = value;
            BumpRevision();
        }
    }

    auto CharacterControllerComponent::GetHalfHeight() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mHalfHeight;
    }

    auto CharacterControllerComponent::SetMaxSlopeAngle( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mMaxSlopeAngle != value ) {
            mMaxSlopeAngle = value;
            BumpRevision();
        }
    }

    auto CharacterControllerComponent::GetMaxSlopeAngle() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mMaxSlopeAngle;
    }

    auto CharacterControllerComponent::SetMaxStepHeight( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mMaxStepHeight != value ) {
            mMaxStepHeight = value;
            BumpRevision();
        }
    }

    auto CharacterControllerComponent::GetMaxStepHeight() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mMaxStepHeight;
    }

    auto CharacterControllerComponent::SetMaxStrength( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mMaxStrength != value ) {
            mMaxStrength = value;
            BumpRevision();
        }
    }

    auto CharacterControllerComponent::GetMaxStrength() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mMaxStrength;
    }

    auto CharacterControllerComponent::SetGravityFactor( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mGravityFactor != value ) {
            mGravityFactor = value;
            BumpRevision();
        }
    }

    auto CharacterControllerComponent::GetGravityFactor() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mGravityFactor;
    }

    auto CharacterControllerComponent::SetStickToFloor( bool value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mStickToFloor != value ) {
            mStickToFloor = value;
            BumpRevision();
        }
    }

    auto CharacterControllerComponent::DoesStickToFloor() const -> bool {
        MKT_BEGIN_PROFILER();
        return mStickToFloor;
    }

    auto CharacterControllerComponent::SetEnabled( bool value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mEnabled != value ) {
            mEnabled = value;
            BumpRevision();
        }
    }

    auto CharacterControllerComponent::IsEnabled() const -> bool {
        MKT_BEGIN_PROFILER();
        return mEnabled;
    }

    auto RagdollComponent::SetMode( const RagdollMode value ) -> void {
        if ( mMode != value ) {
            mMode = value;
            mResting = false;
            BumpRevision();
        }
    }

    auto RagdollComponent::SetStrength( const core::f32 value ) -> void {
        mStrength = glm::clamp( value, 0.0f, 1.0f );
        BumpRevision();
    }

    auto RagdollComponent::SetGetUpClips( const eastl::vector<eastl::string> &value ) -> void {
        mGetUpClips = value;
        BumpRevision();
    }

    auto RagdollComponent::SetEnabled( const bool value ) -> void {
        if ( mEnabled != value ) {
            mEnabled = value;
            BumpRevision();
        }
    }

    auto RagdollComponent::Push( const RagdollPush &push ) -> void {
        mPushes.push_back( push );
    }

    auto RagdollComponent::SetPartStrength( const RagdollStrength &strength ) -> void {
        mPartStrengths.push_back( strength );
    }

    auto RagdollComponent::GetUp( const core::f32 seconds ) -> void {
        mGetUp = glm::max( seconds, 0.0f );
    }

    auto RagdollComponent::SetLying( const bool resting, const bool faceDown ) -> void {
        mResting = resting;
        mFaceDown = faceDown;
    }

    auto RagdollComponent::TakePushes() -> eastl::vector<RagdollPush> {
        return eastl::exchange( mPushes, {} );
    }

    auto RagdollComponent::TakePartStrengths() -> eastl::vector<RagdollStrength> {
        return eastl::exchange( mPartStrengths, {} );
    }

    auto RagdollComponent::TakeGetUp() -> eastl::optional<core::f32> {
        return eastl::exchange( mGetUp, eastl::nullopt );
    }

    auto RagdollComponent::GetMode() const -> RagdollMode {
        return mMode;
    }

    auto RagdollComponent::GetStrength() const -> core::f32 {
        return mStrength;
    }

    auto RagdollComponent::GetGetUpClips() const -> const eastl::vector<eastl::string> & {
        return mGetUpClips;
    }

    auto RagdollComponent::IsEnabled() const -> bool {
        return mEnabled;
    }

    auto RagdollComponent::IsResting() const -> bool {
        return mResting;
    }

    auto RagdollComponent::IsFaceDown() const -> bool {
        return mFaceDown;
    }

    auto SoftBodyComponent::SetModel( const asset::AssetRef<asset::Model> &value ) -> void {
        MKT_BEGIN_PROFILER();
        mModel = value;
        BumpRevision();
    }

    auto SoftBodyComponent::GetModel() const -> const asset::AssetRef<asset::Model> & {
        MKT_BEGIN_PROFILER();
        return mModel;
    }

    auto SoftBodyComponent::SetMeshIndex( core::u32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mMeshIndex != value ) {
            mMeshIndex = value;
            BumpRevision();
        }
    }

    auto SoftBodyComponent::GetMeshIndex() const -> core::u32 {
        MKT_BEGIN_PROFILER();
        return mMeshIndex;
    }

    auto SoftBodyComponent::SetVertexMass( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mVertexMass != value ) {
            mVertexMass = value;
            BumpRevision();
        }
    }

    auto SoftBodyComponent::GetVertexMass() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mVertexMass;
    }

    auto SoftBodyComponent::SetGravityFactor( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mGravityFactor != value ) {
            mGravityFactor = value;
            BumpRevision();
        }
    }

    auto SoftBodyComponent::GetGravityFactor() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mGravityFactor;
    }

    auto SoftBodyComponent::SetLinearDamping( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mLinearDamping != value ) {
            mLinearDamping = value;
            BumpRevision();
        }
    }

    auto SoftBodyComponent::GetLinearDamping() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mLinearDamping;
    }

    auto SoftBodyComponent::SetPressure( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mPressure != value ) {
            mPressure = value;
            BumpRevision();
        }
    }

    auto SoftBodyComponent::GetPressure() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mPressure;
    }

    auto SoftBodyComponent::SetEdgeCompliance( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mEdgeCompliance != value ) {
            mEdgeCompliance = value;
            BumpRevision();
        }
    }

    SoftBodyComponent::SoftBodyComponent( const core::u32 solverIterations ) {
        SetSolverIterations( solverIterations );
    }

    auto SoftBodyComponent::SetSolverIterations( const core::u32 value ) -> void {
        MKT_BEGIN_PROFILER();
        const auto iterations{ glm::clamp( value, kMinSoftBodySolverIterations, kMaxSoftBodySolverIterations ) };

        if ( mSolverIterations != iterations ) {
            mSolverIterations = iterations;
            BumpRevision();
        }
    }

    auto SoftBodyComponent::GetSolverIterations() const -> core::u32 {
        MKT_BEGIN_PROFILER();
        return mSolverIterations;
    }

    auto SoftBodyComponent::GetEdgeCompliance() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mEdgeCompliance;
    }

    auto SoftBodyComponent::SetPinnedVertices( const eastl::vector<core::u32> &value ) -> void {
        MKT_BEGIN_PROFILER();
        mPinnedVertices = value;
        BumpRevision();
    }

    auto SoftBodyComponent::GetPinnedVertices() const -> const eastl::vector<core::u32> & {
        MKT_BEGIN_PROFILER();
        return mPinnedVertices;
    }

    auto SoftBodyComponent::SetEnabled( bool value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mEnabled != value ) {
            mEnabled = value;
            BumpRevision();
        }
    }

    auto SoftBodyComponent::IsEnabled() const -> bool {
        MKT_BEGIN_PROFILER();
        return mEnabled;
    }

    ClothComponent::ClothComponent()
        : SoftBodyComponent{ kDefaultClothSolverIterations } {
    }

    auto ClothComponent::SetBendCompliance( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mBendCompliance != value ) {
            mBendCompliance = value;
            BumpRevision();
        }
    }

    auto ClothComponent::GetBendCompliance() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mBendCompliance;
    }

    auto ClothComponent::SetDrag( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mDrag != value ) {
            mDrag = value;
        }
    }

    auto ClothComponent::GetDrag() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mDrag;
    }

    auto ClothComponent::SetLift( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mLift != value ) {
            mLift = value;
        }
    }

    auto ClothComponent::GetLift() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mLift;
    }

    auto ClothComponent::SetWindVelocity( const core::float3 &velocity ) -> void {
        mWindVelocity = velocity;
    }

    auto ClothComponent::SetWindGustStrength( core::f32 strength ) -> void {
        mWindGustStrength = strength;
    }

    auto ClothComponent::GetWindVelocity() const -> const core::float3 & {
        return mWindVelocity;
    }

    auto ClothComponent::GetWindGustStrength() const -> core::f32 {
        return mWindGustStrength;
    }

    auto BuoyancyComponent::SetWaterVolumeEntityID( core::u64 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mWaterVolumeEntityID != value ) {
            mWaterVolumeEntityID = value;
            BumpRevision();
        }
    }

    auto BuoyancyComponent::GetWaterVolumeEntityID() const -> core::u64 {
        MKT_BEGIN_PROFILER();
        return mWaterVolumeEntityID;
    }

    auto BuoyancyComponent::SetBuoyancyFactor( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mBuoyancyFactor != value ) {
            mBuoyancyFactor = value;
            BumpRevision();
        }
    }

    auto BuoyancyComponent::GetBuoyancyFactor() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mBuoyancyFactor;
    }

    auto BuoyancyComponent::SetLinearDrag( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mLinearDrag != value ) {
            mLinearDrag = value;
            BumpRevision();
        }
    }

    auto BuoyancyComponent::GetLinearDrag() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mLinearDrag;
    }

    auto BuoyancyComponent::SetAngularDrag( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mAngularDrag != value ) {
            mAngularDrag = value;
            BumpRevision();
        }
    }

    auto BuoyancyComponent::GetAngularDrag() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mAngularDrag;
    }

    auto BuoyancyComponent::SetEnabled( bool value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mEnabled != value ) {
            mEnabled = value;
            BumpRevision();
        }
    }

    auto BuoyancyComponent::IsEnabled() const -> bool {
        MKT_BEGIN_PROFILER();
        return mEnabled;
    }

    auto WaterVolumeComponent::SetHalfExtents( const core::float3 &value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mHalfExtents != value ) {
            mHalfExtents = value;
            BumpRevision();
        }
    }

    auto WaterVolumeComponent::GetHalfExtents() const -> const core::float3 & {
        MKT_BEGIN_PROFILER();
        return mHalfExtents;
    }

    auto WaterVolumeComponent::SetSurfaceOffset( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mSurfaceOffset != value ) {
            mSurfaceOffset = value;
            BumpRevision();
        }
    }

    auto WaterVolumeComponent::GetSurfaceOffset() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mSurfaceOffset;
    }

    auto WaterVolumeComponent::SetDensity( core::f32 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mDensity != value ) {
            mDensity = value;
            BumpRevision();
        }
    }

    auto WaterVolumeComponent::GetDensity() const -> core::f32 {
        MKT_BEGIN_PROFILER();
        return mDensity;
    }

    auto WaterVolumeComponent::SetFlowVelocity( const core::float3 &value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mFlowVelocity != value ) {
            mFlowVelocity = value;
            BumpRevision();
        }
    }

    auto WaterVolumeComponent::GetFlowVelocity() const -> const core::float3 & {
        MKT_BEGIN_PROFILER();
        return mFlowVelocity;
    }

    auto WaterVolumeComponent::SetWaterSurfaceEntityID( core::u64 value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mWaterSurfaceEntityID != value ) {
            mWaterSurfaceEntityID = value;
            BumpRevision();
        }
    }

    auto WaterVolumeComponent::GetWaterSurfaceEntityID() const -> core::u64 {
        MKT_BEGIN_PROFILER();
        return mWaterSurfaceEntityID;
    }

    auto WaterVolumeComponent::SetEnabled( bool value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mEnabled != value ) {
            mEnabled = value;
            BumpRevision();
        }
    }

    auto WaterVolumeComponent::IsEnabled() const -> bool {
        MKT_BEGIN_PROFILER();
        return mEnabled;
    }
}// namespace mikoto::scene
