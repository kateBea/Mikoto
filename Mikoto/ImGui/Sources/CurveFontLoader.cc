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

#include <imgui.h>
#include <imgui_internal.h>

#include <EASTL/algorithm.h>

#include <glm/common.hpp>

#include <Assets/FontFactory.hh>

#include <Core/Profiler.hh>

#include <ImGui/CurveFontLoader.hh>

#include <Logging/Logger.hh>

#include <Text/GlyphPages.hh>

namespace mikoto::imgui {

    // Room around a letter for half a pixel of antialiasing, in ems: enough from about six pixels an em.
    static constexpr core::f32 kGlyphMargin{ 0.08f };

    // Matches ImGui_Helpers.slang: a letter's coordinates start past any picture's.
    static constexpr core::f32 kGlyphCoordinate{ 2.0f };
    static constexpr core::f32 kGlyphSpan{ 2.0f };

    struct CurveFontLoader::Callbacks : ImFontLoader {
        CurveFontLoader *mOwner{};
    };

    CurveFontLoader::Source::Source( eastl::span<const core::ubyte> file, core::u32 faceIndex )
        : mFace{ file, faceIndex } {
    }

    CurveFontLoader::CurveFontLoader( renderer::rhi::IGpuDevice &device )
        : mDevice{ device }, mUploads{ device }, mCallbacks{ eastl::make_unique<Callbacks>() } {
        static_assert( sizeof( ImWchar ) == sizeof( core::u32 ), "ImGui has to be built with IMGUI_USE_WCHAR32." );

        mCallbacks->mOwner = this;
        mCallbacks->Name = "Mikoto curves";
        mCallbacks->FontSrcInit = &OnSourceAdded;
        mCallbacks->FontSrcDestroy = &OnSourceDestroyed;
        mCallbacks->FontSrcContainsGlyph = &HasGlyph;
        mCallbacks->FontBakedInit = &OnSizeAdded;
        mCallbacks->FontBakedLoadGlyph = &OnGlyphWanted;
    }

    CurveFontLoader::~CurveFontLoader() = default;

    auto CurveFontLoader::Attach( ImFontAtlas &atlas ) -> void {
        atlas.SetFontLoader( mCallbacks.get() );
    }

    auto CurveFontLoader::GetSource( const ImFontConfig &config ) -> Source & {
        return *static_cast<Source *>( config.FontLoaderData );
    }

    auto CurveFontLoader::OnSourceAdded( ImFontAtlas *atlas, ImFontConfig *config ) -> bool {
        MKT_BEGIN_PROFILER();
        auto &owner{ *static_cast<const Callbacks *>( atlas->FontLoader )->mOwner };

        try {
            auto source{ eastl::make_unique<Source>(
                eastl::span<const core::ubyte>{ static_cast<const core::ubyte *>( config->FontData ), static_cast<core::usize>( config->FontDataSize ) }, config->FontNo ) };
            const auto referenceSize{ config->DstFont->Sources[0]->SizePixels };

            if ( config->MergeMode && config->SizePixels == 0.0f ) {
                config->SizePixels = referenceSize;
            }

            // As ImGui's own loader: a font's size is its height from descender to ascender, not its em.
            const auto &metrics{ source->mFace.GetMetrics() };
            source->mPixelsPerEm = config->ExtraSizeScale / eastl::max( metrics.mAscender - metrics.mDescender, 0.01f );

            if ( config->MergeMode && config->SizePixels != 0.0f && referenceSize != 0.0f ) {
                source->mPixelsPerEm *= config->SizePixels / referenceSize;
            }

            config->FontLoaderData = source.get();
            owner.mSources.push_back( eastl::move( source ) );
            return true;
        } catch ( const std::exception &error ) {
            MKT_CORE_LOGGER_ERROR( "The interface can't use the font {}: {}", config->Name, error.what() );
            return false;
        }
    }

    auto CurveFontLoader::OnSourceDestroyed( ImFontAtlas *atlas, ImFontConfig *config ) -> void {
        if ( config->FontLoaderData ) {
            static_cast<const Callbacks *>( atlas->FontLoader )->mOwner->RemoveSource( GetSource( *config ) );
            config->FontLoaderData = nullptr;
        }
    }

    auto CurveFontLoader::RemoveSource( Source &source ) -> void {
        for ( const auto &[character, glyph]: source.mGlyphs ) {
            mGlyphs[glyph] = {};
            mFreeGlyphs.push_back( glyph );
        }

        // The renderer keeps the textures while frames that use them are in flight.
        for ( const auto page: source.mPages ) {
            mPages[page] = {};
            mFreePages.push_back( page );
        }

        eastl::erase_if( mSources, [&source]( const auto &entry ) {
            return entry.get() == &source;
        } );
        ++mRevision;
    }

    auto CurveFontLoader::HasGlyph( ImFontAtlas *, ImFontConfig *config, core::u32 character ) -> bool {
        return GetSource( *config ).mFace.GetGlyphIndex( character ) != 0;
    }

    auto CurveFontLoader::OnSizeAdded( ImFontAtlas *, ImFontConfig *config, ImFontBaked *baked, void * ) -> bool {
        // Merged fonts sit on the first one's baseline.
        if ( !config->MergeMode ) {
            const auto &source{ GetSource( *config ) };
            const auto scale{ source.mPixelsPerEm / config->ExtraSizeScale * baked->Size };
            baked->Ascent = glm::ceil( source.mFace.GetMetrics().mAscender * scale );
            baked->Descent = glm::floor( source.mFace.GetMetrics().mDescender * scale );
        }

        return true;
    }

    auto CurveFontLoader::OnGlyphWanted( ImFontAtlas *atlas, ImFontConfig *config, ImFontBaked *baked, void *, core::u32 character,
        ImFontGlyph *glyph, core::f32 *advance ) -> bool {
        auto &source{ GetSource( *config ) };
        const auto box{ source.mFace.GetGlyphBox( character ) };

        if ( !box ) {
            return false;
        }

        const auto pixelsPerEm{ source.mPixelsPerEm * baked->Size };

        // Asked for the width alone.
        if ( advance ) {
            *advance = box->mAdvance * pixelsPerEm;
            return true;
        }

        glyph->Codepoint = character;
        glyph->AdvanceX = box->mAdvance * pixelsPerEm;

        if ( box->mBounds.x >= box->mBounds.z || box->mBounds.y >= box->mBounds.w ) {
            return true;
        }

        const auto index{ static_cast<const Callbacks *>( atlas->FontLoader )->mOwner->FindGlyph( source, character, *box ) };
        const auto referenceSize{ baked->OwnerFont->Sources[0]->SizePixels };
        const auto offsetScale{ referenceSize != 0.0f ? baked->Size / referenceSize : 1.0f };
        const core::float2 offset{ glm::round( config->GlyphOffset.x * offsetScale ), glm::round( config->GlyphOffset.y * offsetScale ) + glm::round( baked->Ascent ) };

        glyph->X0 = ( box->mBounds.x - kGlyphMargin ) * pixelsPerEm + offset.x;
        glyph->Y0 = -( box->mBounds.w + kGlyphMargin ) * pixelsPerEm + offset.y;
        glyph->X1 = ( box->mBounds.z + kGlyphMargin ) * pixelsPerEm + offset.x;
        glyph->Y1 = -( box->mBounds.y - kGlyphMargin ) * pixelsPerEm + offset.y;

        glyph->U0 = kGlyphCoordinate + static_cast<core::f32>( index ) * kGlyphSpan;
        glyph->U1 = glyph->U0 + 1.0f;
        glyph->V0 = 0.0f;
        glyph->V1 = 1.0f;
        glyph->Visible = true;
        return true;
    }

    auto CurveFontLoader::FindGlyph( Source &source, core::u32 character, const text::GlyphBox &box ) -> core::u32 {
        const auto [entry, isNew]{ source.mGlyphs.try_emplace( character ) };

        if ( !isNew ) {
            return entry->second;
        }

        if ( mFreeGlyphs.empty() ) {
            entry->second = static_cast<core::u32>( mGlyphs.size() );
            mGlyphs.emplace_back();
        }
        else {
            entry->second = mFreeGlyphs.back();
            mFreeGlyphs.pop_back();
        }

        mGlyphs[entry->second].mBounds = box.mBounds + core::float4{ -kGlyphMargin, -kGlyphMargin, kGlyphMargin, kGlyphMargin };
        source.mPending.push_back( character );
        ++mRevision;
        return entry->second;
    }

    auto CurveFontLoader::MakeGlyphs() -> void {
        for ( auto &source: mSources ) {
            if ( !source->mPending.empty() ) {
                MakeGlyphs( *source );
            }
        }

        // The frame that draws them is submitted later.
        mUploads.Submit();
    }

    auto CurveFontLoader::MakeGlyphs( Source &source ) -> void {
        MKT_BEGIN_PROFILER();

        try {
            const auto page{ text::GenerateOutlineGlyphs( source.mFace, source.mPending ) };
            source.mPending.clear();

            CurveGlyphPage textures{
                .mCurves = asset::FontFactory::UploadTexels( mDevice, mUploads, page.mCurves, renderer::rhi::Format::eRGBA32_FLOAT ),
                .mBands = asset::FontFactory::UploadTexels( mDevice, mUploads, page.mBands, renderer::rhi::Format::eRG16_UINT ),
            };

            if ( !textures.mCurves || !textures.mBands ) {
                return;
            }

            core::u32 index{};

            if ( mFreePages.empty() ) {
                index = static_cast<core::u32>( mPages.size() );
                mPages.push_back( eastl::move( textures ) );
            }
            else {
                index = mFreePages.back();
                mFreePages.pop_back();
                mPages[index] = eastl::move( textures );
            }

            source.mPages.push_back( index );

            for ( const auto &glyph: page.mGlyphs ) {
                const auto found{ source.mGlyphs.find( glyph.mKey ) };

                if ( found != source.mGlyphs.end() && glyph.HasImage() ) {
                    auto &curve{ mGlyphs[found->second] };
                    curve.mBandTransform = glyph.mBandTransform;
                    curve.mBands = glyph.mBands;
                    curve.mPage = index;
                }
            }
        } catch ( const std::exception &error ) {
            source.mPending.clear();
            MKT_CORE_LOGGER_ERROR( "Letters of the interface could not be made: {}", error.what() );
        }

        ++mRevision;
    }

    auto CurveFontLoader::GetGlyphs() const -> eastl::span<const CurveGlyph> {
        return mGlyphs;
    }

    auto CurveFontLoader::GetPages() const -> eastl::span<const CurveGlyphPage> {
        return mPages;
    }

    auto CurveFontLoader::GetRevision() const -> core::u64 {
        return mRevision;
    }
}// namespace mikoto::imgui
