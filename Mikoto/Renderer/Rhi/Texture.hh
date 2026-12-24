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

#ifndef MIKOTO_RENDERER_RHI_TEXTURE_HH
#define MIKOTO_RENDERER_RHI_TEXTURE_HH

#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Assets/Image.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Memory/BufferSpan.hh>

#include <Renderer/Rhi/DeviceObject.hh>
#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/Utility.hh>

namespace mikoto::renderer::rhi {

    /**
     * Creation parameters for an RHI texture and its optional CPU initializer.
     */
    struct TextureCreateDescription {
        eastl::string mName{};

        core::u32 mWidth{};
        core::u32 mHeight{};
        core::u32 mDepth{ 1 }; /**< Voxel depth for Texture3D; other dimensions retain one. */
        core::u32 mMipCount{ 1 };

        bool mKeepInitializerResources{ false };

        /**
         * Only one of these can be used, this is provided so we can
         * initialize a GPU texture from an Image or a buffer of raw bytes from CPU side
         */
        asset::ImageHandle mImageHandle{};

        /**
         * Can init texture from a buffer as well, example usages are noise texture
         * from SSAO
         */
        memory::BufferSpanHandle mBufferSpan{};

        TextureSubresourceSet mSubresourceSet{};

        ResourceType mResourceType{ ResourceType::eInvalid };
        TextureLayoutFlags mInitialLayout{ TextureLayoutBits::Unknown };

        /** Layout established by Initialize; subsequent uses belong to command buffers. */
        constexpr auto SetInitialLayout( TextureLayoutFlags layout ) -> TextureCreateDescription& {
            mInitialLayout = layout;
            return *this;
        }

        Format mFormat{ Format::eRGBA8_SNORM };
        HeapType mHeapType{ HeapType::eDeviceLocal };
        Multisampling mMultisampling{ Multisampling::eMsaaX1 };
        TextureDimension mDimension{ TextureDimension::eTexture2D };

        TextureUsageFlags mUsage{ TextureUsageFlagsBits::None };

        /**
         * Sets a backend debug name.
         */
        auto SetName( eastl::string_view name ) -> TextureCreateDescription &;

        auto SetWidth( core::u32 width ) -> TextureCreateDescription &;

        auto SetHeight( core::u32 height ) -> TextureCreateDescription &;

        /** Sets the voxel depth of a 3D texture, independently of array layers. */
        auto SetDepth( core::u32 depth ) -> TextureCreateDescription &;

        auto SetMipCount( core::u32 count ) -> TextureCreateDescription &;

        /**
         * Uses @p image as initialization data and enables copy-destination usage.
         * Allocates at least the image's stored mip count, preserving larger explicit allocations.
         */
        auto SetImageData( asset::ImageHandle image ) -> TextureCreateDescription &;

        /**
         * Uses @p buffer as initialization data and enables copy-destination usage.
         */
        auto SetBufferData( memory::BufferSpanHandle buffer ) -> TextureCreateDescription &;

        auto SetHeapType( HeapType heapType ) -> TextureCreateDescription &;

        auto SetMultisampling( Multisampling sampleCount ) -> TextureCreateDescription &;

        auto SetFormat( Format usage ) -> TextureCreateDescription &;

        auto SetDimensions( TextureDimension dimensions ) -> TextureCreateDescription &;

        /**
         * Adds one or more intended texture usages.
         */
        auto SetUsage( TextureUsageFlags usage ) -> TextureCreateDescription &;

        auto SetResourceType( ResourceType usage ) -> TextureCreateDescription &;

        auto SetSubResources( const TextureSubresourceSet &subResources ) -> TextureCreateDescription &;

    };

    /**
     * Creation parameters for an RHI sampler.
     */
    struct SamplerCreateDescription {
        core::f32 mMipLevels{ 1.0f };
        core::f32 mMaxAnisotropy{ 1.0f };

        CompareOp mCompareOp{ CompareOp::eNever };

        SamplerMipmapMode mMipMapMode{ SamplerMipmapMode::eLinear };

        SamplerFilter mMinFilter{ SamplerFilter::eNearest };
        SamplerFilter mMagFilter{ SamplerFilter::eNearest };
        SamplerWrapMode mWrapU{ SamplerWrapMode::eRepeat };
        SamplerWrapMode mWrapV{ SamplerWrapMode::eRepeat };
        SamplerWrapMode mWrapW{ SamplerWrapMode::eRepeat };

        Color mBorderColor{ 0.0f, 0.0f, 0.0f, 1.0f };

        auto SetMipLevels( float mipLevels ) -> SamplerCreateDescription &;
        auto SetMaxAnisotropy( float anisotropy ) -> SamplerCreateDescription &;

        auto SetBorderColor( const Color &color ) -> SamplerCreateDescription &;

        auto SetMipmapMode( SamplerMipmapMode mode ) -> SamplerCreateDescription &;

        auto SetFilter( SamplerFilter filter ) -> SamplerCreateDescription &;

        auto SetMinFilter( SamplerFilter filter ) -> SamplerCreateDescription &;

        auto SetMagFilter( SamplerFilter filter ) -> SamplerCreateDescription &;

        auto SetWrap( SamplerWrapMode wrap ) -> SamplerCreateDescription &;

        auto SetWrapU( SamplerWrapMode wrap ) -> SamplerCreateDescription &;

        auto SetWrapV( SamplerWrapMode wrap ) -> SamplerCreateDescription &;

        auto SetWrapW( SamplerWrapMode wrap ) -> SamplerCreateDescription &;
    };

    /**
     * Backend-independent interface for immutable sampler state.
     */
    class ISampler : public DeviceObject {
    public:
        using DeviceObject::Initialize;

        /**
         * Returns the minification filter.
         */
        MKT_NODISCARD virtual auto GetMinFilter() const -> SamplerFilter = 0;

        /**
         * Returns the magnification filter.
         */
        MKT_NODISCARD virtual auto GetMagFilter() const -> SamplerFilter = 0;

        /**
         * Returns the U-axis wrapping mode.
         */
        MKT_NODISCARD virtual auto GetWrapU() const -> SamplerWrapMode = 0;

        /**
         * Returns the V-axis wrapping mode.
         */
        MKT_NODISCARD virtual auto GetWrapV() const -> SamplerWrapMode = 0;

        /**
         * Returns the W-axis wrapping mode.
         */
        MKT_NODISCARD virtual auto GetWrapW() const -> SamplerWrapMode = 0;

        /**
         * Returns the maximum mip level sampled by this sampler.
         */
        MKT_NODISCARD virtual auto GetMipLevels() const -> float = 0;

    protected:
        /**
         * Creates immutable sampler state in the active backend.
         */
        auto Initialize() -> void override = 0;

        /**
         * Releases native sampler state.
         */
        auto Destroy() -> void override = 0;
    };

    using SamplerHandle = core::Ref<ISampler>;

    /**
     * Backend-independent interface for a GPU texture.
     *
     * The texture may retain either an image initializer or a raw buffer
     * initializer, depending on how its creation description was populated.
     */
    class ITexture : public DeviceObject {
    public:
        /**
         * Returns the texture format.
         */
        /** Immutable initialized layout, used only when importing a previously unseen image. */
        MKT_NODISCARD virtual auto GetInitialLayout() const -> TextureLayoutFlags = 0;

        MKT_NODISCARD virtual auto GetFormat() const -> Format = 0;

        /**
         * Returns the base mip width in texels.
         */
        MKT_NODISCARD virtual auto GetWidth() const -> core::u32 = 0;

        /**
         * Returns the base mip height in texels.
         */
        MKT_NODISCARD virtual auto GetHeight() const -> core::u32 = 0;

        /** Returns mip-zero voxel depth. Non-volume textures return one. */
        MKT_NODISCARD virtual auto GetDepth() const -> core::u32 = 0;

        /**
         * Returns the declared texture usages.
         */
        MKT_NODISCARD virtual auto GetTextureUsage() const -> TextureUsageFlags = 0;

        /**
         * Returns the retained image initializer, if any.
         */
        MKT_NODISCARD virtual auto GetImage() const -> asset::ImageHandle = 0;

        /**
         * Returns the retained initializer byte count, or zero when no initializer was retained.
         */
        MKT_NODISCARD virtual auto GetSizeBytes() const -> core::usize = 0;

        /**
         * Returns the texture dimensionality.
         */
        MKT_NODISCARD virtual auto GetDimension() const -> TextureDimension = 0;

        /**
         * Returns the multisampling mode.
         */
        MKT_NODISCARD virtual auto GetSampleCount() const -> Multisampling = 0;

        /**
         * Returns the number of mip levels.
         */
        MKT_NODISCARD virtual auto GetMipLevelCount() const -> core::u32 = 0;
        /** Logical texel/block storage, excluding driver alignment and allocation overhead. */
        MKT_NODISCARD virtual auto GetStorageSizeBytes() const -> core::usize = 0;

        /**
         * Destroys the texture.
         */
        ~ITexture() override = default;
    };

    using TextureHandle = core::Ref<ITexture>;
}// namespace mikoto::renderer::rhi

#endif// MIKOTO_RENDERER_RHI_TEXTURE_HH
