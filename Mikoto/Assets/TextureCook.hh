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

#ifndef MIKOTO_ASSETS_TEXTURE_COOK_HH
#define MIKOTO_ASSETS_TEXTURE_COOK_HH

#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Assets/Image.hh>
#include <Assets/TextureFile.hh>
#include <Assets/TextureEncoder.hh>

#include <Renderer/Rhi/GpuDevice.hh>

namespace mikoto::asset {

    /** An image being compressed right now, counted in finished blocks of 4 by 4 texels. */
    struct TextureCompressionProgress {
        filesystem::Path mPath{};
        core::u32 mWidth{};
        core::u32 mHeight{};
        ImageFormat mFormat{};
        core::usize mCompletedBlocks{};
        core::usize mTotalBlocks{};
    };

    /** Whose blocks a texture is compressed into. Graphics cards of computers read BC, and the chips of phones ASTC. */
    enum class TextureBlocks : core::u8 {
        eComputer,
        ePhone,
    };

    /** What to make of an image. */
    struct TextureCookDescription {
        ImageHandle mSource{};
        TextureKind mKind{ TextureKind::eImage };
        EncodeQuality mQuality{ EncodeQuality::eBalanced };
        TextureBlocks mBlocks{ TextureBlocks::eComputer };
    };

    /**
     * The format a kind is stored in once it is compressed; HDR pixels are always light. Light is stored as for computers
     * in any case: few phones read it in blocks, so it is decompressed there.
     */
    MKT_NODISCARD auto GetCookedFormat( TextureKind kind, ImageFormat source, TextureBlocks blocks = TextureBlocks::eComputer ) -> ImageFormat;

    /** Copies active compression work without waiting for the workers. */
    MKT_NODISCARD auto GetTextureCompressionProgress() -> eastl::vector<TextureCompressionProgress>;

    /**
     * Configures the workers shared with mesh and texture imports, before their first use.
     * @param count Zero leaves three logical processors free; more than that is capped.
     * @throws core::RuntimeException If running workers would need resizing.
     */
    auto SetTextureCompressionWorkerCount( core::u32 count ) -> void;
    MKT_NODISCARD auto GetTextureCompressionWorkerCount() -> core::u32;

    /**
     * Adds the smaller levels an image misses, each averaged the way its kind asks for: color in
     * linear light and weighted by opacity, normals as directions, everything else as numbers.
     * A compressed image keeps its own first level.
     */
    MKT_NODISCARD auto GenerateImageMipChain( const ImageHandle &image ) -> ImageHandle;

    /**
     * Compresses every level an image has, on the import workers, and waits for them. The format
     * follows the image's kind ( GetCookedFormat ). Images no block format can hold stay as they are:
     * numbers ( TextureKind::eData ), and light that is transparent, negative or above 65,504.
     */
    MKT_NODISCARD auto CompressImage( const ImageHandle &image, EncodeQuality quality = EncodeQuality::eBalanced, TextureBlocks blocks = TextureBlocks::eComputer ) -> ImageHandle;

    /** An image's levels as plain RGBA, for the processor to read. */
    MKT_NODISCARD auto DecompressImage( const ImageHandle &image ) -> ImageHandle;

    /** The finished chain with its format: levels, then blocks. */
    MKT_NODISCARD auto CookTexture( const TextureCookDescription &description ) -> ImageHandle;

    /** Whether shaders can read a compressed format as it is. */
    MKT_NODISCARD auto CanReadBlocks( const renderer::rhi::IGpuDevice &device, ImageFormat format ) -> bool;

    /** Builds missing levels and decompresses formats the device cannot take. */
    MKT_NODISCARD auto PrepareImageForUpload( const ImageHandle &image, renderer::rhi::IGpuDevice &device ) -> ImageHandle;

    /**
     * Reads a texture's file. A compressed one comes from the texture cache when that is newer than
     * the file; otherwise it is cooked at preview quality and cached, so the first look is quick.
     * KTX2 files keep the blocks they come with.
     * @returns The image; Image::mIsPreview says that RefineTextureImage can still make a better one.
     */
    MKT_NODISCARD auto LoadTextureImage( const filesystem::Path &source, TextureKind kind = TextureKind::eImage, bool compress = false ) -> ImageHandle;

    /** A texture's file in the texture cache, or its own when that is KTX2. */
    struct CookedTextureFile {
        TextureFile mFile{};
        bool mIsPreview{}; /**< RefineTextureImage can still make a better one. */
    };

    /**
     * Opens what LoadTextureImage would read for a compressed texture, for its levels one by one.
     * @returns Nothing when the texture has not been cooked yet, or is never cooked.
     */
    MKT_NODISCARD auto OpenTextureFile( const filesystem::Path &source, TextureKind kind ) -> eastl::optional<CookedTextureFile>;

    /** Whether the cache has a texture as @p kind, even of an older version of its file: something uses it so. */
    MKT_NODISCARD auto IsTextureCooked( const filesystem::Path &source, TextureKind kind ) -> bool;

    /**
     * Cooks a texture and caches it, for the next time it is loaded.
     * Does nothing when the cache has it already.
     */
    auto RefineTextureImage( const filesystem::Path &source, TextureKind kind, EncodeQuality quality = EncodeQuality::eBalanced, TextureBlocks blocks = TextureBlocks::eComputer ) -> void;
}

#endif// MIKOTO_ASSETS_TEXTURE_COOK_HH
