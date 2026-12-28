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

#ifndef MIKOTO_EDITOR_APPLICATION_FACE_SHADOW_MAP_HH
#define MIKOTO_EDITOR_APPLICATION_FACE_SHADOW_MAP_HH

#include <EASTL/array.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Application/ParallelRows.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::editor {

    /** Where the light stands in a picture of the face from the front, and the channel of the map that knows about it. */
    enum class FaceLightSide : core::u32 {
        eRight, /**< the character's left: red */
        eLeft,  /**< green */

        eCount,
    };

    inline constexpr core::usize kFaceLightSides{ static_cast<core::usize>( FaceLightSide::eCount ) };

    /** What each texel of a face's texture shows. Places are in the head's space: X to its left, Y up, Z where it looks. */
    struct FaceTexels {
        core::u32 mSize{};

        eastl::vector<core::ubyte> mIsCovered{};
        eastl::vector<core::float3> mPlaces{};
        eastl::vector<core::u32> mNearest{}; /**< the covered texel nearest to each: itself if it is one */
        eastl::vector<core::u32> mMirrored{}; /**< the texel that shows the same spot on the other half of the face */

        /** Both halves of the face are the same part of the texture, so no map can tell them apart. */
        bool mSharesHalves{};
    };

    /**
     * A face shadow map while it is painted. The light goes around the head from the front to the back and stops at a few
     * angles. For every texel this holds at how many of them, from the front on, it is lit: so a spot that went dark
     * stays dark, whatever is painted.
     */
    class FaceShadowMap final {
    public:
        // [Constants]
        static constexpr core::u32 kMostAngles{ 24 };

        // [Types]
        /** What painting does: shade or light, at one angle or at all of them. */
        struct Stroke {
            FaceLightSide mSide{};
            core::u32 mAngle{};
            bool mIsLight{};
            bool mIsForAllAngles{};
        };

    public:
        FaceShadowMap() = default;

        /** Lit like a ball ( GetBallAngle ). */
        FaceShadowMap( const FaceTexels &texels, core::u32 angles );

        /** @param isPainted Called for each texel, from several threads. */
        template<typename Select>
        auto Paint( const Stroke &stroke, const FaceTexels &texels, Select &&isPainted ) -> void {
            RunRows( texels.mSize, [&]( const core::u32 begin, const core::u32 end ) {
                for ( auto texel{ static_cast<core::usize>( begin ) * texels.mSize }; texel < static_cast<core::usize>( end ) * texels.mSize; ++texel ) {
                    if ( texels.mIsCovered[texel] && isPainted( texel ) ) {
                        PaintTexel( stroke, texel );
                    }
                }
            } );

            mIsLeftCurrent = false;
        }

        /** The next angle gets this one's picture. */
        auto CopyToNext( FaceLightSide side, core::u32 angle ) -> void;

        /** Lights one angle like a ball again. */
        auto ResetToBall( const FaceTexels &texels, FaceLightSide side, core::u32 angle ) -> void;

        /** Without its own sides, the left one is the right one mirrored. */
        auto SetHasOwnSides( const FaceTexels &texels, bool value ) -> void;

        /** Another texture size or other angles, with the shapes kept. */
        MKT_NODISCARD auto Convert( const FaceTexels &from, const FaceTexels &to, core::u32 angles ) const -> FaceShadowMap;

        /**
         * Reads a finished map.
         * @param values One value for each texel of a side, 0 to 1. Without a second side the first is mirrored.
         */
        MKT_NODISCARD static auto Read( const FaceTexels &texels, core::u32 angles, eastl::span<const core::f32> right, eastl::span<const core::f32> left ) -> FaceShadowMap;

        /** Reads one picture for each angle, from the front on, for a light at the right: 1 is lit. */
        MKT_NODISCARD static auto ReadPictures( const FaceTexels &texels, eastl::span<const eastl::vector<core::f32>> pictures ) -> FaceShadowMap;

        MKT_NODISCARD auto GetAngles() const -> core::u32;
        MKT_NODISCARD auto HasOwnSides() const -> bool;

        /** At how many angles each texel is lit. The left side of a mirrored map is made on demand. */
        MKT_NODISCARD auto GetCounts( const FaceTexels &texels, FaceLightSide side ) const -> const eastl::vector<core::ubyte> &;

        /**
         * The finished map of a side: ( 1 - cos( a ) ) / 2 for the angle a at which a texel goes dark. Between two painted
         * edges the angle follows the distances to them, so the shade moves evenly from one to the other:
         *
         *   a = a0 + ( a1 - a0 ) * d0 / ( d0 + d1 )
         *
         * C. Green, "Improved Alpha-Tested Magnification for Vector Textures and Special Effects", 2007
         * https://dl.acm.org/doi/10.1145/1281500.1281665
         */
        MKT_NODISCARD auto Blend( const FaceTexels &texels, FaceLightSide side ) const -> eastl::vector<core::f32>;

        /** In few bytes, for undo. */
        MKT_NODISCARD auto Pack() const -> eastl::vector<core::ubyte>;
        MKT_NODISCARD static auto Unpack( eastl::span<const core::ubyte> bytes ) -> FaceShadowMap;

        /** An angle of the light in radians, 0 before the face; and what a map holds for it. */
        MKT_NODISCARD static auto GetAngle( core::u32 index, core::u32 angles ) -> core::f32;
        MKT_NODISCARD static auto GetMapValue( core::f32 angle ) -> core::f32;

    private:
        // [Internal usage]
        auto PaintTexel( const Stroke &stroke, core::usize texel ) -> void;

        MKT_NODISCARD static auto CountLit( core::f32 value, core::u32 angles ) -> core::ubyte;

    private:
        core::u32 mAngles{};
        bool mHasOwnSides{};
        eastl::array<eastl::vector<core::ubyte>, kFaceLightSides> mCounts{};

        // The left side of a mirrored map was made from the right one as it is now.
        mutable bool mIsLeftCurrent{};
        mutable eastl::vector<core::ubyte> mMirroredCounts{};
    };

    /** The angle at which a ball in the head's place goes dark at @p place, in radians. */
    MKT_NODISCARD auto GetBallAngle( const core::float3 &place, FaceLightSide side ) -> core::f32;

    /**
     * For every texel the nearest one that @p isSite marks, or its own index where nothing is marked.
     *
     * P. Felzenszwalb, D. Huttenlocher, "Distance Transforms of Sampled Functions", 2012
     * https://doi.org/10.4086/toc.2012.v008a019
     */
    MKT_NODISCARD auto FindNearestTexels( eastl::span<const core::ubyte> isSite, core::u32 size ) -> eastl::vector<core::u32>;
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_FACE_SHADOW_MAP_HH
