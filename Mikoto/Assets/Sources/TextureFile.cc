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

#include <bit>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <zstd.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Assets/ImageProcessing.hh>
#include <Assets/TextureFile.hh>

namespace mikoto::asset {
    using namespace mikoto::core;

    static_assert( std::endian::native == std::endian::little, "KTX2 files are little-endian and read as they are." );

    // supercompressionScheme
    static constexpr u32 kSchemeNone{ 0 };
    static constexpr u32 kSchemeZstandard{ 2 };

    // Values and keys together; what WriteImageCompressed adds is far smaller.
    static constexpr u32 kMaximumKeyValueBytes{ 64 * 1024 };
    static constexpr u32 kMaximumLevels{ 32 };
    static constexpr u32 kKeyValueAlignment{ 4 };

    // The file's first bytes, as the specification lays them out.
    struct KtxHeader {
        eastl::array<ubyte, 12> mIdentifier{};
        u32 mVulkanFormat{};
        u32 mTypeSize{};
        u32 mPixelWidth{};
        u32 mPixelHeight{};
        u32 mPixelDepth{};
        u32 mLayerCount{};
        u32 mFaceCount{};
        u32 mLevelCount{};
        u32 mSupercompressionScheme{};
        u32 mDescriptorOffset{};
        u32 mDescriptorBytes{};
        u32 mKeyValueOffset{};
        u32 mKeyValueBytes{};
        u32 mGlobalOffset[2]{};
        u32 mGlobalBytes[2]{};
    };

    static_assert( sizeof( KtxHeader ) == 80 );

    auto TextureFile::Open( const filesystem::Path &path ) -> eastl::optional<TextureFile> {
        MKT_BEGIN_PROFILER();
        std::ifstream input{ path.GetPathTyped<std::filesystem::path>(), std::ios::binary };
        KtxHeader header{};

        if ( !input.read( reinterpret_cast<char *>( &header ), sizeof( header ) ) || header.mIdentifier != kKtx2Signature ) {
            return eastl::nullopt;
        }

        const bool isPlain2D{ header.mPixelWidth > 0 && header.mPixelHeight > 0 && header.mPixelDepth == 0 && header.mLayerCount == 0 && header.mFaceCount == 1 };
        const bool isReadable{ header.mSupercompressionScheme == kSchemeNone || header.mSupercompressionScheme == kSchemeZstandard };

        if ( !isPlain2D || !isReadable || header.mLevelCount == 0 || header.mLevelCount > kMaximumLevels || header.mKeyValueBytes > kMaximumKeyValueBytes ) {
            return eastl::nullopt;
        }

        TextureFile file{};
        file.mPath = path;
        file.mWidth = header.mPixelWidth;
        file.mHeight = header.mPixelHeight;
        file.mIsCompressed = header.mSupercompressionScheme == kSchemeZstandard;

        try {
            file.mFormat = GetKtxImageFormat( header.mVulkanFormat );
        } catch ( const std::exception & ) {
            return eastl::nullopt;
        }

        file.mLevels.resize( header.mLevelCount );
        input.read( reinterpret_cast<char *>( file.mLevels.data() ), static_cast<std::streamsize>( file.mLevels.size() * sizeof( Level ) ) );

        for ( u32 level{}; level < header.mLevelCount; ++level ) {
            const auto &entry{ file.mLevels[level] };
            const bool isWhole{ file.mIsCompressed || entry.mStoredBytes == entry.mBytes };

            if ( !input || !isWhole || entry.mBytes != GetImageLevelBytes( file.mFormat, file.GetWidth( level ), file.GetHeight( level ) ) ||
                 entry.mStoredBytes > ZSTD_compressBound( entry.mBytes ) ) {
                return eastl::nullopt;
            }
        }

        if ( header.mKeyValueBytes > 0 ) {
            eastl::string keyValues( header.mKeyValueBytes, '\0' );
            input.seekg( header.mKeyValueOffset );

            if ( !input.read( keyValues.data(), static_cast<std::streamsize>( keyValues.size() ) ) ) {
                return eastl::nullopt;
            }

            file.ReadStamp( keyValues );
        }

        return file;
    }

    // Entries follow each other: a length, then a key that ends in a zero, then its value.
    auto TextureFile::ReadStamp( const eastl::string_view keyValues ) -> void {
        usize offset{};

        while ( offset + sizeof( u32 ) <= keyValues.size() ) {
            u32 length{};
            std::memcpy( &length, keyValues.data() + offset, sizeof( length ) );
            offset += sizeof( length );

            if ( length > keyValues.size() - offset ) {
                return;
            }

            const auto entry{ keyValues.substr( offset, length ) };
            const auto end{ entry.find( '\0' ) };

            if ( end != eastl::string_view::npos && entry.substr( 0, end ) == kImageStampKey ) {
                const auto value{ entry.substr( end + 1 ) };
                mStamp.assign( value.data(), value.size() );
                return;
            }

            offset += ( usize{ length } + kKeyValueAlignment - 1 ) / kKeyValueAlignment * kKeyValueAlignment;
        }
    }

    auto TextureFile::Read( const u32 firstLevel ) const -> ImageHandle {
        MKT_BEGIN_PROFILER();

        if ( firstLevel >= GetLevelCount() ) {
            MKT_THROW_RUNTIME_ERROR( "A texture file was asked for a level it does not have." );
        }

        std::ifstream input{ mPath.GetPathTyped<std::filesystem::path>(), std::ios::binary };
        eastl::vector<ubyte> pixels( GetBytes( firstLevel ) );
        eastl::vector<ubyte> stored{};
        usize offset{};

        for ( u32 level{ firstLevel }; level < GetLevelCount(); ++level ) {
            const auto &entry{ mLevels[level] };
            const auto bytes{ static_cast<usize>( entry.mBytes ) };
            auto *target{ pixels.data() + offset };

            if ( mIsCompressed ) {
                stored.resize( static_cast<usize>( entry.mStoredBytes ) );
                target = stored.data();
            }

            input.seekg( static_cast<std::streamoff>( entry.mOffset ) );

            if ( !input.read( reinterpret_cast<char *>( target ), static_cast<std::streamsize>( entry.mStoredBytes ) ) ) {
                MKT_THROW_RUNTIME_ERROR( "Cannot read a level of a texture file." );
            }

            if ( mIsCompressed && ZSTD_decompress( pixels.data() + offset, bytes, stored.data(), stored.size() ) != bytes ) {
                MKT_THROW_RUNTIME_ERROR( "A level of a texture file is damaged." );
            }

            offset += bytes;
        }

        auto image{ ImageHandle::New() };
        image->mFormat = mFormat;
        image->mWidth = GetWidth( firstLevel );
        image->mHeight = GetHeight( firstLevel );
        image->mMipCount = GetLevelCount() - firstLevel;
        image->mChannels = mFormat == ImageFormat::eCompressed_BC6 ? 3 : 4;
        image->mBufferSpan = memory::BufferSpanHandle::New( pixels.data(), pixels.size() );
        ValidateImage( image );

        return image;
    }

    auto TextureFile::GetWidth( const u32 level ) const -> u32 {
        return eastl::max( 1u, mWidth >> level );
    }

    auto TextureFile::GetHeight( const u32 level ) const -> u32 {
        return eastl::max( 1u, mHeight >> level );
    }

    auto TextureFile::GetFormat() const -> ImageFormat {
        return mFormat;
    }

    auto TextureFile::GetLevelCount() const -> u32 {
        return static_cast<u32>( mLevels.size() );
    }

    auto TextureFile::GetBytes( const u32 firstLevel ) const -> usize {
        usize bytes{};

        for ( u32 level{ firstLevel }; level < GetLevelCount(); ++level ) {
            bytes += static_cast<usize>( mLevels[level].mBytes );
        }

        return bytes;
    }

    auto TextureFile::GetStamp() const -> eastl::string_view {
        return mStamp;
    }
}
