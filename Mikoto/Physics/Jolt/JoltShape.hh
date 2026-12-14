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

#ifndef MIKOTO_PHYSICS_JOLT_JOLT_SHAPE_HH
#define MIKOTO_PHYSICS_JOLT_JOLT_SHAPE_HH

#include <EASTL/string.h>

#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>

#include <Core/Core.hh>

#include <Physics/Shape.hh>

namespace mikoto::physics::jolt {

    /** A collider cooked by Jolt. No scene, renderer or device dependency, so cooking runs on
     * any thread and can be validated headlessly.
     */
    class JoltShape final : public Shape {
    public:
        explicit JoltShape( JPH::RefConst<JPH::Shape> shape );

        MKT_NODISCARD auto MustBeStatic() const -> bool override;
        MKT_NODISCARD auto GetNative() const -> const JPH::Shape *;

        /** On invalid geometry, an empty handle and an error suitable for the inspector. */
        MKT_NODISCARD static auto Cook( const ColliderShapeDescription &description, eastl::string &error ) -> ShapeHandle;

    private:
        JPH::RefConst<JPH::Shape> mNative{};
    };

    /** The native shape of a handle this backend cooked. */
    MKT_NODISCARD inline auto GetNativeShape( const ShapeHandle &shape ) -> const JPH::Shape * {
        return shape ? static_cast<const JoltShape &>( *shape ).GetNative() : nullptr;
    }
}// namespace mikoto::physics::jolt

#endif// MIKOTO_PHYSICS_JOLT_JOLT_SHAPE_HH
