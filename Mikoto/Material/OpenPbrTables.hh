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

#ifndef MIKOTO_MATERIAL_OPEN_PBR_TABLES_HH
#define MIKOTO_MATERIAL_OPEN_PBR_TABLES_HH

#include <EASTL/array.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::material {

    /**
     * OpenPBR's precomputed tables, in the order of Adobe's LUT ids ( openpbr_data_constants.h ).
     * "Energy complement" is 1 − E: the energy a single-scattering GGX lobe loses at a
     * view angle, which multiple-scattering compensation and albedo-scaling layering give back
     * ( Kulla and Conty 2017; Turquin 2019 ). The fuzz table holds Zeltner et al.'s LTC fit.
     */
    enum class OpenPbrTable : core::u32 {
        eIdealDielectricEnergyComplement,       /**< 3D: IOR, roughness, cos θ */
        eIdealDielectricAverageEnergyComplement, /**< 2D: IOR, roughness */
        eIdealDielectricReflectionRatio,        /**< 2D: IOR, roughness */
        eOpaqueDielectricEnergyComplement,      /**< 3D: IOR, roughness, cos θ */
        eOpaqueDielectricAverageEnergyComplement, /**< 2D: IOR, roughness */
        eIdealMetalEnergyComplement,            /**< 2D: roughness, cos θ */
        eIdealMetalAverageEnergyComplement,     /**< 1D: roughness */
        eFuzzLtc,                               /**< 2D: roughness, cos θ; three coefficients */

        eCount,
    };

    inline constexpr core::u32 kOpenPbrTableCount{ static_cast<core::u32>( OpenPbrTable::eCount ) };

    /** Entries per axis of every table. */
    inline constexpr core::u32 kOpenPbrTableSize{ 32 };

    /** Where the converted tables live, under the working directory's resources. */
    inline constexpr core::cstr kOpenPbrTablesPath{ "Resources/OpenPBR/OpenPbrTables.bin" };

    /** One table's shape: entries along each axis, contiguous axis first, and floats per entry. */
    struct OpenPbrTableShape {
        core::u32 mWidth{};
        core::u32 mHeight{};
        core::u32 mDepth{};
        core::u32 mChannels{};
        core::usize mOffset{}; /**< in floats, into OpenPbrTables::mValues */

        MKT_NODISCARD auto GetValueCount() const -> core::usize {
            return core::usize{ mWidth } * mHeight * mDepth * mChannels;
        }
    };

    /** Every table's values as floats, as the renderer uploads them and the editor plots them. */
    struct OpenPbrTables {
        eastl::array<OpenPbrTableShape, kOpenPbrTableCount> mShapes{};
        eastl::vector<core::f32> mValues{};

        MKT_NODISCARD auto GetShape( OpenPbrTable table ) const -> const OpenPbrTableShape & {
            return mShapes[static_cast<core::u32>( table )];
        }

        MKT_NODISCARD auto GetValues( OpenPbrTable table ) const -> eastl::span<const core::f32> {
            const auto &shape{ GetShape( table ) };
            return { mValues.data() + shape.mOffset, shape.GetValueCount() };
        }
    };

    /**
     * Reads OpenPbrTables.bin: Adobe openpbr-bsdf's tables ( Apache-2.0, see Licenses/openpbr-bsdf.txt )
     * converted to floats. The file is a header ( magic, version, table count ), one shape per table
     * ( width, height, depth, channels ) and the values, all little-endian.
     * @throws RuntimeException When the file is missing or doesn't hold the eight tables expected.
     */
    MKT_NODISCARD auto LoadOpenPbrTables( const filesystem::Path &path = filesystem::Path{ kOpenPbrTablesPath } ) -> OpenPbrTables;

    /**
     * The metal table's energy complement 1 − E( μ ) at a roughness and view cosine, interpolated
     * as the shaders do; for plots and checks on the CPU.
     */
    MKT_NODISCARD auto LookUpMetalEnergyComplement( const OpenPbrTables &tables, core::f32 roughness, core::f32 cosTheta ) -> core::f32;

    /** The opaque dielectric table's energy complement at an IOR, roughness and view cosine. */
    MKT_NODISCARD auto LookUpOpaqueDielectricEnergyComplement( const OpenPbrTables &tables, core::f32 ior, core::f32 roughness, core::f32 cosTheta ) -> core::f32;
}// namespace mikoto::material

#endif// MIKOTO_MATERIAL_OPEN_PBR_TABLES_HH
