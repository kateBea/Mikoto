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

#ifndef MIKOTO_ASSETS_FONT_FACTORY_HH
#define MIKOTO_ASSETS_FONT_FACTORY_HH

#include <mutex>

#include <ankerl/unordered_dense.h>

#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>

#include <Core/Core.hh>
#include <Core/Service.hh>
#include <Core/Singleton.hh>

#include <Assets/AssetFont.hh>
#include <Assets/TextureUploader.hh>

#include <Renderer/Text/Font.hh>

#include <Text/GlyphOutline.hh>
#include <Text/GlyphPages.hh>

namespace mikoto::asset {

    /** Settings of the font factory. */
    struct FontFactoryCreateInfo {
        renderer::rhi::IGpuDevice *mDevice{};
    };

    /**
     * Opens fonts and makes their glyphs. A font asset is a font file, or a .mktfont that names one:
     *
     *   Font: Inter-VariableFont.ttf
     *   Weight: 700                          # of a variable font, optional
     *   Fallback: [ NotoSansJP-Bold.ttf ]    # for characters the font lacks, in order
     *
     * Paths are relative to the .mktfont. A font without a list falls back to Noto Sans JP; emoji always
     * come from a colour font.
     */
    class FontFactory final : public core::ServiceBase, public core::Singleton<FontFactory> {
    public:
        explicit FontFactory( const FontFactoryCreateInfo &options );

        auto Shutdown() -> void override;
        auto Initialize() -> void override;

        /** The font with the glyphs of ASCII, or null, with a log entry, when it can't be read. */
        MKT_NODISCARD auto LoadFont( const FontLoadDescription &description ) -> renderer::FontHandle;

        /** Makes what a text needs and the font does not have yet: glyphs, and the kerning of its neighbours. */
        auto EnsureGlyphs( renderer::Font &font, eastl::span<const core::u32> codepoints ) -> void;

        /** The shape of a character, from the font or the fallback that has it. Empty for spaces and emoji. */
        MKT_NODISCARD auto GetOutline( renderer::Font &font, core::u32 codepoint ) -> text::GlyphOutline;

        /** The letters Aa, for a thumbnail. */
        MKT_NODISCARD auto DrawSample( renderer::Font &font, core::u32 pixelSize ) -> renderer::rhi::TextureHandle;

        /**
         * Texels of a glyph page as a texture; null when there are none.
         * @param uploads Takes the texels; submitting them is the caller's.
         */
        MKT_NODISCARD static auto UploadTexels( renderer::rhi::IGpuDevice &device, TextureUploader &uploads, const text::TexelData &texels, renderer::rhi::Format format ) -> renderer::rhi::TextureHandle;

    private:
        // [Internal usage]
        MKT_NODISCARD auto OpenFont( const filesystem::Path &path, core::f32 pixelSize ) -> renderer::FontHandle;
        MKT_NODISCARD auto GetFallbackFont( const filesystem::Path &path ) -> renderer::FontHandle;

        auto AddOutlines( renderer::Font &font, eastl::span<const core::u32> codepoints ) -> void;
        auto AddFallbacks( renderer::Font &font, eastl::span<const core::u32> codepoints ) -> void;
        auto AddColorGlyphs( renderer::Font &font, eastl::span<const core::u32> codepoints ) -> void;
        auto AddPage( renderer::Font &font, const text::GlyphPageData &page ) -> void;

        /** What the last glyphs were uploaded with; made for the first ones. */
        MKT_NODISCARD auto GetUploads() -> TextureUploader &;

    private:
        renderer::rhi::IGpuDevice *mDevice{};
        eastl::unique_ptr<TextureUploader> mUploads{};

        // Fallback fonts by path; many fonts share them.
        ankerl::unordered_dense::map<eastl::string, renderer::FontHandle> mFallbackFonts{};

        // Loads run on workers while the renderer asks for glyphs.
        std::recursive_mutex mMutex{};
    };
}// namespace mikoto::asset

#endif// MIKOTO_ASSETS_FONT_FACTORY_HH
