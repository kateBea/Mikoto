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

#ifndef MIKOTO_SCENE_MESH_RESIDENCY_HH
#define MIKOTO_SCENE_MESH_RESIDENCY_HH

#include <chrono>

#include <EASTL/vector.h>

#include <entt/entt.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scene {

    class Camera;
    class MeshComponent;
    class TagComponent;
    class TransformComponent;
    class World;

    /**
     * Which meshes and textures of a world stay loaded: those in range of a view rendered lately,
     * and those physics, animation or area lights need. Without any view everything stays.
     */
    class MeshResidency {
    public:
        /** Reviews the world's meshes, a few times a second. */
        auto Update( World &world ) -> void;

        /** Tells where a view looks from; each view calls it whenever it renders.
         * @param retainDistant Meshes past the camera's far plane are needed too. */
        auto UpdateView( const void *owner, const Camera &camera, bool retainDistant ) -> void;

    private:
        // [Internal types]
        struct View {
            const void *mOwner{};
            core::float3 mPosition{};
            core::f32 mRange{};
            std::chrono::steady_clock::time_point mLastSeen{};
        };

    private:
        // [Internal usage]
        MKT_NODISCARD auto IsRequired( const entt::registry &registry, entt::entity entity, const MeshComponent &mesh,
            const TransformComponent &transform, const TagComponent &tag ) const -> bool;

    private:
        eastl::vector<View> mViews{};
        std::chrono::steady_clock::time_point mLastUpdate{};
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_MESH_RESIDENCY_HH
