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
#include <EASTL/utility.h>

#include <glm/glm.hpp>

#include <Core/Exception.hh>

#include <Assets/AssetTexture.hh>

#include <Renderer/Rhi/Texture.hh>

namespace mikoto::asset {

    static constexpr core::f32 kFadeSeconds{ 0.25f };

    auto TextureLoadDescription::SetPath( const filesystem::Path& path ) -> TextureLoadDescription& {
        MKT_BEGIN_PROFILER();
        mPath = path;
        return *this;
    }

    auto TextureLoadDescription::SetDimensions( renderer::rhi::TextureDimension dim ) -> TextureLoadDescription& {
        MKT_BEGIN_PROFILER();
        mDimension = dim;
        return *this;
    }

    auto TextureLoadDescription::GetVariant() const -> core::u32 {
        return static_cast<core::u32>( mKind ) + ( mIsStreamed ? static_cast<core::u32>( TextureKind::eCount ) : 0u );
    }

    Texture::Texture( core::Ref<renderer::rhi::ITexture> resource, AssetRef<Texture> reference, TextureKind kind )
        : mReference{ eastl::move( reference ) },
          mResource{ eastl::move( resource ) },
          mKind{ kind } {
        if ( !mResource ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot construct Texture without a resource." );
        }
    }

    Texture::~Texture() = default;

    auto Texture::SetStream( const core::uint2 size, eastl::vector<TextureStreamLevel> levels, const core::u32 firstLevel ) -> void {
        mWholeSize = size;
        mLevels = eastl::move( levels );
        mFirstLevel = firstLevel;
    }

    auto Texture::SetResident( core::Ref<renderer::rhi::ITexture> resource, const core::u32 firstLevel ) -> void {
        if ( firstLevel < mFirstLevel ) {
            mFadeFromSize = mLevels[mFirstLevel].mSize;
            mFadeStart = std::chrono::steady_clock::now();
        }

        mResource = eastl::move( resource );
        mFirstLevel = firstLevel;
    }

    auto Texture::Request( const core::u32 size ) -> void {
        auto current{ mRequestedSize.load() };

        while ( size > current && !mRequestedSize.compare_exchange_weak( current, size ) ) {
            // Another view asked in between; current holds what it wrote.
        }
    }

    auto Texture::AgeRequests() -> void {
        mOlderRequestedSize.store( mRequestedSize.exchange( 0 ) );
    }

    auto Texture::IsStreamed() const -> bool {
        return !mLevels.empty();
    }

    auto Texture::GetFirstLevel() const -> core::u32 {
        return mFirstLevel;
    }

    auto Texture::GetRequestedSize() const -> core::u32 {
        return eastl::max( mRequestedSize.load(), mOlderRequestedSize.load() );
    }

    auto Texture::GetStreamLevels() const -> const eastl::vector<TextureStreamLevel>& {
        return mLevels;
    }

    auto Texture::FindLevel( const core::u32 size ) const -> core::u32 {
        core::u32 found{};

        for ( core::u32 level{}; level < mLevels.size(); ++level ) {
            if ( level > 0 && mLevels[level].mSize < size ) {
                break;
            }

            if ( mLevels[level].mCanBeFirst ) {
                found = level;
            }
        }

        return found;
    }

    auto Texture::GetFadeSize() const -> core::f32 {
        if ( mFadeFromSize == 0 ) {
            return 0.0f;
        }

        const std::chrono::duration<core::f32> elapsed{ std::chrono::steady_clock::now() - mFadeStart };
        const auto progress{ elapsed.count() / kFadeSeconds };

        // Equal steps in time are equal steps in levels.
        const auto from{ static_cast<core::f32>( mFadeFromSize ) };
        return progress >= 1.0f ? 0.0f : from * glm::pow( static_cast<core::f32>( mLevels[mFirstLevel].mSize ) / from, progress );
    }

    auto Texture::GetKind() const -> TextureKind {
        return mKind;
    }

    auto Texture::GetVariant() const -> core::u32 {
        return static_cast<core::u32>( mKind ) + ( IsStreamed() ? static_cast<core::u32>( TextureKind::eCount ) : 0u );
    }

    auto Texture::GetResource() const -> core::Ref<renderer::rhi::ITexture> {
        return mResource;
    }

    auto Texture::GetFormat() const -> renderer::rhi::Format {
        return mResource->GetFormat();
    }

    auto Texture::GetWidth() const -> core::u32 {
        return IsStreamed() ? mWholeSize.x : mResource->GetWidth();
    }

    auto Texture::GetHeight() const -> core::u32 {
        return IsStreamed() ? mWholeSize.y : mResource->GetHeight();
    }

    auto Texture::GetTextureUsage() const -> renderer::rhi::TextureUsageFlags {
        return mResource->GetTextureUsage();
    }

    auto Texture::GetSourcePath() const -> const filesystem::Path& {
        return mReference.GetPath();
    }

    auto Texture::GetDimension() const -> renderer::rhi::TextureDimension {
        return mResource->GetDimension();
    }

    auto Texture::GetSampleCount() const -> renderer::rhi::Multisampling {
        return mResource->GetSampleCount();
    }

    auto Texture::GetMipLevelCount() const -> core::u32 {
        return mResource->GetMipLevelCount();
    }

    auto Texture::GetStorageSizeBytes() const -> core::usize {
        return mResource->GetStorageSizeBytes();
    }

    auto Texture::CanEvict() const -> bool {
        return mResource->GetRefCount() == 1;
    }

    auto Texture::GetResidentMemoryUsage() const -> AssetMemoryUsage {
        return { sizeof( *this ), mResource->GetStorageSizeBytes() };
    }
}// namespace mikoto::asset
