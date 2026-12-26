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


#ifndef MIKOTO_EDITOR_FRACTURE_RECIPE_HH
#define MIKOTO_EDITOR_FRACTURE_RECIPE_HH

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::editor {

    /** How something is cut into pieces. */
    enum class FracturePattern : core::u8 {
        eEven,     /**< pieces of about the same size: stone, concrete */
        eClusters, /**< small pieces in some places, large ones between */
        eLine,     /**< small pieces along a line */
        eImpact,   /**< rings and spokes around a point: glass */
        eSlices,   /**< flat cuts along the axes: planks, slabs */
        eBricks,   /**< rows that are shifted against each other */
        ePicture,  /**< the areas that lines in a picture enclose */
        eCount
    };

    /** One round of cuts. Sizes and places are in metres along the axes of the actor. */
    struct FractureCut {
        FracturePattern mPattern{ FracturePattern::eEven };

        core::u32 mPieces{ 24 };                /**< even: how many; clusters and line: how many in each, or along it */
        core::u32 mClusters{ 4 };
        core::f32 mRadius{ 0.5f };              /**< of a cluster, around the line, of the impact */
        core::float3 mStretch{ 1.0f };          /**< splinters: pieces that are longer along an axis */

        // Line and impact.
        core::float3 mPoint{};
        core::float3 mEnd{ 0.0f, 1.0f, 0.0f };
        core::float3 mNormal{ 0.0f, 0.0f, 1.0f };
        core::u32 mRings{ 5 };
        core::u32 mSpokes{ 11 };

        core::uint3 mSlices{ 0, 3, 0 };         /**< cuts across each axis */
        core::float3 mBrick{ 0.25f, 0.08f, 0.12f }; /**< length, height and depth */
        core::f32 mUnevenness{ 0.2f };          /**< 0 to 1 */

        filesystem::Path mPicture{};            /**< seen against the normal */
        core::f32 mPictureSize{};               /**< metres; 0 covers everything */

        // Which pieces of the round before are cut.
        core::f32 mSmallest{};                  /**< cubic metres */
        core::float3 mCenter{};
        core::f32 mReach{};                     /**< from the center; 0 is everywhere */
    };

    /** Everything a cut mesh comes from, besides the mesh. */
    struct FractureRecipe {
        eastl::vector<FractureCut> mCuts{ FractureCut{} };

        bool mIsByPart{};              /**< parts that don't touch each other in the mesh are pieces from the start */
        core::f32 mThickness{};        /**< metres; makes an open surface solid */
        core::u32 mSeed{ 1 };

        core::f32 mRoughness{};        /**< metres that broken faces go up and down */
        core::f32 mRoughnessSize{ 0.15f }; /**< metres from one bump to the next */
        core::f32 mInsideScale{ 1.0f }; /**< pictures of the inside material per metre */

        core::f32 mMergeBelow{};       /**< cubic metres: smaller pieces join a neighbour */
        core::u32 mMostHulls{ 1 };     /**< collision shapes per piece; more follow hollow pieces */

        MKT_NODISCARD auto ToText() const -> eastl::string;

        /** Values that are missing keep their defaults. */
        MKT_NODISCARD static auto FromText( const eastl::string &text ) -> FractureRecipe;
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_FRACTURE_RECIPE_HH
