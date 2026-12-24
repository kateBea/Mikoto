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

#include <EASTL/algorithm.h>

#include <Scene/Component.hh>
#include <Scene/Components/DryAreaComponent.hh>
#include <Scene/World.hh>

namespace mikoto::scene {
    using namespace mikoto::core;

    static constexpr eastl::array<float3, SlabShape::kDirectionCount> kDirections{
        float3{ 1.0f, 0.0f, 0.0f },
        float3{ 0.0f, 1.0f, 0.0f },
        float3{ 0.0f, 0.0f, 1.0f },
        float3{ 1.0f, 1.0f, 0.0f },
        float3{ 1.0f, -1.0f, 0.0f },
        float3{ 1.0f, 0.0f, 1.0f },
        float3{ 1.0f, 0.0f, -1.0f },
        float3{ 0.0f, 1.0f, 1.0f },
        float3{ 0.0f, 1.0f, -1.0f },
        float3{ 1.0f, 1.0f, 1.0f },
        float3{ 1.0f, 1.0f, -1.0f },
        float3{ 1.0f, -1.0f, 1.0f },
        float3{ 1.0f, -1.0f, -1.0f },
    };

    auto SlabShape::Contains( const float3 &point ) const -> bool {
        for ( usize index{}; index < kDirectionCount; ++index ) {
            const f32 along{ glm::dot( point, kDirections[index] ) };

            if ( along < mSlabs[index].x || along > mSlabs[index].y ) {
                return false;
            }
        }

        return true;
    }

    auto SlabShape::FromBox( const float3 &halfExtents ) -> SlabShape {
        static constexpr usize kAxisCount{ 3 };
        SlabShape shape{};

        for ( usize index{}; index < kDirectionCount; ++index ) {
            const f32 reach{ index < kAxisCount ? halfExtents[static_cast<int>( index )] : kUnbounded };
            shape.mSlabs[index] = { -reach, reach };
        }

        return shape;
    }

    auto SlabShape::FromPoints( const eastl::span<const float3> points, const f32 margin ) -> SlabShape {
        SlabShape shape{};

        for ( usize index{}; index < kDirectionCount; ++index ) {
            float2 reach{ kUnbounded, -kUnbounded };

            for ( const auto &point: points ) {
                const f32 along{ glm::dot( point, kDirections[index] ) };
                reach = { eastl::min( reach.x, along ), eastl::max( reach.y, along ) };
            }

            const f32 inside{ margin * glm::length( kDirections[index] ) };
            shape.mSlabs[index] = reach + float2{ inside, -inside };
        }

        return shape;
    }

    auto DryArea::Contains( const float3 &position ) const -> bool {
        return mShape.Contains( float3{ mWorldToLocal * float4{ position, 1.0f } } );
    }

    auto UpdateDryAreas( World &world ) -> void {
        auto &registry{ world.GetRegistry() };

        for ( const auto entity: registry.view<DryAreaComponent>() ) {
            const auto &area{ registry.get<DryAreaComponent>( entity ) };

            if ( area.mShape == DryAreaShape::eBox ) {
                registry.emplace_or_replace<DryAreaState>( entity, DryAreaState{ .mShape = SlabShape::FromBox( area.mHalfExtents ) } );
                continue;
            }

            const auto *component{ registry.try_get<MeshComponent>( entity ) };
            const auto *mesh{ component ? component->GetMesh() : nullptr };
            const auto *state{ registry.try_get<DryAreaState>( entity ) };

            if ( !mesh || mesh->GetCollisionVertices().empty() ) {
                registry.remove<DryAreaState>( entity );
            }
            else if ( !state || state->mMesh != mesh || state->mMargin != area.mMargin ) {
                const auto &points{ mesh->GetCollisionVertices() };
                registry.emplace_or_replace<DryAreaState>( entity, DryAreaState{
                    .mShape = SlabShape::FromPoints( { points.data(), points.size() }, area.mMargin ),
                    .mMesh = mesh,
                    .mMargin = area.mMargin,
                } );
            }
        }
    }

    auto GetDryAreas( const World &world ) -> eastl::vector<DryArea> {
        eastl::vector<DryArea> areas{};
        const auto &registry{ world.GetRegistry() };

        for ( const auto [entity, area, state, transform, tag]: registry.view<DryAreaComponent, DryAreaState, TransformComponent, TagComponent>().each() ) {
            if ( area.mEnabled && tag.IsActive() ) {
                areas.push_back( { .mEntity = entity, .mWorldToLocal = glm::inverse( transform.GetWorldTransform() ), .mShape = state.mShape } );
            }
        }

        return areas;
    }

    // Whether an actor is a body, or below it in the hierarchy.
    static auto BelongsTo( const World &world, entt::entity entity, const entt::entity body ) -> bool {
        const auto &registry{ world.GetRegistry() };

        while ( entity != entt::null && entity != body ) {
            const auto *relation{ registry.try_get<RelationComponent>( entity ) };
            const auto *parent{ relation && relation->GetParent() ? world.FindByID( *relation->GetParent() ) : nullptr };
            entity = parent ? parent->Get() : entt::null;
        }

        return entity != entt::null;
    }

    auto IsInDryArea( const World &world, const float3 &position, const entt::entity body ) -> bool {
        const auto areas{ GetDryAreas( world ) };
        return eastl::any_of( areas.begin(), areas.end(), [&]( const DryArea &area ) {
            return area.Contains( position ) && ( body == entt::null || !BelongsTo( world, area.mEntity, body ) );
        } );
    }
}// namespace mikoto::scene
