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

#ifndef MIKOTO_PHYSICS_BOX3D_SHAPE_HH
#define MIKOTO_PHYSICS_BOX3D_SHAPE_HH

#if defined( MIKOTO_ENABLE_BOX3D )

#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <box3d/collision.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Physics/Shape.hh>

namespace mikoto::physics {

    /** One Box3D shape of a cooked collider, in the body's frame. Its hull, mesh or height field is
     * shared by every body that uses it.
     */
    struct Box3DPrimitive {
        enum class Kind : core::u8 {
            eSphere,
            eCapsule,
            eHull,
            eMesh,
            eHeightField
        };

        Kind mKind{ Kind::eHull };
        b3Sphere mSphere{};
        b3Capsule mCapsule{};
        eastl::shared_ptr<const b3HullData> mHull{};
        eastl::shared_ptr<const b3MeshData> mMesh{};
        eastl::shared_ptr<const b3HeightFieldData> mHeightField{};

        /** Where a height field's first sample lies. Box3D starts it at the body's origin, so one that
         * lies elsewhere gets a body of its own. */
        core::float3 mOffset{};
    };

    /** A collider cooked for Box3D: a body gets one shape for each primitive.
     *
     * Box3D has spheres, capsules, convex hulls, meshes and height fields; boxes, cylinders and planes
     * become hulls. Shapes live on bodies rather than being shared, so this is a recipe: the world
     * creates the shapes from it whenever a body takes the collider.
     */
    class Box3DShape final : public Shape {
    public:
        explicit Box3DShape( eastl::vector<Box3DPrimitive> primitives, const core::float3 &centerOfMassOffset );

        /** Meshes and height fields have no volume, hence no mass. */
        MKT_NODISCARD auto MustBeStatic() const -> bool override;

        MKT_NODISCARD auto GetPrimitives() const -> eastl::span<const Box3DPrimitive>;

        MKT_NODISCARD auto GetCenterOfMassOffset() const -> const core::float3 &;

        /** Any thread. */
        MKT_NODISCARD static auto Cook( const ColliderShapeDescription &description, eastl::string &error ) -> ShapeHandle;

    private:
        eastl::vector<Box3DPrimitive> mPrimitives{};
        core::float3 mCenterOfMassOffset{};
    };
}// namespace mikoto::physics

#endif// MIKOTO_ENABLE_BOX3D

#endif// MIKOTO_PHYSICS_BOX3D_SHAPE_HH
