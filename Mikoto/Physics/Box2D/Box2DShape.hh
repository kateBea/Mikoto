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


#ifndef MIKOTO_PHYSICS_BOX2D_SHAPE_HH
#define MIKOTO_PHYSICS_BOX2D_SHAPE_HH

#if defined( MIKOTO_ENABLE_BOX2D )

#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <box2d/collision.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Physics/Shape.hh>

namespace mikoto::physics {

    /** The turn about Z of a rotation ( where it takes the X axis ): all a 2D body keeps of it. */
    MKT_NODISCARD inline auto GetAngleAboutZ( const core::quat &rotation ) -> core::f32 {
        const auto axis{ rotation * core::float3{ 1.0f, 0.0f, 0.0f } };
        return glm::atan( axis.y, axis.x );
    }

    /** One Box2D shape of a cooked collider, in the body's frame. */
    struct Box2DPrimitive {
        enum class Kind : core::u8 {
            eCircle,
            eCapsule,
            ePolygon,
            eSegment
        };

        Kind mKind{ Kind::ePolygon };
        b2Circle mCircle{};
        b2Capsule mCapsule{};
        b2Polygon mPolygon{};
        b2Segment mSegment{};
    };

    /** A collider cooked for Box2D: the primitives a body gets one shape each of.
     * Box2D keeps shapes on bodies rather than sharing them, so this is a recipe: the world
     * creates the shapes from it whenever a body takes the collider.
     */
    class Box2DShape final : public Shape {
    public:
        explicit Box2DShape( eastl::vector<Box2DPrimitive> primitives );

        /** Edges alone have no area, hence no mass: only static bodies use them. */
        MKT_NODISCARD auto MustBeStatic() const -> bool override;
        MKT_NODISCARD auto GetPrimitives() const -> eastl::span<const Box2DPrimitive>;

        /** Cooks a 2D collider on the XY plane; the description's scale applies in X and Y. */
        MKT_NODISCARD static auto Cook( const ColliderShapeDescription &description, eastl::string &error ) -> ShapeHandle;

    private:
        eastl::vector<Box2DPrimitive> mPrimitives{};
    };

}// namespace mikoto::physics

#endif// MIKOTO_ENABLE_BOX2D

#endif// MIKOTO_PHYSICS_BOX2D_SHAPE_HH
