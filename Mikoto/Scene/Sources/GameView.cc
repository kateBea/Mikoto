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

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <Core/Profiler.hh>

#include <Scene/Actor.hh>
#include <Scene/CameraShake.hh>
#include <Scene/Component.hh>
#include <Scene/GameView.hh>
#include <Scene/World.hh>

namespace mikoto::scene {

    // What of a camera moves over to the next one.
    struct CameraPose {
        core::float3 mPosition{};
        core::quat mRotation{ 1.0f, 0.0f, 0.0f, 0.0f };
        core::f32 mFieldOfView{};
        core::f32 mOrthographicHeight{};
        ProjectionType mProjection{};
        core::f32 mFocusDistance{};
        core::f32 mAperture{};
    };

    static auto GetPose( const Actor &actor ) -> CameraPose {
        const auto &camera{ actor.GetComponent<CameraComponent>().GetCamera() };
        const auto &lens{ camera.GetDepthOfFieldSettings() };
        // A pose without scale: nested nonuniformly scaled actors must not scale or shear the view.
        const auto pose{ Camera::ExtractRenderPose( actor.GetComponent<TransformComponent>().GetWorldTransform() ) };

        return {
            .mPosition = core::float3{ pose[3] },
            .mRotation = glm::quat_cast( pose ),
            .mFieldOfView = camera.GetFOV(),
            .mOrthographicHeight = camera.GetOrthographicHeight(),
            .mProjection = camera.GetProjectionType(),
            .mFocusDistance = lens.mFocusDistance,
            .mAperture = lens.mAperture,
        };
    }

    static auto Blend( const CameraPose &from, const CameraPose &to, const core::f32 weight ) -> CameraPose {
        return {
            .mPosition = glm::mix( from.mPosition, to.mPosition, weight ),
            .mRotation = glm::slerp( from.mRotation, to.mRotation, weight ),
            .mFieldOfView = glm::mix( from.mFieldOfView, to.mFieldOfView, weight ),

            // A height only leads over to another height, not from a perspective camera's unused one.
            .mOrthographicHeight = from.mProjection == to.mProjection ? glm::mix( from.mOrthographicHeight, to.mOrthographicHeight, weight ) : to.mOrthographicHeight,
            .mProjection = to.mProjection,
            .mFocusDistance = glm::mix( from.mFocusDistance, to.mFocusDistance, weight ),
            .mAperture = glm::mix( from.mAperture, to.mAperture, weight ),
        };
    }

    auto UpdateGameView( const World &world, const core::float2 &size, SceneCamera &camera ) -> bool {
        MKT_BEGIN_PROFILER();
        const auto layers{ world.GetCameraDirector().GetLayers( world ) };

        if ( layers.empty() ) {
            return false;
        }

        // The look and the lens are the last camera's, whose pose the others only lead over to.
        const auto &component{ layers.back().mCamera->GetComponent<CameraComponent>() };
        camera.CopyView( component.GetCamera() );
        auto pose{ Camera::ExtractRenderPose( layers.back().mCamera->GetComponent<TransformComponent>().GetWorldTransform() ) };

        if ( layers.size() > 1 ) {
            auto blended{ GetPose( *layers.front().mCamera ) };

            for ( core::usize index{ 1 }; index < layers.size(); ++index ) {
                blended = Blend( blended, GetPose( *layers[index].mCamera ), layers[index].mWeight );
            }

            pose = glm::translate( core::float4x4{ 1.0f }, blended.mPosition ) * glm::mat4_cast( blended.mRotation );
            camera.SetFieldOfView( blended.mFieldOfView );
            camera.SetOrthographicHeight( blended.mOrthographicHeight );

            auto lens{ camera.GetDepthOfFieldSettings() };
            lens.mFocusDistance = blended.mFocusDistance;
            lens.mAperture = blended.mAperture;
            camera.SetDepthOfFieldSettings( lens );
        }

        // Authored glTF aspect ratios and orthographic extents remain fixed.
        if ( !component.IsAspectRatioFixed() ) {
            camera.SetViewportSize( size.x, size.y );
        }

        camera.FitPixelArt();

        // Camera shakes move the view only, on top of the camera actors' poses.
        ApplyCameraShake( camera, pose, world.GetCameraShakes().GetOffset() );

        // The view moves by whole pixels, or sprites that stand still would flicker.
        if ( camera.GetPixelArt().mEnabled ) {
            auto snapped{ camera.GetTransform() };
            snapped[3] = core::float4{ camera.SnapToPixels( core::float3{ snapped[3] } ), 1.0f };
            camera.SetRenderPose( snapped );
        }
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
