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


#ifndef MIKOTO_SCENE_PHYSICS_2D_COMPONENTS_HH
#define MIKOTO_SCENE_PHYSICS_2D_COMPONENTS_HH

#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Physics/Shape.hh>

namespace mikoto::scene {

    /** Colliders of 2D scenes ( Box2D ), after Unity's Collider2D family. They lie on
     * the actor's XY plane; the actor's rigid body ( RigidBodyComponent ) moves them in X and Y
     * and turns them about Z. Sizes are in metres before the actor's scale.
     */
    class BoxCollider2DComponent final : public core::RevisionTracked {
    public:
        auto SetTrigger( bool value ) -> void;
        auto SetSize( const core::float2 &value ) -> void;
        auto SetOffset( const core::float2 &value ) -> void;

        MKT_NODISCARD auto IsTrigger() const -> bool;
        MKT_NODISCARD auto GetSize() const -> const core::float2 &;
        MKT_NODISCARD auto GetOffset() const -> const core::float2 &;

        MKT_NODISCARD static auto GetColliderType() -> physics::ColliderType;

    private:
        core::float2 mSize{ 1.0f, 1.0f };
        core::float2 mOffset{};
        bool mTrigger{};
    };

    /** A circle for 2D physics. */
    class CircleCollider2DComponent final : public core::RevisionTracked {
    public:
        auto SetTrigger( bool value ) -> void;
        auto SetRadius( core::f32 value ) -> void;
        auto SetOffset( const core::float2 &value ) -> void;

        MKT_NODISCARD auto IsTrigger() const -> bool;
        MKT_NODISCARD auto GetRadius() const -> core::f32;
        MKT_NODISCARD auto GetOffset() const -> const core::float2 &;

        MKT_NODISCARD static auto GetColliderType() -> physics::ColliderType;

    private:
        core::f32 mRadius{ 0.5f };
        core::float2 mOffset{};
        bool mTrigger{};
    };

    /** Upright when its height is the larger side, lying down otherwise ( Unity's CapsuleCollider2D ). */
    class CapsuleCollider2DComponent final : public core::RevisionTracked {
    public:
        auto SetTrigger( bool value ) -> void;
        auto SetSize( const core::float2 &value ) -> void;
        auto SetOffset( const core::float2 &value ) -> void;

        MKT_NODISCARD auto IsTrigger() const -> bool;
        MKT_NODISCARD auto GetSize() const -> const core::float2 &;
        MKT_NODISCARD auto GetOffset() const -> const core::float2 &;

        MKT_NODISCARD static auto GetColliderType() -> physics::ColliderType;

    private:
        core::float2 mSize{ 0.5f, 1.0f };
        core::float2 mOffset{};
        bool mTrigger{};
    };

    /** A convex polygon of at most 8 points ( Box2D's limit ); the hull of the points is used. */
    class PolygonCollider2DComponent final : public core::RevisionTracked {
    public:
        PolygonCollider2DComponent();

        auto SetTrigger( bool value ) -> void;
        auto SetOffset( const core::float2 &value ) -> void;
        auto SetPoints( const eastl::vector<core::float2> &value ) -> void;

        MKT_NODISCARD auto IsTrigger() const -> bool;
        MKT_NODISCARD auto GetOffset() const -> const core::float2 &;
        MKT_NODISCARD auto GetPoints() const -> const eastl::vector<core::float2> &;

        MKT_NODISCARD static auto GetColliderType() -> physics::ColliderType;

    private:
        eastl::vector<core::float2> mPoints{};
        core::float2 mOffset{};
        bool mTrigger{};
    };

    /** A line through points, two-sided; with Loop the last point joins the first. Edges have
     * no area, so a body made of them alone should be static ( ground, walls ).
     */
    class EdgeCollider2DComponent final : public core::RevisionTracked {
    public:
        EdgeCollider2DComponent();

        auto SetLoop( bool value ) -> void;
        auto SetTrigger( bool value ) -> void;
        auto SetOffset( const core::float2 &value ) -> void;
        auto SetPoints( const eastl::vector<core::float2> &value ) -> void;

        MKT_NODISCARD auto IsLoop() const -> bool;
        MKT_NODISCARD auto IsTrigger() const -> bool;
        MKT_NODISCARD auto GetOffset() const -> const core::float2 &;
        MKT_NODISCARD auto GetPoints() const -> const eastl::vector<core::float2> &;

        MKT_NODISCARD static auto GetColliderType() -> physics::ColliderType;

    private:
        eastl::vector<core::float2> mPoints{};
        bool mLoop{};
        core::float2 mOffset{};
        bool mTrigger{};
    };

    /** Collides with the solid cells of the actor's TilemapComponent, merged into as few boxes
     * as the grid allows, so bodies slide along floors without catching on tile seams. It
     * follows the tile map's edits ( Tilemap.SetTile ).
     */
    class TilemapCollider2DComponent final : public core::RevisionTracked {
    public:
        auto SetTrigger( bool value ) -> void;

        MKT_NODISCARD auto IsTrigger() const -> bool;

        MKT_NODISCARD static auto GetColliderType() -> physics::ColliderType;

    private:
        bool mTrigger{};
    };

}// namespace mikoto::scene

#endif// MIKOTO_SCENE_PHYSICS_2D_COMPONENTS_HH
