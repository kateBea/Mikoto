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

#ifndef MIKOTO_PHYSICS_SHAPE_HH
#define MIKOTO_PHYSICS_SHAPE_HH

#include <EASTL/numeric_limits.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/shared_ptr.h>

#include <glm/glm.hpp>
#include <glm/gtx/compatibility.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Profiler.hh>
#include <Core/ReferenceCounted.hh>

namespace mikoto::physics {

    /** A height-field sample with no collision ( holes, padding ), like Jolt's
     * HeightFieldShapeConstants::cNoCollisionValue. Backends map it to their own marker.
     */
    inline constexpr core::f32 kHeightFieldNoCollision{ eastl::numeric_limits<core::f32>::max() };

    /** Immutable cooked collider shared through Mikoto's intrusive references. Each backend
     * cooks its own ( IPhysicsEngine::CookShape ) and keeps its native shape in a subclass;
     * actors retain their own native reference, so releasing a handle cannot invalidate a
     * shape the solver still uses.
     */
    class Shape : public core::ReferenceCounted<Shape> {
    public:
        /** Triangle meshes, planes and height fields have no volume: only static actors use them. */
        MKT_NODISCARD virtual auto MustBeStatic() const -> bool = 0;

        ~Shape() override;

    protected:
        Shape() = default;
    };

    using ShapeHandle = core::RefConst<Shape>;

    /** A shape inside a compound and its place there. */
    struct CompoundShapePart {
        ShapeHandle mShape{};
        core::float3 mPosition{};
        core::quat mRotation{ 1, 0, 0, 0 };
        auto operator==( const CompoundShapePart& ) const -> bool = default;
    };

    /** The shapes an engine can make. */
    enum class ColliderShapeKind {
        eBox,
        eSphere,
        eCapsule,
        eMesh,
        eCylinder,
        eTaperedCapsule,
        eTaperedCylinder,
        ePlane,
        eHeightField,
        eCompound,
        /**
         * 2D only: their points are mPoints2D. Box, sphere and capsule descriptions
         * serve the 2D box, circle and capsule, on the XY plane.
         */
        ePolygon2D,
        eEdge2D,       /**< mLoop joins the last point to the first */
        eRectangles2D  /**< pairs of points: each rectangle's lower left, then its upper right */
    };

    /** A collision shape. Which fields count depends on its kind. */
    struct ColliderShapeDescription {
        ColliderShapeKind mKind{ ColliderShapeKind::eBox };

        // Size and placement.
        core::float3 mDimensions{ 0.5f }; /**< box half extents; sphere radius x; capsule radius x / half height y */
        core::float3 mOffset{};
        core::float3 mCenterOfMassOffset{};
        core::float3 mScale{ 1.0f };

        bool mIsConvex{ true };
        bool mMutable{};

        // Planes and height fields.
        core::f32 mPlaneDistance{};
        core::u32 mSampleCount{};
        eastl::shared_ptr<const eastl::vector<core::f32>> mHeights{};

        eastl::vector<CompoundShapePart> mParts{};

        eastl::span<const core::float3> mVertices{};
        eastl::span<const core::u32> mIndices{};

        /** Owned, unlike the mesh spans: 2D shapes come from small component lists. */
        eastl::vector<core::float2> mPoints2D{};
        bool mLoop{};

        auto operator==( const ColliderShapeDescription& rhs ) const -> bool;
    };

    /** Whether a body stays, is moved by code, or moves by forces. */
    enum class BodyType {
        eStatic,
        eKinematic,
        eDynamic
    };

    /** The shapes a component can have. */
    enum class ColliderType {
        eBox,
        eSphere,
        eCapsule,
        eMesh,
        eHeightField,
        eCompound,
        eCylinder,
        eTaperedCapsule,
        eTaperedCylinder,
        ePlane,
        eBox2D,
        eCircle2D,
        eCapsule2D,
        ePolygon2D,
        eEdge2D,
        eTilemap2D,
        eCount,
    };

    /** Where gravity is taken from. */
    enum class GravityBody {
        eEarth,
        eMoon,
        eMars,
        eJupiter,
    };

}

#endif// MIKOTO_PHYSICS_SHAPE_HH
