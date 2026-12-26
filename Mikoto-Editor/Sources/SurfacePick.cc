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

#include <cmath>
#include <cstring>
#include <limits>

#include <EASTL/algorithm.h>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <Physics/PhysicsSceneBridge.hh>
#include <Physics/RayCast.hh>
#include <Renderer/Core/MeshRenderData.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Application/SurfacePick.hh>

namespace mikoto::editor {

    // Below this the ray runs parallel to a triangle's plane, or a direction is too short to normalize.
    static constexpr core::f32 kParallelEpsilon{ 1e-8f };

    // Ray against an axis-aligned box ( slab test ); the entry distance, or a miss.
    static auto IntersectBounds( const core::float3 &origin, const core::float3 &inverseDirection, const core::float3 &minimum,
        const core::float3 &maximum, core::f32 maxDistance ) -> bool {
        const auto t0{ ( minimum - origin ) * inverseDirection };
        const auto t1{ ( maximum - origin ) * inverseDirection };
        // Not "near" and "far": Windows headers define those as macros.
        const auto entries{ glm::min( t0, t1 ) };
        const auto exits{ glm::max( t0, t1 ) };
        const core::f32 enter{ glm::max( glm::max( entries.x, entries.y ), glm::max( entries.z, 0.0f ) ) };
        const core::f32 leave{ glm::min( glm::min( exits.x, exits.y ), glm::min( exits.z, maxDistance ) ) };
        return enter <= leave;
    }

    // Moller-Trumbore: t along the ray, or a negative value for a miss.
    static auto IntersectTriangle( const core::float3 &origin, const core::float3 &direction, const core::float3 &a,
        const core::float3 &b, const core::float3 &c ) -> core::f32 {
        const auto edge1{ b - a };
        const auto edge2{ c - a };
        const auto p{ glm::cross( direction, edge2 ) };
        const core::f32 determinant{ glm::dot( edge1, p ) };

        if ( std::abs( determinant ) < kParallelEpsilon ) {
            return -1.0f;
        }

        const core::f32 inverse{ 1.0f / determinant };
        const auto s{ origin - a };
        const core::f32 u{ glm::dot( s, p ) * inverse };

        if ( u < 0.0f || u > 1.0f ) {
            return -1.0f;
        }

        const auto q{ glm::cross( s, edge1 ) };
        const core::f32 v{ glm::dot( direction, q ) * inverse };

        if ( v < 0.0f || u + v > 1.0f ) {
            return -1.0f;
        }

        return glm::dot( edge2, q ) * inverse;
    }

    static auto Contains( eastl::span<const core::u64> actors, core::u64 id ) -> bool {
        return eastl::find( actors.begin(), actors.end(), id ) != actors.end();
    }

    // Physics bodies carry their actor's id as user data.
    static auto AcceptsBody( const void *context, core::u64 userData ) -> bool {
        return !Contains( *static_cast<const eastl::span<const core::u64> *>( context ), userData );
    }

    auto PickSurface( scene::World &world, const core::float3 &origin, const core::float3 &direction, core::f32 maxDistance,
        eastl::span<const core::u64> ignore ) -> eastl::optional<SurfaceHit> {
        if ( glm::dot( direction, direction ) < kParallelEpsilon ) {
            return eastl::nullopt;
        }

        const auto ray{ glm::normalize( direction ) };
        eastl::optional<SurfaceHit> nearest{};
        core::f32 best{ maxDistance };

        for ( const auto [entity, tag, transform, mesh]: world.GetRegistry().view<scene::TagComponent, scene::TransformComponent, scene::MeshComponent>().each() ) {
            const auto *node{ tag.IsActive() && !mesh.IsReplaced() && !Contains( ignore, tag.GetGuid() ) ? mesh.GetMesh() : nullptr };
            const auto data{ node ? node->GetRenderData() : nullptr };

            if ( !data || data->GetIndices().empty() ) {
                continue;
            }

            // In the mesh's own space, where its positions are; distances stay in world units
            // because the hit is taken back to world space before comparing.
            const auto &toWorld{ transform.GetWorldTransform() };
            const auto toLocal{ glm::inverse( toWorld ) };
            const core::float3 localOrigin{ toLocal * core::float4{ origin, 1.0f } };
            const core::float3 localRay{ toLocal * core::float4{ ray, 0.0f } };
            const core::float3 inverseRay{ 1.0f / localRay };
            const auto center{ data->GetSortCenter() };
            const auto extent{ data->GetBoundsExtent() };

            if ( !IntersectBounds( localOrigin, inverseRay, center - extent, center + extent, std::numeric_limits<core::f32>::max() ) ) {
                continue;
            }

            const auto attributes{ data->GetAttributes() };
            const auto offset{ data->GetOffsets()[static_cast<core::usize>( renderer::MeshStream::Position )] };
            const auto indices{ data->GetIndices() };
            const auto vertexCount{ data->GetVertexCount() };

            if ( offset + static_cast<core::u64>( vertexCount ) * sizeof( core::float3 ) > attributes.size() ) {
                continue;
            }

            const auto position = [&]( core::u32 index ) {
                core::float3 value{};
                std::memcpy( &value, attributes.data() + offset + static_cast<core::u64>( index ) * sizeof( core::float3 ), sizeof( value ) );
                return value;
            };

            for ( core::usize triangle{}; triangle + 2 < indices.size(); triangle += 3 ) {
                const auto i0{ indices[triangle] };
                const auto i1{ indices[triangle + 1] };
                const auto i2{ indices[triangle + 2] };

                if ( i0 >= vertexCount || i1 >= vertexCount || i2 >= vertexCount ) {
                    continue;
                }

                const auto a{ position( i0 ) };
                const auto b{ position( i1 ) };
                const auto c{ position( i2 ) };
                const core::f32 t{ IntersectTriangle( localOrigin, localRay, a, b, c ) };

                if ( t <= 0.0f ) {
                    continue;
                }

                const core::float3 hit{ toWorld * core::float4{ localOrigin + localRay * t, 1.0f } };
                const core::f32 distance{ glm::length( hit - origin ) };

                if ( distance >= best ) {
                    continue;
                }

                // The face normal in world space, through the inverse transpose, toward the viewer.
                auto normal{ glm::normalize( glm::transpose( glm::mat3{ toLocal } ) * glm::cross( b - a, c - a ) ) };
                normal = glm::dot( normal, ray ) > 0.0f ? -normal : normal;

                best = distance;
                nearest = SurfaceHit{ .mPosition = hit, .mNormal = normal, .mDistance = distance, .mEntity = entity };
            }
        }

        // Colliders: terrain and shapes with no mesh of their own.
        if ( const auto *physics{ world.GetPhysics() } ) {
            const physics::PhysicsQueryFilter filter{ .mAccept = ignore.empty() ? nullptr : &AcceptsBody, .mAcceptContext = &ignore };
            const auto hit{ physics->CastRay( physics::RayCast{ origin, ray * best }, filter ) };

            if ( hit.HasHit() ) {
                const auto distance{ glm::length( hit.GetPosition() - origin ) };

                if ( distance < best ) {
                    auto normal{ glm::length( hit.GetNormal() ) > kParallelEpsilon ? glm::normalize( hit.GetNormal() ) : -ray };
                    normal = glm::dot( normal, ray ) > 0.0f ? -normal : normal;
                    nearest = SurfaceHit{ .mPosition = hit.GetPosition(), .mNormal = normal, .mDistance = distance };
                }
            }
        }

        return nearest;
    }

    auto FindNearestVertex( scene::World &world, eastl::span<const core::u64> actors, const ScreenProjection &project,
        const core::float2 &mouse, core::f32 radius ) -> eastl::optional<core::float3> {
        eastl::optional<core::float3> nearest{};
        auto best{ radius * radius };

        for ( const auto [entity, tag, transform, mesh]: world.GetRegistry().view<scene::TagComponent, scene::TransformComponent, scene::MeshComponent>().each() ) {
            const auto *node{ tag.IsActive() && !mesh.IsReplaced() && Contains( actors, tag.GetGuid() ) ? mesh.GetMesh() : nullptr };
            const auto data{ node ? node->GetRenderData() : nullptr };

            if ( !data ) {
                continue;
            }

            const auto attributes{ data->GetAttributes() };
            const auto offset{ data->GetOffsets()[static_cast<core::usize>( renderer::MeshStream::Position )] };
            const auto vertexCount{ data->GetVertexCount() };

            if ( offset + static_cast<core::u64>( vertexCount ) * sizeof( core::float3 ) > attributes.size() ) {
                continue;
            }

            const auto &toWorld{ transform.GetWorldTransform() };

            for ( core::u32 index{}; index < vertexCount; ++index ) {
                core::float3 local{};
                std::memcpy( &local, attributes.data() + offset + static_cast<core::u64>( index ) * sizeof( core::float3 ), sizeof( local ) );
                const core::float3 point{ toWorld * core::float4{ local, 1.0f } };
                core::float2 screen{};

                if ( !project( point, screen ) ) {
                    continue;
                }

                const auto offsetOnScreen{ screen - mouse };

                if ( const auto distance{ glm::dot( offsetOnScreen, offsetOnScreen ) }; distance < best ) {
                    best = distance;
                    nearest = point;
                }
            }
        }

        return nearest;
    }

    auto GetSurfaceRotation( const core::float3 &normal, const core::float3 &right ) -> core::quat {
        const auto up{ glm::normalize( normal ) };
        auto x{ right - up * glm::dot( right, up ) };

        if ( glm::dot( x, x ) < kParallelEpsilon ) {
            const core::float3 reference{ std::abs( up.y ) < 0.99f ? core::float3{ 0.0f, 1.0f, 0.0f } : core::float3{ 1.0f, 0.0f, 0.0f } };
            x = glm::cross( reference, up );
        }

        x = glm::normalize( x );
        const auto z{ glm::cross( x, up ) };
        return glm::quat_cast( glm::mat3{ x, up, z } );
    }

}// namespace mikoto::editor
