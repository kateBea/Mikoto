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

#ifndef MIKOTO_RHI_TEXTURE_HH
#define MIKOTO_RHI_TEXTURE_HH

#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Rhi/ShaderResource.hh>
#include <Rhi/Types.hh>
#include <Rhi/Utility.hh>

namespace mikoto::rhi {

    /**
     * Creation parameters for an RHI texture. It starts empty: what goes in is copied by a command list.
     */
    struct TextureCreateDescription {
        eastl::string mName{};

        core::u32 mWidth{};
        core::u32 mHeight{};
        core::u32 mDepth{ 1 }; /**< Voxel depth for Texture3D; other dimensions retain one. */
        core::u32 mMipCount{ 1 };

        TextureSubresourceSet mSubresourceSet{};

        ResourceType mResourceType{ ResourceType::eInvalid };

        Format mFormat{ Format::eRGBA8_SNORM };
        HeapType mHeapType{ HeapType::eDeviceLocal };
        Multisampling mMultisampling{ Multisampling::eMsaaX1 };
        TextureDimension mDimension{ TextureDimension::eTexture2D };

        TextureUsageFlags mUsage{ TextureUsageFlagsBits::None };

        auto SetName( eastl::string_view name ) -> TextureCreateDescription &;
        auto SetWidth( core::u32 width ) -> TextureCreateDescription &;
        auto SetHeight( core::u32 height ) -> TextureCreateDescription &;

        /** Sets the voxel depth of a 3D texture, independently of array layers. */
        auto SetDepth( core::u32 depth ) -> TextureCreateDescription &;
        auto SetMipCount( core::u32 count ) -> TextureCreateDescription &;

        auto SetFormat( Format usage ) -> TextureCreateDescription &;
        auto SetHeapType( HeapType heapType ) -> TextureCreateDescription &;
        auto SetDimensions( TextureDimension dimensions ) -> TextureCreateDescription &;
        auto SetMultisampling( Multisampling sampleCount ) -> TextureCreateDescription &;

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
        eastl::string mName{};

        core::f32 mMipLevels{ 1.0f };
        core::f32 mMaxAnisotropy{ 1.0f };
        core::f32 mMipBias{}; /**< in mips; below zero is sharper */

        CompareOp mCompareOp{ CompareOp::eNever };

        SamplerMipmapMode mMipMapMode{ SamplerMipmapMode::eLinear };

        SamplerFilter mMinFilter{ SamplerFilter::eNearest };
        SamplerFilter mMagFilter{ SamplerFilter::eNearest };
        SamplerWrapMode mWrapU{ SamplerWrapMode::eRepeat };
        SamplerWrapMode mWrapV{ SamplerWrapMode::eRepeat };
        SamplerWrapMode mWrapW{ SamplerWrapMode::eRepeat };

        Color mBorderColor{ 0.0f, 0.0f, 0.0f, 1.0f };

        auto SetName( eastl::string_view name ) -> SamplerCreateDescription &;
        auto SetMipLevels( float mipLevels ) -> SamplerCreateDescription &;
        auto SetMaxAnisotropy( float anisotropy ) -> SamplerCreateDescription &;
        auto SetMipBias( float mips ) -> SamplerCreateDescription &;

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
    class ISampler : public ShaderResource {
    public:
        using ShaderResource::Initialize;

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
     */
    class ITexture : public ShaderResource {
    public:
        /** The layout of a texture that nothing has used yet: where its first barrier starts from. */
        MKT_NODISCARD virtual auto GetInitialLayout() const -> TextureLayoutFlags = 0;

        /**
         * Returns the texture format.
         */
        MKT_NODISCARD virtual auto GetFormat() const -> Format = 0;

        /**
         * Returns the base mip width in texels.
         */
        MKT_NODISCARD virtual auto GetWidth() const -> core::u32 = 0;

        /**
         * Returns the base mip height in texels.
         */
        MKT_NODISCARD virtual auto GetHeight() const -> core::u32 = 0;

        /** 
         * Returns mip-zero voxel depth. Non-volume textures return one. 
         */
        MKT_NODISCARD virtual auto GetDepth() const -> core::u32 = 0;

        /**
         * Returns the declared texture usages.
         */
        MKT_NODISCARD virtual auto GetTextureUsage() const -> TextureUsageFlags = 0;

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

        /** 
         * Logical texel/block storage, excluding driver alignment and allocation overhead. 
         */
        MKT_NODISCARD virtual auto GetStorageSizeBytes() const -> core::usize = 0;

        /**
         * Destroys the texture.
         */
        ~ITexture() override = default;
    };

    using TextureHandle = core::Ref<ITexture>;
}// namespace mikoto::rhi

#endif// MIKOTO_RHI_TEXTURE_HH