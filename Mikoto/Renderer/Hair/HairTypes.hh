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

// GPU records of strand hair. base/Hair_Types.slang mirrors every struct and
// constant here; keep the two in step.

#ifndef MIKOTO_RENDERER_HAIR_HAIR_TYPES_HH
#define MIKOTO_RENDERER_HAIR_HAIR_TYPES_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::renderer {

    inline constexpr core::u32 kHairGroupSize{ 64 };

    /**
     * Self-shadowing: the strands' projected area splatted into a grid over each groom's box and
     * marched toward the light, a voxel form of deep opacity maps ( Yuksel and Keyser 2008 ).
     * The grid covers a box measured around the strands every frame ( HairDensity_Comp ), so its
     * cells follow the hair, not the reach the strands could have.
     */
    inline constexpr core::u32 kHairDensityResolution{ 64 };
    inline constexpr core::u32 kHairDensityCells{ kHairDensityResolution * kHairDensityResolution * kHairDensityResolution };

    // Each groom's block of the density buffer: the measured box ( header ), then the cells.
    inline constexpr core::u32 kHairDensityHeaderWords{ 8 };
    inline constexpr core::u32 kHairDensityWords{ kHairDensityHeaderWords + kHairDensityCells };

    /**
     * Density cells hold fixed-point projected area ( m^2 ): 2^24 units per square metre keeps a
     * 0.1 mm fibre's 1 cm segment ( 1e-6 m^2 ) at 16 units.
     */
    inline constexpr core::f32 kHairDensityScale{ 16777216.0f };

    /**
     * The model of traced strands' material records ( MeshMaterialInfo::mFlags.x ), past every
     * material::SurfaceModel ( SurfaceModelHair in base/PathTracing_Constants.slang ).
     */
    inline constexpr core::u32 kHairMaterialModel{ 9 };

    /**
     * Strides that spread a subset of a groom's strands over all of it ( raster LOD, traced
     * budgets ): primes, so for any count they do not divide, k stride mod n visits every strand
     * once.
     */
    inline constexpr core::u32 kHairStrandStrides[]{ 7919u, 104729u, 1299709u };

    /** The stride that picks @p drawn of @p count strands spread over the groom ( 1 for all ). */
    MKT_NODISCARD inline auto GetHairStrandStride( core::u32 count, core::u32 drawn ) -> core::u32 {
        if ( drawn >= count ) {
            return 1;
        }

        for ( const auto stride: kHairStrandStrides ) {
            if ( count % stride != 0 ) {
                return stride;
            }
        }

        return 1;
    }

    /** HairStrandRecord::mFrame of a strand that follows its groom's transform ( not skinned ). */
    inline constexpr core::u32 kHairNoFrame{ ~0u };

    /** HairGroomRecord::mMaterial of a groom that looks as its appearance says. */
    inline constexpr core::u32 kHairNoMaterial{ ~0u };

    // HairGroomRecord::mOptions.x flags.
    inline constexpr core::u32 kHairSimulateBit{ 1u << 0 };// guides are simulated; otherwise they follow the pose rigidly
    inline constexpr core::u32 kHairResetBit{ 1u << 1 };   // positions restart from the pose this frame

    /** Body capsules a groom collides with ( HairWorld::BuildCapsules ); keep in sync with Hair_Types.slang. */
    inline constexpr core::u32 kHairMaxCapsules{ 8 };

    /** A groom as shaders read it. */
    struct HairGroomRecord {
        // Placement.
        core::float4x4 mTransform{ 1.0f }; /**< groom space to world, relative to the world's origin */
        core::float4 mBoundsMinimum{};    /**< conservative world box for culling ( xyz ), w: unused */
        core::float4 mBoundsMaximum{};

        // Fibre optics.
        core::float4 mAbsorption{};       /**< sigma_a per unit fibre radius ( xyz ), w: eta */
        core::float4 mRoughness{};        /**< beta_m, beta_n, cuticle tilt alpha ( radians ), w: unused */

        // Forces.
        core::float4 mSimulation{};       /**< damping, local stiffness, global stiffness, gravity ( m/s^2 ) */
        core::float4 mCollision{};        /**< sphere centre ( world ) and radius; radius 0: none */
        core::float4 mWind{};             /**< wind velocity ( m/s ) at the groom, w: drag ( 1/s ) */
        core::float4 mStep{};             /**< step ( s ), step / previous step, time ( s ), unused */

        core::float4 mColor{};            /**< raster single-pass transmittance exp( -4 sigma_a ), w: unused */

        core::uint4 mLayout{};            /**< first strand, strand count, points per strand, first point */
        core::uint4 mOptions{};           // flags, constraint iterations, first word of the density block, capsule count
        core::uint4 mMaterial{ kHairNoMaterial, 0u, 0u, 0u }; /**< its row in HairStorage::eMaterials */
        /** Capsule c: end A ( xyz, world ) and radius ( w ) in [ 2 c ], end B in [ 2 c + 1 ]. */
        core::float4 mCapsules[kHairMaxCapsules * 2]{};
    };

    /** A card as shaders read it ( asset::GroomCard ). */
    struct HairCardRecord {
        core::u32 mStrand{}; /**< global index */
        core::uint3 mPadding{};
        core::float4 mPicture{};
    };

    /** A strand as shaders read it: its groom, its guide and how it is turned against it. */
    struct HairStrandRecord {
        core::u32 mGroom{};
        core::u32 mGuide{}; /**< global index of the strand that guides it ( a guide guides itself ) */
        core::u32 mFrame{ kHairNoFrame }; /**< its skinned root frame, or kHairNoFrame */
        core::f32 mLength{};
        core::float2 mRootUv{};
        core::f32 mRandom{};
        core::u32 mPadding{};
    };

}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_HAIR_HAIR_TYPES_HH
