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

#ifndef MIKOTO_IMGUI_CURVE_FONT_LOADER_HH
#define MIKOTO_IMGUI_CURVE_FONT_LOADER_HH

#include <ankerl/unordered_dense.h>

#include <EASTL/span.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Assets/TextureUploader.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Texture.hh>

#include <Text/FontFace.hh>

struct ImFont;
struct ImFontAtlas;
struct ImFontBaked;
struct ImFontConfig;
struct ImFontGlyph;
struct ImFontLoader;

namespace mikoto::imgui {

    /** A letter as ImGui_Vert and ImGui_Frag draw it. */
    struct CurveGlyph {
        core::float4 mBounds{}; /**< its box in ems, with room for its antialiased edge: left, bottom, right, top */
        core::float4 mBandTransform{};
        core::uint4 mBands{};
        core::u32 mPage{ ~core::u32{} }; /**< none until its curves are made */
        core::u32 mPadding[3]{};
    };

    /** The textures of glyphs that were made together. */
    struct CurveGlyphPage {
        renderer::rhi::TextureHandle mCurves{};
        renderer::rhi::TextureHandle mBands{};
    };

    /**
     * Reads fonts for ImGui without drawing them into its atlas: ImGui gets the size of each letter, and
     * texture coordinates that name its glyph instead of a place in a picture. The renderer then draws the
     * letter from its curves, so one glyph serves every size and zoom.
     */
    class CurveFontLoader final : public core::INonCopyable, public core::INonMoveable {
    public:
        explicit CurveFontLoader( renderer::rhi::IGpuDevice &device );

        /** Fonts added to the atlas from now on are read here. The atlas goes before the loader does. */
        auto Attach( ImFontAtlas &atlas ) -> void;

        /** Makes the curves of letters asked for since the last call. */
        auto MakeGlyphs() -> void;

        MKT_NODISCARD auto GetGlyphs() const -> eastl::span<const CurveGlyph>;
        MKT_NODISCARD auto GetPages() const -> eastl::span<const CurveGlyphPage>;

        /** Increments whenever GetGlyphs changes. */
        MKT_NODISCARD auto GetRevision() const -> core::u64;

        ~CurveFontLoader();

    private:
        // [Internal types]
        // A font file of an ImGui font; merged fonts have several.
        struct Source {
            explicit Source( eastl::span<const core::ubyte> file, core::u32 faceIndex );

            text::FontFace mFace;
            core::f32 mPixelsPerEm{};// at size 1
            ankerl::unordered_dense::map<core::u32, core::u32> mGlyphs{};// character -> index in the list of all glyphs
            eastl::vector<core::u32> mPending{};
            eastl::vector<core::u32> mPages{};
        };

        // The table of functions ImGui calls, and whose they are.
        struct Callbacks;

    private:
        // [Internal usage]
        auto MakeGlyphs( Source &source ) -> void;
        auto RemoveSource( Source &source ) -> void;

        MKT_NODISCARD auto FindGlyph( Source &source, core::u32 character, const text::GlyphBox &box ) -> core::u32;

        MKT_NODISCARD static auto GetSource( const ImFontConfig &config ) -> Source &;

        static auto OnSourceDestroyed( ImFontAtlas *atlas, ImFontConfig *config ) -> void;
        MKT_NODISCARD static auto OnSourceAdded( ImFontAtlas *atlas, ImFontConfig *config ) -> bool;
        MKT_NODISCARD static auto OnSizeAdded( ImFontAtlas *atlas, ImFontConfig *config, ImFontBaked *baked, void *data ) -> bool;
        MKT_NODISCARD static auto HasGlyph( ImFontAtlas *atlas, ImFontConfig *config, core::u32 character ) -> bool;
        MKT_NODISCARD static auto OnGlyphWanted( ImFontAtlas *atlas, ImFontConfig *config, ImFontBaked *baked, void *data, core::u32 character,
            ImFontGlyph *glyph, core::f32 *advance ) -> bool;

    private:
        renderer::rhi::IGpuDevice &mDevice;
        asset::TextureUploader mUploads;
        eastl::unique_ptr<Callbacks> mCallbacks;
        eastl::vector<eastl::unique_ptr<Source>> mSources{};

        // Every source's glyphs and pages, with the places of those that are gone.
        eastl::vector<CurveGlyph> mGlyphs{};
        eastl::vector<CurveGlyphPage> mPages{};
        eastl::vector<core::u32> mFreeGlyphs{};
        eastl::vector<core::u32> mFreePages{};
        core::u64 mRevision{};
    };
}// namespace mikoto::imgui

#endif// MIKOTO_IMGUI_CURVE_FONT_LOADER_HH
