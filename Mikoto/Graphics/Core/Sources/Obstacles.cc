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


#include <Core/Profiler.hh>

#include <Graphics/Core/Obstacles.hh>

#include <Scene/Components/CoreComponents.hh>
#include <Scene/Components/PhysicsComponents.hh>
#include <Scene/World.hh>

namespace mikoto::graphics {

    using namespace core;

    static auto GetPose( const float4x4 &transform, const float3 &offset ) -> float4x4 {
        float4x4 pose{ 1.0f };

        for ( u32 axis{}; axis < 3; ++axis ) {
            const float3 side{ transform[axis] };
            const auto length{ glm::length( side ) };
            pose[axis] = { length > 0.0f ? side / length : float3{ 0.0f }, 0.0f };
        }

        pose[3] = transform * float4{ offset, 1.0f };
        return pose;
    }

    static auto GetScale( const float4x4 &transform ) -> float3 {
        return { glm::length( float3{ transform[0] } ), glm::length( float3{ transform[1] } ), glm::length( float3{ transform[2] } ) };
    }

    auto ObstacleTracker::Clear() -> void {
        mObstacles.clear();
        mPlaces.clear();
    }

    auto ObstacleTracker::Update( const scene::World &world, const f32 delta ) -> void {
        MKT_BEGIN_PROFILER();

        const auto &registry{ world.GetRegistry() };
        mObstacles.clear();

        ankerl::unordered_dense::map<u64, float3> places{};

        const auto gather{ [&]<typename Collider>( const auto &getShape ) {
            for ( const auto [entity, tag, transform, collider]: registry.view<scene::TagComponent, scene::TransformComponent, Collider>().each() ) {
                if ( !tag.IsActive() || collider.IsTrigger() ) {
                    continue;
                }

                const auto &matrix{ transform.GetWorldTransform() };
                Obstacle obstacle{ .mPose = GetPose( matrix, collider.GetOffset() ) };
                getShape( collider, GetScale( matrix ), obstacle );

                const float3 place{ obstacle.mPose[3] };
                const u64 id{ tag.GetGuid() };
                const auto before{ mPlaces.find( id ) };

                if ( before != mPlaces.end() && delta > 0.0f ) {
                    obstacle.mVelocity = ( place - before->second ) / delta;
                }

                places[id] = place;
                mObstacles.push_back( obstacle );
            }
        } };

        gather.template operator()<scene::SphereColliderComponent>( []( const auto &collider, const float3 &scale, Obstacle &obstacle ) {
            obstacle.mRounding = collider.GetRadius() * glm::max( scale.x, glm::max( scale.y, scale.z ) );
        } );
        gather.template operator()<scene::CapsuleColliderComponent>( []( const auto &collider, const float3 &scale, Obstacle &obstacle ) {
            obstacle.mHalfSize.y = collider.GetHalfHeight() * scale.y;
            obstacle.mRounding = collider.GetRadius() * glm::max( scale.x, scale.z );
        } );
        gather.template operator()<scene::BoxColliderComponent>( []( const auto &collider, const float3 &scale, Obstacle &obstacle ) {
            obstacle.mHalfSize = collider.GetHalfExtents() * scale;
        } );
        gather.template operator()<scene::CylinderColliderComponent>( []( const auto &collider, const float3 &scale, Obstacle &obstacle ) {
            // Between a round and a square block.
            const auto rounding{ 0.5f * collider.GetRadius() * glm::max( scale.x, scale.z ) };
            obstacle.mHalfSize = { rounding, glm::max( collider.GetHalfHeight() * scale.y - rounding, 0.0f ), rounding };
            obstacle.mRounding = rounding;
        } );

        mPlaces.swap( places );
    }
}// namespace mikoto::graphics
