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

#include <EASTL/vector.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <Application/EditorState.hh>
#include <Application/SceneUndo.hh>
#include <Application/TerrainTiles.hh>
#include <Application/TerrainTools.hh>

#include <Core/String.hh>

#include <Graphics/Modules/Landscape/TerrainEditing.hh>

#include <Scene/Component.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    using namespace mikoto::core;

    // Terrains whose edges are nearer than this share of a grid step touch.
    static constexpr f32 kTouchingShare{ 0.01f };

    // Heights that differ by less, in units of the height scale, are the same.
    static constexpr f32 kSameHeight{ 1.0e-6f };

    auto CanSplitTerrain( const scene::Actor &terrain, const u32 side ) -> bool {
        const auto world{ terrain.GetComponent<scene::LandscapeComponent>().GetWorldDescription() };
        return side > 1 && world.mComponentsX % side == 0 && world.mComponentsY % side == 0;
    }

    // One tile's part of the terrain's maps.
    static auto CutMaps( const graphics::WorldDescription &tile, const uint2 first, const uint2 size, eastl::span<const f32> heights,
        const graphics::TerrainPaintMap *paint, const graphics::TerrainHoleMap *holes ) -> graphics::TerrainMaps {
        const uint2 points{ tile.GetResolutionX(), tile.GetResolutionY() };
        eastl::vector<f32> tileHeights{};
        auto tilePaint{ eastl::make_shared<graphics::TerrainPaintMap>() };
        auto tileHoles{ eastl::make_shared<graphics::TerrainHoleMap>() };
        bool hasHoles{};

        tilePaint->mWidth = points.x;
        tilePaint->mHeight = points.y;
        tileHoles->mWidth = points.x - 1;
        tileHoles->mHeight = points.y - 1;
        tileHoles->mBits.resize( graphics::TerrainHoleMap::GetWordCount( tileHoles->mWidth, tileHoles->mHeight ) );

        for ( u32 y{}; y < points.y; ++y ) {
            for ( u32 x{}; x < points.x; ++x ) {
                const auto source{ static_cast<usize>( first.y + y ) * size.x + first.x + x };
                tileHeights.push_back( heights[source] );

                if ( paint ) {
                    tilePaint->mWeights.push_back( paint->mWeights[source] );
                }

                if ( holes && x + 1 < points.x && y + 1 < points.y && holes->IsOpen( first.x + x, first.y + y ) ) {
                    const auto bit{ static_cast<usize>( y ) * tileHoles->mWidth + x };
                    tileHoles->mBits[bit / 32] |= 1u << ( bit % 32 );
                    hasHoles = true;
                }
            }
        }

        graphics::TerrainMaps maps{ .mHeights = eastl::make_shared<asset::Heightmap>( points.x, points.y, tileHeights, tile.mPrecision ) };

        if ( paint ) {
            maps.mPaint = tilePaint;
        }

        if ( hasHoles ) {
            maps.mHoles = tileHoles;
        }

        return maps;
    }

    auto SplitTerrain( EditorState &state, scene::Actor &terrain, const u32 side ) -> void {
        if ( !state.mActiveScene || !CanSplitTerrain( terrain, side ) ) {
            return;
        }

        auto &scene{ *state.mActiveScene };
        const auto id{ static_cast<u64>( terrain.GetComponent<scene::TagComponent>().GetGuid() ) };
        const eastl::string name{ terrain.GetComponent<scene::TagComponent>().GetTag() };
        const auto label{ MKT_LOC( "undo_terrain_split" ) };
        state.mTerrainGesture.SetTarget( state, nullptr );
        state.mUndo.BeginTransaction( state, label );

        const auto world{ terrain.GetComponent<scene::LandscapeComponent>().GetWorldDescription() };
        const uint2 size{ world.GetResolutionX(), world.GetResolutionY() };
        auto tileWorld{ world };
        tileWorld.mComponentsX /= side;
        tileWorld.mComponentsY /= side;
        tileWorld.mOrigin = -tileWorld.GetWorldSize() * 0.5f;
        const uint2 step{ tileWorld.GetResolutionX() - 1, tileWorld.GetResolutionY() - 1 };
        const auto transform{ terrain.GetComponent<scene::TransformComponent>().GetTransform() };

        // The whole terrain on its own grid.
        const auto source{ terrain.GetComponent<scene::LandscapeComponent>().GetMaps() };
        graphics::TerrainStroke fitted{ world, terrain.GetComponent<scene::LandscapeComponent>().GetSurfaceSettings(), source };
        const auto heights{ fitted.GetMaps().mHeights->GetHeights() };
        const auto *paint{ source.mPaint ? &fitted.GetPaint() : nullptr };
        const auto holes{ fitted.GetMaps().mHoles };

        // Each tile sits in its own middle, where the partition looks for it.
        const auto place{ [&]( scene::Actor &tile, const uint2 index ) {
            auto &landscape{ tile.GetComponent<scene::LandscapeComponent>() };
            landscape.SetEditLayers( {} );
            landscape.SetComponentCount( tileWorld.mComponentsX, tileWorld.mComponentsY );
            landscape.SetOrigin( tileWorld.mOrigin );
            landscape.ClearHeightmap();
            landscape.SetMaps( CutMaps( tileWorld, index * step, size, heights, paint, holes.get() ) );

            const auto middle{ world.mOrigin + ( float2{ index } + 0.5f ) * tileWorld.GetWorldSize() };
            tile.GetComponent<scene::TransformComponent>().SetTransform( glm::translate( transform, float3{ middle.x, 0.0f, middle.y } ) );
            tile.GetComponent<scene::TagComponent>().SetTag( string::Format( "{} {}, {}", name, index.x + 1, index.y + 1 ) );

            if ( tile.HasComponent<scene::HeightFieldColliderComponent>() ) {
                if ( auto &collider{ tile.GetComponent<scene::HeightFieldColliderComponent>() }; collider.GetLandscapeEntityID() == id ) {
                    collider.SetLandscapeEntityID( static_cast<u64>( tile.GetComponent<scene::TagComponent>().GetGuid() ) );
                }
            }
        } };

        {
            const ScopedActorEdit edit{ state, label, eastl::span<const u64>{ &id, 1 } };
            place( terrain, {} );
        }

        eastl::vector<u64> tiles{};

        for ( u32 index{ 1 }; index < side * side; ++index ) {
            if ( auto *tile{ scene.DuplicateActor( scene.FindByID( id ) ) } ) {
                place( *tile, { index % side, index / side } );
                tiles.push_back( static_cast<u64>( tile->GetComponent<scene::TagComponent>().GetGuid() ) );
            }
        }

        RecordCreatedActors( state, label, tiles );
        state.mUndo.EndTransaction( state );
        state.mHasUnsavedChanges = true;
    }

    // Copies the edge of one terrain onto the edge of the one that touches it. @return Whether any height changed.
    static auto CopyEdge( const scene::LandscapeComponent &from, scene::LandscapeComponent &to, const glm::ivec2 offset ) -> bool {
        const auto world{ to.GetWorldDescription() };
        const glm::ivec2 fromSize{ from.GetHeightmap()->GetWidth(), from.GetHeightmap()->GetHeight() };
        graphics::TerrainStroke fitted{ world, to.GetSurfaceSettings(), to.GetMaps() };
        auto maps{ fitted.GetMaps() };
        const glm::ivec2 toSize{ maps.mHeights->GetWidth(), maps.mHeights->GetHeight() };

        // The points both have: @p offset is where the other one's first point is in this one's grid.
        const auto first{ glm::max( -offset, glm::ivec2{ 0 } ) };
        const auto last{ glm::min( fromSize - offset, toSize ) - 1 };

        // Touching, not overlapping.
        if ( glm::any( glm::lessThan( last, first ) ) || ( last.x > first.x && last.y > first.y ) ) {
            return false;
        }

        auto heights{ maps.mHeights->GetHeights() };
        bool changed{};

        for ( i32 y{ first.y }; y <= last.y; ++y ) {
            for ( i32 x{ first.x }; x <= last.x; ++x ) {
                auto &height{ heights[static_cast<usize>( y ) * toSize.x + x] };
                const f32 wanted{ from.GetHeightmap()->Load( static_cast<u32>( x + offset.x ), static_cast<u32>( y + offset.y ) ) };
                changed |= glm::abs( height - wanted ) > kSameHeight;
                height = wanted;
            }
        }

        if ( changed ) {
            const asset::HeightmapRegion region{ .mFirst = uint2{ first }, .mLast = uint2{ last } };
            maps.mHeights = eastl::make_shared<asset::Heightmap>( *maps.mHeights, heights, region );
            to.SetMaps( maps );
        }

        return changed;
    }

    auto StitchTerrain( EditorState &state, scene::Actor &terrain ) -> void {
        auto &scene{ *state.mActiveScene };
        const auto &landscape{ terrain.GetComponent<scene::LandscapeComponent>() };
        const auto world{ landscape.GetWorldDescription() };

        if ( !landscape.GetHeightmap() ) {
            return;
        }

        const auto toLocal{ glm::inverse( terrain.GetComponent<scene::TransformComponent>().GetWorldTransform() ) };

        for ( const auto entity: scene.GetRegistry().view<scene::LandscapeComponent, scene::TransformComponent, scene::TagComponent>() ) {
            const auto id{ static_cast<u64>( scene.GetRegistry().get<scene::TagComponent>( entity ).GetGuid() ) };
            auto *other{ scene.FindByID( id ) };

            if ( !other || other == &terrain || id == static_cast<u64>( terrain.GetComponent<scene::TagComponent>().GetGuid() ) ) {
                continue;
            }

            auto &neighbour{ other->GetComponent<scene::LandscapeComponent>() };
            const auto otherWorld{ neighbour.GetWorldDescription() };

            // Layers would bring the old edge back.
            if ( otherWorld.mVertexSpacing != world.mVertexSpacing || otherWorld.mHeightScale != world.mHeightScale ||
                 otherWorld.mBaseElevation != world.mBaseElevation || !neighbour.GetEditLayers().empty() ) {
                continue;
            }

            // Both the same way up and round, whole grid steps apart.
            const auto between{ toLocal * other->GetComponent<scene::TransformComponent>().GetWorldTransform() };
            const float3 origin{ between * float4{ otherWorld.mOrigin.x, 0.0f, otherWorld.mOrigin.y, 1.0f } };
            const auto steps{ ( float2{ origin.x, origin.z } - world.mOrigin ) / world.mVertexSpacing };
            const auto whole{ glm::round( steps ) };
            const bool isTurned{ glm::distance( float3{ between[0] }, float3{ 1.0f, 0.0f, 0.0f } ) > kTouchingShare ||
                                 glm::distance( float3{ between[2] }, float3{ 0.0f, 0.0f, 1.0f } ) > kTouchingShare };

            if ( isTurned || glm::abs( origin.y ) > kTouchingShare || glm::distance( steps, whole ) > kTouchingShare ) {
                continue;
            }

            auto before{ CaptureTerrain( neighbour ) };

            if ( CopyEdge( landscape, neighbour, glm::ivec2{ whole } ) ) {
                state.mUndo.Push( state, MKT_LOC( "undo_terrain_sculpt" ), eastl::make_unique<TerrainEditCommand>( id, eastl::move( before ), CaptureTerrain( neighbour ) ) );
            }
        }
    }
}// namespace mikoto::editor
