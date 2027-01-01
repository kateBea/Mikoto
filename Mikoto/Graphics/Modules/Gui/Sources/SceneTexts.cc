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

#include <ranges>
#include <span>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <Assets/FontFactory.hh>

#include <Core/Profiler.hh>

#include <Graphics/Modules/Gui/SceneTexts.hh>

#include <Scene/Camera.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Text/Utility.hh>

namespace mikoto::graphics {

    using namespace mikoto::core;

    // Corner radius of the card behind screen text, in pixels.
    static constexpr f32 kCardRounding{ 8.0f };

    // How far emoji float before the fronts of thick letters, in metres.
    static constexpr f32 kEmojiDistance{ 0.002f };

    auto SceneTexts::Gather( const scene::World *world ) -> void {
        mTexts.clear();

        for ( auto &request: mGlyphRequests | std::views::values ) {
            request.mCharacters.clear();
            request.mIsUsed = false;
        }

        if ( !world ) {
            return;
        }

        for ( const auto [entity, transform, text, tag]: world->GetRegistry().view<scene::TransformComponent, scene::TextComponent, scene::TagComponent>().each() ) {
            if ( !tag.IsActive() || !text.HasFont() || text.GetRenderColor().a <= 0.0f ) {
                continue;
            }

            mTexts.push_back( { .mText = &text, .mTransform = &transform } );
            auto &request{ mGlyphRequests[text.GetFontHandle().GetPtr()] };
            request.mIsUsed = true;

            for ( const auto character: text.GetUnicodeContents() ) {
                request.mCharacters.push_back( character.GetValue() );
            }

            // An emoji at the end of one text must not join the start of the next.
            request.mCharacters.push_back( '\n' );
        }

        // Before the keys are used: a font no text has any more may be gone.
        std::erase_if( mGlyphRequests, []( const auto &entry ) {
            return !entry.second.mIsUsed;
        } );

        for ( auto &[font, request]: mGlyphRequests ) {
            asset::FontFactory::Get()->EnsureGlyphs( *font, request.mCharacters );
        }
    }

    auto SceneTexts::GetTexts() const -> eastl::span<const SceneText> {
        return mTexts;
    }

    auto SceneTexts::Layout( const scene::TextComponent &text, usize limit ) -> void {
        const auto characters{ text.GetUnicodeContents().GetCodePoints() };
        text::LayoutTextInto( *text.GetFont(), std::span<const text::CodePoint>{ characters.data(), characters.size() }, text.GetLayoutOptions(), mLayout, limit );
    }

    auto SceneTexts::PlaceInWorld( const SceneText &item, const float4x4 &viewProjection, usize limit ) -> CanvasText {
        const auto &text{ *item.mText };
        auto transform{ item.mTransform->GetWorldTransform() };
        Layout( text, limit );

        // Thick letters are meshes; only emoji are left, just before their fronts.
        if ( text.IsExtruded() ) {
            eastl::erase_if( mLayout.mGlyphs, [&text]( const text::GlyphQuad &quad ) {
                const auto *glyph{ text.GetFont()->FindGlyph( quad.mKey ) };
                return !glyph || glyph->mImageType != GlyphImageType::eColor;
            } );
            transform = glm::translate( transform, float3{ 0.0f, 0.0f, text.GetDepth() + kEmojiDistance } );
        }

        return CanvasText{
            .mFont = text.GetFont(),
            .mLayout = &mLayout,
            .mTransform = viewProjection * transform,
            .mSize = text.GetSize(),
            .mIsYDown = false,
            .mStyle = text.GetRenderStyle(),
        };
    }

    auto SceneTexts::PlaceOnScreen( const SceneText &item, const float4x4 &projection, usize limit ) -> CanvasText {
        const auto &text{ *item.mText };
        auto placement{ text.GetScreenPlacement() };
        Layout( text, limit );

        // Upright text at its own size starts on a row of pixels.
        if ( placement.mRotation == 0.0f && placement.mScale == float2{ 1.0f } ) {
            placement.mPosition.y = text::SnapToPixelRow( *text.GetFont(), placement.mPosition.y, text.GetSize() );
        }

        return CanvasText{
            .mFont = text.GetFont(),
            .mLayout = &mLayout,
            .mTransform = projection * text::ScreenTextModel( placement ),
            .mSize = text.GetSize(),
            .mIsYDown = true,
            .mStyle = text.GetRenderStyle(),
        };
    }

    auto SceneTexts::MakeCard( const SceneText &item, const CanvasText &placed ) -> CanvasQuad {
        const auto &layout{ *placed.mLayout };
        const float2 padding{ item.mText->GetBackgroundPadding() };
        auto card{ MakeCanvasRectangle( placed.mTransform, { layout.mMinimum - padding, layout.mMaximum - layout.mMinimum + 2.0f * padding }, item.mText->GetBackground() ) };
        card.mRounding = kCardRounding;
        return card;
    }

    auto SceneTexts::HasCard( const SceneText &item ) -> bool {
        return item.mText->GetBackground().a > 0.0f;
    }

    auto SceneTexts::GetViewProjection( const SceneText &item, const scene::Camera *camera ) -> eastl::optional<float4x4> {
        const auto *view{ item.mText->GetCamera() ? item.mText->GetCamera() : camera };
        return view ? eastl::optional<float4x4>{ view->GetProjection() * view->GetViewMatrix() } : eastl::nullopt;
    }

    auto SceneTexts::GetScreenProjection( const scene::Camera *camera, float2 targetSize ) -> float4x4 {
        auto width{ targetSize.x };

        if ( camera ) {
            if ( const auto [viewportWidth, viewportHeight]{ camera->GetViewPort() }; viewportHeight > 0.0f ) {
                width = targetSize.y * viewportWidth / viewportHeight;
            }
        }

        return text::ScreenTextProjection( width, targetSize.y );
    }
}// namespace mikoto::graphics
