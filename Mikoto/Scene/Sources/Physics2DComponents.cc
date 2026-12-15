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


#include <Scene/Components/Physics2DComponents.hh>

namespace mikoto::scene {

    // A new polygon is a unit square; a new edge a 2 m line, both centred on the actor.
    static const eastl::vector<core::float2> kDefaultPolygon{ { -0.5f, -0.5f }, { 0.5f, -0.5f }, { 0.5f, 0.5f }, { -0.5f, 0.5f } };
    static const eastl::vector<core::float2> kDefaultEdge{ { -1.0f, 0.0f }, { 1.0f, 0.0f } };

    /** Stores @p value; true when it differed, so the caller bumps its revision. */
    template<typename T>
    static auto Replace( T &field, const T &value ) -> bool {
        if ( field == value ) {
            return false;
        }

        field = value;
        return true;
    }

    // ---------------------------------------------------------------- Box

    auto BoxCollider2DComponent::SetSize( const core::float2 &value ) -> void {
        if ( Replace( mSize, value ) ) {
            BumpRevision();
        }
    }

    auto BoxCollider2DComponent::SetOffset( const core::float2 &value ) -> void {
        if ( Replace( mOffset, value ) ) {
            BumpRevision();
        }
    }

    auto BoxCollider2DComponent::SetTrigger( bool value ) -> void {
        if ( Replace( mTrigger, value ) ) {
            BumpRevision();
        }
    }

    auto BoxCollider2DComponent::GetSize() const -> const core::float2 & {
        return mSize;
    }

    auto BoxCollider2DComponent::GetOffset() const -> const core::float2 & {
        return mOffset;
    }

    auto BoxCollider2DComponent::IsTrigger() const -> bool {
        return mTrigger;
    }

    auto BoxCollider2DComponent::GetColliderType() -> physics::ColliderType {
        return physics::ColliderType::eBox2D;
    }

    // ---------------------------------------------------------------- Circle

    auto CircleCollider2DComponent::SetRadius( core::f32 value ) -> void {
        if ( Replace( mRadius, value ) ) {
            BumpRevision();
        }
    }

    auto CircleCollider2DComponent::SetOffset( const core::float2 &value ) -> void {
        if ( Replace( mOffset, value ) ) {
            BumpRevision();
        }
    }

    auto CircleCollider2DComponent::SetTrigger( bool value ) -> void {
        if ( Replace( mTrigger, value ) ) {
            BumpRevision();
        }
    }

    auto CircleCollider2DComponent::GetRadius() const -> core::f32 {
        return mRadius;
    }

    auto CircleCollider2DComponent::GetOffset() const -> const core::float2 & {
        return mOffset;
    }

    auto CircleCollider2DComponent::IsTrigger() const -> bool {
        return mTrigger;
    }

    auto CircleCollider2DComponent::GetColliderType() -> physics::ColliderType {
        return physics::ColliderType::eCircle2D;
    }

    // ---------------------------------------------------------------- Capsule

    auto CapsuleCollider2DComponent::SetSize( const core::float2 &value ) -> void {
        if ( Replace( mSize, value ) ) {
            BumpRevision();
        }
    }

    auto CapsuleCollider2DComponent::SetOffset( const core::float2 &value ) -> void {
        if ( Replace( mOffset, value ) ) {
            BumpRevision();
        }
    }

    auto CapsuleCollider2DComponent::SetTrigger( bool value ) -> void {
        if ( Replace( mTrigger, value ) ) {
            BumpRevision();
        }
    }

    auto CapsuleCollider2DComponent::GetSize() const -> const core::float2 & {
        return mSize;
    }

    auto CapsuleCollider2DComponent::GetOffset() const -> const core::float2 & {
        return mOffset;
    }

    auto CapsuleCollider2DComponent::IsTrigger() const -> bool {
        return mTrigger;
    }

    auto CapsuleCollider2DComponent::GetColliderType() -> physics::ColliderType {
        return physics::ColliderType::eCapsule2D;
    }

    // ---------------------------------------------------------------- Polygon

    PolygonCollider2DComponent::PolygonCollider2DComponent()
        : mPoints{ kDefaultPolygon } {
    }

    auto PolygonCollider2DComponent::SetPoints( const eastl::vector<core::float2> &value ) -> void {
        if ( Replace( mPoints, value ) ) {
            BumpRevision();
        }
    }

    auto PolygonCollider2DComponent::SetOffset( const core::float2 &value ) -> void {
        if ( Replace( mOffset, value ) ) {
            BumpRevision();
        }
    }

    auto PolygonCollider2DComponent::SetTrigger( bool value ) -> void {
        if ( Replace( mTrigger, value ) ) {
            BumpRevision();
        }
    }

    auto PolygonCollider2DComponent::GetPoints() const -> const eastl::vector<core::float2> & {
        return mPoints;
    }

    auto PolygonCollider2DComponent::GetOffset() const -> const core::float2 & {
        return mOffset;
    }

    auto PolygonCollider2DComponent::IsTrigger() const -> bool {
        return mTrigger;
    }

    auto PolygonCollider2DComponent::GetColliderType() -> physics::ColliderType {
        return physics::ColliderType::ePolygon2D;
    }

    // ---------------------------------------------------------------- Edge

    EdgeCollider2DComponent::EdgeCollider2DComponent()
        : mPoints{ kDefaultEdge } {
    }

    auto EdgeCollider2DComponent::SetPoints( const eastl::vector<core::float2> &value ) -> void {
        if ( Replace( mPoints, value ) ) {
            BumpRevision();
        }
    }

    auto EdgeCollider2DComponent::SetLoop( bool value ) -> void {
        if ( Replace( mLoop, value ) ) {
            BumpRevision();
        }
    }

    auto EdgeCollider2DComponent::SetOffset( const core::float2 &value ) -> void {
        if ( Replace( mOffset, value ) ) {
            BumpRevision();
        }
    }

    auto EdgeCollider2DComponent::SetTrigger( bool value ) -> void {
        if ( Replace( mTrigger, value ) ) {
            BumpRevision();
        }
    }

    auto EdgeCollider2DComponent::GetPoints() const -> const eastl::vector<core::float2> & {
        return mPoints;
    }

    auto EdgeCollider2DComponent::IsLoop() const -> bool {
        return mLoop;
    }

    auto EdgeCollider2DComponent::GetOffset() const -> const core::float2 & {
        return mOffset;
    }

    auto EdgeCollider2DComponent::IsTrigger() const -> bool {
        return mTrigger;
    }

    auto EdgeCollider2DComponent::GetColliderType() -> physics::ColliderType {
        return physics::ColliderType::eEdge2D;
    }

    // ---------------------------------------------------------------- Tilemap

    auto TilemapCollider2DComponent::SetTrigger( bool value ) -> void {
        if ( Replace( mTrigger, value ) ) {
            BumpRevision();
        }
    }

    auto TilemapCollider2DComponent::IsTrigger() const -> bool {
        return mTrigger;
    }

    auto TilemapCollider2DComponent::GetColliderType() -> physics::ColliderType {
        return physics::ColliderType::eTilemap2D;
    }

}// namespace mikoto::scene
