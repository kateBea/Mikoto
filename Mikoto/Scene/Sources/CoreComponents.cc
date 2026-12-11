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

#include <atomic>

#include <EASTL/utility.h>

#include <glm/glm.hpp>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Math/Math.hh>

#include <Scene/Components/CoreComponents.hh>
#include <Scene/World.hh>

namespace mikoto::scene {

    TagComponent::TagComponent( eastl::string_view tag, bool active )
        : mTag{ tag }, mIsActive{ active } {
    }

    auto TagComponent::GetGuid() const -> core::u32 {
        return mGuid;
    }

    auto TagComponent::GetGuidObject() -> math::random::Guid & {
        // Mutable identity access is rare (duplication); publish its pending edit.
        NotifyGeometryChanged( false );
        return mGuid;
    }

    auto TagComponent::IsActive() const -> bool {
        return mIsActive;
    }

    auto TagComponent::GetTag() const -> const eastl::string & {
        MKT_BEGIN_PROFILER();
        return mTag;
    }

    auto TagComponent::SetTag( eastl::string_view newName ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mTag == newName ) {
            return;
        }

        mTag = newName;

        if ( mScene ) {
            mScene->NotifyHierarchyChanged( false );
        }
    }

    TagComponent::TagComponent( const TagComponent &other )
        : mGuid{ other.mGuid }, mTag{ other.mTag }, mIsActive{ other.mIsActive } {
    }

    TagComponent::TagComponent( TagComponent &&other ) noexcept
        : GeometryChangeSource{ eastl::move( other ) },
          mScene{ other.mScene },
          mTag{ eastl::move( other.mTag ) },
          mGuid{ other.mGuid },
          mIsActive{ other.mIsActive } {
        other.mScene = nullptr;
    }

    auto TagComponent::operator=( const TagComponent &other ) -> TagComponent & {
        if ( this != &other ) {
            // Assignment edits the destination entity; it must not subscribe to
            // the source scene or replace the GUID used by the owning scene map.
            SetTag( other.mTag );
            mIsActive = other.mIsActive;
            GeometryChangeSource::operator=( other );
        }

        return *this;
    }

    auto TagComponent::operator=( TagComponent &&other ) noexcept -> TagComponent & {
        if ( this != &other ) {
            // EnTT may move components when compacting storage. Transfer their
            // ownership and identity along with the data in that case.
            GeometryChangeSource::operator=( eastl::move( other ) );
            mScene = other.mScene;
            mGuid = other.mGuid;
            mTag = eastl::move( other.mTag );
            mIsActive = other.mIsActive;
            other.mScene = nullptr;
        }

        return *this;
    }

    RelationComponent::RelationComponent( const RelationComponent &other )
        : mParent{ other.mParent }, mChildrenIDs{ other.mChildrenIDs } {
    }

    auto RelationComponent::operator=( const RelationComponent &other ) -> RelationComponent & {
        if ( this != &other ) {
            if ( mScene ) {
                // An attached relation owns its children. Copying another
                // entity's child IDs would create two owners for one subtree.
                SetParent( other.mParent.value_or( 0 ) );
            }
            else {
                mParent = other.mParent;
                mChildrenIDs = other.mChildrenIDs;
            }
        }

        return *this;
    }

    auto RelationComponent::RegisterChild( core::u64 id ) -> void {
        if ( mChildrenIDs.insert( id ).second && mScene ) {
            mScene->NotifyHierarchyChanged( true );
        }
    }

    auto RelationComponent::EraseChild( core::u64 id ) -> void {
        if ( mChildrenIDs.erase( id ) && mScene ) {
            mScene->NotifyHierarchyChanged( true );
        }
    }

    auto RelationComponent::SetParent( core::u64 uid ) -> void {
        if ( mScene ) {
            ( void )mScene->ReparentActor( mEntityID, uid );
        }
        else {
            mParent = uid ? eastl::make_optional( uid ) : eastl::nullopt;
        }
    }

    auto GroupComponent::AddEntity( core::u64 entityID ) -> bool {
        if ( mScene ) {
            mScene->SetActorGroup( entityID, mEntityID );
            return Contains( entityID );
        }
        return mChildren.insert( entityID ).second;
    }

    auto GroupComponent::RemoveActor( core::u64 entityID ) -> void {
        if ( !Contains( entityID ) ) {
            return;
        }

        if ( mScene ) {
            mScene->SetActorGroup( entityID, 0 );
        }
        else {
            mChildren.erase( entityID );
        }
    }

    auto GroupComponent::Contains( core::u64 entityID ) const -> bool {
        return mChildren.contains( entityID );
    }

    auto GroupComponent::HasChildren() const -> bool {
        return !mChildren.empty();
    }

    auto GroupComponent::GetChildren() const -> const ankerl::unordered_dense::set<core::u64> & {
        return mChildren;
    }

    auto TagComponent::SetActive( bool value ) -> void {
        MKT_BEGIN_PROFILER();
        if ( mIsActive != value ) {
            mIsActive = value;
            NotifyGeometryChanged();
        }
    }

    auto HighlightComponent::SetHighlighted( bool value ) -> void {
        MKT_BEGIN_PROFILER();
        if ( mIsHighlighted != value ) {
            mIsHighlighted = value;
            NotifyGeometryChanged( false );
        }
    }

    auto HighlightComponent::IsHighlighted() const -> bool {
        return mIsHighlighted;
    }

    TransformComponent::TransformComponent() {
        MKT_BEGIN_PROFILER();
        ComputeTransform( mTranslation, mScale, mRotation );
        mWorldTransform = mTransform;
    }

    TransformComponent::TransformComponent(
        const core::float3 &position,
        const core::float3 &size,
        const core::float3 &angles,
        const core::float4x4 &worldTransform )
        : mWorldTransform{ worldTransform } {
        MKT_BEGIN_PROFILER();
        ComputeTransform( position, size, angles );
    }

    TransformComponent::TransformComponent( const TransformComponent &other ) {
        *this = other;
    }

    TransformComponent::TransformComponent( TransformComponent &&other ) noexcept
        : GeometryChangeSource{ eastl::move( other ) } {
        *this = other;
    }

    auto TransformComponent::NextWorldRevision() -> core::u64 {
        static std::atomic<core::u64> revision{ 1 };
        return revision.fetch_add( 1, std::memory_order_relaxed );
    }

    auto TransformComponent::operator=( const TransformComponent &other ) -> TransformComponent & {
        if ( this != &other ) {
            mTranslation = other.mTranslation;
            mRotation = other.mRotation;
            mScale = other.mScale;
            mTransform = other.mTransform;
            mWorldTransform = other.mWorldTransform;
            mWorldRevision = NextWorldRevision();
            mHasUniformScale = other.mHasUniformScale;
            GeometryChangeSource::operator=( other );
            // A clean source can be copied into a different scene or parent.
            mTransformDirty = true;
        }

        return *this;
    }

    auto TransformComponent::operator=( TransformComponent &&other ) noexcept -> TransformComponent & {
        if ( this != &other ) {
            GeometryChangeSource::operator=( eastl::move( other ) );
            *this = static_cast<const TransformComponent &>( other );
        }
        return *this;
    }

    auto TransformComponent::GetTranslation() const -> const core::float3 & {
        MKT_BEGIN_PROFILER();
        return mTranslation;
    }

    auto TransformComponent::GetRotation() const -> const core::float3 & {
        MKT_BEGIN_PROFILER();
        return mRotation;
    }

    auto TransformComponent::GetScale() const -> const core::float3 & {
        MKT_BEGIN_PROFILER();
        return mScale;
    }

    auto TransformComponent::GetTransform() const -> const core::float4x4 & {
        MKT_BEGIN_PROFILER();
        return mTransform;
    }

    auto TransformComponent::HasUniformScale() const -> bool {
        MKT_BEGIN_PROFILER();
        return mHasUniformScale;
    }

    auto TransformComponent::GetRotationQuat() const -> core::quat {
        MKT_BEGIN_PROFILER();
        return glm::quat_cast( math::EntityRotationMatrix( mRotation ) );
    }

    auto TransformComponent::GetWorldTransform() const -> const core::float4x4 & {
        return mWorldTransform;
    }

    auto TransformComponent::SetWorldTransform( const core::float4x4 &worldTransform ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mWorldTransform != worldTransform ) {
            mWorldTransform = worldTransform;
            mWorldRevision = NextWorldRevision();
            NotifyGeometryChanged( false );
        }
        // Local space remains authoritative at the next scene update.
        mTransformDirty = true;
    }

    auto TransformComponent::ComputeTransform( const core::float3 &position, const core::float3 &size, const core::float3 &angles ) -> void {
        MKT_BEGIN_PROFILER();
        mTranslation = position;
        mRotation = angles;
        mScale = size;

        // The stored transform is parent-relative, using degrees in YXZ order.
        // Editor pivot handling is applied before assigning this local transform.
        RecomputeLocalTransform();
    }

    auto TransformComponent::RecomputeLocalTransform() -> void {
        const auto transform{ math::RecomputeTransform( mTranslation, mScale, mRotation ) };

        if ( mTransform != transform ) {
            mTransform = transform;
            mTransformDirty = true;
        }
    }

    auto TransformComponent::SetTransform( const core::float4x4 &transform ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mTransform == transform ) {
            return;
        }

        mTransform = transform;
        math::Decompose( mTransform, mTranslation, mRotation, mScale );
        mTransformDirty = true;
    }

    auto TransformComponent::SetTranslation( const core::float3 &value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mTranslation == value ) {
            return;
        }

        mTranslation = value;
        // Translation must preserve the exact imported/gizmo basis, including
        // negative scale and shear under a nonuniformly scaled parent.
        mTransform[3] = core::float4{ value, 1.0f };
        mTransformDirty = true;
    }

    auto TransformComponent::SetRotation( const core::float3 &value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mRotation == value ) {
            return;
        }
        // Replace only the orientation. Rebuilding from displayed TRS values
        // would discard shear introduced by a scaled parent or imported mesh.
        const auto delta{ math::EntityRotationMatrix( value ) * glm::transpose( math::EntityRotationMatrix( mRotation ) ) };

        for ( int column{}; column < 3; ++column ) {
            mTransform[column] = delta * mTransform[column];
        }

        mRotation = value;
        mTransformDirty = true;
    }

    auto TransformComponent::SetRotation( const core::quat &quaternion ) -> void {
        MKT_BEGIN_PROFILER();
        SetRotation( math::EntityRotationDegrees( glm::mat4_cast( glm::normalize( quaternion ) ) ) );
    }

    auto TransformComponent::SetScale( const core::float3 &value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mHasUniformScale ) {
            mScale = value;
        }
        else {
            float offSet{ 0 };

            if ( value.x != mScale.x ) {
                offSet = value.x - mScale.x;
            }
            else if ( value.y != mScale.y ) {
                offSet = value.y - mScale.y;
            }
            else if ( value.z != mScale.z ) {
                offSet = value.z - mScale.z;
            }

            if ( offSet != 0 ) {
                mScale.x += offSet;
                mScale.y += offSet;
                mScale.z += offSet;
            }
        }

        RecomputeLocalTransform();
    }

    auto TransformComponent::SetUniformSale( const bool value ) -> void {
        MKT_BEGIN_PROFILER();
        mHasUniformScale = value;
    }

    auto TransformComponent::GetWorldRevision() const -> core::u64 {
        return mWorldRevision;
    }

    RelationComponent::RelationComponent( const eastl::optional<core::u64> parent )
        : mParent{ parent } {
    }

    auto RelationComponent::IsChild( const core::u64 id ) const -> bool {
        MKT_BEGIN_PROFILER();
        return mChildrenIDs.contains( id );
    }

    auto RelationComponent::HasChildren() const -> bool {
        MKT_BEGIN_PROFILER();
        return !mChildrenIDs.empty();
    }

    auto RelationComponent::HasParent() const -> bool {
        MKT_BEGIN_PROFILER();
        return mParent.has_value();
    }

    auto RelationComponent::GetParent() const -> const eastl::optional<core::u64> & {
        MKT_BEGIN_PROFILER();
        return mParent;
    }

    auto RelationComponent::IsLeaf() const -> bool {
        MKT_BEGIN_PROFILER();
        return mChildrenIDs.empty();
    }

    auto RelationComponent::GetChildren() const -> const ankerl::unordered_dense::set<core::u64> & {
        MKT_BEGIN_PROFILER();
        return ( mChildrenIDs );
    }
}// namespace mikoto::scene
