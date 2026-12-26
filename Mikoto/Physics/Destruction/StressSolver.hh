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


#ifndef MIKOTO_PHYSICS_DESTRUCTION_STRESS_SOLVER_HH
#define MIKOTO_PHYSICS_DESTRUCTION_STRESS_SOLVER_HH

#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Physics/Destruction/FractureGraph.hh>

namespace mikoto::physics {

    /** Something that presses on a piece during a step. */
    struct FractureLoad {
        core::u32 mPiece{};
        core::float3 mPoint{};
        core::float3 mImpulse{}; /**< newton seconds */
    };

    /** What a bond bears. */
    struct BondStress {
        core::float3 mForce{};  /**< newtons on the second piece */
        core::float3 mTorque{}; /**< newton metres on the second piece */
        core::f32 mShare{};     /**< of what it can bear; above 1 it breaks */
    };

    /**
     * Finds how weight and pressure travel through the bonds of an island to its anchors: the impulses that keep every
     * piece where its neighbours hold it. A conjugate gradient, a bit of it per step: a large island takes some steps
     * until its bonds feel the whole load, and one that rests costs nothing.
     */
    class StressSolver final {
    public:
        explicit StressSolver( FractureGraph &graph );

        /**
         * Goes on with the answer for these loads, or for the ones of an earlier step until that is found.
         * @param gravity Metres per second squared, along the axes of the actor.
         * @param step Seconds that the loads act.
         * @return Whether it is found. Until then the bonds bear less than they will.
         */
        auto Solve( core::u32 island, const core::float3 &gravity, eastl::span<const FractureLoad> loads, core::f32 step ) -> bool;

        /**
         * Breaks the bonds of an island that bear too much, the worst first: what they carried goes to others then.
         * @return How many.
         */
        auto BreakOverloaded( core::u32 island ) -> core::u32;

        MKT_NODISCARD auto GetStress( core::u32 bond ) const -> const BondStress & { return mStress[bond]; }

    private:
        // A force and a turning force, or a speed and a turning speed.
        struct Twist {
            core::float3 mLinear{};
            core::float3 mAngular{};
        };

        /** A bond as the solver sees it. */
        struct Link {
            core::u32 mBond{};
            core::uint2 mBodies{};
            core::float3 mArmA{};
            core::float3 mArmB{};
            core::float2 mCompliance{}; /**< linear, angular */
            core::float2 mInverseDiagonal{};
        };

        struct Body {
            core::f32 mInverseMass{};
            core::f32 mInverseInertia{};
        };

        /** The loads on an island, and how far the search for its impulses got. */
        struct Problem {
            core::u32 mRevision{}; /**< of the island; 0 is none */
            eastl::vector<Body> mBodies{};
            eastl::vector<Link> mLinks{};
            eastl::vector<Twist> mFree{}; /**< the speeds of the pieces if nothing held them */

            eastl::vector<Twist> mSolution{};
            eastl::vector<Twist> mResidual{};
            eastl::vector<Twist> mDirection{};
            core::f64 mLeft{};
            core::f64 mGoal{};

            MKT_NODISCARD auto IsSolved() const -> bool { return mLeft <= mGoal; }
        };

        /** The bodies and links of an island as it is now. */
        auto Prepare( core::u32 island, Problem &problem ) -> void;

        /** Starts from the impulses of before. */
        auto Start( Problem &problem ) -> void;

        auto Iterate( Problem &problem ) -> void;
        auto Measure( const Problem &problem, core::f32 step ) -> void;

        /** What impulses do to the speeds between the bodies of each link. */
        auto Multiply( const Problem &problem, const eastl::vector<Twist> &impulses, eastl::vector<Twist> &result ) -> void;

        MKT_NODISCARD static auto GetSlip( const Link &link, const Twist &a, const Twist &b ) -> Twist;

        /** Squared, each part against what is usual for its link. */
        MKT_NODISCARD static auto GetSize( const Problem &problem, const eastl::vector<Twist> &slips ) -> core::f64;

    private:
        FractureGraph &mGraph;
        eastl::vector<BondStress> mStress{};
        eastl::vector<Twist> mImpulses{}; /**< by bond, of the last answer */
        eastl::vector<Problem> mProblems{}; /**< by island */

        // Work space.
        eastl::vector<core::u32> mBodyOf{}; /**< by piece */
        eastl::vector<Twist> mSpeeds{};
        eastl::vector<Twist> mProduct{};
    };
}// namespace mikoto::physics

#endif// MIKOTO_PHYSICS_DESTRUCTION_STRESS_SOLVER_HH
