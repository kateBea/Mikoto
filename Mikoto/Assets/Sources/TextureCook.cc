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

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/atomic.h>
#include <EASTL/optional.h>
#include <EASTL/vector.h>

#include <glm/gtc/packing.hpp>
#include <glm/glm.hpp>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Logging/Logger.hh>

#include <Filesystem/CacheDirectories.hh>
#include <Filesystem/File.hh>

#include <Assets/ImageProcessing.hh>
#include <Assets/TextureCook.hh>
#include <Assets/Utility.hh>

namespace mikoto::asset {
    using namespace mikoto::core;

    namespace fs = std::filesystem;

    // Bump it when an encoder or the averaging changes, so textures are cooked again.
    static constexpr u32 kTextureCacheVersion{ 6 };

    static constexpr u32 kBlockSide{ 4 };
    static constexpr usize kChannels{ 4 };

    // Images up to this many blocks are done sooner by one thread than by waking the others.
    static constexpr usize kSerialBlockLimit{ 512 };

    // The largest half float, the brightest BC6H can store.
    static constexpr f32 kMaximumLight{ 65504.0f };

    // ===============================
    // Progress
    // ===============================

    struct CompressionActivity;

    struct CompressionActivities {
        std::mutex mMutex{};
        eastl::vector<const CompressionActivity *> mActive{};
    };

    static auto GetActiveCompressions() -> CompressionActivities & {
        static CompressionActivities activities{};
        return activities;
    }

    // Registered while an image is compressed. Workers count whole rows, so no lock is taken for a block.
    struct CompressionActivity {
        TextureCompressionProgress mProgress{};
        eastl::atomic<usize> mCompleted{};

        CompressionActivity( const Image &image, const ImageFormat format, const usize blocks )
            : mProgress{
                .mPath = image.mFileHandle ? image.mFileHandle->GetPath() : filesystem::Path{},
                .mWidth = image.mWidth,
                .mHeight = image.mHeight,
                .mFormat = format,
                .mTotalBlocks = blocks,
            } {
            auto &activities{ GetActiveCompressions() };
            const std::lock_guard lock{ activities.mMutex };
            activities.mActive.push_back( this );
        }

        ~CompressionActivity() {
            auto &activities{ GetActiveCompressions() };
            const std::lock_guard lock{ activities.mMutex };
            activities.mActive.erase( eastl::find( activities.mActive.begin(), activities.mActive.end(), this ) );
        }

        DISABLE_COPY_AND_MOVE_FOR( CompressionActivity );
    };

    auto GetTextureCompressionProgress() -> eastl::vector<TextureCompressionProgress> {
        auto &activities{ GetActiveCompressions() };
        const std::lock_guard lock{ activities.mMutex };
        eastl::vector<TextureCompressionProgress> result{};
        result.reserve( activities.mActive.size() );

        for ( const auto *activity: activities.mActive ) {
            result.push_back( activity->mProgress );
            result.back().mCompletedBlocks = activity->mCompleted.load( eastl::memory_order_relaxed );
        }

        return result;
    }

    auto SetTextureCompressionWorkerCount( const u32 count ) -> void {
        SetImportWorkerCount( count );
    }

    auto GetTextureCompressionWorkerCount() -> u32 {
        return GetImportWorkerCount();
    }

    // ===============================
    // Levels
    // ===============================

    // A level's place in an image's bytes. Levels follow each other without gaps.
    struct ImageLevel {
        usize mOffset{};
        u32 mWidth{};
        u32 mHeight{};
    };

    static auto GetLevels( const u32 width, const u32 height, const u32 count, const ImageFormat format ) -> eastl::vector<ImageLevel> {
        eastl::vector<ImageLevel> levels( count );
        usize offset{};

        for ( u32 index{}; index < count; ++index ) {
            levels[index] = ImageLevel{
                .mOffset = offset,
                .mWidth = eastl::max( 1u, width >> index ),
                .mHeight = eastl::max( 1u, height >> index ),
            };
            offset += GetImageLevelBytes( format, levels[index].mWidth, levels[index].mHeight );
        }

        return levels;
    }

    static auto GetPixels( const Image &image ) -> const ubyte * {
        return static_cast<const ubyte *>( image.mBufferSpan->GetData() );
    }

    // The same image with other bytes.
    static auto WithPixels( const Image &image, const ImageFormat format, const u32 mipCount, const eastl::vector<ubyte> &pixels ) -> ImageHandle {
        auto result{ ImageHandle::New() };
        result->mFileHandle = image.mFileHandle;
        result->mWidth = image.mWidth;
        result->mHeight = image.mHeight;
        result->mChannels = 4;
        result->mMipCount = mipCount;
        result->mFormat = format;
        result->mKind = image.mKind;
        result->mIsPreview = image.mIsPreview;
        result->mBufferSpan = memory::BufferSpanHandle::New( pixels.data(), pixels.size() );
        return result;
    }

    static auto DecodeSrgb( const f32 value ) -> f32 {
        return value <= 0.04045f ? value / 12.92f : std::pow( ( value + 0.055f ) / 1.055f, 2.4f );
    }

    static auto EncodeSrgb( const f32 value ) -> f32 {
        return value <= 0.0031308f ? value * 12.92f : 1.055f * std::pow( value, 1.0f / 2.4f ) - 0.055f;
    }

    static auto GetSrgbTable() -> const eastl::array<f32, 256> & {
        static const auto table{ [] {
            eastl::array<f32, 256> values{};

            for ( usize index{}; index < values.size(); ++index ) {
                values[index] = DecodeSrgb( static_cast<f32>( index ) / 255.0f );
            }

            return values;
        }() };

        return table;
    }

    static auto IsColor( const TextureKind kind ) -> bool {
        return kind == TextureKind::eImage || kind == TextureKind::eColor;
    }

    // A stored texel as numbers that may be averaged: linear light, or a direction.
    static auto LoadTexel( const ubyte *pixel, const TextureKind kind, const bool isFloat ) -> float4 {
        if ( isFloat ) {
            float4 value{};
            std::memcpy( &value, pixel, sizeof( value ) );
            return value;
        }

        if ( IsColor( kind ) ) {
            const auto &linear{ GetSrgbTable() };
            return { linear[pixel[0]], linear[pixel[1]], linear[pixel[2]], pixel[3] / 255.0f };
        }

        const float4 value{ float4{ pixel[0], pixel[1], pixel[2], pixel[3] } / 255.0f };
        return kind == TextureKind::eNormal ? float4{ float3{ value } * 2.0f - 1.0f, value.w } : value;
    }

    static auto StoreTexel( float4 value, const TextureKind kind, const bool isFloat, ubyte *pixel ) -> void {
        if ( isFloat ) {
            std::memcpy( pixel, &value, sizeof( value ) );
            return;
        }

        if ( IsColor( kind ) ) {
            value = { EncodeSrgb( value.x ), EncodeSrgb( value.y ), EncodeSrgb( value.z ), value.w };
        }
        else if ( kind == TextureKind::eNormal ) {
            value = { float3{ value } * 0.5f + 0.5f, value.w };
        }

        const auto bytes{ glm::round( glm::clamp( value, 0.0f, 1.0f ) * 255.0f ) };

        for ( usize channel{}; channel < kChannels; ++channel ) {
            pixel[channel] = static_cast<ubyte>( bytes[static_cast<i32>( channel )] );
        }
    }

    // The texels of a finer level one texel of the next covers along an axis, and how much of each.
    // Odd sizes don't halve: the last texel counts too, in part.
    struct Footprint {
        u32 mFirst{};
        u32 mCount{};
        eastl::array<f32, 4> mWeights{};
    };

    static auto GetFootprint( const u32 index, const u32 size, const u32 nextSize ) -> Footprint {
        const f64 ratio{ static_cast<f64>( size ) / nextSize };
        const f64 begin{ index * ratio };
        const f64 end{ ( index + 1 ) * ratio };
        Footprint footprint{ .mFirst = static_cast<u32>( begin ) };

        for ( u32 texel{ footprint.mFirst }; texel < size && texel < end && footprint.mCount < footprint.mWeights.size(); ++texel ) {
            const f64 covered{ std::min( end, texel + 1.0 ) - std::max( begin, static_cast<f64>( texel ) ) };
            footprint.mWeights[footprint.mCount++] = static_cast<f32>( covered / ratio );
        }

        return footprint;
    }

    // Averages one level into the next. Colour counts as much as it is visible: a leaf's transparent
    // border must not darken it.
    static auto FilterLevel( const eastl::vector<float4> &source, const ImageLevel &from, const ImageLevel &to, const TextureKind kind,
        eastl::vector<float4> &destination ) -> void {
        constexpr f32 kInvisibleWeight{ 1.0f / 1024.0f };
        destination.resize( usize{ to.mWidth } * to.mHeight );

        const auto filterRow{ [&]( const usize row ) {
            const auto rows{ GetFootprint( static_cast<u32>( row ), from.mHeight, to.mHeight ) };

            for ( u32 column{}; column < to.mWidth; ++column ) {
                const auto columns{ GetFootprint( column, from.mWidth, to.mWidth ) };
                float4 sum{ 0.0f };
                f32 colorWeight{};

                for ( u32 y{}; y < rows.mCount; ++y ) {
                    for ( u32 x{}; x < columns.mCount; ++x ) {
                        const auto &texel{ source[usize{ rows.mFirst + y } * from.mWidth + columns.mFirst + x] };
                        const f32 weight{ rows.mWeights[y] * columns.mWeights[x] };
                        const f32 visible{ IsColor( kind ) ? weight * ( texel.w + kInvisibleWeight ) : weight };
                        sum += float4{ float3{ texel } * visible, texel.w * weight };
                        colorWeight += visible;
                    }
                }

                float3 color{ float3{ sum } / colorWeight };

                if ( kind == TextureKind::eNormal && glm::dot( color, color ) > 0.0f ) {
                    color = glm::normalize( color );
                }

                destination[row * to.mWidth + column] = float4{ color, sum.w };
            }
        } };

        if ( destination.size() <= kSerialBlockLimit * kBlockSide * kBlockSide ) {
            for ( usize row{}; row < to.mHeight; ++row ) {
                filterRow( row );
            }
        }
        else {
            RunImportJobs( to.mHeight, filterRow );
        }
    }

    auto GenerateImageMipChain( const ImageHandle &image ) -> ImageHandle {
        MKT_BEGIN_PROFILER();
        ValidateImage( image );

        if ( image->mMipCount > 1 || ( image->mWidth == 1 && image->mHeight == 1 ) || image->mKind == TextureKind::eData ) {
            return image;
        }

        // Only games for phones have it, and nothing there can take it apart.
        if ( image->mFormat == ImageFormat::eCompressed_ASTC ) {
            return image;
        }

        if ( IsBlockCompressed( image->mFormat ) ) {
            auto result{ CompressImage( GenerateImageMipChain( DecompressImage( image ) ) ) };

            // The first level stays as its author compressed it.
            if ( result->mFormat == image->mFormat ) {
                eastl::vector<ubyte> pixels{ GetPixels( *result ), GetPixels( *result ) + result->mBufferSpan->GetSize() };
                std::memcpy( pixels.data(), image->mBufferSpan->GetData(), image->mBufferSpan->GetSize() );
                result->mBufferSpan = memory::BufferSpanHandle::New( pixels.data(), pixels.size() );
            }

            return result;
        }

        const bool isFloat{ image->mFormat == ImageFormat::eRGBA32_FLOAT };
        const usize texelBytes{ GetImageLevelBytes( image->mFormat, 1, 1 ) };
        const u32 mipCount{ static_cast<u32>( std::bit_width( eastl::max( image->mWidth, image->mHeight ) ) ) };
        const auto levels{ GetLevels( image->mWidth, image->mHeight, mipCount, image->mFormat ) };
        const auto *base{ GetPixels( *image ) };

        eastl::vector<ubyte> pixels( levels.back().mOffset + texelBytes );
        std::memcpy( pixels.data(), base, image->mBufferSpan->GetSize() );

        // Levels are averaged from each other before they are rounded to bytes.
        eastl::vector<float4> current( usize{ image->mWidth } * image->mHeight );
        eastl::vector<float4> next{};

        for ( usize texel{}; texel < current.size(); ++texel ) {
            current[texel] = LoadTexel( base + texel * texelBytes, image->mKind, isFloat );
        }

        for ( u32 index{ 1 }; index < mipCount; ++index ) {
            FilterLevel( current, levels[index - 1], levels[index], image->mKind, next );

            for ( usize texel{}; texel < next.size(); ++texel ) {
                StoreTexel( next[texel], image->mKind, isFloat, pixels.data() + levels[index].mOffset + texel * texelBytes );
            }

            eastl::swap( current, next );
        }

        return WithPixels( *image, image->mFormat, mipCount, pixels );
    }

    // ===============================
    // Blocks
    // ===============================

    auto GetCookedFormat( const TextureKind kind, const ImageFormat source, const TextureBlocks blocks ) -> ImageFormat {
        if ( IsBlockCompressed( source ) || kind == TextureKind::eData ) {
            return source;
        }

        if ( source == ImageFormat::eRGBA32_FLOAT ) {
            return ImageFormat::eCompressed_BC6;
        }

        if ( blocks == TextureBlocks::ePhone ) {
            return ImageFormat::eCompressed_ASTC;
        }

        switch ( kind ) {
            case TextureKind::eNormal:
                return ImageFormat::eCompressed_BC5;
            case TextureKind::eMask:
                return ImageFormat::eCompressed_BC4;
            default:
                return ImageFormat::eCompressed_BC7;
        }
    }

    // BC6H has no opacity and no sign.
    static auto CanStoreLight( const Image &image ) -> bool {
        const auto *pixels{ GetPixels( image ) };

        for ( usize offset{}; offset < image.mBufferSpan->GetSize(); offset += sizeof( float4 ) ) {
            float4 value{};
            std::memcpy( &value, pixels + offset, sizeof( value ) );

            // Written so that a value that is not a number fails as well.
            const bool isStorable{ value.x >= 0.0f && value.y >= 0.0f && value.z >= 0.0f &&
                                   value.x <= kMaximumLight && value.y <= kMaximumLight && value.z <= kMaximumLight };

            if ( value.w != 1.0f || !isStorable ) {
                return false;
            }
        }

        return true;
    }

    // Four rows of texels as the encoders take them. The last texels repeat where the image ends inside a block.
    static auto LoadBlockRow( const Image &image, const ImageLevel &level, const u32 blockRow, const u32 blocks, eastl::vector<ubyte> &pixels ) -> void {
        const bool isFloat{ image.mFormat == ImageFormat::eRGBA32_FLOAT };
        const usize sourceBytes{ GetImageLevelBytes( image.mFormat, 1, 1 ) };
        const usize texelBytes{ isFloat ? kChannels * sizeof( u16 ) : kChannels };
        const auto *source{ GetPixels( image ) + level.mOffset };
        const u32 width{ blocks * kBlockSide };
        pixels.resize( usize{ width } * kBlockSide * texelBytes );

        for ( u32 y{}; y < kBlockSide; ++y ) {
            const u32 row{ eastl::min( blockRow * kBlockSide + y, level.mHeight - 1 ) };

            for ( u32 x{}; x < width; ++x ) {
                const auto *texel{ source + ( usize{ row } * level.mWidth + eastl::min( x, level.mWidth - 1 ) ) * sourceBytes };
                auto *output{ pixels.data() + ( usize{ y } * width + x ) * texelBytes };

                if ( isFloat ) {
                    float4 value{};
                    std::memcpy( &value, texel, sizeof( value ) );
                    const auto halves{ glm::packHalf4x16( value ) };
                    std::memcpy( output, &halves, sizeof( halves ) );
                }
                else {
                    std::memcpy( output, texel, texelBytes );
                }
            }
        }
    }

    auto CompressImage( const ImageHandle &image, const EncodeQuality quality, const TextureBlocks target ) -> ImageHandle {
        MKT_BEGIN_PROFILER();
        ValidateImage( image );

        const auto format{ GetCookedFormat( image->mKind, image->mFormat, target ) };
        const auto *encoder{ FindTextureEncoder( format ) };

        if ( format == image->mFormat || !encoder || ( format == ImageFormat::eCompressed_BC6 && !CanStoreLight( *image ) ) ) {
            return image;
        }

        const auto sourceLevels{ GetLevels( image->mWidth, image->mHeight, image->mMipCount, image->mFormat ) };
        const auto levels{ GetLevels( image->mWidth, image->mHeight, image->mMipCount, format ) };
        const usize blockBytes{ GetImageLevelBytes( format, 1, 1 ) };
        eastl::vector<ubyte> blocks( levels.back().mOffset + GetImageLevelBytes( format, levels.back().mWidth, levels.back().mHeight ) );
        CompressionActivity activity{ *image, format, blocks.size() / blockBytes };

        for ( u32 index{}; index < image->mMipCount; ++index ) {
            const auto &level{ levels[index] };
            const u32 blocksPerRow{ ( level.mWidth + kBlockSide - 1 ) / kBlockSide };
            const u32 blockRows{ ( level.mHeight + kBlockSide - 1 ) / kBlockSide };

            const auto encodeRow{ [&]( const usize row ) {
                eastl::vector<ubyte> pixels{};
                LoadBlockRow( *image, sourceLevels[index], static_cast<u32>( row ), blocksPerRow, pixels );

                const usize rowBytes{ usize{ blocksPerRow } * blockBytes };
                encoder->Encode( BlockRun{
                    .mPixels = { pixels.data(), pixels.size() },
                    .mBlocks = { blocks.data() + level.mOffset + row * rowBytes, rowBytes },
                    .mFormat = format,
                    .mQuality = quality,
                } );
                activity.mCompleted.fetch_add( blocksPerRow, eastl::memory_order_relaxed );
            } };

            if ( usize{ blocksPerRow } * blockRows <= kSerialBlockLimit ) {
                for ( usize row{}; row < blockRows; ++row ) {
                    encodeRow( row );
                }
            }
            else {
                RunImportJobs( blockRows, encodeRow );
            }
        }

        return WithPixels( *image, format, image->mMipCount, blocks );
    }

    auto DecompressImage( const ImageHandle &image ) -> ImageHandle {
        MKT_BEGIN_PROFILER();
        ValidateImage( image );

        if ( !IsBlockCompressed( image->mFormat ) ) {
            return image;
        }

        const auto format{ image->mFormat == ImageFormat::eCompressed_BC6 ? ImageFormat::eRGBA32_FLOAT : ImageFormat::eRGBA8_UINT };
        const usize texelBytes{ GetImageLevelBytes( format, 1, 1 ) };
        const usize blockBytes{ GetImageLevelBytes( image->mFormat, 1, 1 ) };
        const auto sourceLevels{ GetLevels( image->mWidth, image->mHeight, image->mMipCount, image->mFormat ) };
        const auto levels{ GetLevels( image->mWidth, image->mHeight, image->mMipCount, format ) };
        eastl::vector<ubyte> pixels( levels.back().mOffset + GetImageLevelBytes( format, levels.back().mWidth, levels.back().mHeight ) );

        for ( u32 index{}; index < image->mMipCount; ++index ) {
            const auto &level{ levels[index] };
            const auto *block{ GetPixels( *image ) + sourceLevels[index].mOffset };

            for ( u32 top{}; top < level.mHeight; top += kBlockSide ) {
                for ( u32 left{}; left < level.mWidth; left += kBlockSide, block += blockBytes ) {
                    eastl::array<ubyte, kBlockSide * kBlockSide * sizeof( float4 )> texels{};
                    DecodeBlock( image->mFormat, block, texels.data() );

                    const usize columns{ eastl::min( kBlockSide, level.mWidth - left ) };

                    for ( u32 y{}; y < eastl::min( kBlockSide, level.mHeight - top ); ++y ) {
                        std::memcpy( pixels.data() + level.mOffset + ( usize{ top + y } * level.mWidth + left ) * texelBytes,
                            texels.data() + usize{ y } * kBlockSide * texelBytes, columns * texelBytes );
                    }
                }
            }
        }

        return WithPixels( *image, format, image->mMipCount, pixels );
    }

    auto CookTexture( const TextureCookDescription &description ) -> ImageHandle {
        auto source{ description.mSource };
        ValidateImage( source );

        if ( source->mKind != description.mKind ) {
            // Shares the pixels; only what they mean changes.
            auto image{ ImageHandle::New() };
            image->mFileHandle = source->mFileHandle;
            image->mBufferSpan = source->mBufferSpan;
            image->mWidth = source->mWidth;
            image->mHeight = source->mHeight;
            image->mChannels = source->mChannels;
            image->mMipCount = source->mMipCount;
            image->mFormat = source->mFormat;
            image->mKind = description.mKind;
            source = image;
        }

        return CompressImage( GenerateImageMipChain( source ), description.mQuality, description.mBlocks );
    }

    auto CanReadBlocks( const renderer::rhi::IGpuDevice &device, const ImageFormat format ) -> bool {
        return format == ImageFormat::eCompressed_ASTC ? device.SupportsASTCTextureCompression() : device.SupportsBCTextureCompression();
    }

    auto PrepareImageForUpload( const ImageHandle &image, renderer::rhi::IGpuDevice &device ) -> ImageHandle {
        if ( !image ) {
            return image;
        }

        // Direct3D 12 wants whole blocks in the first level.
        const bool isDirect3D{ device.IsGraphicsApi( renderer::rhi::GraphicsAPI::eD3D12 ) };
        const bool hasPartialBlocks{ image->mWidth % kBlockSide != 0 || image->mHeight % kBlockSide != 0 };

        if ( IsBlockCompressed( image->mFormat ) && ( !CanReadBlocks( device, image->mFormat ) || ( isDirect3D && hasPartialBlocks ) ) ) {
            return GenerateImageMipChain( DecompressImage( image ) );
        }

        return GenerateImageMipChain( image );
    }

    // ===============================
    // Cache
    // ===============================

    // Where a texture's cooked file is, and what it must say about the file it was made from.
    struct CachedTexture {
        filesystem::Path mFinal{};
        filesystem::Path mPreview{};
        eastl::string mStamp{};
    };

    static auto GetKindName( const TextureKind kind ) -> eastl::string_view {
        switch ( kind ) {
            case TextureKind::eImage:
                return "image";
            case TextureKind::eColor:
                return "color";
            case TextureKind::eNormal:
                return "normal";
            case TextureKind::eMask:
                return "mask";
            case TextureKind::ePacked:
                return "packed";
            default:
                return "data";
        }
    }

    static auto GetCachedTexture( const filesystem::Path &source, const TextureKind kind ) -> CachedTexture {
        const auto native{ source.GetPathTyped<fs::path>() };
        const auto modified{ filesystem::CacheDirectories::GetRoots().mIsSealed ? 0 : fs::last_write_time( native ).time_since_epoch().count() };
        const auto file{ [&]( const eastl::string_view quality ) {
            return filesystem::CacheDirectories::GetEntry( filesystem::CacheKind::eTextures, source,
                string::Format( ".{}{}.ktx2", GetKindName( kind ), quality ) );
        } };

        return CachedTexture{
            .mFinal = file( "" ),
            .mPreview = file( ".preview" ),
            .mStamp = string::Format( "{}|{}|{}", kTextureCacheVersion, modified, fs::file_size( native ) ),
        };
    }

    static auto IsKtxFile( const filesystem::Path &path ) -> bool {
        eastl::array<ubyte, kKtx2Signature.size()> header{};
        std::ifstream input{ path.GetPathTyped<fs::path>(), std::ios::binary };
        input.read( reinterpret_cast<char *>( header.data() ), header.size() );
        return IsKtx2( header.data(), static_cast<usize>( input.gcount() ) );
    }

    static auto DecodeSource( const filesystem::Path &source, const TextureKind kind ) -> ImageHandle {
        auto image{ ProcessImage2D( filesystem::FileHandle::New( source ) ) };
        image->mKind = kind;
        return image;
    }

    static auto WriteCachedTexture( const filesystem::Path &file, const ImageHandle &image, const eastl::string_view stamp ) -> void {
        try {
            WriteImageCompressed( file, image, stamp );
        } catch ( const std::exception &error ) {
            // A full disk or a read-only folder must not keep the texture from showing.
            MKT_CORE_LOGGER_WARN( "Cannot cache texture '{}': {}", file.GetC_Str(), error.what() );
        }
    }

    // A cached file, if it was made from the source as it is now.
    static auto OpenCachedTexture( const filesystem::Path &path, const eastl::string_view stamp ) -> eastl::optional<TextureFile> {
        auto file{ TextureFile::Open( path ) };
        return file && file->GetStamp() == stamp ? eastl::move( file ) : eastl::nullopt;
    }

    auto OpenTextureFile( const filesystem::Path &source, const TextureKind kind ) -> eastl::optional<CookedTextureFile> {
        if ( kind == TextureKind::eData ) {
            return eastl::nullopt;
        }

        if ( IsKtxFile( source ) ) {
            auto file{ TextureFile::Open( source ) };
            return file ? eastl::make_optional( CookedTextureFile{ .mFile = eastl::move( *file ) } ) : eastl::nullopt;
        }

        const auto cached{ GetCachedTexture( source, kind ) };

        if ( auto file{ OpenCachedTexture( cached.mFinal, cached.mStamp ) } ) {
            filesystem::CacheDirectories::Touch( cached.mFinal );
            return CookedTextureFile{ .mFile = eastl::move( *file ) };
        }

        if ( auto file{ OpenCachedTexture( cached.mPreview, cached.mStamp ) } ) {
            return CookedTextureFile{ .mFile = eastl::move( *file ), .mIsPreview = true };
        }

        return eastl::nullopt;
    }

    auto LoadTextureImage( const filesystem::Path &source, const TextureKind kind, const bool compress ) -> ImageHandle {
        MKT_BEGIN_PROFILER();

        if ( !compress || kind == TextureKind::eData || IsKtxFile( source ) ) {
            return DecodeSource( source, kind );
        }

        const auto cached{ GetCachedTexture( source, kind ) };

        if ( auto image{ LoadCachedImage( cached.mFinal, cached.mStamp ) } ) {
            image->mKind = kind;
            return image;
        }

        auto image{ LoadCachedImage( cached.mPreview, cached.mStamp ) };

        if ( !image ) {
            image = CookTexture( {
                .mSource = DecodeSource( source, kind ),
                .mKind = kind,
                .mQuality = EncodeQuality::ePreview,
            } );
            WriteCachedTexture( cached.mPreview, image, cached.mStamp );
        }

        image->mKind = kind;
        image->mIsPreview = IsBlockCompressed( image->mFormat );
        return image;
    }

    auto IsTextureCooked( const filesystem::Path &source, const TextureKind kind ) -> bool {
        const auto cached{ GetCachedTexture( source, kind ) };
        return cached.mFinal.Exists() || cached.mPreview.Exists();
    }

    auto RefineTextureImage( const filesystem::Path &source, const TextureKind kind, const EncodeQuality quality, const TextureBlocks blocks ) -> void {
        MKT_BEGIN_PROFILER();
        const auto cached{ GetCachedTexture( source, kind ) };

        if ( OpenCachedTexture( cached.mFinal, cached.mStamp ) ) {
            return;
        }

        WriteCachedTexture( cached.mFinal, CookTexture( {
            .mSource = DecodeSource( source, kind ),
            .mKind = kind,
            .mQuality = quality,
            .mBlocks = blocks,
        } ), cached.mStamp );

        std::error_code ignored{};
        fs::remove( cached.mPreview.GetPathTyped<fs::path>(), ignored );
    }
}
