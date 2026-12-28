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

#ifndef MIKOTO_EDITOR_APPLICATION_FACE_SHADOW_VIEW_HH
#define MIKOTO_EDITOR_APPLICATION_FACE_SHADOW_VIEW_HH

#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <glm/glm.hpp>

#include <Application/FaceShadowMap.hh>
#include <Application/FaceShadowModel.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::editor {

    /** From where the character is seen, without perspective. */
    struct FaceShadowCamera {
        core::f32 mYaw{};
        core::f32 mPitch{};
        core::float2 mCenter{ 0.0f }; /**< the spot in the picture's middle, in half widths of the face */
        core::f32 mScale{ 100.0f };   /**< pixels for half a width of the face */

        MKT_NODISCARD friend auto operator==( const FaceShadowCamera &, const FaceShadowCamera & ) -> bool = default;
    };

    /** How the light falls in a picture. */
    struct FaceShadowLight {
        FaceLightSide mSide{};
        core::f32 mAngle{}; /**< in radians, 0 before the face */

        /** The painted angle that is shown as it is. Without one the finished map decides. */
        eastl::optional<core::u32> mPaintedAngle{};

        /** A line where the shade ends at the angle before. */
        bool mShowsEdgeBefore{};

        /** Hair shades the face, and the rest of the character has light and shade too. */
        bool mIsFinished{};
    };

    /** Draws the character on the processor: which spot each pixel shows is found once, and how it is lit as often as it changes. */
    class FaceShadowView final {
    public:
        /** @param showsAll The whole character and not only its face. */
        auto Render( const FaceShadowModel &model, const FaceShadowCamera &camera, const core::uint2 &size, bool showsAll ) -> void;

        /**
         * The picture, as many pixels as Render was asked for.
         * @param values The finished map of the light's side; not needed for a painted angle.
         */
        MKT_NODISCARD auto Shade( const FaceShadowModel &model, const FaceTexels &texels, const FaceShadowMap &map, eastl::span<const core::f32> values,
            const FaceShadowLight &light ) const -> eastl::vector<glm::u8vec4>;

        /**
         * Finds out where in the picture each texel of the face is, if it can be seen there.
         * @param isReflected The spot across the face counts, for painting a mirrored map at its other side.
         */
        auto PlaceTexels( const FaceTexels &texels, bool isReflected ) -> void;

        /** The texel's place in pixels; not a number where it is hidden. */
        MKT_NODISCARD auto GetTexelPlace( core::usize texel ) const -> const core::float2 &;

        MKT_NODISCARD auto GetSize() const -> const core::uint2 &;

    private:
        // [Internal constants]
        static constexpr core::u32 kSamples{ 2 }; /**< along each side of a pixel */
        static constexpr core::ubyte kNoSurface{ 255 };

    private:
        // [Internal types]
        /** What a sample shows. */
        struct Sample {
            glm::u8vec4 mColor{};
            core::float2 mMapUv{};
            core::float3 mNormal{};
        };

    private:
        // [Internal usage]
        auto RasterizeRows( const FaceShadowModel &model, eastl::span<const core::float3> places, core::u32 indexCount, core::u32 begin, core::u32 end ) -> void;
        MKT_NODISCARD auto IsShadedByHair( const FaceShadowModel &model, core::usize sample, const glm::ivec2 &offset ) const -> bool;
        MKT_NODISCARD auto HasOutline( const FaceShadowModel &model, core::u32 column, core::u32 row ) const -> bool;

        /** Right, up and toward the eye. */
        MKT_NODISCARD static auto GetAxes( const FaceShadowCamera &camera ) -> glm::mat3;

    private:
        FaceShadowCamera mCamera{};
        core::uint2 mSize{};
        core::uint2 mSampled{};

        eastl::vector<core::f32> mDepths{};
        eastl::vector<core::ubyte> mSurfaces{};
        eastl::vector<Sample> mShown{};
        eastl::vector<core::float2> mTexelPlaces{};
    };

    /** The map as a picture: red for a light at the right, green at the left, or grey for one side. Islands get a blue border if asked. */
    MKT_NODISCARD auto MakeMapPicture( const FaceTexels &texels, eastl::span<const core::f32> right, eastl::span<const core::f32> left, bool hasBorders ) -> eastl::vector<glm::u8vec4>;
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_FACE_SHADOW_VIEW_HH
