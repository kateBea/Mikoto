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

#include <EASTL/array.h>

#include <Core/Profiler.hh>

#include <Scene/Actor.hh>
#include <Scene/CameraShake.hh>
#include <Scene/Component.hh>
#include <Scene/GameView.hh>
#include <Scene/World.hh>

namespace mikoto::scene {

    auto UpdateGameView( const World &world, const core::float2 &size, SceneCamera &camera ) -> bool {
        MKT_BEGIN_PROFILER();

        const auto *actor{ world.GetMainCamera() };

        if ( !actor ) {
            return false;
        }

        const auto &component{ actor->GetComponent<CameraComponent>() };
        camera.CopyView( component.GetCamera() );

        // Authored glTF aspect ratios and orthographic extents remain fixed.
        if ( !component.IsAspectRatioFixed() ) {
            camera.SetViewportSize( size.x, size.y );
        }

        // A pose without scale: nested nonuniformly scaled actors must not scale or shear the
        // view. Camera shakes move the view only, on top of the camera actor's pose.
        const auto pose{ Camera::ExtractRenderPose( actor->GetComponent<TransformComponent>().GetWorldTransform() ) };
        ApplyCameraShake( camera, pose, world.GetCameraShakes().GetOffset() );
        return true;
    }

    static auto IncludeActor( const World &world, const core::u64 id, math::Bounds &bounds ) -> void {
        const auto *actor{ world.FindByID( id ) };

        if ( !actor ) {
            return;
        }

        const auto *mesh{ actor->HasComponent<MeshComponent>() ? &actor->GetComponent<MeshComponent>() : nullptr };

        if ( mesh && mesh->HasMesh() ) {
            const auto meshBounds{ mesh->GetMesh()->GetTransformedBounds( actor->GetComponent<TransformComponent>().GetWorldTransform() ) };

            if ( meshBounds.mIsValid ) {
                bounds.Include( meshBounds.mMinimum );
                bounds.Include( meshBounds.mMaximum );
            }
        }

        for ( const auto child: actor->GetComponent<RelationComponent>().GetChildren() ) {
            IncludeActor( world, child, bounds );
        }
    }

    auto GetActorBounds( const World &world, const core::u64 id ) -> math::Bounds {
        math::Bounds bounds{};
        IncludeActor( world, id, bounds );
        return bounds;
    }

    // A box is out of view when all its corners are beyond the same side of the view. In clip
    // space the view is -w <= x, y <= w and 0 <= z <= w ( Gribb and Hartmann, "Fast Extraction of
    // Viewing Frustum Planes", 2001 ).
    auto IsInView( const Camera &camera, const math::Bounds &bounds ) -> bool {
        static constexpr core::usize kCornerCount{ 8 };

        if ( !bounds.mIsValid ) {
            return false;
        }

        const auto viewProjection{ camera.GetViewProjection() };
        eastl::array<core::usize, 6> beyond{};

        for ( core::usize corner{}; corner < kCornerCount; ++corner ) {
            const core::float3 position{
                corner & 1 ? bounds.mMaximum.x : bounds.mMinimum.x,
                corner & 2 ? bounds.mMaximum.y : bounds.mMinimum.y,
                corner & 4 ? bounds.mMaximum.z : bounds.mMinimum.z,
            };
            const auto clip{ viewProjection * core::float4{ position, 1.0f } };

            beyond[0] += clip.x < -clip.w;
            beyond[1] += clip.x > clip.w;
            beyond[2] += clip.y < -clip.w;
            beyond[3] += clip.y > clip.w;
            beyond[4] += clip.z < 0.0f;
            beyond[5] += clip.z > clip.w;
        }

        for ( const auto count: beyond ) {
            if ( count == kCornerCount ) {
                return false;
            }
        }

        return true;
    }

}// namespace mikoto::scene
