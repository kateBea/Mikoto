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

#include <glm/glm.hpp>
#include <glm/packing.hpp>

#include <Core/Profiler.hh>

#include <Renderer/Gui/CanvasText.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;

    struct LetterLook {
        CanvasQuadKind mKind{ CanvasQuadKind::eGlyph };
        float4 mColor{};
        float2 mOffset{};// in ems, y down
        f32 mGrowth{};   // how far beyond the letter it draws, in ems
        f32 mInner{};    // a soft edge's reach into the letter
        u32 mRecord{};   // the text's record, for the letters themselves
    };

    auto MakeCanvasRectangle( const float4x4 &transform, const CanvasRect &rectangle, const float4 &color ) -> CanvasQuad {
        const auto &[position, size]{ rectangle };
        CanvasQuad quad{};
        quad.mPositions[0] = transform * float4{ position, 0.0f, 1.0f };
        quad.mPositions[1] = transform * float4{ position.x + size.x, position.y, 0.0f, 1.0f };
        quad.mPositions[2] = transform * float4{ position + size, 0.0f, 1.0f };
        quad.mPositions[3] = transform * float4{ position.x, position.y + size.y, 0.0f, 1.0f };
        quad.mSize = size;
        quad.mColor = color;
        return quad;
    }

    static auto AddLetters( const CanvasText &text, const CanvasTextSink &sink, const LetterLook &look ) -> void {
        const auto pages{ text.mFont->GetPages() };
        const auto &style{ text.mStyle };
        const bool isSoft{ look.mKind == CanvasQuadKind::eSoftGlyph };
        const auto growth{ look.mGrowth * text.mSize };
        const auto offset{ look.mOffset * text.mSize * float2{ 1.0f, text.mIsYDown ? 1.0f : -1.0f } };
        const auto record{ look.mRecord << kCanvasRecordShift };

        // The outline fades with the letters too.
        const auto outline{ glm::packUnorm4x8( float4{ float3{ style.mOutlineColor }, style.mOutlineColor.a * style.mColor.a } ) };

        for ( const auto &letter: text.mLayout->mGlyphs ) {
            const auto *glyph{ text.mFont->FindGlyph( letter.mKey ) };

            if ( !glyph || glyph->mPage >= pages.size() ) {
                continue;
            }

            const auto &page{ pages[glyph->mPage] };

            // An emoji is a picture: it has no outline to soften or draw around.
            if ( glyph->mImageType == GlyphImageType::eColor ) {
                if ( isSoft || !page.mColor ) {
                    continue;
                }

                const auto &image{ glyph->mImageBounds };
                auto quad{ MakeCanvasRectangle( text.mTransform, { letter.mPosition, letter.mSize }, look.mColor ) };
                quad.mUV = text.mIsYDown ? float4{ image.x, image.w, image.z, image.y } : image;
                quad.mKind = CanvasQuadKind::eColorGlyph;

                if ( !sink( quad, page, *glyph ) ) {
                    return;
                }

                continue;
            }

            if ( !page.mCurves || glyph->mStrokeCount == 0 ) {
                continue;
            }

            auto quad{ MakeCanvasRectangle( text.mTransform, { letter.mPosition + offset - growth, letter.mSize + 2.0f * growth }, look.mColor ) };
            const auto bounds{ glyph->mBounds + float4{ -look.mGrowth, -look.mGrowth, look.mGrowth, look.mGrowth } };
            quad.mUV = text.mIsYDown ? float4{ bounds.x, bounds.w, bounds.z, bounds.y } : bounds;
            quad.mKind = static_cast<CanvasQuadKind>( static_cast<u32>( look.mKind ) | record );
            quad.mStroke = isSoft ? look.mGrowth : 0.0f;
            quad.mBlur = look.mInner;
            quad.mRounding = isSoft ? 0.0f : look.mGrowth;
            quad.mTexture = outline;

            if ( !sink( quad, page, *glyph ) ) {
                return;
            }
        }
    }

    auto AddTextQuads( const CanvasText &text, const CanvasTextSink &sink ) -> void {
        MKT_BEGIN_PROFILER();

        const auto &style{ text.mStyle };
        const auto opacity{ style.mColor.a };

        // What lies behind the letters fades with them.
        const auto fade{ [opacity]( const float4 &color ) {
            return float4{ float3{ color }, color.a * opacity };
        } };

        if ( style.mShadowColor.a > 0.0f ) {
            AddLetters( text, sink, {
                .mKind = style.mShadowBlur > 0.0f ? CanvasQuadKind::eSoftGlyph : CanvasQuadKind::eGlyph,
                .mColor = fade( style.mShadowColor ),
                .mOffset = style.mShadowOffset,
                .mGrowth = style.mShadowBlur,
                .mInner = style.mShadowBlur,
            } );
        }

        if ( style.mGlowColor.a > 0.0f && style.mGlowRadius > 0.0f ) {
            AddLetters( text, sink, {
                .mKind = CanvasQuadKind::eSoftGlyph,
                .mColor = fade( style.mGlowColor ),
                .mGrowth = style.mGlowRadius,
            } );
        }

        AddLetters( text, sink, {
            .mKind = CanvasQuadKind::eGlyph,
            .mColor = style.mColor,
            .mGrowth = style.mOutlineWidth,
            .mRecord = text.mRecord,
        } );
    }
}// namespace mikoto::renderer
