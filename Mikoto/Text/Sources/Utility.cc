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

#include <EASTL/algorithm.h>
#include <EASTL/string_view.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <glm/glm.hpp>
#include <glm/gtx/compatibility.hpp>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Text/TextLayout.hh>
#include <Text/Utility.hh>

namespace mikoto::text {

    using namespace mikoto::core;

    auto ConvertFromUtf8( eastl::string_view utf8 ) -> UnicodeString {
        MKT_BEGIN_PROFILER();
        return UnicodeString{ utf8 };
    }

    auto GetUnicodeFromUtf8( eastl::string_view utf8 ) -> eastl::vector<core::u32> {
        MKT_BEGIN_PROFILER();
        eastl::vector<core::u32> codepoints{};
        codepoints.reserve( utf8.size() );

        ForEachUtf8CodePoint( utf8,
            [&]( core::u32 point ) {
            codepoints.push_back( point );
        } );

        return codepoints;
    }

    auto ScreenTextModel( const ScreenPlacement& placement ) -> core::float4x4 {
        MKT_BEGIN_PROFILER();
        const float c = glm::cos( placement.mRotation );
        const float s = glm::sin( placement.mRotation );
        core::float4x4 result{ 1.0f };
        result[0] = { c * placement.mScale.x, s * placement.mScale.x, 0, 0 };
        result[1] = { -s * placement.mScale.y, c * placement.mScale.y, 0, 0 };
        result[3] = { placement.mPosition, 0, 1 };
        return result;
    }

    auto ScreenTextProjection( float width, float height ) -> core::float4x4 {
        MKT_BEGIN_PROFILER();
        core::float4x4 result{ 0.0f };
        result[0][0] = 2.0f / eastl::max( width, 1.0f );
        result[1][1] = -2.0f / eastl::max( height, 1.0f );
        result[3] = { -1, 1, 0.5f, 1 };
        return result;
    }

    auto SnapToPixelRow( const renderer::Font& font, core::f32 top, core::f32 size ) -> core::f32 {
        const auto ascent{ font.GetAscender() * size };
        return glm::round( top + ascent ) - ascent;
    }

    auto SetScreenTextModel( ScreenPlacement& placement, const core::float4x4& model ) -> bool {
        MKT_BEGIN_PROFILER();
        const float sx = glm::length( core::float2{ model[0] } );

        if ( sx < 0.00001f ) {
            return false;
        }

        const float sy = ( model[0][0] * model[1][1] - model[0][1] * model[1][0] ) / sx;

        if ( glm::abs( sy ) < 0.00001f ) {
            return false;
        }

        placement.mPosition = core::float2{ model[3] };
        placement.mScale = { sx, sy };
        placement.mRotation = glm::atan2( model[0][1], model[0][0] );
        return true;
    }

    auto IsEmojiBase( core::u32 cp ) -> bool {
        return ( cp >= 0x1F000 && cp <= 0x1FAFF ) || ( cp >= 0x2600 && cp <= 0x27BF ) ||
               ( cp >= 0x2194 && cp <= 0x21FF ) || ( cp >= 0x2300 && cp <= 0x23FF ) ||
               ( cp >= 0x2B00 && cp <= 0x2BFF ) || cp == 0xA9 || cp == 0xAE || cp == 0x203C ||
               cp == 0x2049 || cp == 0x2122 || cp == 0x2139 || cp == 0x3030 || cp == 0x303D ||
               cp == 0x3297 || cp == 0x3299 || cp == '#' || cp == '*' || ( cp >= '0' && cp <= '9' );
    }

    auto EmojiSequenceLength( std::span<const core::u32> points ) -> core::usize {
        if ( points.empty() || !IsEmojiBase( points.front() ) ) {
            return 0;
        }

        const core::usize limit{ eastl::min( points.size(), kMaxEmojiSequence ) };
        core::usize length{ 1 };

        if ( points[0] >= 0x1F1E6 && points[0] <= 0x1F1FF && limit > 1 &&
             points[1] >= 0x1F1E6 && points[1] <= 0x1F1FF ) {
            ++length;
        }
        while ( length < limit ) {
            const auto cp{ points[length] };

            if ( cp == 0xFE0F || cp == 0xFE0E || cp == 0x20E3 || ( cp >= 0x1F3FB && cp <= 0x1F3FF ) ||
                 ( cp >= 0xE0020 && cp <= 0xE007F ) ) {
                ++length;
            }
            else if ( cp == 0x200D && length + 1 < limit && IsEmojiBase( points[length + 1] ) ) {
                length += 2;
            }
            else {
                break;
            }
        }
        // Digits and punctuation become emoji only in a keycap sequence.
        if ( points[0] < 128 && points[length - 1] != 0x20E3 ) {
            return 0;
        }

        return length;
    }

    auto IsLineBreak( core::u32 cp ) -> bool {
        MKT_BEGIN_PROFILER();
        return cp == '\r' || cp == '\n' || cp == 0x85 || cp == 0x2028 || cp == 0x2029;
    }

    auto CodePointValue( core::u32 value ) -> core::u32 {
        MKT_BEGIN_PROFILER();
        return value;
    }

    auto CodePointValue( CodePoint value ) -> core::u32 {
        MKT_BEGIN_PROFILER();
        return value.GetValue();
    }

    auto LayoutText( const renderer::Font& font, std::span<const core::u32> codepoints, const LayoutOptions& options, core::usize maxGlyphs ) -> TextLayout {
        MKT_BEGIN_PROFILER();
        TextLayout result;
        LayoutTextInto( font, codepoints, options, result, maxGlyphs );
        return result;
    }

    auto LayoutText( const renderer::Font& font, const UnicodeString& contents, const LayoutOptions& options, core::usize maxGlyphs ) -> TextLayout {
        MKT_BEGIN_PROFILER();
        TextLayout result;
        const auto points{ contents.GetCodePoints() };
        LayoutTextInto( font, std::span<const CodePoint>{ points.data(), points.size() }, options, result, maxGlyphs );
        return result;
    }
}// namespace mikoto::text
