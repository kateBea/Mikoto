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

#include <glm/glm.hpp>

#include <Application/TerrainPaths.hh>

#include <Scene/Component.hh>

namespace mikoto::editor {

    using namespace mikoto::core;

    // Splines are followed in steps of this many grid points.
    static constexpr f32 kPathStep{ 2.0f };

    // A dragged spline moves the ground this often, in seconds.
    static constexpr f32 kRefreshPeriod{ 0.15f };

    auto GetTerrainPath( scene::World &scene, scene::Actor &terrain, const u64 spline ) -> renderer::TerrainPath {
        auto *actor{ scene.FindByID( spline ) };

        if ( !actor || !actor->HasComponent<scene::SplineComponent>() ) {
            return {};
        }

        const auto spacing{ terrain.GetComponent<scene::LandscapeComponent>().GetWorldDescription().mVertexSpacing };
        const auto toTerrain{ glm::inverse( terrain.GetComponent<scene::TransformComponent>().GetWorldTransform() ) *
                              actor->GetComponent<scene::TransformComponent>().GetWorldTransform() };
        renderer::TerrainPath path{};

        for ( const auto &point: actor->GetComponent<scene::SplineComponent>().Sample( spacing * kPathStep ) ) {
            path.push_back( {
                .mPosition = float3{ toTerrain * float4{ point.mPosition, 1.0f } },
                .mWidth = point.mWidth,
            } );
        }

        return path;
    }

    auto GetHeightBelowPaths( const scene::LandscapeComponent &landscape, const float2 uv ) -> f32 {
        const auto world{ landscape.GetWorldDescription() };
        const auto &layers{ landscape.GetEditLayers() };
        const auto ground{ layers.empty() ? landscape.GetHeightmap() : landscape.GetMapsBelowLayers().mHeights };
        f32 height{ ground ? ground->Sample( uv ) : 0.0f };

        for ( const auto &layer: layers ) {
            if ( layer.mKind == renderer::TerrainEditLayerKind::eSculpt && layer.mIsVisible && layer.mHeights ) {
                height += layer.mHeights->Sample( uv ) * layer.mOpacity;
            }
        }

        return world.mBaseElevation + height * world.mHeightScale;
    }

    auto ComposeTerrain( scene::World &scene, scene::Actor &terrain ) -> void {
        terrain.GetComponent<scene::LandscapeComponent>().ComposeLayers( [&]( const u64 spline ) {
            return GetTerrainPath( scene, terrain, spline );
        } );
    }

    auto TerrainPathWatch::Update( scene::World &scene, const f32 seconds ) -> void {
        if ( mScene != &scene ) {
            mScene = &scene;
            mTerrains.clear();
        }

        for ( const auto entity: scene.GetRegistry().view<scene::LandscapeComponent>() ) {
            const auto id{ static_cast<u64>( scene.GetRegistry().get<scene::TagComponent>( entity ).GetGuid() ) };
            auto *terrain{ scene.FindByID( id ) };

            if ( !terrain ) {
                continue;
            }

            renderer::TerrainPath points{};

            for ( const auto &layer: terrain->GetComponent<scene::LandscapeComponent>().GetEditLayers() ) {
                if ( layer.mKind == renderer::TerrainEditLayerKind::ePath ) {
                    const auto path{ GetTerrainPath( scene, *terrain, layer.mSpline ) };
                    points.insert( points.end(), path.begin(), path.end() );
                }
            }

            // The scene file holds the finished ground, so the first look at a terrain applies nothing.
            const auto [watched, isNew]{ mTerrains.try_emplace( id ) };
            watched->second.mAge += seconds;

            if ( isNew ) {
                watched->second.mPoints = eastl::move( points );
                continue;
            }

            if ( watched->second.mAge < kRefreshPeriod || watched->second.mPoints == points ) {
                continue;
            }

            watched->second = { .mPoints = eastl::move( points ) };
            ComposeTerrain( scene, *terrain );
        }
    }
}// namespace mikoto::editor
