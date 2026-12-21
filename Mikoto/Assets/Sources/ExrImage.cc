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
#include <cstring>
#include <fstream>
#include <numeric>

#include <EASTL/array.h>
#include <EASTL/sort.h>

#include <glm/gtc/packing.hpp>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Assets/ExrImage.hh>

namespace mikoto::asset {

    using namespace mikoto::core;

    // OpenEXR's single-part scanline layout, as written and read here ( OpenEXR, "OpenEXR File Layout" ):
    //
    //   magic number 20000630, version 2 ( flags: bit 9 tiled, bit 11 deep, bit 12 multi-part: all off )
    //   header       attributes "name\0type\0" size value, ended by an empty name; channels sorted by name
    //   offset table one u64 file offset per scanline block
    //   blocks       y, byte count, then the line's samples channel by channel in header order
    //
    // Without compression every block is one scanline. Values are little-endian, which the engine's
    // platforms ( x86-64, ARM64 ) already are, so they are copied as they lie in memory.
    // https://openexr.com/en/latest/OpenEXRFileLayout.html
    static constexpr u32 kExrMagic{ 20000630 };
    static constexpr u32 kExrVersion{ 2 };
    static constexpr u32 kExrTiledFlag{ 1u << 9 };
    static constexpr u32 kExrDeepFlag{ 1u << 11 };
    static constexpr u32 kExrMultiPartFlag{ 1u << 12 };
    static constexpr u32 kExrVersionMask{ 0xFF };
    static constexpr u8 kExrNoCompression{ 0 };
    static constexpr u8 kExrIncreasingY{ 0 };
    static constexpr u32 kExrRgbChannels{ 3 };

    // RGB channel names, in the order the interleaved helpers use.
    static constexpr eastl::string_view kRgbNames[kExrRgbChannels]{ "R", "G", "B" };

    // The bytes one sample of a channel takes.
    MKT_NODISCARD static auto GetSampleBytes( const ExrPixelType type ) -> u32 {
        return type == ExrPixelType::eHalf ? sizeof( u16 ) : sizeof( f32 );
    }

    MKT_NODISCARD static auto GetChannelName( const eastl::string_view layer, const eastl::string_view channel ) -> eastl::string {
        if ( layer.empty() ) {
            return eastl::string{ channel };
        }

        eastl::string name{ layer };
        name += '.';
        name.append( channel.data(), channel.size() );
        return name;
    }

    auto ExrImage::Find( const eastl::string_view name ) const -> const ExrChannel * {
        const auto found{ eastl::find_if( mChannels.begin(), mChannels.end(), [name]( const ExrChannel &channel ) {
            return eastl::string_view{ channel.mName } == name;
        } ) };

        return found != mChannels.end() ? &*found : nullptr;
    }

    auto ExrImage::FindAttribute( const eastl::string_view name ) const -> const eastl::string * {
        const auto found{ eastl::find_if( mAttributes.begin(), mAttributes.end(), [name]( const auto &attribute ) {
            return eastl::string_view{ attribute.first } == name;
        } ) };

        return found != mAttributes.end() ? &found->second : nullptr;
    }

    auto ExrImage::AddRgb( const eastl::string_view layer, const f32 *pixels, const u32 stride ) -> void {
        const usize count{ usize{ mWidth } * mHeight };

        for ( u32 component{}; component < kExrRgbChannels; ++component ) {
            ExrChannel channel{ .mName = GetChannelName( layer, kRgbNames[component] ) };
            channel.mSamples.resize( count );

            for ( usize pixel{}; pixel < count; ++pixel ) {
                channel.mSamples[pixel] = pixels[pixel * stride + component];
            }

            mChannels.push_back( eastl::move( channel ) );
        }
    }

    auto ExrImage::GetRgb( const eastl::string_view layer ) const -> eastl::vector<f32> {
        const ExrChannel *channels[kExrRgbChannels]{};

        for ( u32 component{}; component < kExrRgbChannels; ++component ) {
            channels[component] = Find( GetChannelName( layer, kRgbNames[component] ) );

            if ( !channels[component] ) {
                return {};
            }
        }

        const usize count{ usize{ mWidth } * mHeight };
        eastl::vector<f32> rgb( count * kExrRgbChannels );

        for ( usize pixel{}; pixel < count; ++pixel ) {
            for ( u32 component{}; component < kExrRgbChannels; ++component ) {
                rgb[pixel * kExrRgbChannels + component] = channels[component]->mSamples[pixel];
            }
        }

        return rgb;
    }

    // Appends a value's bytes as they lie in memory ( little-endian, see above ).
    template<typename T>
    static auto Append( eastl::vector<u8> &bytes, const T &value ) -> void {
        const auto *begin{ reinterpret_cast<const u8 *>( &value ) };
        bytes.insert( bytes.end(), begin, begin + sizeof( T ) );
    }

    static auto AppendString( eastl::vector<u8> &bytes, const eastl::string_view text ) -> void {
        bytes.insert( bytes.end(), text.begin(), text.end() );
        bytes.push_back( 0 );
    }

    // One header attribute: name, type, the value's size, then the value written by @p value.
    template<typename Writer>
    static auto AppendAttribute( eastl::vector<u8> &bytes, const eastl::string_view name, const eastl::string_view type, Writer &&value ) -> void {
        AppendString( bytes, name );
        AppendString( bytes, type );

        eastl::vector<u8> payload{};
        value( payload );
        Append( bytes, static_cast<i32>( payload.size() ) );
        bytes.insert( bytes.end(), payload.begin(), payload.end() );
    }

    auto WriteExr( const filesystem::Path &path, const ExrImage &image, const ExrPixelType type ) -> void {
        MKT_BEGIN_PROFILER();

        const usize count{ usize{ image.mWidth } * image.mHeight };

        if ( count == 0 || image.mChannels.empty() ) {
            MKT_THROW_RUNTIME_ERROR( "An EXR image needs a size and at least one channel." );
        }

        for ( const auto &channel: image.mChannels ) {
            if ( channel.mSamples.size() != count || channel.mName.empty() ) {
                MKT_THROW_RUNTIME_ERROR( "Every EXR channel needs a name and one sample per pixel." );
            }
        }

        // OpenEXR lists channels sorted by name, and each scanline follows that order.
        eastl::vector<usize> order( image.mChannels.size() );
        std::iota( order.begin(), order.end(), usize{} );
        eastl::sort( order.begin(), order.end(), [&image]( const usize left, const usize right ) {
            return image.mChannels[left].mName < image.mChannels[right].mName;
        } );

        const i32 maxX{ static_cast<i32>( image.mWidth ) - 1 };
        const i32 maxY{ static_cast<i32>( image.mHeight ) - 1 };

        eastl::vector<u8> bytes{};
        Append( bytes, kExrMagic );
        Append( bytes, kExrVersion );

        AppendAttribute( bytes, "channels", "chlist", [&]( eastl::vector<u8> &value ) {
            for ( const auto index: order ) {
                AppendString( value, image.mChannels[index].mName );
                Append( value, static_cast<i32>( type ) );
                Append( value, u8{} );               // pLinear
                Append( value, eastl::array<u8, 3>{} );// reserved
                Append( value, i32{ 1 } );             // x sampling
                Append( value, i32{ 1 } );             // y sampling
            }

            value.push_back( 0 );
        } );
        AppendAttribute( bytes, "compression", "compression", []( eastl::vector<u8> &value ) { Append( value, kExrNoCompression ); } );
        AppendAttribute( bytes, "dataWindow", "box2i", [&]( eastl::vector<u8> &value ) {
            Append( value, eastl::array<i32, 4>{ 0, 0, maxX, maxY } );
        } );
        AppendAttribute( bytes, "displayWindow", "box2i", [&]( eastl::vector<u8> &value ) {
            Append( value, eastl::array<i32, 4>{ 0, 0, maxX, maxY } );
        } );
        AppendAttribute( bytes, "lineOrder", "lineOrder", []( eastl::vector<u8> &value ) { Append( value, kExrIncreasingY ); } );
        AppendAttribute( bytes, "pixelAspectRatio", "float", []( eastl::vector<u8> &value ) { Append( value, 1.0f ); } );
        AppendAttribute( bytes, "screenWindowCenter", "v2f", []( eastl::vector<u8> &value ) { Append( value, eastl::array<f32, 2>{} ); } );
        AppendAttribute( bytes, "screenWindowWidth", "float", []( eastl::vector<u8> &value ) { Append( value, 1.0f ); } );

        // A string attribute's value is its bytes, without a terminator: the size says where it ends.
        for ( const auto &[name, text]: image.mAttributes ) {
            AppendAttribute( bytes, name, "string", [&text]( eastl::vector<u8> &value ) {
                value.insert( value.end(), text.begin(), text.end() );
            } );
        }
        bytes.push_back( 0 );

        // The offset table follows the header; every block has the same size.
        const usize lineBytes{ usize{ image.mWidth } * GetSampleBytes( type ) * image.mChannels.size() };
        const usize blockBytes{ 2 * sizeof( i32 ) + lineBytes };
        const usize firstBlock{ bytes.size() + usize{ image.mHeight } * sizeof( u64 ) };

        for ( u32 line{}; line < image.mHeight; ++line ) {
            Append( bytes, static_cast<u64>( firstBlock + usize{ line } * blockBytes ) );
        }

        bytes.reserve( bytes.size() + usize{ image.mHeight } * blockBytes );

        for ( u32 line{}; line < image.mHeight; ++line ) {
            Append( bytes, static_cast<i32>( line ) );
            Append( bytes, static_cast<i32>( lineBytes ) );

            for ( const auto index: order ) {
                const auto *samples{ image.mChannels[index].mSamples.data() + usize{ line } * image.mWidth };

                for ( u32 x{}; x < image.mWidth; ++x ) {
                    if ( type == ExrPixelType::eHalf ) {
                        Append( bytes, static_cast<u16>( glm::packHalf1x16( samples[x] ) ) );
                    }
                    else {
                        Append( bytes, samples[x] );
                    }
                }
            }
        }

        std::ofstream stream{ path.GetPathTyped<std::filesystem::path>(), std::ios::binary | std::ios::trunc };
        stream.write( reinterpret_cast<const char *>( bytes.data() ), static_cast<std::streamsize>( bytes.size() ) );

        if ( !stream ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot write the EXR file." );
        }
    }

    // Reads the file's bytes in order, refusing to run past the end.
    struct ExrReader {
        const eastl::vector<u8> &mBytes;
        usize mOffset{};

        template<typename T>
        auto Read() -> T {
            if ( mOffset + sizeof( T ) > mBytes.size() ) {
                MKT_THROW_RUNTIME_ERROR( "The EXR file ends early." );
            }

            T value{};
            std::memcpy( &value, mBytes.data() + mOffset, sizeof( T ) );
            mOffset += sizeof( T );
            return value;
        }

        auto ReadString() -> eastl::string {
            eastl::string text{};

            while ( true ) {
                const auto character{ Read<char>() };

                if ( character == '\0' ) {
                    return text;
                }

                text.push_back( character );
            }
        }
    };

    // A channel as the header lists it.
    struct ExrChannelInfo {
        eastl::string mName{};
        ExrPixelType mType{};
    };

    auto ReadExr( const filesystem::Path &path ) -> ExrImage {
        MKT_BEGIN_PROFILER();

        std::ifstream stream{ path.GetPathTyped<std::filesystem::path>(), std::ios::binary };

        if ( !stream ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot open the EXR file." );
        }

        stream.seekg( 0, std::ios::end );
        eastl::vector<u8> bytes( static_cast<usize>( stream.tellg() ) );
        stream.seekg( 0, std::ios::beg );
        stream.read( reinterpret_cast<char *>( bytes.data() ), static_cast<std::streamsize>( bytes.size() ) );

        if ( !stream ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot read the EXR file." );
        }

        ExrReader reader{ bytes };

        const auto magic{ reader.Read<u32>() };
        const auto version{ reader.Read<u32>() };

        if ( magic != kExrMagic ) {
            MKT_THROW_RUNTIME_ERROR( "Not an EXR file." );
        }

        if ( ( version & kExrVersionMask ) != kExrVersion || ( version & ( kExrTiledFlag | kExrDeepFlag | kExrMultiPartFlag ) ) != 0 ) {
            MKT_THROW_RUNTIME_ERROR( "Only single-part scanline EXR files are supported." );
        }

        eastl::vector<ExrChannelInfo> channels{};
        eastl::vector<eastl::pair<eastl::string, eastl::string>> attributes{};
        eastl::array<i32, 4> window{};
        bool hasWindow{};
        u8 compression{ kExrNoCompression };

        while ( true ) {
            const auto name{ reader.ReadString() };

            if ( name.empty() ) {
                break;
            }

            const auto type{ reader.ReadString() };
            const auto size{ reader.Read<i32>() };
            const auto end{ reader.mOffset + static_cast<usize>( size ) };

            if ( size < 0 || end > bytes.size() ) {
                MKT_THROW_RUNTIME_ERROR( "A malformed EXR header attribute." );
            }

            if ( name == "channels" && type == "chlist" ) {
                while ( reader.mOffset < end ) {
                    auto channel{ reader.ReadString() };

                    if ( channel.empty() ) {
                        break;
                    }

                    const auto pixelType{ reader.Read<i32>() };
                    reader.mOffset += sizeof( u8 ) + 3 * sizeof( u8 );// pLinear, reserved
                    const auto xSampling{ reader.Read<i32>() };
                    const auto ySampling{ reader.Read<i32>() };

                    if ( ( pixelType != static_cast<i32>( ExrPixelType::eHalf ) && pixelType != static_cast<i32>( ExrPixelType::eFloat ) ) ||
                         xSampling != 1 || ySampling != 1 ) {
                        MKT_THROW_RUNTIME_ERROR( "Only full-resolution HALF and FLOAT EXR channels are supported." );
                    }

                    channels.push_back( { .mName = eastl::move( channel ), .mType = static_cast<ExrPixelType>( pixelType ) } );
                }
            }
            else if ( type == "string" ) {
                const auto *text{ reinterpret_cast<const char *>( bytes.data() + reader.mOffset ) };
                attributes.emplace_back( name, eastl::string{ text, text + size } );
            }
            else if ( name == "compression" ) {
                compression = reader.Read<u8>();
            }
            else if ( name == "dataWindow" ) {
                window = reader.Read<eastl::array<i32, 4>>();
                hasWindow = true;
            }

            reader.mOffset = end;
        }

        if ( compression != kExrNoCompression ) {
            MKT_THROW_RUNTIME_ERROR( "Only uncompressed EXR files are supported." );
        }

        if ( !hasWindow || channels.empty() || window[2] < window[0] || window[3] < window[1] ) {
            MKT_THROW_RUNTIME_ERROR( "The EXR file has no channels or data window." );
        }

        ExrImage image{
            .mWidth = static_cast<u32>( window[2] - window[0] + 1 ),
            .mHeight = static_cast<u32>( window[3] - window[1] + 1 ),
            .mAttributes = eastl::move( attributes ),
        };

        for ( const auto &channel: channels ) {
            image.mChannels.push_back( { .mName = channel.mName, .mSamples = eastl::vector<f32>( usize{ image.mWidth } * image.mHeight ) } );
        }

        // Without compression each block is one scanline; the offsets point at them.
        eastl::vector<u64> offsets( image.mHeight );

        for ( auto &offset: offsets ) {
            offset = reader.Read<u64>();
        }

        for ( const auto offset: offsets ) {
            reader.mOffset = static_cast<usize>( offset );
            const auto line{ reader.Read<i32>() - window[1] };
            ( void )reader.Read<i32>();// byte count, implied by the channels

            if ( line < 0 || static_cast<u32>( line ) >= image.mHeight ) {
                MKT_THROW_RUNTIME_ERROR( "An EXR scanline lies outside its data window." );
            }

            for ( usize index{}; index < channels.size(); ++index ) {
                auto *samples{ image.mChannels[index].mSamples.data() + usize{ static_cast<u32>( line ) } * image.mWidth };

                for ( u32 x{}; x < image.mWidth; ++x ) {
                    samples[x] = channels[index].mType == ExrPixelType::eHalf ? glm::unpackHalf1x16( reader.Read<u16>() ) : reader.Read<f32>();
                }
            }
        }

        return image;
    }
}// namespace mikoto::asset
