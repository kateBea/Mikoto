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

#include <EASTL/algorithm.h>
#include <EASTL/numeric.h>
#include <EASTL/utility.h>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include <Core/Profiler.hh>

#include <Physics/Destruction/FractureGraph.hh>

namespace mikoto::physics {

    using namespace core;

    // How far the sides of a crack are pulled apart until nothing holds them, in metres. Times strength and area it is
    // the energy a bond takes.
    static constexpr f32 kCrackOpening{ 0.001f };

    // Energy the near bonds could not take goes on to the others, this often.
    static constexpr u32 kEnergyPasses{ 4 };

    // A hit reaches at least a bit past the nearest bond.
    static constexpr f32 kLeastReach{ 1.5f };

    // What is hit itself is held by bonds that may be out of reach. They get at least this share, 1 at the point:
    // whatever has the energy to go through does.
    static constexpr f32 kStruckShare{ 0.5f };

    static constexpr f32 kSmallestArea{ 1.0e-8f };

    auto GraphBond::GetToughness() const -> f32 {
        return mStrength * mArea * kCrackOpening;
    }

    FractureGraph::FractureGraph( eastl::shared_ptr<const asset::Fracture> fracture, const float3 &scale, const FractureStrength &strength )
        : mFracture{ eastl::move( fracture ) },
          mScale{ scale } {
        MKT_BEGIN_PROFILER();

        // A box that is stretched along its axes: a face grows by the two directions along it.
        const auto stretch{ glm::abs( mScale ) };
        const auto volumeScale{ stretch.x * stretch.y * stretch.z };
        const float3 faceScale{ stretch.y * stretch.z, stretch.x * stretch.z, stretch.x * stretch.y };

        for ( const auto &source: mFracture->mPieces ) {
            const auto volume{ source.mVolume * volumeScale };
            mPieces.push_back( {
                .mCenter = source.mCenter * mScale,
                .mVolume = volume,
                .mMass = volume * strength.mDensity,
                .mRadius = std::cbrt( volume * 3.0f / ( 4.0f * glm::pi<f32>() ) ),
            } );
        }

        for ( const auto &source: mFracture->mBonds ) {
            const auto face{ source.mNormal * glm::sign( mScale ) * faceScale * source.mArea };
            const auto area{ glm::length( face ) };
            mBonds.push_back( {
                .mPieces = source.mPieces,
                .mCenter = source.mCenter * mScale,
                .mNormal = area > kSmallestArea ? face / area : source.mNormal,
                .mArea = glm::max( area, kSmallestArea ),
                .mStrength = strength.mStrength * std::pow( glm::max( strength.mInner, 1.0f ), static_cast<f32>( mFracture->GetBondLevel( source ) ) ),
            } );
        }

        // Which bonds a piece has: counted, then filled in.
        mFirstBonds.assign( mPieces.size() + 1, 0 );

        for ( const auto &bond: mBonds ) {
            ++mFirstBonds[bond.mPieces.x + 1];
            ++mFirstBonds[bond.mPieces.y + 1];
        }

        eastl::partial_sum( mFirstBonds.begin(), mFirstBonds.end(), mFirstBonds.begin() );
        mPieceBonds.resize( mBonds.size() * 2 );
        auto next{ mFirstBonds };

        for ( u32 index{}; index < mBonds.size(); ++index ) {
            mPieceBonds[next[mBonds[index].mPieces.x]++] = index;
            mPieceBonds[next[mBonds[index].mPieces.y]++] = index;
        }

        // Everything is one island, whether or not bonds connect it: Split finds out.
        auto &whole{ mIslands.emplace_back() };
        whole.mPieces.resize( mPieces.size() );
        eastl::iota( whole.mPieces.begin(), whole.mPieces.end(), 0u );
        DescribeIsland( whole );
    }

    auto FractureGraph::GetBondsOf( const u32 piece ) const -> eastl::span<const u32> {
        return { mPieceBonds.data() + mFirstBonds[piece], mFirstBonds[piece + 1] - mFirstBonds[piece] };
    }

    auto FractureGraph::Hit( const u32 island, const float3 &point, f32 radius, f32 energy ) -> FractureHit {
        MKT_BEGIN_PROFILER();

        struct Reached {
            u32 mBond{};
            f32 mDistance{};
            f32 mWeight{};
        };

        eastl::vector<Reached> reached{};
        f32 nearest{ eastl::numeric_limits<f32>::max() };
        const auto struck{ FindNearestPiece( island, point ) };

        for ( const auto piece: mIslands[island].mPieces ) {
            for ( const auto index: GetBondsOf( piece ) ) {
                const auto &bond{ mBonds[index] };

                // Each bond once: from its first piece.
                if ( bond.mPieces.x != piece || bond.IsBroken() ) {
                    continue;
                }

                // To the edge of the bond, not to its middle.
                const auto distance{ glm::max( glm::distance( bond.mCenter, point ) - std::sqrt( bond.mArea ) * 0.5f, 0.0f ) };
                nearest = glm::min( nearest, distance );
                reached.push_back( { .mBond = index, .mDistance = distance } );
            }
        }

        radius = glm::max( radius, nearest * kLeastReach + eastl::numeric_limits<f32>::epsilon() );
        FractureHit result{};

        for ( auto &entry: reached ) {
            const auto &bond{ mBonds[entry.mBond] };
            const bool isStruck{ bond.mPieces.x == struck || bond.mPieces.y == struck };
            const auto share{ glm::max( 1.0f - entry.mDistance / radius, isStruck ? kStruckShare : 0.0f ) };
            entry.mWeight = share * share * bond.mArea;
        }

        reached.erase( eastl::remove_if( reached.begin(), reached.end(), []( const Reached &entry ) { return entry.mWeight <= 0.0f; } ), reached.end() );

        for ( u32 pass{}; pass < kEnergyPasses && energy > 0.0f && !reached.empty(); ++pass ) {
            f32 total{};

            for ( const auto &entry: reached ) {
                total += entry.mWeight;
            }

            if ( total <= 0.0f ) {
                break;
            }

            f32 spent{};

            for ( const auto &entry: reached ) {
                auto &bond{ mBonds[entry.mBond] };
                const auto offered{ energy * entry.mWeight / total };
                const auto needed{ bond.mHealth * bond.GetToughness() };

                if ( offered >= needed ) {
                    spent += needed;
                    ++result.mBroken;
                    BreakBond( entry.mBond );
                }
                else {
                    spent += offered;
                    bond.mHealth -= offered / bond.GetToughness();
                }
            }

            energy -= spent;
            result.mSpent += spent;
            const auto whole{ eastl::remove_if( reached.begin(), reached.end(), [this]( const Reached &entry ) { return mBonds[entry.mBond].IsBroken(); } ) };

            // Nothing broke: all of the energy is spent.
            if ( whole == reached.end() ) {
                break;
            }

            reached.erase( whole, reached.end() );
        }

        return result;
    }

    auto FractureGraph::BreakBond( const u32 bond ) -> void {
        if ( mBonds[bond].IsBroken() ) {
            return;
        }

        mBonds[bond].mHealth = 0.0f;
        mNewlyBroken.push_back( bond );
        mHasBroken = true;
        ++mIslands[mPieces[mBonds[bond].mPieces.x].mIsland].mRevision;
    }

    auto FractureGraph::TakeBroken() -> eastl::vector<u32> {
        return eastl::exchange( mNewlyBroken, {} );
    }

    auto FractureGraph::RemovePiece( const u32 piece ) -> void {
        auto &removed{ mPieces[piece] };

        if ( removed.mIsRemoved ) {
            return;
        }

        removed.mIsRemoved = true;

        for ( const auto bond: GetBondsOf( piece ) ) {
            BreakBond( bond );
        }

        auto &island{ mIslands[removed.mIsland] };
        island.mPieces.erase( eastl::remove( island.mPieces.begin(), island.mPieces.end(), piece ), island.mPieces.end() );
        DescribeIsland( island );
    }

    auto FractureGraph::SetAnchored( const u32 piece, const bool anchored ) -> void {
        mPieces[piece].mIsAnchored = anchored;
        DescribeIsland( mIslands[mPieces[piece].mIsland] );
    }

    auto FractureGraph::Split( const u32 island ) -> eastl::vector<u32> {
        MKT_BEGIN_PROFILER();

        const auto pieces{ mIslands[island].mPieces };
        eastl::vector<GraphIsland> parts{};
        eastl::vector<u32> open{};

        // Pieces that a part has already are marked by an island that doesn't exist.
        for ( const auto start: pieces ) {
            if ( mPieces[start].mIsland == kNone ) {
                continue;
            }

            auto &part{ parts.emplace_back() };
            mPieces[start].mIsland = kNone;
            open.push_back( start );

            while ( !open.empty() ) {
                const auto piece{ open.back() };
                open.pop_back();
                part.mPieces.push_back( piece );

                for ( const auto index: GetBondsOf( piece ) ) {
                    const auto &bond{ mBonds[index] };
                    const auto other{ bond.mPieces.x == piece ? bond.mPieces.y : bond.mPieces.x };

                    if ( !bond.IsBroken() && mPieces[other].mIsland != kNone ) {
                        mPieces[other].mIsland = kNone;
                        open.push_back( other );
                    }
                }
            }

            DescribeIsland( part );
        }

        const auto main{ eastl::max_element( parts.begin(), parts.end(), []( const GraphIsland &a, const GraphIsland &b ) {
            return a.mIsAnchored != b.mIsAnchored ? b.mIsAnchored : a.mVolume < b.mVolume;
        } ) };

        eastl::vector<u32> added{};

        for ( auto part{ parts.begin() }; part != parts.end(); ++part ) {
            auto number{ island };

            if ( part != main ) {
                number = static_cast<u32>( mIslands.size() );
                mIslands.emplace_back();
                added.push_back( number );
            }

            for ( const auto piece: part->mPieces ) {
                mPieces[piece].mIsland = number;
            }

            part->mRevision = mIslands[number].mRevision + 1;
            mIslands[number] = eastl::move( *part );
        }

        return added;
    }

    auto FractureGraph::FindNearestPiece( const u32 island, const float3 &point ) const -> u32 {
        u32 nearest{ kNone };
        f32 best{ eastl::numeric_limits<f32>::max() };

        for ( const auto index: mIslands[island].mPieces ) {
            const auto &piece{ mPieces[index] };
            const auto distance{ glm::distance( piece.mCenter, point ) - piece.mRadius };

            if ( distance < best ) {
                best = distance;
                nearest = index;
            }
        }

        return nearest;
    }

    auto FractureGraph::DescribeIsland( GraphIsland &island ) const -> void {
        ++island.mRevision;
        island.mVolume = 0.0f;
        island.mMass = 0.0f;
        island.mCenter = {};
        island.mIsAnchored = false;

        for ( const auto index: island.mPieces ) {
            const auto &piece{ mPieces[index] };
            island.mVolume += piece.mVolume;
            island.mMass += piece.mMass;
            island.mCenter += piece.mCenter * piece.mMass;
            island.mIsAnchored = island.mIsAnchored || piece.mIsAnchored;
        }

        island.mCenter /= glm::max( island.mMass, eastl::numeric_limits<f32>::epsilon() );
    }
}// namespace mikoto::physics
