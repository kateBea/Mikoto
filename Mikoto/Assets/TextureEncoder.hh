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

#ifndef MIKOTO_ASSETS_TEXTURE_ENCODER_HH
#define MIKOTO_ASSETS_TEXTURE_ENCODER_HH

#include <EASTL/span.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Assets/Image.hh>

namespace mikoto::asset {

    /** How hard an encoder tries. */
    enum class EncodeQuality : core::u8 {
        ePreview,  /**< instant, for the first look at an import */
        eBalanced,
        eBest,
    };

    /**
     * Blocks of 4 by 4 texels, side by side: four rows of texels without gaps between them.
     * A texel is RGBA8, or four half floats for BC6H.
     */
    struct BlockRun {
        eastl::span<const core::ubyte> mPixels{};
        eastl::span<core::ubyte> mBlocks{};
        ImageFormat mFormat{};
        EncodeQuality mQuality{ EncodeQuality::eBalanced };
    };

    /** Turns pixels into blocks a GPU Device reads. Called from many threads at once. */
    class ITextureEncoder {
    public:
        virtual auto Encode( const BlockRun &run ) const -> void = 0;

        MKT_NODISCARD virtual auto GetName() const -> eastl::string_view = 0;
        MKT_NODISCARD virtual auto Supports( ImageFormat format ) const -> bool = 0;

        virtual ~ITextureEncoder() = default;
    };

    /** Every encoder of this build, the preferred ones first. */
    MKT_NODISCARD auto GetTextureEncoders() -> eastl::span<const ITextureEncoder *const>;

    /** The preferred encoder for a format, or null: without ISPC nothing writes BC6H, and on a phone nothing ASTC. */
    MKT_NODISCARD auto FindTextureEncoder( ImageFormat format ) -> const ITextureEncoder *;

    /** Reads one block back as RGBA8, or as RGBA32F for BC6H. */
    auto DecodeBlock( ImageFormat format, const core::ubyte *block, core::ubyte *pixels ) -> void;
}

#endif// MIKOTO_ASSETS_TEXTURE_ENCODER_HH
