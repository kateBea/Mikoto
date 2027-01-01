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

#include <limits>

#include <entt/entt.hpp>

#include <glm/glm.hpp>

#include <Core/Profiler.hh>

#include <Renderer/Core/MeshRenderData.hh>

#include <Scene/Component.hh>
#include <Scene/SpriteSheet.hh>
#include <Scene/Systems/KeepInViewSystem.hh>
#include <Scene/World.hh>

namespace mikoto::scene {
    using namespace mikoto::core;

    static constexpr f32 kDefaultFadeSeconds{ 0.3f };
    static constexpr f32 kSmallestStretch{ 1e-6f };

    auto KeepInViewSystem::GetPhase() const -> WorldPhase {
        return WorldPhase::ePublish;
    }

    // Whether the way from @p from to @p to goes through the box, and ends outside of it.
    static auto IsInTheWay( const float3 &from, const float3 &to, const float3 &halfExtents ) -> bool {
        if ( glm::all( glm::lessThanEqual( glm::abs( to ), halfExtents ) ) ) {
            return false;
        }

        const auto way{ to - from };
        f32 enters{ 0.0f };
        f32 leaves{ 1.0f };

        for ( i32 axis{}; axis < 3; ++axis ) {
            if ( glm::abs( way[axis] ) < kSmallestStretch ) {
                if ( glm::abs( from[axis] ) > halfExtents[axis] ) {
                    return false;
                }

                continue;
            }

            const auto first{ ( -halfExtents[axis] - from[axis] ) / way[axis] };
            const auto second{ ( halfExtents[axis] - from[axis] ) / way[axis] };
            enters = glm::max( enters, glm::min( first, second ) );
            leaves = glm::min( leaves, glm::max( first, second ) );
        }

        return enters <= leaves;
    }

    // Whether @p entity is @p ancestor or anywhere below it.
    static auto IsPartOf( const World &world, entt::entity entity, const entt::entity ancestor ) -> bool {
        const auto &registry{ world.GetRegistry() };

        while ( entity != ancestor ) {
            const auto *relation{ registry.try_get<RelationComponent>( entity ) };
            const auto *parent{ relation && relation->HasParent() ? world.FindByID( *relation->GetParent() ) : nullptr };

            if ( !parent ) {
                return false;
            }

            entity = parent->Get();
        }

        return true;
    }

    auto KeepInViewSystem::FindSights( World &world ) -> void {
        mSights.clear();
        const auto *camera{ world.GetMainCamera() };

        if ( !camera ) {
            return;
        }

        const auto &view{ camera->GetComponent<TransformComponent>().GetWorldTransform() };
        const float3 eye{ view[3] };
        const float3 ahead{ -glm::normalize( float3{ view[2] } ) };
        const bool isFlat{ camera->HasComponent<CameraComponent>() && camera->GetComponent<CameraComponent>().GetCamera().GetProjectionType() == ProjectionType::eOrthographic };

        for ( const auto [entity, keep, transform, tag]: world.GetRegistry().view<KeepInViewComponent, TransformComponent, TagComponent>().each() ) {
            if ( !tag.IsActive() ) {
                continue;
            }

            const auto actor{ float3{ transform.GetWorldTransform()[3] } + float3{ 0.0f, keep.mHeight, 0.0f } };

            // Without perspective, one looks from straight in front of it.
            const auto from{ isFlat ? actor - ahead * glm::max( glm::dot( actor - eye, ahead ), 0.0f ) : eye };
            mSights.push_back( { .mCamera = from, .mActor = actor, .mSettings = keep, .mOwner = entity } );
        }
    }

    auto KeepInViewSystem::FindSight( const World &world, const entt::entity owner, const float4x4 &transform, const float3 &center, const float3 &extent ) const -> const Sight * {
        const float3 middle{ transform * float4{ center, 1.0f } };
        const float3 scale{ glm::length( float3{ transform[0] } ), glm::length( float3{ transform[1] } ), glm::length( float3{ transform[2] } ) };
        const auto reach{ glm::length( extent * scale ) };

        for ( const auto &sight: mSights ) {
            // A sphere around it rules out nearly everything.
            const auto way{ sight.mActor - sight.mCamera };
            const auto length{ glm::dot( way, way ) };
            const auto along{ length > 0.0f ? glm::clamp( glm::dot( middle - sight.mCamera, way ) / length, 0.0f, 1.0f ) : 0.0f };

            if ( glm::distance( middle, sight.mCamera + way * along ) > reach + sight.mSettings.mRadius ) {
                continue;
            }

            const auto &layer{ sight.mSettings.mLayer };

            if ( ( layer && world.GetRegistry().get<TagComponent>( owner ).GetLayer() != *layer ) || IsPartOf( world, owner, sight.mOwner ) ) {
                continue;
            }

            // In its own space. One without a thickness, such as a sprite, has none across it.
            auto space{ transform };

            for ( i32 axis{}; axis < 3; ++axis ) {
                space[axis] = scale[axis] > kSmallestStretch ? space[axis] / scale[axis] : space[axis];
            }

            if ( glm::abs( glm::determinant( space ) ) < kSmallestStretch ) {
                continue;
            }

            const auto toSpace{ glm::inverse( space ) };
            const auto place = [&]( const float3 &point ) {
                return float3{ toSpace * float4{ point, 1.0f } } - center * scale;
            };

            if ( IsInTheWay( place( sight.mCamera ), place( sight.mActor ), extent * scale + sight.mSettings.mRadius ) ) {
                return &sight;
            }
        }

        return nullptr;
    }

    auto KeepInViewSystem::Consider( World &world, const entt::entity entity, const float4x4 &transform, const float3 &center, const float3 &extent, const f32 seconds ) -> void {
        auto &registry{ world.GetRegistry() };
        const auto *part{ registry.try_get<RenderPartComponent>( entity ) };
        const auto *sight{ FindSight( world, part && registry.valid( part->mOwner ) ? part->mOwner : entity, transform, center, extent ) };
        const auto *faded{ registry.try_get<FadedComponent>( entity ) };

        if ( !sight && !faded ) {
            return;
        }

        const auto amount{ faded ? faded->mAmount : 0.0f };
        const auto target{ sight ? 1.0f - sight->mSettings.mRemaining : 0.0f };
        const auto length{ sight ? sight->mSettings.mFadeSeconds : mSights.empty() ? kDefaultFadeSeconds : mSights.front().mSettings.mFadeSeconds };
        const auto step{ length > 0.0f ? seconds / length : 1.0f };
        const auto next{ amount + glm::clamp( target - amount, -step, step ) };

        if ( next <= 0.0f ) {
            registry.remove<FadedComponent>( entity );
        }
        else if ( next != amount ) {
            registry.emplace_or_replace<FadedComponent>( entity, FadedComponent{ .mAmount = next } );
        }
    }

    auto KeepInViewSystem::Update( WorldFrame &frame ) -> void {
        MKT_BEGIN_PROFILER();

        auto &world{ frame.mWorld };
        auto &registry{ world.GetRegistry() };

        if ( frame.mState == WorldState::eIdle || ( registry.view<KeepInViewComponent>().empty() && registry.view<FadedComponent>().empty() ) ) {
            return;
        }

        FindSights( world );

        for ( const auto [entity, mesh, transform, tag]: registry.view<MeshComponent, TransformComponent, TagComponent>().each() ) {
            const auto *node{ tag.IsActive() ? mesh.GetMesh() : nullptr };

            if ( node && node->GetRenderData() && !mesh.IsShadowOnly() ) {
                const auto &data{ node->GetRenderData() };
                Consider( world, entity, transform.GetWorldTransform() * node->GetSkinBinding().mBindPoseTransform, data->GetSortCenter(), data->GetBoundsExtent(), frame.mTime.mUnscaledDelta );
            }
        }

        // Lit sprites are meshes already.
        for ( const auto [entity, sprite, slot, playback, transform, tag]: registry.view<SpriteRendererComponent, SpriteSheetSlot, SpritePlayback, TransformComponent, TagComponent>().each() ) {
            const auto &sheet{ slot.GetSheet() };
            const auto *picture{ tag.IsActive() && !sprite.mIsLit && sheet ? playback.GetFrame( sprite, *sheet ) : nullptr };

            if ( picture && sprite.mPixelsPerUnit > 0.0f ) {
                const auto size{ picture->mPixels / sprite.mPixelsPerUnit };
                Consider( world, entity, transform.GetWorldTransform(), float3{ size * ( 0.5f - sprite.mPivot ), 0.0f }, float3{ size * 0.5f, 0.0f }, frame.mTime.mUnscaledDelta );
            }
        }
    }
}// namespace mikoto::scene
