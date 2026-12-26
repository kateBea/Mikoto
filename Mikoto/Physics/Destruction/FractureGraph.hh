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


#ifndef MIKOTO_PHYSICS_DESTRUCTION_FRACTURE_GRAPH_HH
#define MIKOTO_PHYSICS_DESTRUCTION_FRACTURE_GRAPH_HH

#include <EASTL/numeric_limits.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Assets/Fracture.hh>

namespace mikoto::physics {

    /** What something breakable is made of. */
    struct FractureStrength {
        core::f32 mDensity{ 2400.0f }; /**< kilograms per cubic metre */
        core::f32 mStrength{ 2.0e6f }; /**< pascals a bond bears when it is pulled or sheared */
        core::f32 mInner{ 2.0f };      /**< how much stronger the bonds of each further level are */

        MKT_NODISCARD auto operator==( const FractureStrength & ) const -> bool = default;
    };

    /** A piece as it is in the world: metres, along the axes of its actor. */
    struct GraphPiece {
        core::float3 mCenter{};
        core::f32 mVolume{};
        core::f32 mMass{};
        core::f32 mRadius{};  /**< of a ball of the same volume */
        core::u32 mIsland{};
        bool mIsRemoved{};
        bool mIsAnchored{};
    };

    /** A bond as it is in the world. */
    struct GraphBond {
        core::uint2 mPieces{};
        core::float3 mCenter{};
        core::float3 mNormal{};
        core::f32 mArea{};
        core::f32 mStrength{}; /**< pascals */
        core::f32 mHealth{ 1.0f }; /**< what hits left of it; 0 is broken */

        MKT_NODISCARD auto IsBroken() const -> bool { return mHealth <= 0.0f; }

        /** Joules that break it when it is whole. */
        MKT_NODISCARD auto GetToughness() const -> core::f32;
    };

    /** Pieces that hold together. */
    struct GraphIsland {
        eastl::vector<core::u32> mPieces{};
        core::f32 mVolume{};
        core::f32 mMass{};
        core::float3 mCenter{}; /**< of mass */
        core::u32 mRevision{}; /**< changes with its pieces, bonds and anchors */
        bool mIsAnchored{};

        MKT_NODISCARD auto IsEmpty() const -> bool { return mPieces.empty(); }
    };

    /** What a hit did. */
    struct FractureHit {
        core::f32 mSpent{}; /**< joules the bonds took */
        core::u32 mBroken{}; /**< bonds */
    };

    /**
     * Pieces, the bonds between them, and the islands that hold together. It knows nothing of bodies or of the scene:
     * the scene bridge gives every island a body.
     */
    class FractureGraph final {
    public:
        static constexpr core::u32 kNone{ eastl::numeric_limits<core::u32>::max() };

        FractureGraph( eastl::shared_ptr<const asset::Fracture> fracture, const core::float3 &scale, const FractureStrength &strength );

        /** Spends energy on the bonds of an island around a point, the near ones first. */
        auto Hit( core::u32 island, const core::float3 &point, core::f32 radius, core::f32 energy ) -> FractureHit;

        auto BreakBond( core::u32 bond ) -> void;

        /** Takes a piece out, and with it its bonds. */
        auto RemovePiece( core::u32 piece ) -> void;

        auto SetAnchored( core::u32 piece, bool anchored ) -> void;

        /**
         * Finds what an island fell apart into. The largest part keeps the island's number, or the largest one that is
         * anchored.
         * @return The new islands; none if it still holds.
         */
        auto Split( core::u32 island ) -> eastl::vector<core::u32>;

        /** The piece of an island whose middle is nearest to a point, or kNone. */
        MKT_NODISCARD auto FindNearestPiece( core::u32 island, const core::float3 &point ) const -> core::u32;

        MKT_NODISCARD auto GetFracture() const -> const asset::Fracture & { return *mFracture; }
        MKT_NODISCARD auto GetScale() const -> const core::float3 & { return mScale; }

        MKT_NODISCARD auto GetPieces() const -> eastl::span<const GraphPiece> { return mPieces; }
        MKT_NODISCARD auto GetBonds() const -> eastl::span<const GraphBond> { return mBonds; }
        MKT_NODISCARD auto GetIslands() const -> eastl::span<const GraphIsland> { return mIslands; }

        /** The bonds of a piece, the broken ones too. */
        MKT_NODISCARD auto GetBondsOf( core::u32 piece ) const -> eastl::span<const core::u32>;

        /** The bonds that broke since the last call. */
        MKT_NODISCARD auto TakeBroken() -> eastl::vector<core::u32>;

        MKT_NODISCARD auto HasBrokenBonds() const -> bool { return mHasBroken; }

    private:
        auto DescribeIsland( GraphIsland &island ) const -> void;

    private:
        eastl::shared_ptr<const asset::Fracture> mFracture{};
        core::float3 mScale{ 1.0f };

        eastl::vector<GraphPiece> mPieces{};
        eastl::vector<GraphBond> mBonds{};
        eastl::vector<GraphIsland> mIslands{};
        eastl::vector<core::u32> mNewlyBroken{};
        bool mHasBroken{};

        // The bonds of each piece, one after the other.
        eastl::vector<core::u32> mFirstBonds{};
        eastl::vector<core::u32> mPieceBonds{};
    };
}// namespace mikoto::physics

#endif// MIKOTO_PHYSICS_DESTRUCTION_FRACTURE_GRAPH_HH
