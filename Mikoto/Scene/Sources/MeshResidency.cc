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

#include <ankerl/unordered_dense.h>

#include <EASTL/algorithm.h>

#include <glm/glm.hpp>

#include <Core/Profiler.hh>

#include <Material/SurfaceMaterial.hh>

#include <Scene/ActorCreation.hh>
#include <Scene/Camera.hh>
#include <Scene/Component.hh>
#include <Scene/MeshResidency.hh>
#include <Scene/World.hh>

namespace mikoto::scene {

    auto MeshResidency::UpdateView( const void *owner, const Camera &camera, bool retainDistant ) -> void {
        MKT_BEGIN_PROFILER();

        auto view{ eastl::find_if( mViews.begin(), mViews.end(),
            [owner]( const View &candidate ) {
                return candidate.mOwner == owner;
            } ) };

        if ( view == mViews.end() ) {
            mViews.emplace_back();
            view = mViews.end() - 1;
        }

        // Keep some margin beyond the far plane to avoid dropping meshes at the
        // visible boundary. Views that retain distant geometry bypass this range.
        constexpr core::f32 rangeMargin{ 1.25f };
        const core::f32 range{ retainDistant ? std::numeric_limits<core::f32>::max() : camera.GetFarPlane() * rangeMargin };

        view->mOwner = owner;
        view->mPosition = camera.GetPosition();
        view->mRange = range;
        view->mLastSeen = std::chrono::steady_clock::now();
    }

    auto MeshResidency::IsRequired( const entt::registry &registry, entt::entity entity, const MeshComponent &mesh,
        const TransformComponent &transform, const TagComponent &tag ) const -> bool {
        // Without a live view, retain meshes. Physics and animation also need
        // their data independently of visibility, including inactive entities.
        if ( mViews.empty() ||
             registry.any_of<MeshColliderComponent, RigidBodyComponent, SkinnedMeshRenderer, MorphedMeshComponent>( entity ) ) {
            return true;
        }

        if ( !tag.IsActive() ) {
            return false;
        }

        // Transform the local bounds into a conservative world-space sphere.
        // Absolute basis vectors account for rotation and non-uniform scale.
        const auto &world{ transform.GetWorldTransform() };
        const auto &localExtent{ mesh.GetStreamingExtent() };
        const core::float3 center{ world * core::float4{ mesh.GetStreamingCenter(), 1.0f } };

        const core::float3 worldExtent{
            glm::abs( core::float3{ world[0] } ) * localExtent.x +
            glm::abs( core::float3{ world[1] } ) * localExtent.y +
            glm::abs( core::float3{ world[2] } ) * localExtent.z
        };
        const core::f32 radius{ glm::length( worldExtent ) };

        // A mesh stays resident if any active view needs it.
        for ( const auto &view: mViews ) {
            if ( glm::distance( center, view.mPosition ) <= view.mRange + radius ) {
                return true;
            }
        }

        return false;
    }

    auto MeshResidency::Update( World &world ) -> void {
        MKT_BEGIN_PROFILER();

        constexpr std::chrono::milliseconds updateInterval{ 250 };
        constexpr std::chrono::seconds viewTimeout{ 2 };
        const auto now{ std::chrono::steady_clock::now() };

        if ( now - mLastUpdate < updateInterval ) {
            return;
        }

        mLastUpdate = now;

        // Views refresh their timestamp when rendered. Remove views belonging
        // to closed or inactive panels before calculating the remaining demand.
        eastl::erase_if( mViews, [now, viewTimeout]( const View &view ) {
            return now - view.mLastSeen > viewTimeout;
        } );

        auto &registry{ world.GetRegistry() };
        ankerl::unordered_dense::set<const asset::Model *> residentModels{};
        const auto meshes{ registry.view<MeshComponent, TransformComponent, TagComponent>() };

        for ( auto [entity, mesh, transform, tag]: meshes.each() ) {
            const bool requiresResidency{ IsRequired( registry, entity, mesh, transform, tag ) };
            mesh.UpdateResidency( requiresResidency );

            if ( const auto model{ mesh.GetModel() } ) {
                residentModels.insert( model.GetPtr() );
            }

            // Texture residency follows the same demand as the owning mesh.
            auto *materialComponent{ registry.try_get<MaterialComponent>( entity ) };

            if ( !materialComponent ) {
                continue;
            }

            if ( auto *surfaceMaterial{ dynamic_cast<material::SurfaceMaterial *>( materialComponent->GetMaterial().GetPtr() ) } ) {
                surfaceMaterial->UpdateTextureResidency( requiresResidency );
            }
        }

        // An emitting rectangle can light visible receivers while its own
        // mesh is culled, or have a material without any visible mesh at all.
        for ( auto [entity, light, tag]: registry.view<LightComponent, TagComponent>().each() ) {
            if ( !light.IsTypeActive( renderer::LightType::eAreaLight ) ) {
                continue;
            }
            const auto &area{ light.Get<renderer::AreaLight>() };
            const auto *selected{ world.FindByID( area.GetEmissionSourceEntityID() ) };
            const auto sourceEntity{ area.GetEmissionSourceEntityID() ? ( selected ? selected->Get() : entt::null ) : entity };
            const auto *source{ registry.try_get<MaterialComponent>( sourceEntity ) };
            if ( auto *surface{ source ? dynamic_cast<material::SurfaceMaterial *>( source->GetMaterial().GetPtr() ) : nullptr } ) {
                surface->UpdateTextureResidency( tag.IsActive() && area.GetShape() == renderer::AreaLightShape::eRectangle &&
                                                 area.IsMaterialEmissionEnabled() );
            }
        }

        world.GetActorCreation().ReleaseModels( residentModels );
    }
}// namespace mikoto::scene
