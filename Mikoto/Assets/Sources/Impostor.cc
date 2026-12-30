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

#include <cstring>
#include <filesystem>
#include <fstream>

#include <EASTL/array.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Filesystem/FileSystem.hh>

#include <Assets/ImageProcessing.hh>
#include <Assets/Impostor.hh>
#include <Assets/TextureCook.hh>
#include <Assets/TextureUploader.hh>
#include <Assets/Utility.hh>

namespace mikoto::asset {
    using namespace mikoto::core;

    // "MKIM" read as a little-endian integer.
    static constexpr u32 kImpostorMagic{ 0x4D494B4Du };
    static constexpr u32 kImpostorVersion{ 1 };
    static constexpr cstr kImpostorExtension{ "mktimpostor" };

    static constexpr u32 kChannels{ 4 };
    static constexpr u32 kSmallestPicture{ 8 };// texels a side in the last mip: kCoarsestPicture in ImpostorCard_Frag.slang
    static constexpr f32 kCoverage{ 0.5f };    // what a pixel needs to be drawn
    static constexpr u32 kRows{ 8 };
    static constexpr u32 kRowSteps{ 16 };

    // A texel while it is worked on: color in linear light, or the four numbers of the surface.
    struct ImpostorTexel {
        float4 mColor{};  // alpha: coverage
        float4 mSurface{};
    };

    struct ImpostorLevel {
        u32 mSide{};
        eastl::vector<ImpostorTexel> mTexels{};
    };

    struct ImpostorFileHeader {
        u32 mMagic{ kImpostorMagic };
        u32 mVersion{ kImpostorVersion };
        u32 mGrid{};
        u32 mViewResolution{};
        u32 mUpperHalfOnly{};
        f32 mRoughness{};
        u32 mMipCount{};
        u32 mFormat{};
        float4 mSphere{};
        u64 mColorBytes{};
        u64 mSurfaceBytes{};
    };

    static auto DecodeSrgb( f32 value ) -> f32 {
        return value <= 0.04045f ? value / 12.92f : glm::pow( ( value + 0.055f ) / 1.055f, 2.4f );
    }

    static auto EncodeSrgb( f32 value ) -> f32 {
        return value <= 0.0031308f ? value * 12.92f : 1.055f * glm::pow( value, 1.0f / 2.4f ) - 0.055f;
    }

    static auto ToByte( f32 value ) -> ubyte {
        return as<ubyte>( glm::round( glm::clamp( value, 0.0f, 1.0f ) * 255.0f ) );
    }

    // Averages texels by how much of each the model covers, so that nothing takes the color of the void.
    static auto Average( const ImpostorTexel *first, u32 count ) -> ImpostorTexel {
        ImpostorTexel sum{};

        for ( u32 index{}; index < count; ++index ) {
            const auto weight{ first[index].mColor.a };
            sum.mColor += float4{ float3{ first[index].mColor } * weight, weight };
            sum.mSurface += first[index].mSurface * weight;
        }

        const auto weight{ sum.mColor.a };

        if ( weight > 0.0f ) {
            sum.mColor = float4{ float3{ sum.mColor } / weight, weight / as<f32>( count ) };
            sum.mSurface /= weight;
        }

        return sum;
    }

    static auto Shrink( const ImpostorLevel &source ) -> ImpostorLevel {
        ImpostorLevel result{ .mSide = source.mSide / 2 };
        result.mTexels.resize( usize{ result.mSide } * result.mSide );

        for ( u32 y{}; y < result.mSide; ++y ) {
            for ( u32 x{}; x < result.mSide; ++x ) {
                const usize place{ usize{ y } * 2 * source.mSide + x * 2 };
                const eastl::array<ImpostorTexel, 4> texels{
                    source.mTexels[place],
                    source.mTexels[place + 1],
                    source.mTexels[place + source.mSide],
                    source.mTexels[place + source.mSide + 1],
                };
                result.mTexels[usize{ y } * result.mSide + x] = Average( texels.data(), as<u32>( texels.size() ) );
            }
        }

        return result;
    }

    // One picture as it was drawn, already averaged down to the size it is kept at.
    static auto ReadPicture( const ImpostorPictures &pictures, u32 cellX, u32 cellY ) -> ImpostorLevel {
        const auto &description{ pictures.mDescription };
        const u32 scale{ pictures.mScale };
        const usize width{ usize{ description.mGrid } * description.mViewResolution * scale };
        ImpostorLevel level{ .mSide = description.mViewResolution };
        level.mTexels.resize( usize{ level.mSide } * level.mSide );
        eastl::vector<ImpostorTexel> drawn( usize{ scale } * scale );

        for ( u32 y{}; y < level.mSide; ++y ) {
            for ( u32 x{}; x < level.mSide; ++x ) {
                for ( u32 sample{}; sample < drawn.size(); ++sample ) {
                    const usize column{ ( usize{ cellX } * level.mSide + x ) * scale + sample % scale };
                    const usize row{ ( usize{ cellY } * level.mSide + y ) * scale + sample / scale };
                    const auto *color{ pictures.mColor.data() + ( row * width + column ) * kChannels };
                    const auto *surface{ pictures.mSurface.data() + ( row * width + column ) * kChannels };

                    drawn[sample] = ImpostorTexel{
                        .mColor = { DecodeSrgb( color[0] / 255.0f ), DecodeSrgb( color[1] / 255.0f ), DecodeSrgb( color[2] / 255.0f ), color[3] / 255.0f },
                        .mSurface = float4{ surface[0], surface[1], surface[2], surface[3] } / 255.0f,
                    };
                }

                level.mTexels[usize{ y } * level.mSide + x] = Average( drawn.data(), as<u32>( drawn.size() ) );
            }
        }

        return level;
    }

    static auto GetCoveredShare( const ImpostorLevel &level, f32 scale ) -> f32 {
        usize covered{};

        for ( const auto &texel: level.mTexels ) {
            covered += texel.mColor.a * scale >= kCoverage ? 1 : 0;
        }

        return as<f32>( covered ) / as<f32>( level.mTexels.size() );
    }

    // Averaging thins leaves out until a tree is bald: raise the coverage until as many texels count as before.
    //
    // I. Castaño, "Computing Alpha Mipmaps", 2010. http://the-witness.net/news/2010/09/computing-alpha-mipmaps/
    static auto KeepCoverage( ImpostorLevel &level, f32 share ) -> void {
        static constexpr u32 kSteps{ 12 };
        f32 least{ 0.0f };
        f32 most{ 8.0f };

        for ( u32 step{}; step < kSteps; ++step ) {
            const auto middle{ ( least + most ) * 0.5f };
            ( GetCoveredShare( level, middle ) < share ? least : most ) = middle;
        }

        for ( auto &texel: level.mTexels ) {
            texel.mColor.a = glm::min( texel.mColor.a * most, 1.0f );
        }
    }

    // Texels outside the model take what lies next to it, from the coarser levels: filtering reaches there.
    static auto FillVoid( eastl::vector<ImpostorLevel> &levels ) -> void {
        for ( usize index{ levels.size() - 1 }; index-- > 0; ) {
            auto &level{ levels[index] };
            const auto &coarser{ levels[index + 1] };

            for ( u32 y{}; y < level.mSide; ++y ) {
                for ( u32 x{}; x < level.mSide; ++x ) {
                    auto &texel{ level.mTexels[usize{ y } * level.mSide + x] };

                    if ( texel.mColor.a <= 0.0f ) {
                        const auto &source{ coarser.mTexels[usize{ y / 2 } * coarser.mSide + x / 2] };
                        texel.mColor = float4{ float3{ source.mColor }, 0.0f };
                        texel.mSurface = source.mSurface;
                    }
                }
            }
        }
    }

    static auto FindRows( const ImpostorLevel &level ) -> u64 {
        const u32 rowHeight{ level.mSide / kRows };
        u64 rows{};

        for ( u32 row{}; row < kRows; ++row ) {
            // Pictures start at the top, rows at the bottom.
            const u32 top{ level.mSide - ( row + 1 ) * rowHeight };
            u32 left{ level.mSide };
            u32 right{};

            for ( u32 y{ top }; y < top + rowHeight; ++y ) {
                for ( u32 x{}; x < level.mSide; ++x ) {
                    if ( level.mTexels[usize{ y } * level.mSide + x].mColor.a > 0.0f ) {
                        left = glm::min( left, x );
                        right = glm::max( right, x );
                    }
                }
            }

            // An empty row starts where it ends. One texel more on each side, for filtering.
            const bool isEmpty{ left > right };
            const u32 first{ isEmpty ? kRowSteps / 2 : ( left > 0 ? left - 1 : 0 ) * kRowSteps / level.mSide };
            const u32 last{ isEmpty ? kRowSteps / 2 - 1 : glm::min( right + 1, level.mSide - 1 ) * kRowSteps / level.mSide };
            rows |= u64{ first | last << 4 } << ( row * 8 );
        }

        return rows;
    }

    auto Impostor::Cook( const ImpostorPictures &pictures ) -> ImpostorHandle {
        MKT_BEGIN_PROFILER();

        const auto &description{ pictures.mDescription };
        const u32 side{ description.mGrid * description.mViewResolution };
        const usize drawnBytes{ usize{ side } * side * pictures.mScale * pictures.mScale * kChannels };

        if ( pictures.mColor.size() != drawnBytes || pictures.mSurface.size() != drawnBytes || description.mViewResolution < kSmallestPicture * 2 ) {
            MKT_THROW_INVALID_ARGUMENT( "An impostor's pictures don't match their description." );
        }

        eastl::vector<usize> offsets{};
        usize bytes{};

        for ( u32 resolution{ description.mViewResolution }; resolution >= kSmallestPicture; resolution /= 2 ) {
            offsets.push_back( bytes );
            bytes += usize{ description.mGrid } * resolution * description.mGrid * resolution * kChannels;
        }

        eastl::vector<ubyte> colors( bytes );
        eastl::vector<ubyte> surfaces( bytes );
        auto result{ ImpostorHandle::New() };
        result->mRows.resize( usize{ description.mGrid } * description.mGrid );

        RunImportJobs( result->mRows.size(), [&]( usize picture ) {
            const auto cellX{ as<u32>( picture ) % description.mGrid };
            const auto cellY{ as<u32>( picture ) / description.mGrid };
            eastl::vector<ImpostorLevel> levels{};
            levels.push_back( ReadPicture( pictures, cellX, cellY ) );

            while ( levels.back().mSide > 1 ) {
                levels.push_back( Shrink( levels.back() ) );
            }

            result->mRows[picture] = FindRows( levels.front() );
            const auto share{ GetCoveredShare( levels.front(), 1.0f ) };
            FillVoid( levels );

            for ( usize mip{}; mip < offsets.size(); ++mip ) {
                auto &level{ levels[mip] };

                if ( mip > 0 && share > 0.0f ) {
                    KeepCoverage( level, share );
                }

                const usize width{ usize{ description.mGrid } * level.mSide };

                for ( u32 y{}; y < level.mSide; ++y ) {
                    for ( u32 x{}; x < level.mSide; ++x ) {
                        const auto &texel{ level.mTexels[usize{ y } * level.mSide + x] };
                        const usize place{ offsets[mip] + ( ( usize{ cellY } * level.mSide + y ) * width + usize{ cellX } * level.mSide + x ) * kChannels };

                        for ( u32 channel{}; channel < kChannels; ++channel ) {
                            colors[place + channel] = ToByte( channel < 3 ? EncodeSrgb( texel.mColor[channel] ) : texel.mColor.a );
                            surfaces[place + channel] = ToByte( texel.mSurface[channel] );
                        }
                    }
                }
            }
        } );

        const auto makeImage{ [&]( const eastl::vector<ubyte> &pixels, TextureKind kind ) {
            auto image{ ImageHandle::New() };
            image->mWidth = side;
            image->mHeight = side;
            image->mChannels = kChannels;
            image->mMipCount = as<u32>( offsets.size() );
            image->mFormat = ImageFormat::eRGBA8_UINT;
            image->mKind = kind;
            image->mBufferSpan = memory::BufferSpanHandle::New( pixels.data(), pixels.size() );
            return CompressImage( image );
        } };

        result->mDescription = description;
        result->mSphere = float4{ pictures.mCenter, pictures.mRadius };
        result->mRoughness = pictures.mRoughness;
        result->mColorImage = makeImage( colors, TextureKind::eColor );
        result->mSurfaceImage = makeImage( surfaces, TextureKind::ePacked );
        return result;
    }

    auto Impostor::GetPath( const filesystem::Path &model ) -> filesystem::Path {
        return filesystem::Path{ string::Format( "{}.{}", model.GetC_Str(), kImpostorExtension ) };
    }

    auto Impostor::IsCurrent( const filesystem::Path &model ) -> bool {
        std::error_code error{};
        const auto made{ std::filesystem::last_write_time( GetPath( model ).GetPathTyped<std::filesystem::path>(), error ) };

        if ( error ) {
            return false;
        }

        const auto changed{ std::filesystem::last_write_time( model.GetPathTyped<std::filesystem::path>(), error ) };
        return !error && made >= changed;
    }

    auto Impostor::Save( const filesystem::Path &model ) const -> bool {
        const auto &color{ *mColorImage->mBufferSpan };
        const auto &surface{ *mSurfaceImage->mBufferSpan };
        const ImpostorFileHeader header{
            .mGrid = mDescription.mGrid,
            .mViewResolution = mDescription.mViewResolution,
            .mUpperHalfOnly = mDescription.mUpperHalfOnly ? 1u : 0u,
            .mRoughness = mRoughness,
            .mMipCount = mColorImage->mMipCount,
            .mFormat = as<u32>( mColorImage->mFormat ),
            .mSphere = mSphere,
            .mColorBytes = color.GetSize(),
            .mSurfaceBytes = surface.GetSize(),
        };

        eastl::vector<ubyte> file{};
        const auto append{ [&]( const void *data, usize size ) {
            const auto *bytes{ static_cast<const ubyte *>( data ) };
            file.insert( file.end(), bytes, bytes + size );
        } };

        append( &header, sizeof( header ) );
        append( mRows.data(), mRows.size() * sizeof( mRows[0] ) );
        append( color.GetData(), color.GetSize() );
        append( surface.GetData(), surface.GetSize() );
        return filesystem::ReplaceFileContents( GetPath( model ), file.data(), file.size() );
    }

    auto Impostor::Load( const filesystem::Path &model ) -> ImpostorHandle {
        MKT_BEGIN_PROFILER();

        const auto path{ GetPath( model ) };
        std::ifstream file{ path.GetPathTyped<std::filesystem::path>(), std::ios::binary };

        if ( !file ) {
            return {};
        }

        static constexpr u32 kLargestGrid{ 64 };
        static constexpr u32 kLargestPicture{ 1024 };
        ImpostorFileHeader header{};
        file.read( reinterpret_cast<char *>( &header ), sizeof( header ) );

        const auto format{ as<ImageFormat>( header.mFormat ) };
        const bool isKnown{ file && header.mMagic == kImpostorMagic && header.mVersion == kImpostorVersion && header.mGrid >= 2 && header.mGrid <= kLargestGrid &&
                            header.mViewResolution >= kSmallestPicture && header.mViewResolution <= kLargestPicture && header.mMipCount >= 1 && header.mMipCount <= 16 &&
                            ( format == ImageFormat::eCompressed_BC7 || format == ImageFormat::eRGBA8_UINT ) };

        if ( !isKnown ) {
            MKT_CORE_LOGGER_WARN( "Impostor {} is from another version or damaged; bake it again.", path.GetC_Str() );
            return {};
        }

        const u32 side{ header.mGrid * header.mViewResolution };
        auto result{ ImpostorHandle::New() };
        result->mDescription = ImpostorDescription{
            .mGrid = header.mGrid,
            .mViewResolution = header.mViewResolution,
            .mUpperHalfOnly = header.mUpperHalfOnly != 0,
        };
        result->mSphere = header.mSphere;
        result->mRoughness = header.mRoughness;
        result->mRows.resize( usize{ header.mGrid } * header.mGrid );
        file.read( reinterpret_cast<char *>( result->mRows.data() ), as<std::streamsize>( result->mRows.size() * sizeof( u64 ) ) );

        usize expected{};

        for ( u32 mip{}; mip < header.mMipCount; ++mip ) {
            expected += GetImageLevelBytes( format, glm::max( side >> mip, 1u ), glm::max( side >> mip, 1u ) );
        }

        const auto readImage{ [&]( u64 size, TextureKind kind ) {
            ImageHandle image{};

            if ( size != expected ) {
                return image;
            }

            eastl::vector<ubyte> bytes( as<usize>( size ) );
            file.read( reinterpret_cast<char *>( bytes.data() ), as<std::streamsize>( bytes.size() ) );

            if ( file ) {
                image = ImageHandle::New();
                image->mWidth = side;
                image->mHeight = side;
                image->mChannels = kChannels;
                image->mMipCount = header.mMipCount;
                image->mFormat = format;
                image->mKind = kind;
                image->mBufferSpan = memory::BufferSpanHandle::New( bytes.data(), bytes.size() );
            }

            return image;
        } };

        result->mColorImage = readImage( header.mColorBytes, TextureKind::eColor );
        result->mSurfaceImage = readImage( header.mSurfaceBytes, TextureKind::ePacked );

        if ( !result->mColorImage || !result->mSurfaceImage ) {
            MKT_CORE_LOGGER_WARN( "Impostor {} is cut short; bake it again.", path.GetC_Str() );
            return {};
        }

        return result;
    }

    auto Impostor::CreateTextures( renderer::rhi::IGpuDevice &device ) -> void {
        TextureUploader uploads{ device };

        const auto create{ [&]( const ImageHandle &image, cstr name ) {
            auto texture{ device.CreateTexture( DescribeTexture( *image )
                .SetName( name )
                .SetUsage( renderer::rhi::TextureUsageFlagsBits::ShaderResource ) ) };
            uploads.Write( texture, *image );
            return texture;
        } };

        mColor = create( mColorImage, "Impostor color" );
        mSurface = create( mSurfaceImage, "Impostor surface" );
        uploads.Submit();
    }

    auto Impostor::GetDescription() const -> const ImpostorDescription & {
        return mDescription;
    }

    auto Impostor::GetSphere() const -> float4 {
        return mSphere;
    }

    auto Impostor::GetRoughness() const -> f32 {
        return mRoughness;
    }

    auto Impostor::GetRows() const -> const eastl::vector<u64> & {
        return mRows;
    }

    auto Impostor::GetColor() const -> const renderer::rhi::TextureHandle & {
        return mColor;
    }

    auto Impostor::GetSurface() const -> const renderer::rhi::TextureHandle & {
        return mSurface;
    }

    auto Impostor::GetMemoryBytes() const -> usize {
        return mColorImage->mBufferSpan->GetSize() + mSurfaceImage->mBufferSpan->GetSize();
    }
}
