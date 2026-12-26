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


#ifndef MIKOTO_ASSETS_FRACTURE_HH
#define MIKOTO_ASSETS_FRACTURE_HH

#include <EASTL/array.h>
#include <EASTL/numeric_limits.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::asset {

    inline constexpr core::u32 kMaxFractureLevels{ 4 };

    /** The material slot of the faces that only show once it is broken. */
    inline constexpr core::u32 kInsideMaterial{ eastl::numeric_limits<core::u32>::max() };

    /** The smallest piece something breaks into. */
    struct FracturePiece {
        core::float3 mCenter{};
        core::f32 mVolume{}; /**< cubic metres; mass follows from the density */

        // Its collision shape.
        core::u32 mFirstHull{};
        core::u32 mHullCount{};

        // What is drawn: one section per material.
        core::u32 mFirstSection{};
        core::u32 mSectionCount{};

        /** The larger piece it is a part of, for each level; the last level is the piece itself. */
        eastl::array<core::u32, kMaxFractureLevels> mClusters{};
    };

    /** What holds two pieces together. */
    struct FractureBond {
        core::uint2 mPieces{};
        core::float3 mCenter{};
        core::float3 mNormal{}; /**< from the first piece to the second */
        core::f32 mArea{};      /**< square metres; strength is per area */
    };

    /** Some points around a piece that collisions see. */
    struct FractureHull {
        core::u32 mFirstPoint{};
        core::u32 mPointCount{};
    };

    /** The triangles of a piece that share a material. */
    struct FractureSection {
        core::u32 mMaterial{}; /**< a slot, or kInsideMaterial */
        core::u32 mFirstVertex{};
        core::u32 mVertexCount{};
        core::u32 mFirstIndex{}; /**< indices count from the section's first vertex */
        core::u32 mIndexCount{};
    };

    struct FractureVertex {
        core::float3 mPosition{};
        core::float3 mNormal{};
        core::float2 mUv{};
    };

    /** A mesh that was cut into pieces beforehand ( `.mktfracture` ), in the space of its actor. */
    struct Fracture {
        static constexpr core::cstr kExtension{ ".mktfracture" };

        core::u32 mLevelCount{ 1 };
        core::u32 mMaterialCount{ 1 }; /**< slots outside */

        eastl::vector<FracturePiece> mPieces{};
        eastl::vector<FractureBond> mBonds{};
        eastl::vector<FractureHull> mHulls{};
        eastl::vector<core::float3> mPoints{};
        eastl::vector<FractureSection> mSections{};
        eastl::vector<FractureVertex> mVertices{};
        eastl::vector<core::u32> mIndices{};

        /** The names of the actors whose materials the slots stand for, one per line. */
        eastl::string mSlotNames{};

        /** How it was cut, so that the editor can cut it again. */
        eastl::string mRecipe{};

        /** The first level on which the two pieces of a bond are apart: 0 between the largest pieces. */
        MKT_NODISCARD auto GetBondLevel( const FractureBond &bond ) const -> core::u32;

        /** Whether every index points to something. */
        MKT_NODISCARD auto IsValid() const -> bool;

        /** @throws If the file can't be written. */
        auto Save( const filesystem::Path &path ) const -> void;

        /** Everybody who loads the same file gets the same one. Null if it is missing or damaged. */
        MKT_NODISCARD static auto Load( const filesystem::Path &path ) -> eastl::shared_ptr<const Fracture>;
    };
}// namespace mikoto::asset

#endif// MIKOTO_ASSETS_FRACTURE_HH
