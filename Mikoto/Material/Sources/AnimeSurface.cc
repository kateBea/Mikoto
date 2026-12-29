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

#include <cctype>
#include <string>

#include <glm/common.hpp>

#include <Material/AnimeSurface.hh>

namespace mikoto::material {

    using namespace mikoto::core;

    // Names in material files, in AnimePart order.
    static constexpr cstr kPartNames[static_cast<usize>( AnimePart::eCount )]{ "Face", "Skin", "Hair", "Cloth", "Eyes", "Lens" };

    // What the shade of each part looks like: skin turns warm, hair and clothes a little blue.
    static constexpr float3 kSkinTint{ 0.93f, 0.70f, 0.66f };
    static constexpr float3 kHairTint{ 0.70f, 0.70f, 0.84f };

    // A face shows its edge best where the ball around it turns away.
    static constexpr f32 kFaceEdge{ 0.5125f };
    static constexpr f32 kFaceSoftness{ 0.0125f };
    static constexpr f32 kFaceEdgeLight{ 0.25f };

    static constexpr f32 kWidestOutline{ 12.0f };
    static constexpr f32 kMostBrightness{ 8.0f };
    static constexpr f32 kDeepestLens{ 1.0f };

    // Words in material names, in the order they decide: "eyelash" before "face", since a name can hold both. Some are
    // the pinyin that Chinese studios use: eyelash, highlight ( often misspelt after its first half ), hair and skin.
    struct PartWord {
        eastl::string_view mWord{};
        AnimePart mPart{};
    };

    static constexpr PartWord kPartWords[]{
        { "glasses", AnimePart::eLens },
        { "lens", AnimePart::eLens },
        { "eye", AnimePart::eEyes },
        { "lash", AnimePart::eEyes },
        { "brow", AnimePart::eEyes },
        { "iris", AnimePart::eEyes },
        { "pupil", AnimePart::eEyes },
        { "jiemao", AnimePart::eEyes },
        { "gaog", AnimePart::eEyes },
        { "hair", AnimePart::eHair },
        { "toufa", AnimePart::eHair },
        { "face", AnimePart::eFace },
        { "skin", AnimePart::eSkin },
        { "body", AnimePart::eSkin },
        { "pifu", AnimePart::eSkin },
    };

    static auto FillTints( AnimeSettings &settings, const float3 &tint ) -> void {
        settings.mShadowTints.fill( tint );
    }

    auto AnimeSettings::DrawsOutline() const -> bool {
        return mHasOutline && mOutlineWidth > 0.0f;
    }

    auto GetAnimeSettings( const AnimePart part ) -> AnimeSettings {
        AnimeSettings settings{};
        settings.mPart = part;

        switch ( part ) {
            case AnimePart::eFace:
                settings.mEdge = kFaceEdge;
                settings.mSoftness = kFaceSoftness;
                settings.mEdgeLight = kFaceEdgeLight;
                FillTints( settings, kSkinTint );
                break;

            case AnimePart::eSkin:
                FillTints( settings, kSkinTint );
                break;

            case AnimePart::eHair:
                FillTints( settings, kHairTint );
                break;

            case AnimePart::eEyes:
                settings.mEdgeLight = 0.0f;
                settings.mHasOutline = false;
                settings.mShowsThroughHair = true;
                break;

            case AnimePart::eLens:
                settings.mEdgeLight = 0.0f;
                settings.mHasOutline = false;
                break;

            default:
                break;
        }

        return settings;
    }

    auto GuessAnimePart( const eastl::string_view materialName ) -> AnimePart {
        eastl::string name{ materialName };

        for ( auto &letter: name ) {
            letter = static_cast<char>( std::tolower( static_cast<unsigned char>( letter ) ) );
        }

        for ( const auto &[word, part]: kPartWords ) {
            if ( name.find( word.data(), 0, word.size() ) != eastl::string::npos ) {
                return part;
            }
        }

        return AnimePart::eCloth;
    }

    auto GetAnimePartName( const AnimePart part ) -> cstr {
        return part < AnimePart::eCount ? kPartNames[static_cast<usize>( part )] : "";
    }

    auto SanitizeAnimeSettings( const AnimeSettings &settings ) -> AnimeSettings {
        const float3 black{ 0.0f };
        const float3 white{ 1.0f };

        AnimeSettings result{ settings };
        result.mPart = settings.mPart < AnimePart::eCount ? settings.mPart : AnimePart::eCloth;
        result.mEdge = glm::clamp( settings.mEdge, 0.0f, 1.0f );
        result.mSoftness = glm::clamp( settings.mSoftness, 0.0f, 0.5f );

        for ( auto &tint: result.mShadowTints ) {
            tint = glm::clamp( tint, black, white );
        }

        result.mSkinTint = glm::clamp( settings.mSkinTint, black, white );
        result.mHighlight = glm::clamp( settings.mHighlight, 0.0f, 4.0f );
        result.mHighlightSize = glm::clamp( settings.mHighlightSize, 0.0f, 1.0f );
        result.mEdgeLight = glm::clamp( settings.mEdgeLight, 0.0f, 1.0f );
        result.mOwnLight = glm::clamp( settings.mOwnLight, 0.0f, 1.0f );
        result.mBrightness = glm::clamp( settings.mBrightness, 0.0f, kMostBrightness );
        result.mOutlineWidth = glm::clamp( settings.mOutlineWidth, 0.0f, kWidestOutline );
        result.mOutlineShade = glm::clamp( settings.mOutlineShade, 0.0f, 1.0f );
        result.mOutlineColor = glm::clamp( settings.mOutlineColor, black, white );
        result.mThroughHairStrength = glm::clamp( settings.mThroughHairStrength, 0.0f, 1.0f );
        result.mLensDepth = glm::clamp( settings.mLensDepth, -kDeepestLens, kDeepestLens );
        result.mLensStrength = glm::clamp( settings.mLensStrength, 0.0f, 4.0f );
        return result;
    }

    MKT_NODISCARD static auto WriteColor( const float3 &color ) -> yaml::Node {
        yaml::Node node{};
        node.SetStyle( yaml::NodeStyle::eFlow );

        for ( i32 channel{}; channel < 3; ++channel ) {
            node.push_back( color[channel] );
        }

        return node;
    }

    static auto ReadColor( const yaml::Node &node, float3 &color ) -> void {
        if ( node && node.IsSequence() && node.size() == 3 ) {
            color = float3{ node[0].as<f32>(), node[1].as<f32>(), node[2].as<f32>() };
        }
    }

    auto SerializeAnimeSettings( const AnimeSettings &settings ) -> yaml::Node {
        yaml::Node node{};
        node["Part"] = GetAnimePartName( settings.mPart );
        node["Edge"] = settings.mEdge;
        node["Softness"] = settings.mSoftness;

        for ( const auto &tint: settings.mShadowTints ) {
            node["ShadowTints"].push_back( WriteColor( tint ) );
        }

        node["FindsSkin"] = settings.mFindsSkin;
        node["SkinTint"] = WriteColor( settings.mSkinTint );
        node["Highlight"] = settings.mHighlight;
        node["HighlightSize"] = settings.mHighlightSize;
        node["EdgeLight"] = settings.mEdgeLight;
        node["OwnLight"] = settings.mOwnLight;
        node["Brightness"] = settings.mBrightness;

        auto outline{ node["Outline"] };
        outline["Enabled"] = settings.mHasOutline;
        outline["Width"] = settings.mOutlineWidth;
        outline["Shade"] = settings.mOutlineShade;
        outline["OwnColor"] = settings.mHasOutlineColor;
        outline["Color"] = WriteColor( settings.mOutlineColor );

        node["ThroughHair"]["Enabled"] = settings.mShowsThroughHair;
        node["ThroughHair"]["Strength"] = settings.mThroughHairStrength;
        node["Lens"]["Depth"] = settings.mLensDepth;
        node["Lens"]["Strength"] = settings.mLensStrength;

        if ( settings.mFaceMapHasBothSides ) {
            node["FaceMapHasBothSides"] = true;
        }

        return node;
    }

    auto DeserializeAnimeSettings( const yaml::Node &node ) -> AnimeSettings {
        if ( !node || !node.IsMap() ) {
            return {};
        }

        const auto name{ node["Part"].as<std::string>( "" ) };
        auto part{ AnimePart::eCloth };

        for ( usize index{}; index < static_cast<usize>( AnimePart::eCount ); ++index ) {
            if ( name == kPartNames[index] ) {
                part = static_cast<AnimePart>( index );
            }
        }

        auto settings{ GetAnimeSettings( part ) };
        settings.mEdge = node["Edge"].as<f32>( settings.mEdge );
        settings.mSoftness = node["Softness"].as<f32>( settings.mSoftness );

        if ( const auto tints{ node["ShadowTints"] }; tints && tints.IsSequence() ) {
            for ( usize index{}; index < glm::min( tints.size(), settings.mShadowTints.size() ); ++index ) {
                ReadColor( tints[index], settings.mShadowTints[index] );
            }
        }

        settings.mFindsSkin = node["FindsSkin"].as<bool>( settings.mFindsSkin );
        ReadColor( node["SkinTint"], settings.mSkinTint );
        settings.mFaceMapHasBothSides = node["FaceMapHasBothSides"].as<bool>( settings.mFaceMapHasBothSides );
        settings.mHighlight = node["Highlight"].as<f32>( settings.mHighlight );
        settings.mHighlightSize = node["HighlightSize"].as<f32>( settings.mHighlightSize );
        settings.mEdgeLight = node["EdgeLight"].as<f32>( settings.mEdgeLight );
        settings.mOwnLight = node["OwnLight"].as<f32>( settings.mOwnLight );
        settings.mBrightness = node["Brightness"].as<f32>( settings.mBrightness );

        if ( const auto outline{ node["Outline"] } ) {
            settings.mHasOutline = outline["Enabled"].as<bool>( settings.mHasOutline );
            settings.mOutlineWidth = outline["Width"].as<f32>( settings.mOutlineWidth );
            settings.mOutlineShade = outline["Shade"].as<f32>( settings.mOutlineShade );
            settings.mHasOutlineColor = outline["OwnColor"].as<bool>( settings.mHasOutlineColor );
            ReadColor( outline["Color"], settings.mOutlineColor );
        }

        if ( const auto hair{ node["ThroughHair"] } ) {
            settings.mShowsThroughHair = hair["Enabled"].as<bool>( settings.mShowsThroughHair );
            settings.mThroughHairStrength = hair["Strength"].as<f32>( settings.mThroughHairStrength );
        }

        if ( const auto lens{ node["Lens"] } ) {
            settings.mLensDepth = lens["Depth"].as<f32>( settings.mLensDepth );
            settings.mLensStrength = lens["Strength"].as<f32>( settings.mLensStrength );
        }

        return SanitizeAnimeSettings( settings );
    }
}// namespace mikoto::material
