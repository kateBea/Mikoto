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

#ifndef MIKOTO_MATERIAL_ANIME_SURFACE_HH
#define MIKOTO_MATERIAL_ANIME_SURFACE_HH

#include <EASTL/array.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/YamlParser.hh>

namespace mikoto::material {

    /** Which part of a character a surface is: they take light and shadow in different ways. */
    enum class AnimePart : core::u32 {
        eFace, /**< lit like a ball around the head, or by a face shadow map */
        eSkin,
        eHair, /**< throws its shadow on the face */
        eCloth,
        eEyes, /**< always lit */
        eLens, /**< glass with a picture that seems to lie behind it: the emission texture */

        eCount,
    };

    /** The shadow colors a light map can choose from. */
    inline constexpr core::usize kAnimeShadowTints{ 4 };

    /**
     * How a drawn character takes light ( SurfaceModel::eAnime ): the texture is the color in the light, and one narrow
     * edge divides it from the shade, which takes on a color instead of turning grey.
     */
    struct AnimeSettings {
        AnimePart mPart{ AnimePart::eCloth };

        // The edge between light and shade.
        core::f32 mEdge{ 0.54f };     /**< 0.5 is where a round shape turns away from the light; more makes more shade */
        core::f32 mSoftness{ 0.02f }; /**< half of the edge's width */
        eastl::array<core::float3, kAnimeShadowTints> mShadowTints{ MakeShadowTints() };

        /** Skin that shares its texture with clothes is told by its color, and takes the tint of skin. */
        bool mFindsSkin{};
        core::float3 mSkinTint{ 0.93f, 0.70f, 0.66f };

        /** The face shadow map knows both sides: red for light from the character's left, green from its right. */
        bool mFaceMapHasBothSides{};

        // Highlights, which a light map can hold back or make larger.
        core::f32 mHighlight{};
        core::f32 mHighlightSize{ 0.2f };

        core::f32 mEdgeLight{ 0.5f }; /**< a bright line where the character stands before something far */

        // How much light it seems to give off, and how bright the texture gets in the sun.
        core::f32 mOwnLight{};
        core::f32 mBrightness{ 1.5f };

        // The line around it.
        bool mHasOutline{ true };
        core::f32 mOutlineWidth{ 1.2f }; /**< in pixels */
        core::f32 mOutlineShade{ 0.35f }; /**< how bright the line is against the texture */
        bool mHasOutlineColor{};
        core::float3 mOutlineColor{ 0.05f, 0.025f, 0.03f };

        // Brows and eyes seen through the hair before them.
        bool mShowsThroughHair{};
        core::f32 mThroughHairStrength{ 0.5f };

        // A lens: how deep the picture lies behind the glass, in the texture's width, and how bright it is.
        core::f32 mLensDepth{ 0.05f };
        core::f32 mLensStrength{ 0.5f };

        MKT_NODISCARD auto operator==( const AnimeSettings & ) const -> bool = default;

        MKT_NODISCARD auto DrawsOutline() const -> bool;

    private:
        // [Internal usage]
        MKT_NODISCARD static constexpr auto MakeShadowTints() -> eastl::array<core::float3, kAnimeShadowTints> {
            constexpr core::float3 kCloth{ 0.68f, 0.66f, 0.80f };
            return { kCloth, kCloth, kCloth, kCloth };
        }
    };

    /** What fits a part of a character; its edge, tints, outline and edge light. */
    MKT_NODISCARD auto GetAnimeSettings( AnimePart part ) -> AnimeSettings;

    /** The part a material's name speaks of ( "MI_player_hair_02" ), clothes if it says nothing. */
    MKT_NODISCARD auto GuessAnimePart( eastl::string_view materialName ) -> AnimePart;

    /** The part's name in material files. */
    MKT_NODISCARD auto GetAnimePartName( AnimePart part ) -> core::cstr;

    /** The same settings with every number in its range. */
    MKT_NODISCARD auto SanitizeAnimeSettings( const AnimeSettings &settings ) -> AnimeSettings;

    MKT_NODISCARD auto SerializeAnimeSettings( const AnimeSettings &settings ) -> yaml::Node;
    MKT_NODISCARD auto DeserializeAnimeSettings( const yaml::Node &node ) -> AnimeSettings;
}// namespace mikoto::material

#endif// MIKOTO_MATERIAL_ANIME_SURFACE_HH
