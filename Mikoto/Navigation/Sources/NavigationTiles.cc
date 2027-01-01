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
#include <filesystem>
#include <fstream>
#include <numbers>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/numeric_limits.h>
#include <EASTL/sort.h>
#include <EASTL/unique_ptr.h>

#include <DetourAlloc.h>
#include <DetourNavMesh.h>
#include <DetourNavMeshBuilder.h>
#include <Recast.h>

#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Navigation/NavigationTiles.hh>

#include <Threading/TaskService.hh>

namespace mikoto::navigation {

    // =================================================
    // A tile. The steps are those of Recast's Sample_TileMesh:
    // https://github.com/recastnavigation/recastnavigation/blob/v1.6.0/RecastDemo/Source/Sample_TileMesh.cpp
    // =================================================

    // Cells around a tile that are looked at with it, besides the radius, so that its edges fit its neighbours'.
    static constexpr core::i32 kBorderCells{ 3 };

    // A radius of three cells is three, whatever the division says.
    static constexpr core::f32 kWholeCell{ 0.01f };

    // Patches smaller than this are left out: tops of posts, gaps behind furniture. In squares of the radius.
    static constexpr core::f32 kLeastPatch{ 8.0f };

    // How far an outline may be off, in cells, and how often it is made coarser for a tile with too many polygons.
    static constexpr core::f32 kOutlineError{ 1.3f };
    static constexpr core::u32 kMostOutlineTries{ 4 };
    static constexpr core::f32 kLongestEdge{ 8.0f }; // in radii

    static constexpr core::i32 kPolygonCorners{ DT_VERTS_PER_POLYGON };

    // How often the height of uneven ground is taken, in cells, and how far it may be off, in cell heights.
    static constexpr core::f32 kDetailDistance{ 6.0f };
    static constexpr core::f32 kDetailError{ 1.0f };

    // Under ground that has no bottom, this much is looked at, in metres.
    static constexpr core::f32 kGroundDepth{ 1.0f };

    static constexpr core::u16 kWalkable{ 1 };
    static constexpr core::usize kTriangleCorners{ 3 };

    // Recast's own memory, given back by its functions.
    template<typename T, auto Free>
    struct FreeWith {
        auto operator()( T *object ) const -> void { Free( object ); }
    };

    template<typename T, auto Free>
    using Owned = eastl::unique_ptr<T, FreeWith<T, Free>>;

    // Where the samples of a ground are that a box covers: the first, and one past the last.
    struct SampleRange {
        core::int2 mFirst{};
        core::int2 mEnd{};

        MKT_NODISCARD auto IsEmpty() const -> bool { return mEnd.x - mFirst.x < 2 || mEnd.y - mFirst.y < 2; }
    };

    static auto FindSamples( const NavigationShape &shape, const NavigationBounds &bounds ) -> SampleRange {
        const auto toLocal{ glm::inverse( shape.mToLevel ) };
        auto covered{ NavigationBounds::GetEmpty() };

        for ( core::u32 corner{}; corner < 8; ++corner ) {
            const core::float4 point{ corner & 1 ? bounds.mHigh.x : bounds.mLow.x, corner & 2 ? shape.mBounds.mHigh.y : shape.mBounds.mLow.y, corner & 4 ? bounds.mHigh.z : bounds.mLow.z, 1.0f };
            covered.Add( core::float3{ toLocal * point } );
        }

        const auto count{ static_cast<core::f32>( shape.mSampleCount ) };
        const auto low{ glm::clamp( glm::floor( core::float2{ covered.mLow.x, covered.mLow.z } ), core::float2{}, core::float2{ count } ) };
        const auto high{ glm::clamp( glm::ceil( core::float2{ covered.mHigh.x, covered.mHigh.z } ) + 1.0f, core::float2{}, core::float2{ count } ) };

        return {
            .mFirst = core::int2{ low },
            .mEnd = core::int2{ high },
        };
    }

    // The triangles near a tile.
    struct TileTriangles {
        eastl::vector<core::float3> mCorners{}; // three of each
        NavigationBounds mBounds{ NavigationBounds::GetEmpty() };

        auto Add( const core::float3 &a, const core::float3 &b, const core::float3 &c, const NavigationBounds &tile ) -> void {
            auto bounds{ NavigationBounds::GetEmpty() };
            bounds.Add( a );
            bounds.Add( b );
            bounds.Add( c );

            if ( bounds.Overlaps( tile ) ) {
                mCorners.push_back( a );
                mCorners.push_back( b );
                mCorners.push_back( c );
                mBounds.Add( bounds.mLow );
                mBounds.Add( bounds.mHigh );
            }
        }
    };

    static auto AddMesh( const NavigationTileShape &part, const NavigationBounds &tile, TileTriangles &triangles ) -> void {
        const auto &shape{ *part.mShape };

        // A mirrored mesh is wound the other way round.
        const bool isMirrored{ glm::determinant( core::float3x3{ shape.mToLevel } ) < 0.0f };

        const auto add = [&]( const core::usize triangle ) {
            eastl::array<core::float3, kTriangleCorners> corners{};

            for ( core::usize corner{}; corner < kTriangleCorners; ++corner ) {
                const auto index{ shape.mIndices[triangle * kTriangleCorners + corner] };

                if ( index >= shape.mVertices.size() ) {
                    return;
                }

                corners[corner] = core::float3{ shape.mToLevel * core::float4{ shape.mVertices[index], 1.0f } };
            }

            triangles.Add( corners[0], corners[isMirrored ? 2 : 1], corners[isMirrored ? 1 : 2], tile );
        };

        if ( part.mTriangles ) {
            for ( const auto triangle: *part.mTriangles ) {
                add( triangle );
            }

            return;
        }

        for ( core::usize triangle{}; triangle < shape.mIndices.size() / kTriangleCorners; ++triangle ) {
            add( triangle );
        }
    }

    static auto AddHeights( const NavigationShape &shape, const NavigationBounds &tile, TileTriangles &triangles ) -> void {
        const auto range{ FindSamples( shape, tile ) };
        const auto &heights{ *shape.mHeights };

        const auto isSolid = [&]( const core::i32 x, const core::i32 z ) {
            return heights[static_cast<core::usize>( z ) * shape.mSampleCount + static_cast<core::usize>( x )] != physics::kHeightFieldNoCollision;
        };

        const auto read = [&]( const core::i32 x, const core::i32 z ) {
            const auto height{ heights[static_cast<core::usize>( z ) * shape.mSampleCount + static_cast<core::usize>( x )] };
            return core::float3{ shape.mToLevel * core::float4{ x, height, z, 1.0f } };
        };

        for ( core::i32 z{ range.mFirst.y }; z + 1 < range.mEnd.y; ++z ) {
            for ( core::i32 x{ range.mFirst.x }; x + 1 < range.mEnd.x; ++x ) {
                const bool hasEdge{ isSolid( x + 1, z ) && isSolid( x, z + 1 ) };

                if ( hasEdge && isSolid( x, z ) ) {
                    triangles.Add( read( x, z ), read( x, z + 1 ), read( x + 1, z ), tile );
                }

                if ( hasEdge && isSolid( x + 1, z + 1 ) ) {
                    triangles.Add( read( x + 1, z + 1 ), read( x + 1, z ), read( x, z + 1 ), tile );
                }
            }
        }
    }

    // What part of the heights a convex body has in a tile. One without an end has one here.
    static auto AddReach( const NavigationShape &shape, const NavigationBounds &tile, core::f32 &low, core::f32 &high ) -> void {
        if ( shape.mBounds.IsFinite() ) {
            low = eastl::min( low, shape.mBounds.mLow.y );
            high = eastl::max( high, shape.mBounds.mHigh.y );
            return;
        }

        const auto &plane{ shape.mPlanes.front() };

        // A wall without an end blocks what others have.
        if ( plane.y <= 0.0f ) {
            return;
        }

        for ( const auto x: { tile.mLow.x, tile.mHigh.x } ) {
            for ( const auto z: { tile.mLow.z, tile.mHigh.z } ) {
                const auto height{ ( plane.w - plane.x * x - plane.z * z ) / plane.y };
                low = eastl::min( low, height - kGroundDepth );
                high = eastl::max( high, height );
            }
        }
    }

    // Fills the columns of cells that a convex body reaches into, from its bottom to its top: nobody stands inside of it.
    // Every plane is moved out by half a cell, so that a wall thinner than one is not lost between two.
    static auto AddConvex( rcContext &context, rcHeightfield &field, const NavigationShape &shape, const core::f32 leastUp, const core::i32 climb ) -> void {
        const core::float3 corner{ field.bmin[0], field.bmin[1], field.bmin[2] };
        const auto depth{ field.bmax[1] - field.bmin[1] };
        const auto toCell = [&field]( const core::f32 distance, const core::i32 count ) {
            return static_cast<core::i32>( glm::clamp( std::floor( distance / field.cs ), -1.0f, static_cast<core::f32>( count ) ) );
        };

        const auto firstX{ eastl::max( toCell( shape.mBounds.mLow.x - corner.x, field.width ), 0 ) };
        const auto lastX{ eastl::min( toCell( shape.mBounds.mHigh.x - corner.x, field.width ), field.width - 1 ) };
        const auto firstZ{ eastl::max( toCell( shape.mBounds.mLow.z - corner.z, field.height ), 0 ) };
        const auto lastZ{ eastl::min( toCell( shape.mBounds.mHigh.z - corner.z, field.height ), field.height - 1 ) };

        // Almost upright planes say nothing about height.
        static constexpr core::f32 kIsUpright{ 1.0e-4f };

        for ( core::i32 z{ firstZ }; z <= lastZ; ++z ) {
            for ( core::i32 x{ firstX }; x <= lastX; ++x ) {
                const auto place{ corner + core::float3{ ( static_cast<core::f32>( x ) + 0.5f ) * field.cs, 0.0f, ( static_cast<core::f32>( z ) + 0.5f ) * field.cs } };
                auto low{ 0.0f };
                auto high{ depth };
                auto up{ 0.0f };
                bool isInside{ true };

                for ( const auto &plane: shape.mPlanes ) {
                    const core::float3 normal{ plane };
                    const auto left{ plane.w - glm::dot( normal, place ) + ( glm::abs( normal.x ) + glm::abs( normal.z ) ) * field.cs * 0.5f };

                    if ( glm::abs( normal.y ) < kIsUpright ) {
                        isInside = isInside && left >= 0.0f;
                    }
                    else if ( const auto height{ left / normal.y }; normal.y > 0.0f ) {
                        // At the top edge of the field it is cut, and what is there can't be stood on.
                        up = height <= high ? normal.y : up;
                        high = eastl::min( high, height );
                    }
                    else {
                        low = eastl::max( low, height );
                    }
                }

                if ( !isInside || high < low ) {
                    continue;
                }

                const auto bottom{ glm::clamp( static_cast<core::i32>( std::floor( low / field.ch ) ), 0, RC_SPAN_MAX_HEIGHT - 1 ) };
                const auto top{ glm::clamp( static_cast<core::i32>( std::ceil( high / field.ch ) ), bottom + 1, RC_SPAN_MAX_HEIGHT ) };
                const auto area{ !shape.mIsObstacle && up >= leastUp ? RC_WALKABLE_AREA : RC_NULL_AREA };
                rcAddSpan( &context, field, x, z, static_cast<core::u16>( bottom ), static_cast<core::u16>( top ), area, climb );
            }
        }
    }

    static auto LeaveOutside( rcCompactHeightfield &field, const NavigationBounds &box ) -> void {
        for ( core::i32 z{}; z < field.height; ++z ) {
            for ( core::i32 x{}; x < field.width; ++x ) {
                const auto placeX{ field.bmin[0] + ( static_cast<core::f32>( x ) + 0.5f ) * field.cs };
                const auto placeZ{ field.bmin[2] + ( static_cast<core::f32>( z ) + 0.5f ) * field.cs };
                const bool isOutside{ placeX < box.mLow.x || placeX > box.mHigh.x || placeZ < box.mLow.z || placeZ > box.mHigh.z };
                const auto &cell{ field.cells[x + z * field.width] };

                for ( core::u32 index{ cell.index }; index < cell.index + cell.count; ++index ) {
                    const auto height{ field.bmin[1] + static_cast<core::f32>( field.spans[index].y ) * field.ch };

                    if ( isOutside || height < box.mLow.y || height > box.mHigh.y ) {
                        field.areas[index] = RC_NULL_AREA;
                    }
                }
            }
        }
    }

    auto BuildNavigationTile( const NavigationPlan &plan, const core::u32 tileCells, const NavigationTileKey &key, const eastl::span<const NavigationTileShape> shapes ) -> eastl::vector<core::ubyte> {
        MKT_BEGIN_PROFILER();

        const auto &settings{ plan.mSettings };
        const auto cellSize{ settings.GetCellSize() };
        const auto tileSize{ cellSize * static_cast<core::f32>( tileCells ) };
        const auto radius{ static_cast<core::i32>( std::ceil( settings.mRadius / cellSize - kWholeCell ) ) };
        const auto border{ radius + kBorderCells };
        const auto side{ static_cast<core::i32>( tileCells ) + border * 2 };
        const auto leastUp{ std::cos( glm::radians( settings.mMostSlope ) ) };

        NavigationBounds bounds{};
        bounds.mLow.x = static_cast<core::f32>( key.mX ) * tileSize - static_cast<core::f32>( border ) * cellSize;
        bounds.mLow.z = static_cast<core::f32>( key.mZ ) * tileSize - static_cast<core::f32>( border ) * cellSize;
        bounds.mHigh.x = bounds.mLow.x + static_cast<core::f32>( side ) * cellSize;
        bounds.mHigh.z = bounds.mLow.z + static_cast<core::f32>( side ) * cellSize;

        // What is here, and between which heights.
        TileTriangles triangles{};
        auto low{ eastl::numeric_limits<core::f32>::max() };
        auto high{ -low };

        for ( const auto &part: shapes ) {
            if ( part.mShape->HasTriangles() ) {
                AddMesh( part, bounds, triangles );
            }
            else if ( part.mShape->HasHeights() ) {
                AddHeights( *part.mShape, bounds, triangles );
            }
            else {
                AddReach( *part.mShape, bounds, low, high );
            }
        }

        if ( !triangles.mCorners.empty() ) {
            low = eastl::min( low, triangles.mBounds.mLow.y );
            high = eastl::max( high, triangles.mBounds.mHigh.y );
        }

        if ( low > high ) {
            return {};
        }

        if ( plan.mBox ) {
            // Something over the box still stands in the way.
            low = eastl::max( low, plan.mBox->mLow.y - kGroundDepth );
            high = eastl::min( high, plan.mBox->mHigh.y + settings.mHeight );

            if ( low > high ) {
                return {};
            }
        }

        // A tower or a deep valley is looked at more coarsely than what can be counted.
        static constexpr core::f32 kMostLevels{ RC_SPAN_MAX_HEIGHT - 2.0f };
        const auto cellHeight{ eastl::max( settings.GetCellHeight(), ( high - low ) / kMostLevels ) };
        bounds.mLow.y = low;
        bounds.mHigh.y = high + cellHeight;
        const auto height{ static_cast<core::i32>( std::ceil( settings.mHeight / cellHeight ) ) };
        const auto climb{ static_cast<core::i32>( std::floor( settings.mMostStep / cellHeight ) ) };

        rcContext context{ false };
        const Owned<rcHeightfield, &rcFreeHeightField> field{ rcAllocHeightfield() };

        if ( !field || !rcCreateHeightfield( &context, *field, side, side, &bounds.mLow.x, &bounds.mHigh.x, cellSize, cellHeight ) ) {
            return {};
        }

        for ( core::usize index{}; index + kTriangleCorners <= triangles.mCorners.size(); index += kTriangleCorners ) {
            const auto *corners{ &triangles.mCorners[index] };
            const auto normal{ glm::cross( corners[1] - corners[0], corners[2] - corners[0] ) };
            const bool isGround{ normal.y > 0.0f && normal.y >= leastUp * glm::length( normal ) };
            rcRasterizeTriangle( &context, &corners[0].x, &corners[1].x, &corners[2].x, isGround ? RC_WALKABLE_AREA : RC_NULL_AREA, *field, climb );
        }

        for ( const auto &part: shapes ) {
            if ( !part.mShape->mPlanes.empty() ) {
                AddConvex( context, *field, *part.mShape, leastUp, climb );
            }
        }

        rcFilterLowHangingWalkableObstacles( &context, climb, *field );

        // The ground of a 2D world has no edge to fall from.
        if ( !plan.mIsFlat ) {
            rcFilterLedgeSpans( &context, height, climb, *field );
        }

        rcFilterWalkableLowHeightSpans( &context, height, *field );

        const Owned<rcCompactHeightfield, &rcFreeCompactHeightfield> open{ rcAllocCompactHeightfield() };

        if ( !open || !rcBuildCompactHeightfield( &context, height, climb, *field, *open ) ) {
            return {};
        }

        if ( plan.mBox ) {
            LeaveOutside( *open, *plan.mBox );
        }

        const auto leastPatch{ static_cast<core::i32>( kLeastPatch * static_cast<core::f32>( radius * radius ) ) };

        // Layers: quick, and good for tiles of this size.
        if ( !rcErodeWalkableArea( &context, radius, *open ) || !rcBuildLayerRegions( &context, *open, border, leastPatch ) ) {
            return {};
        }

        Owned<rcPolyMesh, &rcFreePolyMesh> polygons{};
        auto error{ kOutlineError };

        for ( core::u32 attempt{}; attempt < kMostOutlineTries; ++attempt, error *= 2.0f ) {
            const Owned<rcContourSet, &rcFreeContourSet> outlines{ rcAllocContourSet() };
            const auto longest{ static_cast<core::i32>( kLongestEdge * settings.mRadius / cellSize ) };

            if ( !outlines || !rcBuildContours( &context, *open, error, longest, *outlines ) || outlines->nconts == 0 ) {
                return {};
            }

            Owned<rcPolyMesh, &rcFreePolyMesh> made{ rcAllocPolyMesh() };

            if ( !made || !rcBuildPolyMesh( &context, *outlines, kPolygonCorners, *made ) || made->npolys == 0 ) {
                return {};
            }

            if ( made->npolys <= static_cast<core::i32>( kMostNavigationPolygons ) ) {
                polygons = eastl::move( made );
                break;
            }
        }

        if ( !polygons ) {
            MKT_CORE_LOGGER_WARN( "Navigation: a tile at {}, {} has too many polygons and was left out. A larger cell size helps.", key.mX, key.mZ );
            return {};
        }

        // Level ground has no heights to follow.
        Owned<rcPolyMeshDetail, &rcFreePolyMeshDetail> detail{};

        if ( !plan.mIsFlat ) {
            detail.reset( rcAllocPolyMeshDetail() );

            if ( !detail || !rcBuildPolyMeshDetail( &context, *polygons, *open, kDetailDistance * cellSize, kDetailError * cellHeight, *detail ) ) {
                return {};
            }
        }

        for ( core::i32 index{}; index < polygons->npolys; ++index ) {
            polygons->flags[index] = polygons->areas[index] == RC_NULL_AREA ? core::u16{} : kWalkable;
            polygons->areas[index] = 0;
        }

        dtNavMeshCreateParams params{};
        params.verts = polygons->verts;
        params.vertCount = polygons->nverts;
        params.polys = polygons->polys;
        params.polyAreas = polygons->areas;
        params.polyFlags = polygons->flags;
        params.polyCount = polygons->npolys;
        params.nvp = polygons->nvp;

        if ( detail ) {
            params.detailMeshes = detail->meshes;
            params.detailVerts = detail->verts;
            params.detailVertsCount = detail->nverts;
            params.detailTris = detail->tris;
            params.detailTriCount = detail->ntris;
        }

        params.walkableHeight = settings.mHeight;
        params.walkableRadius = settings.mRadius;
        params.walkableClimb = eastl::max( settings.mMostStep, cellHeight );
        params.tileX = key.mX;
        params.tileY = key.mZ;
        params.cs = cellSize;
        params.ch = cellHeight;
        params.buildBvTree = true;
        rcVcopy( params.bmin, polygons->bmin );
        rcVcopy( params.bmax, polygons->bmax );

        unsigned char *data{};
        int size{};

        if ( !dtCreateNavMeshData( &params, &data, &size ) ) {
            return {};
        }

        const auto *bytes{ reinterpret_cast<const core::ubyte *>( data ) };
        eastl::vector<core::ubyte> result( bytes, bytes + size );
        dtFree( data );
        return result;
    }

    // =================================================
    // All tiles
    // =================================================

    // Raised when tiles are made in another way, so that older files are made again.
    static constexpr core::u32 kTileVersion{ 1 };

    // Around ground without an end that alone is the level, and around what stands on it, in metres.
    static constexpr core::f32 kEndlessReach{ 50.0f };

    // Meshes with more triangles are cut up before the tiles are made.
    static constexpr core::usize kLargeMesh{ 256 };

    // Half of the workers stay free for the game.
    static constexpr core::u32 kWorkerShare{ 2 };

    auto NavigationTileKeyHash::operator()( const NavigationTileKey &key ) const noexcept -> core::u64 {
        const auto both{ static_cast<core::u64>( static_cast<core::u32>( key.mX ) ) << 32 | static_cast<core::u32>( key.mZ ) };
        return ankerl::unordered_dense::hash<core::u64>{}( both );
    }

    NavigationBuild::NavigationBuild( CreateInfo createInfo )
        : mInfo{ eastl::move( createInfo ) } {
    }

    auto NavigationBuild::Start( CreateInfo createInfo ) -> eastl::shared_ptr<NavigationBuild> {
        auto build{ eastl::make_shared<NavigationBuild>( eastl::move( createInfo ) ) };

        if ( auto *tasks{ threading::TaskService::GetPtr() } ) {
            tasks->ExecuteWorkerTask( [build] { Run( build ); } );
        }
        else {
            Run( build );
        }

        return build;
    }

    auto NavigationBuild::Run( const eastl::shared_ptr<NavigationBuild> &build ) -> void {
        build->Plan();
        build->mIsPlanned.store( true, std::memory_order_release );

        if ( auto *tasks{ threading::TaskService::GetPtr() } ) {
            const auto helpers{ eastl::min<core::usize>( tasks->GetWorkersCount() / kWorkerShare, build->mTasks.size() ) };

            for ( core::usize helper{ 1 }; helper < helpers; ++helper ) {
                tasks->ExecuteWorkerTask( [build] { build->Work(); } );
            }
        }

        build->Work();
    }

    auto NavigationBuild::Cancel() -> void {
        mIsCancelled.store( true, std::memory_order_relaxed );
    }

    auto NavigationBuild::IsPlanned() const -> bool {
        return mIsPlanned.load( std::memory_order_acquire );
    }

    auto NavigationBuild::IsFinished() const -> bool {
        return IsPlanned() && mFinishedTasks.load( std::memory_order_acquire ) == mTasks.size();
    }

    auto NavigationBuild::GetProgress() const -> core::f32 {
        if ( !IsPlanned() ) {
            return 0.0f;
        }

        return mTasks.empty() ? 1.0f : static_cast<core::f32>( mFinishedTasks.load( std::memory_order_relaxed ) ) / static_cast<core::f32>( mTasks.size() );
    }

    auto NavigationBuild::TakeTiles() -> eastl::vector<NavigationTile> {
        const std::lock_guard lock{ mTilesMutex };
        return eastl::exchange( mTiles, {} );
    }

    auto NavigationBuild::Finish( NavigationTile tile ) -> void {
        const std::lock_guard lock{ mTilesMutex };
        mTiles.push_back( eastl::move( tile ) );
    }

    auto NavigationBuild::GetTileSize() const -> core::f32 {
        return mInfo.mPlan.mSettings.GetCellSize() * static_cast<core::f32>( mTileCells );
    }

    auto NavigationBuild::GetTiles( const NavigationBounds &bounds ) const -> eastl::pair<NavigationTileKey, NavigationTileKey> {
        const auto &settings{ mInfo.mPlan.mSettings };
        const auto border{ settings.mRadius + static_cast<core::f32>( kBorderCells + 1 ) * settings.GetCellSize() };
        const auto toTile = [size = GetTileSize()]( const core::f32 place ) {
            return static_cast<core::i32>( std::floor( place / size ) );
        };

        return {
            NavigationTileKey{ .mX = toTile( bounds.mLow.x - border ), .mZ = toTile( bounds.mLow.z - border ) },
            NavigationTileKey{ .mX = toTile( bounds.mHigh.x + border ), .mZ = toTile( bounds.mHigh.z + border ) },
        };
    }

    auto NavigationBuild::FindExtent() const -> NavigationBounds {
        if ( mInfo.mPlan.mBox ) {
            return *mInfo.mPlan.mBox;
        }

        auto extent{ NavigationBounds::GetEmpty() };
        const NavigationShape *endless{};

        for ( const auto &shape: mInfo.mShapes ) {
            if ( shape->mBounds.IsFinite() ) {
                extent.Add( shape->mBounds.mLow );
                extent.Add( shape->mBounds.mHigh );
            }
            else {
                endless = shape.get();
            }
        }

        if ( endless ) {
            if ( extent.mLow.x > extent.mHigh.x ) {
                extent = {};
            }

            extent.mLow -= kEndlessReach;
            extent.mHigh += kEndlessReach;
        }

        return extent;
    }

    auto NavigationBuild::SortShapes( const NavigationBounds &extent ) const -> TileShapes {
        TileShapes tiles{};
        const auto [firstTile, lastTile]{ GetTiles( extent ) };

        for ( core::u32 index{}; index < mInfo.mShapes.size(); ++index ) {
            const auto &bounds{ mInfo.mShapes[index]->mBounds };

            if ( !bounds.Overlaps( extent ) ) {
                continue;
            }

            NavigationBounds inside{ bounds };
            inside.mLow = glm::max( bounds.mLow, extent.mLow );
            inside.mHigh = glm::min( bounds.mHigh, extent.mHigh );
            const auto [first, last]{ GetTiles( inside ) };

            for ( auto z{ eastl::max( first.mZ, firstTile.mZ ) }; z <= eastl::min( last.mZ, lastTile.mZ ); ++z ) {
                for ( auto x{ eastl::max( first.mX, firstTile.mX ) }; x <= eastl::min( last.mX, lastTile.mX ); ++x ) {
                    tiles[{ .mX = x, .mZ = z }].push_back( index );
                }
            }
        }

        return tiles;
    }

    auto NavigationBuild::HashTile( const NavigationTileKey &key, const eastl::span<const core::u32> shapes ) const -> core::u64 {
        const auto &settings{ mInfo.mPlan.mSettings };
        const auto border{ settings.mRadius + static_cast<core::f32>( kBorderCells + 1 ) * settings.GetCellSize() };
        const auto size{ GetTileSize() };
        NavigationBounds bounds{};
        bounds.mLow = { static_cast<core::f32>( key.mX ) * size - border, 0.0f, static_cast<core::f32>( key.mZ ) * size - border };
        bounds.mHigh = { static_cast<core::f32>( key.mX + 1 ) * size + border, 0.0f, static_cast<core::f32>( key.mZ + 1 ) * size + border };

        eastl::vector<core::u64> hashes{};
        hashes.reserve( shapes.size() );

        for ( const auto index: shapes ) {
            const auto &shape{ *mInfo.mShapes[index] };
            auto hash{ shape.mHash };

            if ( shape.HasHeights() ) {
                const auto range{ FindSamples( shape, bounds ) };
                hash = HashNavigation( hash, &range, sizeof( range ) );

                for ( auto z{ range.mFirst.y }; !range.IsEmpty() && z < range.mEnd.y; ++z ) {
                    const auto *row{ shape.mHeights->data() + static_cast<core::usize>( z ) * shape.mSampleCount + range.mFirst.x };
                    hash = HashNavigation( hash, row, sizeof( core::f32 ) * static_cast<core::usize>( range.mEnd.x - range.mFirst.x ) );
                }
            }

            hashes.push_back( hash );
        }

        // The order of the shapes is that of a table, which is another one each time.
        eastl::sort( hashes.begin(), hashes.end() );
        return HashNavigation( mPlanHash, hashes.data(), hashes.size() * sizeof( core::u64 ) );
    }

    static auto HashPlan( const NavigationPlan &plan, const core::u32 tileCells ) -> core::u64 {
        auto hash{ HashNavigation( kTileVersion, &plan.mSettings, sizeof( plan.mSettings ) ) };
        hash = HashNavigation( hash, &plan.mOrigin, sizeof( plan.mOrigin ) );
        hash = HashNavigation( hash, &tileCells, sizeof( tileCells ) );

        if ( plan.mBox ) {
            hash = HashNavigation( hash, &*plan.mBox, sizeof( *plan.mBox ) );
        }

        return plan.mIsFlat ? ~hash : hash;
    }

    auto NavigationBuild::Plan() -> void {
        MKT_BEGIN_PROFILER();

        mTileCells = eastl::max( mInfo.mTileCells, kNavigationTileCells );
        auto file{ mInfo.mFile.IsEmpty() ? eastl::nullopt : ReadNavigationFile( mInfo.mFile ) };

        if ( file && !( file->mPlan == mInfo.mPlan ) ) {
            file.reset();
        }

        if ( file ) {
            mTileCells = file->mTileCells;
        }

        if ( mInfo.mIsPartial ) {
            PlanPart( eastl::move( file ) );
            return;
        }

        const auto extent{ FindExtent() };

        if ( extent.mLow.x <= extent.mHigh.x ) {
            const auto count = [&]() -> core::f64 {
                const auto [first, last]{ GetTiles( extent ) };
                return ( core::f64{ 1.0 } + last.mX - first.mX ) * ( core::f64{ 1.0 } + last.mZ - first.mZ );
            };

            while ( count() > kMostNavigationTiles && mTileCells < kMostNavigationTileCells ) {
                mTileCells *= 2;
            }

            mIsTooLarge = count() > kMostNavigationTiles;
        }

        mPlanHash = HashPlan( mInfo.mPlan, mTileCells );

        if ( mTileCells != mInfo.mTileCells ) {
            mInfo.mHashes.clear();
        }

        auto shapes{ mIsTooLarge || extent.mLow.x > extent.mHigh.x ? TileShapes{} : SortShapes( extent ) };
        ankerl::unordered_dense::map<NavigationTileKey, core::usize, NavigationTileKeyHash> saved{};

        for ( core::usize index{}; file && index < file->mTiles.size(); ++index ) {
            saved[file->mTiles[index].mKey] = index;
        }

        core::usize savedUses{};

        for ( auto &[key, parts]: shapes ) {
            const auto hash{ HashTile( key, { parts.data(), parts.size() } ) };
            const auto known{ mInfo.mHashes.find( key ) };
            const auto found{ saved.find( key ) };
            const bool isSaved{ found != saved.end() && file->mTiles[found->second].mHash == hash };
            savedUses += isSaved ? 1 : 0;

            if ( known != mInfo.mHashes.end() && known->second == hash ) {
                continue;
            }

            if ( isSaved ) {
                Finish( eastl::move( file->mTiles[found->second] ) );
                continue;
            }

            mTasks.push_back( Task{
                .mKey = key,
                .mHash = hash,
                .mShapes = eastl::move( parts ),
            } );
        }

        for ( const auto &[key, hash]: mInfo.mHashes ) {
            if ( !shapes.contains( key ) ) {
                Finish( {
                    .mKey = key,
                    .mIsGone = true,
                } );
            }
        }

        mIsLikeFile = file && mTasks.empty() && savedUses == file->mTiles.size();
        SplitMeshes();
    }

    // Everything the file has is right, except around what changed since.
    auto NavigationBuild::PlanPart( eastl::optional<NavigationFile> file ) -> void {
        mPlanHash = HashPlan( mInfo.mPlan, mTileCells );
        ankerl::unordered_dense::set<NavigationTileKey, NavigationTileKeyHash> changed{};

        for ( const auto &change: mInfo.mChanges ) {
            if ( !change.IsFinite() || ( mInfo.mPlan.mBox && !change.Overlaps( *mInfo.mPlan.mBox ) ) ) {
                continue;
            }

            const auto [first, last]{ GetTiles( change ) };

            for ( auto z{ first.mZ }; z <= last.mZ; ++z ) {
                for ( auto x{ first.mX }; x <= last.mX; ++x ) {
                    changed.insert( { .mX = x, .mZ = z } );
                }
            }
        }

        if ( file ) {
            for ( auto &tile: file->mTiles ) {
                if ( !changed.contains( tile.mKey ) ) {
                    Finish( eastl::move( tile ) );
                }
            }
        }

        mIsLikeFile = file && changed.empty();

        for ( const auto &key: changed ) {
            const auto size{ GetTileSize() };
            NavigationBounds bounds{};
            bounds.mLow = { static_cast<core::f32>( key.mX ) * size, 0.0f, static_cast<core::f32>( key.mZ ) * size };
            bounds.mHigh = { static_cast<core::f32>( key.mX + 1 ) * size, 0.0f, static_cast<core::f32>( key.mZ + 1 ) * size };
            const auto border{ static_cast<core::f32>( kBorderCells + 1 ) * mInfo.mPlan.mSettings.GetCellSize() + mInfo.mPlan.mSettings.mRadius };
            bounds.mLow -= border;
            bounds.mHigh += border;
            Task task{ .mKey = key };

            for ( core::u32 index{}; index < mInfo.mShapes.size(); ++index ) {
                if ( mInfo.mShapes[index]->mBounds.Overlaps( bounds ) ) {
                    task.mShapes.push_back( index );
                }
            }

            task.mHash = HashTile( key, { task.mShapes.data(), task.mShapes.size() } );
            mTasks.push_back( eastl::move( task ) );
        }

        SplitMeshes();
    }

    auto NavigationBuild::SplitMeshes() -> void {
        MKT_BEGIN_PROFILER();

        ankerl::unordered_dense::set<core::u32> used{};

        for ( const auto &task: mTasks ) {
            for ( const auto index: task.mShapes ) {
                if ( mInfo.mShapes[index]->mIndices.size() > kLargeMesh * kTriangleCorners ) {
                    used.insert( index );
                }
            }
        }

        for ( const auto index: used ) {
            const auto &shape{ *mInfo.mShapes[index] };
            auto &mesh{ mMeshes[index] };
            const auto [first, last]{ GetTiles( shape.mBounds ) };
            mesh.mFirst = first;
            mesh.mSize = { last.mX - first.mX + 1, last.mZ - first.mZ + 1 };

            // More tiles than that are never made: such a mesh is read whole.
            if ( static_cast<core::u64>( mesh.mSize.x ) * mesh.mSize.y > core::u64{ kMostNavigationTiles } * 2 ) {
                mMeshes.erase( index );
                continue;
            }

            const auto triangleCount{ static_cast<core::u32>( shape.mIndices.size() / kTriangleCorners ) };
            mesh.mStarts.resize( core::usize{ mesh.mSize.x } * mesh.mSize.y + 1 );

            const auto visit = [&]( auto &&visitor ) {
                for ( core::u32 triangle{}; triangle < triangleCount; ++triangle ) {
                    auto bounds{ NavigationBounds::GetEmpty() };

                    for ( core::usize corner{}; corner < kTriangleCorners; ++corner ) {
                        const auto vertex{ shape.mIndices[triangle * kTriangleCorners + corner] };

                        if ( vertex < shape.mVertices.size() ) {
                            bounds.Add( core::float3{ shape.mToLevel * core::float4{ shape.mVertices[vertex], 1.0f } } );
                        }
                    }

                    if ( bounds.mLow.x > bounds.mHigh.x ) {
                        continue;
                    }

                    const auto [low, high]{ GetTiles( bounds ) };

                    for ( auto z{ eastl::max( low.mZ, first.mZ ) }; z <= eastl::min( high.mZ, last.mZ ); ++z ) {
                        for ( auto x{ eastl::max( low.mX, first.mX ) }; x <= eastl::min( high.mX, last.mX ); ++x ) {
                            visitor( static_cast<core::usize>( z - first.mZ ) * mesh.mSize.x + static_cast<core::usize>( x - first.mX ), triangle );
                        }
                    }
                }
            };

            // Counted first, then put in their places.
            visit( [&mesh]( const core::usize tile, core::u32 ) { ++mesh.mStarts[tile + 1]; } );

            for ( core::usize tile{ 1 }; tile < mesh.mStarts.size(); ++tile ) {
                mesh.mStarts[tile] += mesh.mStarts[tile - 1];
            }

            mesh.mTriangles.resize( mesh.mStarts.back() );
            auto next{ mesh.mStarts };
            visit( [&]( const core::usize tile, const core::u32 triangle ) { mesh.mTriangles[next[tile]++] = triangle; } );
        }
    }

    auto NavigationBuild::Work() -> void {
        MKT_BEGIN_PROFILER();

        eastl::vector<NavigationTileShape> parts{};

        for ( auto index{ mNextTask.fetch_add( 1, std::memory_order_relaxed ) }; index < mTasks.size(); index = mNextTask.fetch_add( 1, std::memory_order_relaxed ) ) {
            const auto &task{ mTasks[index] };

            if ( !mIsCancelled.load( std::memory_order_relaxed ) ) {
                parts.clear();

                for ( const auto shape: task.mShapes ) {
                    auto &part{ parts.push_back() };
                    part.mShape = mInfo.mShapes[shape].get();

                    if ( const auto found{ mMeshes.find( shape ) }; found != mMeshes.end() ) {
                        const auto &mesh{ found->second };
                        const auto x{ static_cast<core::u32>( task.mKey.mX - mesh.mFirst.mX ) };
                        const auto z{ static_cast<core::u32>( task.mKey.mZ - mesh.mFirst.mZ ) };
                        const bool isInside{ x < mesh.mSize.x && z < mesh.mSize.y };
                        const auto tile{ core::usize{ z } * mesh.mSize.x + x };
                        const auto *triangles{ mesh.mTriangles.data() };
                        part.mTriangles = isInside ? eastl::span<const core::u32>{ triangles + mesh.mStarts[tile], triangles + mesh.mStarts[tile + 1] } : eastl::span<const core::u32>{};
                    }
                }

                Finish( {
                    .mKey = task.mKey,
                    .mHash = task.mHash,
                    .mData = BuildNavigationTile( mInfo.mPlan, mTileCells, task.mKey, { parts.data(), parts.size() } ),
                } );
            }

            mFinishedTasks.fetch_add( 1, std::memory_order_release );
        }
    }

    // =================================================
    // On disk
    // =================================================

    static constexpr core::u32 kFileMark{ 0x4E544B4Du }; // MKTN
    static constexpr core::u32 kFileVersion{ 1 };

    // A file that says it has more than this is damaged.
    static constexpr core::u32 kMostTileBytes{ 16u << 20 };

    template<typename T>
    static auto Write( std::ofstream &stream, const T &value ) -> void {
        static_assert( eastl::is_trivially_copyable_v<T> );
        stream.write( reinterpret_cast<const char *>( &value ), sizeof( T ) );
    }

    template<typename T>
    static auto Read( std::ifstream &stream ) -> T {
        T value{};
        stream.read( reinterpret_cast<char *>( &value ), sizeof( T ) );
        return value;
    }

    auto WriteNavigationFile( const filesystem::Path &path, const NavigationFile &file ) -> bool {
        MKT_BEGIN_PROFILER();

        const auto target{ path.GetPathTyped<std::filesystem::path>() };
        auto temporary{ target };
        temporary += ".new";
        std::error_code error{};
        std::filesystem::create_directories( target.parent_path(), error );

        {
            std::ofstream stream{ temporary, std::ios::binary | std::ios::trunc };
            const auto &settings{ file.mPlan.mSettings };
            Write( stream, kFileMark );
            Write( stream, kFileVersion );
            Write( stream, settings.mRadius );
            Write( stream, settings.mHeight );
            Write( stream, settings.mMostSlope );
            Write( stream, settings.mMostStep );
            Write( stream, settings.mCellSize );
            Write( stream, static_cast<core::u32>( file.mPlan.mIsFlat ) );
            Write( stream, static_cast<core::u32>( file.mPlan.mBox.has_value() ) );
            const auto box{ file.mPlan.mBox.value_or( NavigationBounds{} ) };

            for ( core::i32 axis{}; axis < 3; ++axis ) {
                Write( stream, box.mLow[axis] );
                Write( stream, box.mHigh[axis] );
                Write( stream, file.mPlan.mOrigin[axis] );
            }

            Write( stream, file.mTileCells );
            Write( stream, static_cast<core::u32>( file.mTiles.size() ) );

            for ( const auto &tile: file.mTiles ) {
                Write( stream, tile.mKey.mX );
                Write( stream, tile.mKey.mZ );
                Write( stream, tile.mHash );
                Write( stream, static_cast<core::u32>( tile.mData.size() ) );
                stream.write( reinterpret_cast<const char *>( tile.mData.data() ), static_cast<std::streamsize>( tile.mData.size() ) );
            }

            if ( !stream.flush() ) {
                MKT_CORE_LOGGER_ERROR( "Navigation: couldn't write {}.", path.GetPath() );
                return false;
            }
        }

        std::filesystem::rename( temporary, target, error );

        if ( error ) {
            MKT_CORE_LOGGER_ERROR( "Navigation: couldn't write {}: {}", path.GetPath(), error.message() );
            return false;
        }

        return true;
    }

    auto ReadNavigationFile( const filesystem::Path &path ) -> eastl::optional<NavigationFile> {
        MKT_BEGIN_PROFILER();

        std::ifstream stream{ path.GetPathTyped<std::filesystem::path>(), std::ios::binary };

        if ( !stream || Read<core::u32>( stream ) != kFileMark || Read<core::u32>( stream ) != kFileVersion ) {
            return eastl::nullopt;
        }

        NavigationFile file{};
        auto &settings{ file.mPlan.mSettings };
        settings.mRadius = Read<core::f32>( stream );
        settings.mHeight = Read<core::f32>( stream );
        settings.mMostSlope = Read<core::f32>( stream );
        settings.mMostStep = Read<core::f32>( stream );
        settings.mCellSize = Read<core::f32>( stream );
        file.mPlan.mIsFlat = Read<core::u32>( stream ) != 0;
        const bool hasBox{ Read<core::u32>( stream ) != 0 };
        NavigationBounds box{};

        for ( core::i32 axis{}; axis < 3; ++axis ) {
            box.mLow[axis] = Read<core::f32>( stream );
            box.mHigh[axis] = Read<core::f32>( stream );
            file.mPlan.mOrigin[axis] = Read<core::f64>( stream );
        }

        if ( hasBox ) {
            file.mPlan.mBox = box;
        }

        file.mTileCells = Read<core::u32>( stream );
        const auto count{ Read<core::u32>( stream ) };

        if ( !stream || count > kMostNavigationTiles || file.mTileCells < kNavigationTileCells || file.mTileCells > kMostNavigationTileCells ) {
            return eastl::nullopt;
        }

        file.mTiles.resize( count );

        for ( auto &tile: file.mTiles ) {
            tile.mKey.mX = Read<core::i32>( stream );
            tile.mKey.mZ = Read<core::i32>( stream );
            tile.mHash = Read<core::u64>( stream );
            const auto size{ Read<core::u32>( stream ) };

            if ( !stream || size > kMostTileBytes ) {
                return eastl::nullopt;
            }

            tile.mData.resize( size );
            stream.read( reinterpret_cast<char *>( tile.mData.data() ), static_cast<std::streamsize>( size ) );
        }

        // Cut off at its end.
        if ( !stream ) {
            return eastl::nullopt;
        }

        return file;
    }
}// namespace mikoto::navigation
