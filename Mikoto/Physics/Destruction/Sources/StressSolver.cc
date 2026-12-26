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

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include <Core/Profiler.hh>

#include <Physics/Destruction/StressSolver.hh>

namespace mikoto::physics {

    using namespace core;

    // Bonds give way by this share of what moves their pieces, larger ones less: it decides how several bonds side by
    // side share a load, and is too little to be seen in the result.
    static constexpr f32 kSoftness{ 1.0e-6f };

    // What is left over, against what there was to do.
    static constexpr f64 kGoodEnough{ 1.0e-3 };

    // Loads that differ by less than this share are the same: what rests on something trembles.
    static constexpr f64 kSameLoads{ 0.02 };

    // The work of a step, in links times iterations: about a tenth of a millisecond.
    static constexpr usize kWorkPerStep{ 6'000 };
    static constexpr usize kLeastIterations{ 4 };

    // Stone, concrete and glass bear far more pressure than pull.
    static constexpr f32 kPressureStrength{ 10.0f };

    // A square face: its edge bears 6 M / a^3 when it is bent, and its sides 4.8 T / a^3 when it is twisted.
    static constexpr f32 kBending{ 6.0f };
    static constexpr f32 kTwisting{ 4.8f };

    // Bonds within this share of the worst one break with it.
    static constexpr f32 kBreakTogether{ 0.6f };

    // The inertia of a ball: 2/5 m r^2. Pieces are rarely round, so a bit more.
    static constexpr f32 kInertia{ 0.6f };

    StressSolver::StressSolver( FractureGraph &graph )
        : mGraph{ graph } {
        mStress.resize( graph.GetBonds().size() );
        mImpulses.resize( graph.GetBonds().size() );
        mBodyOf.resize( graph.GetPieces().size() );
    }

    auto StressSolver::GetSlip( const Link &link, const Twist &a, const Twist &b ) -> Twist {
        return {
            .mLinear = b.mLinear + glm::cross( b.mAngular, link.mArmB ) - a.mLinear - glm::cross( a.mAngular, link.mArmA ),
            .mAngular = b.mAngular - a.mAngular,
        };
    }

    auto StressSolver::Prepare( const u32 island, Problem &problem ) -> void {
        const auto pieces{ mGraph.GetPieces() };
        const auto bonds{ mGraph.GetBonds() };
        const auto &members{ mGraph.GetIslands()[island].mPieces };
        auto &bodies{ problem.mBodies };
        auto &links{ problem.mLinks };

        bodies.clear();
        links.clear();
        f32 areas{};

        for ( const auto index: members ) {
            const auto &piece{ pieces[index] };
            const auto inertia{ kInertia * piece.mMass * piece.mRadius * piece.mRadius };
            mBodyOf[index] = static_cast<u32>( bodies.size() );
            bodies.push_back( piece.mIsAnchored ? Body{} : Body{ .mInverseMass = 1.0f / piece.mMass, .mInverseInertia = 1.0f / inertia } );

            for ( const auto bond: mGraph.GetBondsOf( index ) ) {
                const auto &source{ bonds[bond] };

                if ( source.mPieces.x == index && !source.IsBroken() && !( piece.mIsAnchored && pieces[source.mPieces.y].mIsAnchored ) ) {
                    links.push_back( { .mBond = bond } );
                    areas += source.mArea;
                }
            }
        }

        const auto usualArea{ areas / glm::max( static_cast<f32>( links.size() ), 1.0f ) };

        for ( auto &link: links ) {
            const auto &source{ bonds[link.mBond] };
            link.mBodies = { mBodyOf[source.mPieces.x], mBodyOf[source.mPieces.y] };
            link.mArmA = source.mCenter - pieces[source.mPieces.x].mCenter;
            link.mArmB = source.mCenter - pieces[source.mPieces.y].mCenter;

            const auto &a{ bodies[link.mBodies.x] };
            const auto &b{ bodies[link.mBodies.y] };
            constexpr f32 kAverageLever{ 2.0f / 3.0f };
            const auto angular{ a.mInverseInertia + b.mInverseInertia };
            const auto linear{ a.mInverseMass + b.mInverseMass +
                               ( a.mInverseInertia * glm::dot( link.mArmA, link.mArmA ) + b.mInverseInertia * glm::dot( link.mArmB, link.mArmB ) ) * kAverageLever };
            const auto thinness{ usualArea / source.mArea };
            link.mCompliance = float2{ linear * thinness, angular * thinness * thinness } * kSoftness;
            link.mInverseDiagonal = 1.0f / ( float2{ linear, angular } + link.mCompliance );
        }
    }

    auto StressSolver::Multiply( const Problem &problem, const eastl::vector<Twist> &impulses, eastl::vector<Twist> &result ) -> void {
        const auto &links{ problem.mLinks };
        mSpeeds.assign( problem.mBodies.size(), Twist{} );
        result.resize( links.size() );

        for ( usize index{}; index < links.size(); ++index ) {
            const auto &link{ links[index] };
            const auto &impulse{ impulses[index] };
            auto &a{ mSpeeds[link.mBodies.x] };
            auto &b{ mSpeeds[link.mBodies.y] };
            a.mLinear -= impulse.mLinear;
            a.mAngular -= glm::cross( link.mArmA, impulse.mLinear ) + impulse.mAngular;
            b.mLinear += impulse.mLinear;
            b.mAngular += glm::cross( link.mArmB, impulse.mLinear ) + impulse.mAngular;
        }

        for ( usize index{}; index < mSpeeds.size(); ++index ) {
            mSpeeds[index].mLinear *= problem.mBodies[index].mInverseMass;
            mSpeeds[index].mAngular *= problem.mBodies[index].mInverseInertia;
        }

        for ( usize index{}; index < links.size(); ++index ) {
            const auto &link{ links[index] };
            result[index] = GetSlip( link, mSpeeds[link.mBodies.x], mSpeeds[link.mBodies.y] );
            result[index].mLinear += impulses[index].mLinear * link.mCompliance.x;
            result[index].mAngular += impulses[index].mAngular * link.mCompliance.y;
        }
    }

    auto StressSolver::GetSize( const Problem &problem, const eastl::vector<Twist> &slips ) -> f64 {
        f64 size{};

        for ( usize index{}; index < slips.size(); ++index ) {
            const auto &scale{ problem.mLinks[index].mInverseDiagonal };
            const auto &slip{ slips[index] };
            size += f64{ glm::dot( slip.mLinear, slip.mLinear ) * scale.x } + f64{ glm::dot( slip.mAngular, slip.mAngular ) * scale.y };
        }

        return size;
    }

    auto StressSolver::Solve( const u32 island, const float3 &gravity, const eastl::span<const FractureLoad> loads, const f32 step ) -> bool {
        MKT_BEGIN_PROFILER();

        mProblems.resize( mGraph.GetIslands().size() );
        auto &problem{ mProblems[island] };
        const auto revision{ mGraph.GetIslands()[island].mRevision };

        if ( problem.mRevision != revision || problem.IsSolved() ) {
            if ( problem.mRevision != revision ) {
                Prepare( island, problem );
                problem.mFree.clear();
            }

            // How the pieces would move if nothing held them.
            eastl::vector<Twist> free( problem.mBodies.size() );
            f64 change{};
            f64 whole{};

            for ( usize index{}; index < free.size(); ++index ) {
                free[index].mLinear = problem.mBodies[index].mInverseMass > 0.0f ? gravity * step : float3{};
            }

            for ( const auto &load: loads ) {
                const auto &piece{ mGraph.GetPieces()[load.mPiece] };

                if ( piece.mIsland == island ) {
                    const auto body{ mBodyOf[load.mPiece] };
                    free[body].mLinear += load.mImpulse * problem.mBodies[body].mInverseMass;
                    free[body].mAngular += glm::cross( load.mPoint - piece.mCenter, load.mImpulse ) * problem.mBodies[body].mInverseInertia;
                }
            }

            for ( usize index{}; index < problem.mFree.size(); ++index ) {
                const auto linear{ free[index].mLinear - problem.mFree[index].mLinear };
                const auto angular{ free[index].mAngular - problem.mFree[index].mAngular };
                change += f64{ glm::dot( linear, linear ) + glm::dot( angular, angular ) };
                whole += f64{ glm::dot( free[index].mLinear, free[index].mLinear ) + glm::dot( free[index].mAngular, free[index].mAngular ) };
            }

            // The same as what is solved already.
            if ( problem.mRevision == revision && change <= whole * kSameLoads * kSameLoads ) {
                Measure( problem, step );// hits may have weakened the bonds
                return true;
            }

            problem.mRevision = revision;
            problem.mFree = eastl::move( free );
            Start( problem );
        }

        Iterate( problem );
        Measure( problem, step );
        return problem.IsSolved();
    }

    // Preconditioned conjugate gradient: https://en.wikipedia.org/wiki/Conjugate_gradient_method
    auto StressSolver::Start( Problem &problem ) -> void {
        const auto count{ problem.mLinks.size() };
        problem.mSolution.resize( count );
        problem.mResidual.resize( count );
        problem.mDirection.resize( count );
        eastl::vector<Twist> slips( count );

        for ( usize index{}; index < count; ++index ) {
            const auto &link{ problem.mLinks[index] };
            problem.mSolution[index] = mImpulses[link.mBond];
            slips[index] = GetSlip( link, problem.mFree[link.mBodies.x], problem.mFree[link.mBodies.y] );
        }

        Multiply( problem, problem.mSolution, mProduct );

        for ( usize index{}; index < count; ++index ) {
            const auto &scale{ problem.mLinks[index].mInverseDiagonal };
            auto &residual{ problem.mResidual[index] };
            residual = {
                .mLinear = -slips[index].mLinear - mProduct[index].mLinear,
                .mAngular = -slips[index].mAngular - mProduct[index].mAngular,
            };
            problem.mDirection[index] = { .mLinear = residual.mLinear * scale.x, .mAngular = residual.mAngular * scale.y };
        }

        problem.mLeft = GetSize( problem, problem.mResidual );
        problem.mGoal = GetSize( problem, slips ) * kGoodEnough * kGoodEnough;
    }

    auto StressSolver::Iterate( Problem &problem ) -> void {
        const auto count{ problem.mLinks.size() };

        if ( count == 0 ) {
            return;
        }

        const auto iterations{ glm::max( kWorkPerStep / count, kLeastIterations ) };

        for ( usize iteration{}; iteration < iterations && !problem.IsSolved(); ++iteration ) {
            Multiply( problem, problem.mDirection, mProduct );
            f64 curvature{};

            for ( usize index{}; index < count; ++index ) {
                const auto &direction{ problem.mDirection[index] };
                curvature += f64{ glm::dot( direction.mLinear, mProduct[index].mLinear ) } + f64{ glm::dot( direction.mAngular, mProduct[index].mAngular ) };
            }

            // As exact as it gets.
            if ( curvature <= 0.0 ) {
                problem.mLeft = 0.0;
                return;
            }

            const auto advance{ static_cast<f32>( problem.mLeft / curvature ) };

            for ( usize index{}; index < count; ++index ) {
                problem.mSolution[index].mLinear += problem.mDirection[index].mLinear * advance;
                problem.mSolution[index].mAngular += problem.mDirection[index].mAngular * advance;
                problem.mResidual[index].mLinear -= mProduct[index].mLinear * advance;
                problem.mResidual[index].mAngular -= mProduct[index].mAngular * advance;
            }

            const auto left{ GetSize( problem, problem.mResidual ) };
            const auto keep{ static_cast<f32>( left / problem.mLeft ) };
            problem.mLeft = left;

            for ( usize index{}; index < count; ++index ) {
                const auto &scale{ problem.mLinks[index].mInverseDiagonal };
                auto &direction{ problem.mDirection[index] };
                direction.mLinear = problem.mResidual[index].mLinear * scale.x + direction.mLinear * keep;
                direction.mAngular = problem.mResidual[index].mAngular * scale.y + direction.mAngular * keep;
            }
        }
    }

    auto StressSolver::Measure( const Problem &problem, const f32 step ) -> void {
        for ( usize index{}; index < problem.mLinks.size(); ++index ) {
            const auto number{ problem.mLinks[index].mBond };
            const auto &bond{ mGraph.GetBonds()[number] };
            auto &stress{ mStress[number] };
            mImpulses[number] = problem.mSolution[index];
            stress.mForce = problem.mSolution[index].mLinear / step;
            stress.mTorque = problem.mSolution[index].mAngular / step;

            // The bond pulls the second piece back: against the normal when they are pulled apart.
            const auto pull{ -glm::dot( stress.mForce, bond.mNormal ) };
            const auto twist{ glm::dot( stress.mTorque, bond.mNormal ) };
            const auto slide{ glm::length( stress.mForce + bond.mNormal * pull ) };
            const auto bend{ glm::length( stress.mTorque - bond.mNormal * twist ) };
            const auto side{ std::sqrt( bond.mArea ) };
            const auto section{ side * side * side };
            const auto bending{ kBending * bend / section };
            const auto pulled{ pull / bond.mArea + bending };
            const auto pressed{ -pull / bond.mArea + bending };
            const auto sheared{ slide / bond.mArea + kTwisting * std::abs( twist ) / section };
            stress.mShare = glm::max( glm::max( pulled, pressed / kPressureStrength ), sheared ) / ( bond.mStrength * bond.mHealth );
        }
    }

    auto StressSolver::BreakOverloaded( const u32 island ) -> u32 {
        f32 worst{ 1.0f };

        for ( const auto piece: mGraph.GetIslands()[island].mPieces ) {
            for ( const auto bond: mGraph.GetBondsOf( piece ) ) {
                if ( !mGraph.GetBonds()[bond].IsBroken() ) {
                    worst = glm::max( worst, mStress[bond].mShare );
                }
            }
        }

        if ( worst <= 1.0f ) {
            return 0;
        }

        u32 broken{};

        for ( const auto piece: mGraph.GetIslands()[island].mPieces ) {
            for ( const auto bond: mGraph.GetBondsOf( piece ) ) {
                if ( !mGraph.GetBonds()[bond].IsBroken() && mStress[bond].mShare > glm::max( worst * kBreakTogether, 1.0f ) ) {
                    mGraph.BreakBond( bond );
                    mImpulses[bond] = {};
                    mStress[bond] = {};
                    ++broken;
                }
            }
        }

        return broken;
    }
}// namespace mikoto::physics
