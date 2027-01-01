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
#include <random>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <glm/gtx/norm.hpp>

#include <DetourAlloc.h>
#include <DetourCommon.h>

#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Navigation/NavigationMesh.hh>

namespace mikoto::navigation {

    // What a search may look at, and how long a way may be.
    static constexpr core::i32 kMostNodes{ 8192 };
    static constexpr core::i32 kMostPathPolygons{ 2048 };
    static constexpr core::i32 kMostCorners{ 1024 };

    static constexpr core::u32 kMostRandomTries{ 8 };

    // Edges of the finer triangles this close to one of their polygon are parts of it, in metres.
    static constexpr core::f32 kSameEdge{ 0.01f };

    // ---------------------------------------------------------------- NavigationMesh

    NavigationMesh::NavigationMesh( const NavigationSettings &settings, const core::u32 tileCells )
        : mSettings{ settings },
          mTileCells{ tileCells },
          mMesh{ dtAllocNavMesh() },
          mQuery{ dtAllocNavMeshQuery() } {
        dtNavMeshParams params{};
        params.tileWidth = settings.GetCellSize() * static_cast<core::f32>( tileCells );
        params.tileHeight = params.tileWidth;
        params.maxTiles = static_cast<int>( kMostNavigationTiles );
        params.maxPolys = static_cast<int>( kMostNavigationPolygons );

        if ( !mMesh || !mQuery || dtStatusFailed( mMesh->init( &params ) ) || dtStatusFailed( mQuery->init( mMesh.get(), kMostNodes ) ) ) {
            MKT_THROW_RUNTIME_ERROR( "Navigation: not enough memory for a surface." );
        }
    }

    auto NavigationMesh::SetTile( const NavigationTile &tile ) -> void {
        const auto &key{ tile.mKey };

        if ( const auto old{ mMesh->getTileRefAt( key.mX, key.mZ, 0 ) }; old != 0 ) {
            mMesh->removeTile( old, nullptr, nullptr );
        }

        mTiles.erase( key );

        if ( tile.mData.empty() ) {
            return;
        }

        // Detour takes the memory, and writes its links into it.
        auto *data{ static_cast<unsigned char *>( dtAlloc( tile.mData.size(), DT_ALLOC_PERM ) ) };

        if ( !data ) {
            return;
        }

        std::memcpy( data, tile.mData.data(), tile.mData.size() );

        if ( dtStatusFailed( mMesh->addTile( data, static_cast<int>( tile.mData.size() ), DT_TILE_FREE_DATA, 0, nullptr ) ) ) {
            dtFree( data );
            return;
        }

        mTiles.insert( key );
    }

    auto NavigationMesh::GetTile( const NavigationTileKey &key ) const -> eastl::vector<core::ubyte> {
        const auto *tile{ mMesh->getTileAt( key.mX, key.mZ, 0 ) };

        if ( !tile || !tile->header ) {
            return {};
        }

        const auto *bytes{ reinterpret_cast<const core::ubyte *>( tile->data ) };
        return { bytes, bytes + tile->dataSize };
    }

    auto NavigationMesh::FindNearest( const core::float3 &point, const core::f32 reach ) const -> eastl::optional<NavigationPoint> {
        // Somebody in the middle of a step or a jump is still over the same floor.
        const core::float3 extents{ reach, eastl::max( reach, mSettings.mHeight ), reach };
        NavigationPoint nearest{};
        mQuery->findNearestPoly( &point.x, &extents.x, &mFilter, &nearest.mPolygon, &nearest.mPosition.x );

        // The box around a polygon may be near while the polygon isn't.
        const bool isNear{ nearest.mPolygon != 0 && glm::all( glm::lessThanEqual( glm::abs( nearest.mPosition - point ), extents + mSettings.GetCellSize() ) ) };
        return isNear ? eastl::optional{ nearest } : eastl::nullopt;
    }

    auto NavigationMesh::FindPath( const core::float3 &from, const core::float3 &to, const core::f32 reach ) const -> eastl::vector<core::float3> {
        MKT_BEGIN_PROFILER();

        const auto start{ FindNearest( from, reach ) };
        const auto end{ FindNearest( to, reach ) };

        if ( !start || !end ) {
            return {};
        }

        eastl::vector<dtPolyRef> polygons( kMostPathPolygons );
        int count{};
        mQuery->findPath( start->mPolygon, end->mPolygon, &start->mPosition.x, &end->mPosition.x, &mFilter, polygons.data(), &count, kMostPathPolygons );

        // Without a way, Detour gives the one that gets closest.
        if ( count == 0 || polygons[static_cast<core::usize>( count ) - 1] != end->mPolygon ) {
            return {};
        }

        eastl::vector<core::float3> corners( kMostCorners );
        int cornerCount{};
        mQuery->findStraightPath( &start->mPosition.x, &end->mPosition.x, polygons.data(), count, &corners.front().x, nullptr, nullptr, &cornerCount, kMostCorners );
        corners.resize( static_cast<core::usize>( cornerCount ) );
        return corners;
    }

    static auto GetRandom() -> float {
        static thread_local std::minstd_rand generator{ std::random_device{}() };
        return std::uniform_real_distribution{ 0.0f, 1.0f }( generator );
    }

    auto NavigationMesh::FindRandom( const core::float3 &middle, const core::f32 radius, const core::f32 reach ) const -> eastl::optional<core::float3> {
        const auto start{ FindNearest( middle, reach ) };

        if ( !start ) {
            return eastl::nullopt;
        }

        // It picks a polygon that touches the circle, which may be larger than it.
        for ( core::u32 attempt{}; attempt < kMostRandomTries; ++attempt ) {
            dtPolyRef polygon{};
            core::float3 point{};
            const auto status{ mQuery->findRandomPointAroundCircle( start->mPolygon, &start->mPosition.x, radius, &mFilter, &GetRandom, &polygon, &point.x ) };

            if ( dtStatusSucceed( status ) && dtVdist2D( &point.x, &start->mPosition.x ) <= radius ) {
                return point;
            }
        }

        return start->mPosition;
    }

    // Whether nothing continues behind an edge.
    static auto IsOuterEdge( const dtMeshTile &tile, const dtPoly &polygon, const core::i32 edge ) -> bool {
        if ( ( polygon.neis[edge] & DT_EXT_LINK ) == 0 ) {
            return polygon.neis[edge] == 0;
        }

        for ( auto link{ polygon.firstLink }; link != DT_NULL_LINK; link = tile.links[link].next ) {
            if ( tile.links[link].edge == edge ) {
                return false;
            }
        }

        return true;
    }

    static auto VisitTile( const dtMeshTile &tile, const NavigationMesh::EdgeVisitor &visit ) -> void {
        for ( core::i32 index{}; index < tile.header->polyCount; ++index ) {
            const auto &polygon{ tile.polys[index] };
            const auto &detail{ tile.detailMeshes[index] };

            if ( polygon.getType() == DT_POLYTYPE_OFFMESH_CONNECTION ) {
                continue;
            }

            for ( core::i32 edge{}; edge < polygon.vertCount; ++edge ) {
                const bool isOuter{ IsOuterEdge( tile, polygon, edge ) };
                const auto neighbour{ static_cast<core::i32>( polygon.neis[edge] ) };

                // Two polygons share it: one of them shows it.
                if ( !isOuter && ( neighbour & DT_EXT_LINK ) == 0 && neighbour - 1 < index ) {
                    continue;
                }

                const auto *from{ &tile.verts[polygon.verts[edge] * 3] };
                const auto *to{ &tile.verts[polygon.verts[( edge + 1 ) % polygon.vertCount] * 3] };

                // The finer triangles follow the ground.
                for ( core::i32 triangle{}; triangle < detail.triCount; ++triangle ) {
                    const auto *corners{ &tile.detailTris[( detail.triBase + static_cast<core::u32>( triangle ) ) * 4] };
                    eastl::array<const core::f32 *, 3> places{};

                    for ( core::usize corner{}; corner < places.size(); ++corner ) {
                        const auto vertex{ corners[corner] };
                        places[corner] = vertex < polygon.vertCount ? &tile.verts[polygon.verts[vertex] * 3] : &tile.detailVerts[( detail.vertBase + vertex - polygon.vertCount ) * 3];
                    }

                    for ( core::usize first{ 2 }, second{}; second < places.size(); first = second++ ) {
                        core::f32 along{};

                        if ( ( dtGetDetailTriEdgeFlags( corners[3], static_cast<int>( first ) ) & DT_DETAIL_EDGE_BOUNDARY ) != 0 &&
                             dtDistancePtSegSqr2D( places[first], from, to, along ) < kSameEdge * kSameEdge &&
                             dtDistancePtSegSqr2D( places[second], from, to, along ) < kSameEdge * kSameEdge ) {
                            visit( { places[first][0], places[first][1], places[first][2] }, { places[second][0], places[second][1], places[second][2] }, isOuter );
                        }
                    }
                }
            }
        }
    }

    auto NavigationMesh::VisitEdges( const core::float3 &middle, const core::f32 distance, const EdgeVisitor &visit ) const -> void {
        for ( const auto &key: mTiles ) {
            const auto *tile{ mMesh->getTileAt( key.mX, key.mZ, 0 ) };

            if ( !tile || !tile->header ) {
                continue;
            }

            const core::float3 low{ tile->header->bmin[0], tile->header->bmin[1], tile->header->bmin[2] };
            const core::float3 high{ tile->header->bmax[0], tile->header->bmax[1], tile->header->bmax[2] };

            if ( glm::distance2( glm::clamp( middle, low, high ), middle ) <= distance * distance ) {
                VisitTile( *tile, visit );
            }
        }
    }

    // ---------------------------------------------------------------- NavigationCrowd

    // There is always room for this many; for more, twice as many.
    static constexpr core::u32 kLeastRoom{ 64 };

    // Longer updates are cut, so that nobody jumps through a wall after a hitch.
    static constexpr core::f32 kLongestUpdate{ 0.1f };

    // Somebody this far from where the crowd has them was put there, in metres and for each metre per second.
    static constexpr core::f32 kLostDistance{ 1.0f };
    static constexpr core::f32 kLostSeconds{ 0.25f };

    // How far from the surface somebody may be that still gets onto it, in radii.
    static constexpr core::f32 kPlacingReach{ 4.0f };

    // A target that moved less than this, or this share of the way to it, is the same one.
    static constexpr core::f32 kSameTarget{ 0.1f };
    static constexpr core::f32 kSameTargetShare{ 0.05f };

    // How far from the surface a target may be, in metres.
    static constexpr core::f32 kTargetReach{ 2.0f };

    // Closer than this is there.
    static constexpr core::f32 kArrived{ 0.05f };

    // How much wider a group around its target is than one that stands as close as it can.
    static constexpr core::f32 kLooseGroup{ 2.0f };

    // Who stands this close touches, in sums of both radii.
    static constexpr core::f32 kTouching{ 1.5f };

    // What an agent looks at, in radii, as in Recast's Sample_TileMesh.
    static constexpr core::f32 kNeighbourRange{ 12.0f };
    static constexpr core::f32 kPathRange{ 30.0f };
    static constexpr core::f32 kSeparation{ 1.0f };

    // How much it minds that somebody is in its way later on. Detour's 2.5 has everybody wait for everybody at a door:
    // fifty of them took three times as long to get through.
    static constexpr core::f32 kFearOfCollision{ 0.5f };

    // Slower than this share of its speed is hardly moving, and this many seconds of it are enough to give up.
    static constexpr core::f32 kHardlyMoving{ 0.15f };
    static constexpr core::f32 kGivesUpAfter{ 1.0f };

    static constexpr core::f32 kLeastRadius{ 0.01f };

    NavigationCrowd::NavigationCrowd( NavigationMesh &mesh )
        : mMesh{ mesh },
          mCrowd{ dtAllocCrowd() } {
    }

    static auto GetFlat( const core::float3 &value ) -> core::float2 {
        return { value.x, value.z };
    }

    static auto MakeParameters( const NavigationWalker &walker ) -> dtCrowdAgentParams {
        const auto radius{ eastl::max( walker.mRadius, kLeastRadius ) };
        dtCrowdAgentParams params{};
        params.radius = radius;
        params.height = eastl::max( walker.mHeight, radius );
        params.maxSpeed = eastl::max( walker.mSpeed, 0.0f );
        params.maxAcceleration = eastl::max( walker.mAcceleration, 0.0f );
        params.collisionQueryRange = radius * kNeighbourRange;
        params.pathOptimizationRange = radius * kPathRange;
        params.separationWeight = kSeparation;
        params.updateFlags = DT_CROWD_ANTICIPATE_TURNS | DT_CROWD_OPTIMIZE_VIS | DT_CROWD_OPTIMIZE_TOPO;

        if ( walker.mAvoidsOthers ) {
            params.updateFlags |= DT_CROWD_OBSTACLE_AVOIDANCE | DT_CROWD_SEPARATION;
        }

        return params;
    }

    auto NavigationCrowd::SetWalker( const core::u64 id, const NavigationWalker &walker ) -> void {
        auto &member{ mMembers[id] };
        member.mWalker = walker;
        member.mIsSet = true;
    }

    auto NavigationCrowd::MakeRoom() -> void {
        auto largest{ kLeastRadius };

        for ( const auto &[id, member]: mMembers ) {
            largest = eastl::max( largest, member.mWalker.mRadius );
        }

        if ( mMembers.size() <= mMost && largest <= mLargest ) {
            return;
        }

        mMost = eastl::max( mMost, kLeastRoom );

        while ( mMost < mMembers.size() ) {
            mMost *= 2;
        }

        mLargest = eastl::max( largest, mLargest );
        mCrowd->init( static_cast<int>( mMost ), mLargest, &mMesh.GetNative() );
        auto avoidance{ *mCrowd->getObstacleAvoidanceParams( 0 ) };
        avoidance.weightToi = kFearOfCollision;
        mCrowd->setObstacleAvoidanceParams( 0, &avoidance );
        mByAgent.assign( mMost, 0 );

        for ( auto &[id, member]: mMembers ) {
            member.mAgent = -1;
            member.mRequested.reset();
        }
    }

    auto NavigationCrowd::Leave( Member &member ) -> void {
        if ( member.mAgent >= 0 ) {
            mCrowd->removeAgent( member.mAgent );
        }

        member.mAgent = -1;
        member.mRequested.reset();
    }

    // Detour's agent goes to where the walker really is.
    auto NavigationCrowd::Place( const core::u64 id, Member &member ) -> void {
        const auto &walker{ member.mWalker };
        const auto parameters{ MakeParameters( walker ) };

        if ( member.mAgent >= 0 ) {
            auto *agent{ mCrowd->getEditableAgent( member.mAgent ) };
            const auto lost{ kLostDistance + walker.mSpeed * kLostSeconds };
            const bool isLost{ agent->state == DT_CROWDAGENT_STATE_INVALID || dtVdist2D( agent->npos, &walker.mFeet.x ) > lost ||
                               std::abs( agent->npos[1] - walker.mFeet.y ) > eastl::max( walker.mHeight, lost ) };

            if ( !isLost ) {
                agent->corridor.movePosition( &walker.mFeet.x, &mMesh.GetQuery(), &mMesh.GetFilter() );
                dtVcopy( agent->npos, agent->corridor.getPos() );
                mCrowd->updateAgentParameters( member.mAgent, &parameters );
                return;
            }

            Leave( member );
        }

        const auto place{ mMesh.FindNearest( walker.mFeet, parameters.radius * kPlacingReach ) };

        if ( !place ) {
            return;
        }

        member.mAgent = mCrowd->addAgent( &place->mPosition.x, &parameters );

        if ( member.mAgent >= 0 ) {
            mByAgent[static_cast<core::usize>( member.mAgent )] = id;
        }
    }

    auto NavigationCrowd::Aim( Member &member ) -> void {
        const auto &walker{ member.mWalker };

        if ( !walker.mTarget ) {
            if ( member.mRequested ) {
                mCrowd->resetMoveTarget( member.mAgent );
                member.mRequested.reset();
            }

            member.mStride.mHasArrived = false;
            return;
        }

        const auto distance{ glm::distance( walker.mFeet, *walker.mTarget ) };

        if ( !member.mRequested || glm::distance( *member.mRequested, *walker.mTarget ) > eastl::max( kSameTarget, distance * kSameTargetShare ) ) {
            member.mRequested = walker.mTarget;
            member.mStride.mHasArrived = false;

            if ( const auto target{ mMesh.FindNearest( *walker.mTarget, kTargetReach ) } ) {
                mCrowd->requestMoveTarget( member.mAgent, target->mPolygon, &target->mPosition.x );
            }
            else {
                mCrowd->resetMoveTarget( member.mAgent );
            }
        }

        const auto *agent{ mCrowd->getAgent( member.mAgent ) };

        if ( member.mStride.mHasArrived || agent->targetState == DT_CROWDAGENT_TARGET_NONE || agent->targetState == DT_CROWDAGENT_TARGET_FAILED ) {
            return;
        }

        const core::float3 target{ agent->targetPos[0], agent->targetPos[1], agent->targetPos[2] };
        const bool isSameFloor{ std::abs( target.y - agent->npos[1] ) < eastl::max( walker.mHeight, walker.mStoppingDistance ) };
        const bool isThere{ isSameFloor && glm::distance( GetFlat( walker.mFeet ), GetFlat( target ) ) <= walker.mStoppingDistance + kArrived };

        // Within reach through a wall isn't there yet.
        const bool isOnWay{ agent->targetState == DT_CROWDAGENT_TARGET_VALID && !agent->partial };

        if ( isOnWay && ( ( isThere && member.mStride.mRemaining <= 2.0f * walker.mStoppingDistance + walker.mRadius ) || IsQueuedUp( member, *agent ) ) ) {
            member.mStride.mHasArrived = true;
            mCrowd->resetMoveTarget( member.mAgent );
        }
    }

    auto NavigationCrowd::IsQueuedUp( const Member &member, const dtCrowdAgent &agent ) const -> bool {
        // Its way has to lead past the other one, not around a wall between them.
        const auto straight{ glm::distance( member.mWalker.mFeet, *member.mRequested ) };

        if ( member.mStride.mRemaining > 2.0f * straight + member.mWalker.mRadius ) {
            return false;
        }

        for ( core::i32 index{}; index < agent.nneis; ++index ) {
            const auto found{ mMembers.find( mByAgent[static_cast<core::usize>( agent.neis[index].idx )] ) };

            if ( found == mMembers.end() || !found->second.mStride.mHasArrived || !found->second.mRequested ) {
                continue;
            }

            const auto &other{ found->second };
            const auto reach{ member.mWalker.mRadius + other.mWalker.mRadius };

            if ( glm::distance( *other.mRequested, *member.mRequested ) < reach && glm::distance( other.mWalker.mFeet, member.mWalker.mFeet ) < reach * kTouching ) {
                // A group is only as large as it has to be: one that waits at a door behind it isn't there.
                const auto count{ eastl::count_if( mMembers.begin(), mMembers.end(), [&]( const auto &entry ) {
                    return entry.second.mStride.mHasArrived && entry.second.mRequested && glm::distance( *entry.second.mRequested, *member.mRequested ) < reach;
                } ) };
                const auto group{ reach * 0.5f * std::sqrt( static_cast<core::f32>( count + 1 ) ) * kLooseGroup };
                return straight <= member.mWalker.mStoppingDistance + group || member.mHeldUp > kGivesUpAfter;
            }
        }

        return false;
    }

    auto NavigationCrowd::Read( Member &member, const core::f32 seconds ) -> void {
        const auto &walker{ member.mWalker };
        auto &stride{ member.mStride };
        const auto *agent{ mCrowd->getAgent( member.mAgent ) };
        stride.mIsOnSurface = true;
        stride.mPosition = { agent->npos[0], agent->npos[1], agent->npos[2] };

        // The crowd keeps to the polygons, the finer triangles to the ground.
        mMesh.GetQuery().getPolyHeight( agent->corridor.getFirstPoly(), agent->npos, &stride.mPosition.y );

        // Straight to where it should be, and no faster than it can.
        const auto way{ GetFlat( stride.mPosition ) - GetFlat( walker.mFeet ) };
        const auto length{ glm::length( way ) };
        const auto velocity{ length > 0.0f ? way * ( eastl::min( length / seconds, walker.mSpeed ) / length ) : core::float2{} };
        stride.mVelocity = { velocity.x, 0.0f, velocity.y };
        member.mHeldUp = glm::length( velocity ) < walker.mSpeed * kHardlyMoving ? member.mHeldUp + seconds : 0.0f;
        stride.mRemaining = walker.mTarget ? glm::distance( stride.mPosition, *walker.mTarget ) : 0.0f;

        if ( agent->ncorners == 0 || agent->targetState != DT_CROWDAGENT_TARGET_VALID ) {
            return;
        }

        stride.mRemaining = 0.0f;
        const auto *last{ agent->npos };

        for ( core::i32 corner{}; corner < agent->ncorners; ++corner ) {
            const auto *next{ &agent->cornerVerts[corner * 3] };
            stride.mRemaining += dtVdist( last, next );
            last = next;
        }

        // Only the next corners are known.
        if ( ( agent->cornerFlags[agent->ncorners - 1] & DT_STRAIGHTPATH_END ) == 0 ) {
            stride.mRemaining += dtVdist( last, agent->targetPos );
        }
    }

    auto NavigationCrowd::Update( const core::f32 seconds ) -> void {
        MKT_BEGIN_PROFILER();

        for ( auto it{ mMembers.begin() }; it != mMembers.end(); ) {
            if ( it->second.mIsSet ) {
                it->second.mIsSet = false;
                ++it;
                continue;
            }

            Leave( it->second );
            it = mMembers.erase( it );
        }

        if ( mMembers.empty() || seconds <= 0.0f ) {
            return;
        }

        MakeRoom();

        for ( auto &[id, member]: mMembers ) {
            Place( id, member );

            if ( member.mAgent >= 0 ) {
                Aim( member );
            }
        }

        const auto step{ eastl::min( seconds, kLongestUpdate ) };
        mCrowd->update( step, nullptr );

        for ( auto &[id, member]: mMembers ) {
            if ( member.mAgent >= 0 ) {
                Read( member, step );
            }
            else {
                member.mStride = {};
            }
        }
    }

    auto NavigationCrowd::FindStride( const core::u64 id ) const -> const NavigationStride * {
        const auto found{ mMembers.find( id ) };
        return found != mMembers.end() ? &found->second.mStride : nullptr;
    }

    auto NavigationCrowd::VisitPaths( const PathVisitor &visit ) const -> void {
        eastl::vector<core::float3> path{};

        for ( const auto &[id, member]: mMembers ) {
            if ( member.mAgent < 0 || !member.mRequested ) {
                continue;
            }

            const auto *agent{ mCrowd->getAgent( member.mAgent ) };
            path.clear();
            path.push_back( member.mStride.mPosition );

            for ( core::i32 corner{}; corner < agent->ncorners; ++corner ) {
                const auto *place{ &agent->cornerVerts[corner * 3] };
                path.emplace_back( place[0], place[1], place[2] );
            }

            visit( id, { path.data(), path.size() } );
        }
    }
}// namespace mikoto::navigation
