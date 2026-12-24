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
#include <EASTL/numeric_limits.h>
#include <EASTL/sort.h>
#include <EASTL/unordered_map.h>

#include <glm/glm.hpp>

#include <Application/RiverBake.hh>

#include <Assets/AssetModel.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

namespace mikoto::editor {

    using namespace mikoto::core;

    static constexpr u32 kColumns{ RiverGround::kColumns };
    static constexpr f32 kGravity{ 9.81f };

    // Measuring: the side of the squares the grid's places are sorted into, in metres.
    static constexpr f32 kSquare{ 2.0f };

    // Simulating.
    static constexpr f32 kShortestCell{ .3f };// Metres; a fall is nearly no way at all seen from above.
    static constexpr f32 kDryDepth{ .005f };
    static constexpr f32 kFastest{ 14.0f };
    static constexpr f32 kStepShare{ .35f };// How much of a cell the fastest wave crosses in a step.
    static constexpr f32 kLongestStep{ .05f };

    // The time that is simulated: this many times what the water needs from end to end, in seconds.
    static constexpr f32 kPasses{ 2.0f };
    static constexpr f32 kShortestTime{ 40.0f };
    static constexpr f32 kLongestTime{ 400.0f };
    static constexpr f32 kAveragedShare{ .2f };// The last part, whose mean is kept.

    // Drag of the bed: where it starts, how far it goes, and how fast it follows the water's level.
    static constexpr f32 kFirstDrag{ .02f };
    static constexpr float2 kDragRange{ .002f, .15f };
    static constexpr f32 kDragRate{ .4f };

    // Foam, by how fast the water is compared with its own waves and by how hard it is squeezed.
    static constexpr float2 kFoamFroude{ .9f, 1.8f };
    static constexpr float2 kFoamSqueeze{ .4f, 2.0f };
    static constexpr f32 kFoamGrowth{ 1.5f };// Per second.
    static constexpr f32 kFoamDecay{ .35f };

    // The level may leave the spline by this share of the depth.
    static constexpr f32 kLargestOffset{ .75f };
    static constexpr u32 kReportPeriod{ 64 };

    // Where a column lies across the river, in half widths from the middle.
    static auto GetShare( const u32 column ) -> f32 {
        return ( 2.0f * static_cast<f32>( column ) / ( kColumns - 1 ) - 1.0f ) * scene::RiverCourse::kOverhang;
    }

    auto RiverGround::IsOpen( const scene::RiverCourse &course ) const -> bool {
        for ( u32 row{}; row < mRows; ++row ) {
            const auto *heights{ &mHeights[static_cast<usize>( row ) * kColumns] };

            if ( *eastl::min_element( heights, heights + kColumns ) >= course.GetSections()[row].mPosition.y ) {
                return false;
            }
        }

        return mRows > 1;
    }

    // Where a vertical line enters or leaves a mesh.
    struct Crossing {
        f32 mHeight{};
        bool mIsTop{};
    };

    // The highest ground a mesh makes for water at @p level: solid parts that reach over the water stand in
    // it, and what hangs above it, such as a bridge, doesn't count.
    static auto GetMeshGround( eastl::vector<Crossing> &crossings, const f32 level ) -> f32 {
        eastl::sort( crossings.begin(), crossings.end(), []( const Crossing &first, const Crossing &second ) { return first.mHeight > second.mHeight; } );

        for ( usize index{}; index < crossings.size(); ++index ) {
            if ( !crossings[index].mIsTop ) {
                continue;
            }

            const auto bottom{ eastl::find_if( crossings.begin() + index, crossings.end(), []( const Crossing &crossing ) { return !crossing.mIsTop; } ) };

            if ( crossings[index].mHeight < level || ( bottom != crossings.end() && bottom->mHeight < level ) ) {
                return crossings[index].mHeight;
            }
        }

        return -eastl::numeric_limits<f32>::max();
    }

    // Height on a triangle straight above or below a place, or nothing when it isn't over the triangle.
    static auto GetTriangleHeight( const float3 &a, const float3 &b, const float3 &c, const float2 place ) -> eastl::optional<f32> {
        const float2 first{ b.x - a.x, b.z - a.z };
        const float2 second{ c.x - a.x, c.z - a.z };
        const float2 offset{ place.x - a.x, place.y - a.z };
        const f32 area{ first.x * second.y - first.y * second.x };

        if ( glm::abs( area ) < 1e-8f ) {
            return eastl::nullopt;
        }

        const f32 u{ ( offset.x * second.y - offset.y * second.x ) / area };
        const f32 v{ ( first.x * offset.y - first.y * offset.x ) / area };
        return u >= 0.0f && v >= 0.0f && u + v <= 1.0f ? eastl::optional{ a.y + u * ( b.y - a.y ) + v * ( c.y - a.y ) } : eastl::nullopt;
    }

    // Raises the ground to the terrains.
    static auto AddTerrains( const scene::World &world, const eastl::vector<float3> &places, eastl::vector<f32> &heights ) -> void {
        for ( const auto [entity, landscape, transform, tag]:
            world.GetRegistry().view<scene::LandscapeComponent, scene::TransformComponent, scene::TagComponent>().each() ) {
            const auto ground{ tag.IsActive() ? landscape.GetHeightmap() : nullptr };

            if ( !ground ) {
                continue;
            }

            const auto description{ landscape.GetWorldDescription() };
            const auto toLocal{ glm::inverse( transform.GetWorldTransform() ) };

            for ( usize index{}; index < places.size(); ++index ) {
                const float3 local{ toLocal * float4{ places[index], 1.0f } };
                const auto uv{ ( float2{ local.x, local.z } - description.mOrigin ) / description.GetWorldSize() };

                if ( glm::all( glm::greaterThanEqual( uv, float2{ 0.0f } ) ) && glm::all( glm::lessThanEqual( uv, float2{ 1.0f } ) ) ) {
                    const f32 height{ description.mBaseElevation + ground->Sample( uv ) * description.mHeightScale };
                    heights[index] = glm::max( heights[index], float3{ transform.GetWorldTransform() * float4{ local.x, height, local.z, 1.0f } }.y );
                }
            }
        }
    }

    // Raises the ground to the meshes that stand in the river.
    static auto AddMeshes( const scene::World &world, const eastl::vector<float3> &places, eastl::vector<f32> &heights ) -> void {
        float3 lowest{ eastl::numeric_limits<f32>::max() };
        float3 highest{ -eastl::numeric_limits<f32>::max() };
        eastl::unordered_map<i64, eastl::vector<u32>> squares{};

        const auto getSquare{ []( const f32 value ) { return static_cast<i32>( glm::floor( value / kSquare ) ); } };
        const auto getKey{ []( const i32 x, const i32 z ) { return ( static_cast<i64>( x ) << 32 ) | static_cast<u32>( z ); } };

        for ( u32 index{}; index < places.size(); ++index ) {
            const auto &place{ places[index] };
            lowest = glm::min( lowest, place );
            highest = glm::max( highest, place );
            squares[getKey( getSquare( place.x ), getSquare( place.z ) )].push_back( index );
        }

        for ( const auto [entity, component, transform, tag]:
            world.GetRegistry().view<scene::MeshComponent, scene::TransformComponent, scene::TagComponent>().each() ) {
            const auto *mesh{ tag.IsActive() ? component.GetMesh() : nullptr };

            if ( !mesh ) {
                continue;
            }

            eastl::vector<float3> vertices{};
            float3 low{ eastl::numeric_limits<f32>::max() };
            float3 high{ -eastl::numeric_limits<f32>::max() };

            for ( const auto &vertex: mesh->GetCollisionVertices() ) {
                vertices.emplace_back( transform.GetWorldTransform() * float4{ vertex, 1.0f } );
                low = glm::min( low, vertices.back() );
                high = glm::max( high, vertices.back() );
            }

            if ( low.x > highest.x || low.z > highest.z || high.x < lowest.x || high.z < lowest.z ) {
                continue;
            }

            // A mirrored mesh turns its triangles around.
            const bool isMirrored{ glm::determinant( core::float3x3{ transform.GetWorldTransform() } ) < 0.0f };
            const auto &indices{ mesh->GetCollisionIndices() };
            eastl::unordered_map<u32, eastl::vector<Crossing>> crossings{};

            for ( usize index{}; index + 2 < indices.size(); index += 3 ) {
                const auto &a{ vertices[indices[index]] };
                const auto &b{ vertices[indices[index + 1]] };
                const auto &c{ vertices[indices[index + 2]] };
                const auto smallest{ glm::max( glm::min( glm::min( a, b ), c ), lowest ) };
                const auto largest{ glm::min( glm::max( glm::max( a, b ), c ), highest ) };
                const bool isTop{ ( glm::cross( b - a, c - a ).y > 0.0f ) != isMirrored };

                for ( i32 x{ getSquare( smallest.x ) }; x <= getSquare( largest.x ); ++x ) {
                    for ( i32 z{ getSquare( smallest.z ) }; z <= getSquare( largest.z ); ++z ) {
                        const auto square{ squares.find( getKey( x, z ) ) };

                        if ( square == squares.end() ) {
                            continue;
                        }

                        for ( const auto place: square->second ) {
                            if ( const auto height{ GetTriangleHeight( a, b, c, { places[place].x, places[place].z } ) } ) {
                                crossings[place].push_back( { .mHeight = *height, .mIsTop = isTop } );
                            }
                        }
                    }
                }
            }

            for ( auto &[place, found]: crossings ) {
                heights[place] = glm::max( heights[place], GetMeshGround( found, places[place].y ) );
            }
        }
    }

    auto MeasureRiverGround( const scene::World &world, const scene::RiverCourse &course ) -> RiverGround {
        const auto &sections{ course.GetSections() };
        eastl::vector<float3> places{};
        places.reserve( sections.size() * kColumns );

        for ( const auto &section: sections ) {
            for ( u32 column{}; column < kColumns; ++column ) {
                places.push_back( section.mPosition + section.mAcross * ( GetShare( column ) * section.mHalfWidth ) );
            }
        }

        static constexpr f32 kNothing{ -eastl::numeric_limits<f32>::max() };
        RiverGround ground{
            .mRows = static_cast<u32>( sections.size() ),
            .mHeights = eastl::vector<f32>( places.size(), kNothing ),
        };
        AddTerrains( world, places, ground.mHeights );
        AddMeshes( world, places, ground.mHeights );

        for ( usize index{}; index < places.size(); ++index ) {
            const auto &section{ sections[index / kColumns] };
            const f32 offset{ GetShare( static_cast<u32>( index % kColumns ) ) * section.mHalfWidth };

            // Without ground there is the plain bed; what lies deep below it changes nothing.
            const f32 bed{ section.mPosition.y - scene::RiverCourse::GetBedDepth( section, offset ) };
            auto &height{ ground.mHeights[index] };
            height = height > kNothing ? glm::max( height, bed - section.mDepth ) : bed;
        }

        return ground;
    }

    /**
     * Water on the river's grid. Depth and foam are in the middle of the cells, velocities on the sides
     * between them: along the river between two rows, across it between two columns.
     */
    class RiverSolver final {
    public:
        explicit RiverSolver( const scene::RiverCourse &course, const RiverGround &ground, const scene::RiverSettings &settings );

        /** Moves the water on, and returns by how many seconds. */
        auto Step() -> f32;

        /** Adds how the water is now to the mean. */
        auto Measure( f32 seconds ) -> void;

        MKT_NODISCARD auto GetFlow() const -> scene::RiverFlow;

    private:
        // [Internal types]
        struct Row {
            f32 mLevel{};    // of the river's spline
            f32 mDepth{};
            f32 mBefore{};   // metres to the row before it, seen from above
            f32 mLength{};   // of its cells
            f32 mWidth{};    // of its cells
            f32 mHalfWidth{};
            f32 mBend{};     // turn per metre, positive towards the right bank
            f32 mDistance{}; // from the source
            f32 mDrag{ kFirstDrag };
        };

    private:
        // [Internal usage]
        auto MoveAlong( f32 step ) -> void;
        auto MoveAcross( f32 step ) -> void;
        auto MoveWater( f32 step ) -> void;
        auto MoveFoam( f32 step ) -> void;
        auto AdaptDrag( f32 step ) -> void;

        MKT_NODISCARD static auto At( u32 row, u32 column ) -> usize;
        MKT_NODISCARD static auto Side( u32 row, u32 column ) -> usize;
        MKT_NODISCARD auto GetLevel( usize cell ) const -> f32;
        MKT_NODISCARD auto GetStretch( u32 row, f32 column ) const -> f32;

        /** How deep the water is that crosses from one cell to the other. */
        MKT_NODISCARD auto GetCrossingDepth( usize from, usize to ) const -> f32;

    private:
        eastl::vector<Row> mRows{};
        eastl::vector<f32> mGround{};
        eastl::vector<f32> mDepth{};
        eastl::vector<f32> mFoam{};
        eastl::vector<f32> mNextFoam{};
        eastl::vector<f32> mAlong{};// a row more than there are
        eastl::vector<f32> mAcross{};// a column more than there are
        eastl::vector<f32> mFlowAlong{};
        eastl::vector<f32> mFlowAcross{};
        eastl::vector<f32> mOutShare{};
        eastl::vector<f32> mInflow{};// cubic metres per second, by column

        f32 mShortest{ eastl::numeric_limits<f32>::max() };
        f32 mJoinLength{};

        // Sums over the seconds measured: height, both velocities, foam.
        eastl::vector<float4> mSum{};
        eastl::vector<f32> mWetSeconds{};
        f32 mSeconds{};
    };

    RiverSolver::RiverSolver( const scene::RiverCourse &course, const RiverGround &ground, const scene::RiverSettings &settings )
        : mGround{ ground.mHeights }, mJoinLength{ settings.mJoinLength } {
        const auto &sections{ course.GetSections() };
        const auto rows{ static_cast<u32>( sections.size() ) };
        const auto getPlace{ [&]( const u32 row ) { return float2{ sections[row].mPosition.x, sections[row].mPosition.z }; } };

        for ( u32 row{}; row < rows; ++row ) {
            const auto &section{ sections[row] };
            const u32 before{ row > 0 ? row - 1 : 0 };
            const u32 after{ glm::min( row + 1, rows - 1 ) };
            const f32 span{ glm::max( glm::distance( getPlace( before ), getPlace( after ) ), 2.0f * kShortestCell ) };
            const auto turn{ sections[after].mAcross - sections[before].mAcross };

            mRows.push_back( {
                .mLevel = section.mPosition.y,
                .mDepth = section.mDepth,
                .mBefore = glm::max( glm::distance( getPlace( before ), getPlace( row ) ), kShortestCell ),
                .mLength = .5f * span,
                .mWidth = 2.0f * scene::RiverCourse::kOverhang * section.mHalfWidth / ( kColumns - 1 ),
                .mHalfWidth = section.mHalfWidth,
                // The right hand turns back as the river turns right.
                .mBend = -glm::dot( float2{ turn.x, turn.z }, glm::normalize( float2{ section.mAlong.x, section.mAlong.z } + 1e-6f ) ) / span,
                .mDistance = section.mDistance,
            } );
            mShortest = glm::min( mShortest, glm::min( mRows.back().mBefore, mRows.back().mWidth ) );
        }

        const auto cells{ static_cast<usize>( rows ) * kColumns };
        mDepth.resize( cells );
        mFoam.resize( cells );
        mNextFoam.resize( cells );
        mOutShare.resize( cells );
        mSum.resize( cells );
        mWetSeconds.resize( cells );
        mAlong.resize( cells + kColumns );
        mFlowAlong.resize( cells + kColumns );
        mAcross.resize( static_cast<usize>( rows ) * ( kColumns + 1 ) );
        mFlowAcross.resize( mAcross.size() );
        mInflow.resize( kColumns );

        // It starts full, and running as the settings say.
        for ( u32 row{}; row < rows; ++row ) {
            for ( u32 column{}; column < kColumns; ++column ) {
                const auto cell{ At( row, column ) };
                mDepth[cell] = glm::max( mRows[row].mLevel - mGround[cell], 0.0f );
                mAlong[cell + kColumns] = mDepth[cell] > kDryDepth ? sections[row].mSpeed : 0.0f;
            }
        }

        // What comes in: the discharge of the plain bed, most where the ground is deepest.
        f32 discharge{};
        f32 weights{};

        for ( u32 column{}; column < kColumns; ++column ) {
            const f32 offset{ GetShare( column ) * sections.front().mHalfWidth };
            discharge += glm::max( scene::RiverCourse::GetBedDepth( sections.front(), offset ), 0.0f ) * mRows.front().mWidth * sections.front().mSpeed;
            mInflow[column] = glm::pow( mDepth[column], 5.0f / 3.0f );
            weights += mInflow[column];
        }

        for ( auto &inflow: mInflow ) {
            inflow *= discharge / glm::max( weights, 1e-6f );
        }
    }

    auto RiverSolver::At( const u32 row, const u32 column ) -> usize {
        return static_cast<usize>( row ) * kColumns + column;
    }

    auto RiverSolver::Side( const u32 row, const u32 column ) -> usize {
        return static_cast<usize>( row ) * ( kColumns + 1 ) + column;
    }

    auto RiverSolver::GetLevel( const usize cell ) const -> f32 {
        return mGround[cell] + mDepth[cell];
    }

    auto RiverSolver::GetStretch( const u32 row, const f32 column ) const -> f32 {
        // Cells on the inside of a bend are shorter.
        const f32 offset{ ( column - .5f * ( kColumns - 1 ) ) * mRows[row].mWidth };
        return glm::clamp( 1.0f - mRows[row].mBend * offset, .3f, 3.0f );
    }

    auto RiverSolver::GetCrossingDepth( const usize from, const usize to ) const -> f32 {
        return glm::max( GetLevel( from ) - glm::max( mGround[from], mGround[to] ), 0.0f );
    }

    auto RiverSolver::MoveAlong( const f32 step ) -> void {
        const auto rows{ static_cast<u32>( mRows.size() ) };
        // From the end to the source, so that every side still finds the speed that comes towards it.
        for ( u32 row{ rows - 1 }; row > 0; --row ) {
            const f32 length{ mRows[row].mBefore };

            for ( u32 column{}; column < kColumns; ++column ) {
                const auto cell{ At( row, column ) };
                const auto before{ cell - kColumns };
                const f32 depth{ glm::max( GetCrossingDepth( before, cell ), GetCrossingDepth( cell, before ) ) };
                auto &speed{ mAlong[cell] };

                if ( depth < kDryDepth ) {
                    speed = 0.0f;
                    continue;
                }

                const f32 across{ .25f * ( mAcross[Side( row, column )] + mAcross[Side( row, column + 1 )] +
                                           mAcross[Side( row - 1, column )] + mAcross[Side( row - 1, column + 1 )] ) };
                const f32 carriedAlong{ speed > 0.0f ? speed - mAlong[before] : mAlong[cell + kColumns] - speed };
                const f32 carriedAcross{ across > 0.0f ? speed - mAlong[column > 0 ? cell - 1 : cell] : mAlong[column + 1 < kColumns ? cell + 1 : cell] - speed };
                const f32 pull{ kGravity * ( GetLevel( before ) - GetLevel( cell ) ) / length };
                const f32 drag{ .5f * ( mRows[row].mDrag + mRows[row - 1].mDrag ) * glm::length( float2{ speed, across } ) / depth };

                speed += step * ( pull - speed * carriedAlong / length - across * carriedAcross / mRows[row].mWidth );
                speed = glm::clamp( speed / ( 1.0f + step * drag ), -kFastest, kFastest );
            }
        }

        for ( u32 column{}; column < kColumns; ++column ) {
            mAlong[column] = mDepth[column] > kDryDepth ? mInflow[column] / ( mDepth[column] * mRows.front().mWidth ) : 0.0f;
            mAlong[At( rows, column )] = mAlong[At( rows - 1, column )];
        }
    }

    auto RiverSolver::MoveAcross( const f32 step ) -> void {
        const auto rows{ static_cast<u32>( mRows.size() ) };

        for ( u32 row{}; row < rows; ++row ) {
            const f32 width{ mRows[row].mWidth };

            for ( u32 column{ kColumns - 1 }; column > 0; --column ) {
                const auto cell{ At( row, column ) };
                const f32 depth{ glm::max( GetCrossingDepth( cell - 1, cell ), GetCrossingDepth( cell, cell - 1 ) ) };
                const auto side{ Side( row, column ) };
                auto &speed{ mAcross[side] };

                if ( depth < kDryDepth ) {
                    speed = 0.0f;
                    continue;
                }

                const f32 along{ .25f * ( mAlong[cell] + mAlong[cell - 1] + mAlong[cell + kColumns] + mAlong[cell + kColumns - 1] ) };
                const f32 carriedAcross{ speed > 0.0f ? speed - mAcross[side - 1] : mAcross[side + 1] - speed };
                const f32 carriedAlong{ along > 0.0f ? speed - mAcross[row > 0 ? side - ( kColumns + 1 ) : side] :
                                                       mAcross[row + 1 < rows ? side + kColumns + 1 : side] - speed };
                const f32 pull{ kGravity * ( GetLevel( cell - 1 ) - GetLevel( cell ) ) / width };
                const f32 drag{ mRows[row].mDrag * glm::length( float2{ speed, along } ) / depth };

                // In a bend the water leans towards the outer bank.
                speed += step * ( pull - mRows[row].mBend * along * along - speed * carriedAcross / width - along * carriedAlong / mRows[row].mLength );
                speed = glm::clamp( speed / ( 1.0f + step * drag ), -kFastest, kFastest );
            }
        }
    }

    auto RiverSolver::MoveWater( const f32 step ) -> void {
        const auto rows{ static_cast<u32>( mRows.size() ) };

        for ( u32 row{ 1 }; row < rows; ++row ) {
            for ( u32 column{}; column < kColumns; ++column ) {
                const auto cell{ At( row, column ) };
                const f32 speed{ mAlong[cell] };
                const f32 depth{ speed > 0.0f ? GetCrossingDepth( cell - kColumns, cell ) : GetCrossingDepth( cell, cell - kColumns ) };
                mFlowAlong[cell] = speed * depth * .5f * ( mRows[row].mWidth + mRows[row - 1].mWidth );
            }
        }

        for ( u32 column{}; column < kColumns; ++column ) {
            mFlowAlong[column] = mInflow[column];
            const auto last{ At( rows - 1, column ) };
            mFlowAlong[last + kColumns] = glm::max( mAlong[last + kColumns], 0.0f ) * mDepth[last] * mRows.back().mWidth;
        }

        for ( u32 row{}; row < rows; ++row ) {
            for ( u32 column{ 1 }; column < kColumns; ++column ) {
                const auto cell{ At( row, column ) };
                const f32 speed{ mAcross[Side( row, column )] };
                const f32 depth{ speed > 0.0f ? GetCrossingDepth( cell - 1, cell ) : GetCrossingDepth( cell, cell - 1 ) };
                mFlowAcross[Side( row, column )] = speed * depth * mRows[row].mLength * GetStretch( row, static_cast<f32>( column ) - .5f );
            }
        }

        // No cell gives more than it has.
        for ( u32 row{}; row < rows; ++row ) {
            for ( u32 column{}; column < kColumns; ++column ) {
                const auto cell{ At( row, column ) };
                const f32 area{ mRows[row].mLength * GetStretch( row, static_cast<f32>( column ) ) * mRows[row].mWidth };
                const f32 out{ glm::max( mFlowAlong[cell + kColumns], 0.0f ) + glm::max( row > 0 ? -mFlowAlong[cell] : 0.0f, 0.0f ) +
                               glm::max( mFlowAcross[Side( row, column + 1 )], 0.0f ) + glm::max( -mFlowAcross[Side( row, column )], 0.0f ) };
                mOutShare[cell] = glm::min( 1.0f, mDepth[cell] * area / glm::max( out * step, 1e-9f ) );
            }
        }

        const auto getShare{ [this]( const f32 flow, const usize from, const usize to ) { return flow * mOutShare[flow > 0.0f ? from : to]; } };

        for ( u32 row{}; row < rows; ++row ) {
            for ( u32 column{}; column < kColumns; ++column ) {
                const auto cell{ At( row, column ) };
                const f32 area{ mRows[row].mLength * GetStretch( row, static_cast<f32>( column ) ) * mRows[row].mWidth };
                f32 gain{ row > 0 ? getShare( mFlowAlong[cell], cell - kColumns, cell ) : mFlowAlong[cell] };
                gain -= getShare( mFlowAlong[cell + kColumns], cell, row + 1 < rows ? cell + kColumns : cell );
                gain += column > 0 ? getShare( mFlowAcross[Side( row, column )], cell - 1, cell ) : 0.0f;
                gain -= column + 1 < kColumns ? getShare( mFlowAcross[Side( row, column + 1 )], cell, cell + 1 ) : 0.0f;
                mNextFoam[cell] = glm::max( mDepth[cell] + step * gain / area, 0.0f );
            }
        }

        eastl::swap( mDepth, mNextFoam );

        // The river ends in water that stands as high as the spline's end.
        for ( u32 column{}; column < kColumns; ++column ) {
            const auto cell{ At( rows - 1, column ) };
            mDepth[cell] = glm::max( mRows.back().mLevel - mGround[cell], 0.0f );
        }
    }

    auto RiverSolver::MoveFoam( const f32 step ) -> void {
        const auto rows{ static_cast<u32>( mRows.size() ) };

        for ( u32 row{}; row < rows; ++row ) {
            for ( u32 column{}; column < kColumns; ++column ) {
                const auto cell{ At( row, column ) };
                const auto side{ Side( row, column ) };
                const f32 along{ .5f * ( mAlong[cell] + mAlong[cell + kColumns] ) };
                const f32 across{ .5f * ( mAcross[side] + mAcross[side + 1] ) };
                const f32 waveSpeed{ glm::sqrt( kGravity * glm::max( mDepth[cell], kDryDepth ) ) };
                const f32 squeeze{ ( mAlong[cell] - mAlong[cell + kColumns] ) / mRows[row].mLength + ( mAcross[side] - mAcross[side + 1] ) / mRows[row].mWidth };
                const f32 source{ glm::max( glm::smoothstep( kFoamFroude.x, kFoamFroude.y, glm::length( float2{ along, across } ) / waveSpeed ),
                    glm::smoothstep( kFoamSqueeze.x, kFoamSqueeze.y, squeeze ) ) };

                const f32 foam{ mFoam[cell] };
                const f32 upstream{ along > 0.0f ? mFoam[row > 0 ? cell - kColumns : cell] : mFoam[row + 1 < rows ? cell + kColumns : cell] };
                const f32 beside{ across > 0.0f ? mFoam[column > 0 ? cell - 1 : cell] : mFoam[column + 1 < kColumns ? cell + 1 : cell] };
                const f32 carried{ glm::abs( along ) * ( upstream - foam ) / mRows[row].mLength + glm::abs( across ) * ( beside - foam ) / mRows[row].mWidth };

                mNextFoam[cell] = mDepth[cell] > kDryDepth ? glm::clamp( foam + step * ( carried + kFoamGrowth * source * ( 1.0f - foam ) - kFoamDecay * foam ), 0.0f, 1.0f ) : 0.0f;
            }
        }

        eastl::swap( mFoam, mNextFoam );
    }

    auto RiverSolver::AdaptDrag( const f32 step ) -> void {
        for ( u32 row{}; row < mRows.size(); ++row ) {
            f32 error{};
            u32 wet{};

            for ( u32 column{}; column < kColumns; ++column ) {
                const auto cell{ At( row, column ) };

                if ( mDepth[cell] > kDryDepth ) {
                    error += GetLevel( cell ) - mRows[row].mLevel;
                    ++wet;
                }
            }

            // Too low, or dry: more drag holds the water back.
            const f32 share{ wet > 0 ? glm::clamp( error / ( static_cast<f32>( wet ) * mRows[row].mDepth ), -1.0f, 1.0f ) : -1.0f };
            mRows[row].mDrag = glm::clamp( mRows[row].mDrag * glm::exp( -share * kDragRate * step ), kDragRange.x, kDragRange.y );
        }
    }

    auto RiverSolver::Step() -> f32 {
        f32 fastest{};

        for ( usize cell{}; cell < mDepth.size(); ++cell ) {
            fastest = glm::max( fastest, glm::abs( mAlong[cell] ) + glm::sqrt( kGravity * mDepth[cell] ) );
        }

        const f32 step{ glm::min( kStepShare * mShortest / glm::max( fastest, .1f ), kLongestStep ) };
        MoveAlong( step );
        MoveAcross( step );
        MoveWater( step );
        MoveFoam( step );
        AdaptDrag( step );
        return step;
    }

    auto RiverSolver::Measure( const f32 seconds ) -> void {
        for ( u32 row{}; row < mRows.size(); ++row ) {
            for ( u32 column{}; column < kColumns; ++column ) {
                const auto cell{ At( row, column ) };

                if ( mDepth[cell] > kDryDepth ) {
                    const auto side{ Side( row, column ) };
                    mSum[cell] += seconds * float4{ GetLevel( cell ) - mRows[row].mLevel, .5f * ( mAlong[cell] + mAlong[cell + kColumns] ),
                                      .5f * ( mAcross[side] + mAcross[side + 1] ), mFoam[cell] };
                    mWetSeconds[cell] += seconds;
                }
            }
        }

        mSeconds += seconds;
    }

    auto RiverSolver::GetFlow() const -> scene::RiverFlow {
        const auto rows{ static_cast<u32>( mRows.size() ) };
        const f32 length{ mRows.back().mDistance };
        scene::RiverFlow flow{ .mRows = rows, .mColumns = kColumns, .mLength = length, .mCells = eastl::vector<float4>( mDepth.size() ) };
        eastl::vector<f32> means( rows );

        const auto isWet{ [this]( const usize cell ) { return mWetSeconds[cell] > .5f * mSeconds; } };

        for ( u32 row{}; row < rows; ++row ) {
            f32 sum{};
            u32 wet{};

            for ( u32 column{}; column < kColumns; ++column ) {
                const auto cell{ At( row, column ) };

                if ( isWet( cell ) ) {
                    flow.mCells[cell] = mSum[cell] / mWetSeconds[cell];
                    sum += flow.mCells[cell].x;
                    ++wet;
                }
            }

            means[row] = wet > 0 ? sum / static_cast<f32>( wet ) : 0.0f;

            // Under what stands dry, the surface goes on as it is beside it.
            const auto measured{ flow.mCells };

            for ( u32 column{}; column < kColumns; ++column ) {
                for ( u32 reach{ 1 }; !isWet( At( row, column ) ) && reach < kColumns; ++reach ) {
                    const bool isLeft{ column >= reach && isWet( At( row, column - reach ) ) };
                    const bool isRight{ column + reach < kColumns && isWet( At( row, column + reach ) ) };

                    if ( isLeft || isRight ) {
                        flow.mCells[At( row, column )].x = measured[At( row, isLeft ? column - reach : column + reach )].x;
                        break;
                    }
                }
            }
        }

        // The spline says how high the river stands: only what differs from place to place stays.
        for ( u32 row{}; row < rows; ++row ) {
            const auto reach{ static_cast<u32>( glm::max( 2.0f * mRows[row].mHalfWidth / scene::RiverCourse::kSpacing, 1.0f ) ) };
            const u32 first{ row > reach ? row - reach : 0 };
            const u32 last{ glm::min( row + reach, rows - 1 ) };
            f32 mean{};

            for ( u32 beside{ first }; beside <= last; ++beside ) {
                mean += means[beside] / static_cast<f32>( last - first + 1 );
            }

            const f32 toEnd{ glm::min( mRows[row].mDistance, length - mRows[row].mDistance ) };
            const f32 fade{ glm::smoothstep( 0.0f, glm::max( mJoinLength, 1.0f ), toEnd ) };
            const f32 limit{ kLargestOffset * mRows[row].mDepth };

            for ( u32 column{}; column < kColumns; ++column ) {
                auto &height{ flow.mCells[At( row, column )].x };
                height = glm::clamp( height - mean, -limit, limit ) * fade;
            }
        }

        return flow;
    }

    auto SimulateRiver( const scene::RiverCourse &course, const RiverGround &ground, const scene::RiverSettings &settings,
        const eastl::function<bool( f32 share )> &report ) -> eastl::optional<scene::RiverFlow> {
        if ( ground.mRows < 2 || ground.mRows != course.GetSections().size() ) {
            return eastl::nullopt;
        }

        RiverSolver solver{ course, ground, settings };
        const f32 time{ glm::clamp( kPasses * course.GetLength() / glm::max( settings.mSpeed, .2f ), kShortestTime, kLongestTime ) };
        f32 elapsed{};

        for ( u32 step{}; elapsed < time; ++step ) {
            const f32 seconds{ solver.Step() };
            elapsed += seconds;

            if ( elapsed > time * ( 1.0f - kAveragedShare ) ) {
                solver.Measure( seconds );
            }

            if ( step % kReportPeriod == 0 && !report( elapsed / time ) ) {
                return eastl::nullopt;
            }
        }

        return solver.GetFlow();
    }
}// namespace mikoto::editor
