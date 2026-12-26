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

#ifndef MIKOTO_ASSETS_ASSET_TEXTURE_HH
#define MIKOTO_ASSETS_ASSET_TEXTURE_HH

#include <chrono>

#include <EASTL/atomic.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Assets/Asset.hh>
#include <Assets/Image.hh>

#include <Renderer/Rhi/Texture.hh>

namespace mikoto::asset {

    /** Which image to load, and as what kind of texture. */
    struct TextureLoadDescription {
        filesystem::Path mPath{};
        LoadPriority mPriority{ LoadPriority::eNormal };
        renderer::rhi::TextureDimension mDimension{ renderer::rhi::TextureDimension::eTexture2D };
        TextureKind mKind{ TextureKind::eImage };

        /**
         * Starts small and grows as far as the picture needs it ( Texture::Request ). Only for users
         * that ask every frame; the others get a whole texture. Without a cooked file, or on
         * D3D11 and OpenGL, the texture is whole anyway.
         */
        bool mIsStreamed{};

        auto SetPath( const filesystem::Path& path ) -> TextureLoadDescription&;
        auto SetDimensions( renderer::rhi::TextureDimension dim ) -> TextureLoadDescription&;

        /** One file can be loaded as several kinds at once, each a texture of its own. */
        MKT_NODISCARD auto GetVariant() const -> core::u32;
    };

    /** One level of a texture that is partly in memory. */
    struct TextureStreamLevel {
        core::u32 mSize{};   /**< the longer side in texels */
        core::usize mBytes{};/**< of this level and every smaller one */
        bool mCanBeFirst{};  /**< Blocks need a first level that is a multiple of four texels. */
    };

    /** Owns the runtime resource; scenes keep AssetRef/AssetHandle instead of backend objects. */
    class Texture final : public core::ReferenceCounted<Texture> {
    public:
        using Description = TextureLoadDescription;
        static constexpr AssetType kType{ AssetType::eTexture };
        static constexpr core::u32 kVariantCount{ static_cast<core::u32>( TextureKind::eCount ) * 2 };

        /** For Request: every texel there is. */
        static constexpr core::u32 kWholeSize{ 1u << 14 };

    public:
        explicit Texture( core::Ref<renderer::rhi::ITexture> resource, AssetRef<Texture> reference = {}, TextureKind kind = TextureKind::eImage );

        // ===============================
        // Streaming
        // ===============================

        /** Makes the resource the first of many: what the file holds, and which level the resource starts at. */
        auto SetStream( core::uint2 size, eastl::vector<TextureStreamLevel> levels, core::u32 firstLevel ) -> void;

        /** Replaces the resource by one that starts at another level. Engine thread, between frames. */
        auto SetResident( core::Ref<renderer::rhi::ITexture> resource, core::u32 firstLevel ) -> void;

        /**
         * Says how large the picture needs the texture, in texels along its longer side. The largest
         * request of the last seconds counts. Nothing happens to a texture that is not streamed.
         */
        auto Request( core::u32 size ) -> void;

        /** Forgets the older half of the requests. */
        auto AgeRequests() -> void;

        MKT_NODISCARD auto IsStreamed() const -> bool;
        MKT_NODISCARD auto GetFirstLevel() const -> core::u32;
        MKT_NODISCARD auto GetRequestedSize() const -> core::u32;
        MKT_NODISCARD auto GetStreamLevels() const -> const eastl::vector<TextureStreamLevel>&;

        /** The first level that is large enough for a size, among those the texture can start at. */
        MKT_NODISCARD auto FindLevel( core::u32 size ) const -> core::u32;

        /**
         * The size a texture that just grew may show, rising from its old one for a moment so nothing
         * pops. Zero once it shows everything it has.
         */
        MKT_NODISCARD auto GetFadeSize() const -> core::f32;

        MKT_NODISCARD auto CanEvict() const -> bool;

        MKT_NODISCARD auto GetKind() const -> TextureKind;
        MKT_NODISCARD auto GetVariant() const -> core::u32;

        MKT_NODISCARD auto GetWidth() const -> core::u32;
        MKT_NODISCARD auto GetHeight() const -> core::u32;

        MKT_NODISCARD auto GetFormat() const -> renderer::rhi::Format;
        MKT_NODISCARD auto GetSampleCount() const -> renderer::rhi::Multisampling;
        MKT_NODISCARD auto GetDimension() const -> renderer::rhi::TextureDimension;
        MKT_NODISCARD auto GetTextureUsage() const -> renderer::rhi::TextureUsageFlags;

        MKT_NODISCARD auto GetResource() const -> core::Ref<renderer::rhi::ITexture>;

        MKT_NODISCARD auto GetMipLevelCount() const -> core::u32;
        MKT_NODISCARD auto GetStorageSizeBytes() const -> core::usize;
        MKT_NODISCARD auto GetResidentMemoryUsage() const -> AssetMemoryUsage;

        MKT_NODISCARD auto GetSourcePath() const -> const filesystem::Path&;

        ~Texture() override;

    private:
        AssetRef<Texture> mReference{};
        core::Ref<renderer::rhi::ITexture> mResource{};
        TextureKind mKind{ TextureKind::eImage };

        // Streaming; no levels when the resource is all there is.
        core::uint2 mWholeSize{};
        eastl::vector<TextureStreamLevel> mLevels{};
        core::u32 mFirstLevel{};

        core::u32 mFadeFromSize{};
        std::chrono::steady_clock::time_point mFadeStart{};

        // Views on other threads ask as well.
        eastl::atomic<core::u32> mRequestedSize{};
        eastl::atomic<core::u32> mOlderRequestedSize{};
    };
}// namespace mikoto::asset
#endif// MIKOTO_ASSETS_ASSET_TEXTURE_HH
