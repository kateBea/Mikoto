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
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

#include <EASTL/utility.h>

#include <glm/common.hpp>

#include <stb_image.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Assets/AsepriteFile.hh>

namespace mikoto::asset {

    using namespace core;

    static constexpr u16 kFileMagic{ 0xA5E0 };
    static constexpr u16 kFrameMagic{ 0xF1FA };
    static constexpr usize kFileHeaderBytes{ 128 };
    static constexpr usize kFrameHeaderBytes{ 16 };
    static constexpr usize kChunkHeaderBytes{ 6 };

    static constexpr u16 kOldPaletteChunk{ 0x0004 };
    static constexpr u16 kOlderPaletteChunk{ 0x0011 };
    static constexpr u16 kLayerChunk{ 0x2004 };
    static constexpr u16 kCelChunk{ 0x2005 };
    static constexpr u16 kCelExtraChunk{ 0x2006 };
    static constexpr u16 kTagsChunk{ 0x2018 };
    static constexpr u16 kPaletteChunk{ 0x2019 };
    static constexpr u16 kUserDataChunk{ 0x2020 };
    static constexpr u16 kTilesetChunk{ 0x2023 };

    // A drawing larger than this is a damaged file, not pixel art.
    static constexpr u32 kLargestSide{ 16384 };
    static constexpr usize kMostBytes{ usize{ 1 } << 30 };

    static constexpr u32 kChannels{ 4 };
    static constexpr u32 kPaletteSize{ 256 };
    static constexpr f32 kMillisecondsPerSecond{ 1000.0f };

    /** A file's bytes in order. Every read past the end is an error, so a damaged file can't do harm. */
    class AsepriteReader final {
    public:
        explicit AsepriteReader( const u8 *data, const usize size )
            : mData{ data }, mSize{ size } {
        }

        template<typename Value>
        MKT_NODISCARD auto Read() -> Value {
            Value value{};
            std::memcpy( &value, Take( sizeof( Value ) ), sizeof( Value ) );
            return value;
        }

        MKT_NODISCARD auto ReadString() -> eastl::string {
            const usize length{ Read<u16>() };
            return eastl::string{ reinterpret_cast<const char *>( Take( length ) ), length };
        }

        auto Skip( const usize bytes ) -> void {
            ( void )Take( bytes );
        }

        /** The next bytes as a reader of their own. */
        MKT_NODISCARD auto ReadPart( const usize bytes ) -> AsepriteReader {
            return AsepriteReader{ Take( bytes ), bytes };
        }

        MKT_NODISCARD auto Take( const usize bytes ) -> const u8 * {
            if ( bytes > GetRest() ) {
                MKT_THROW_RUNTIME_ERROR( "The file ends too early." );
            }

            const auto *first{ mData + mPlace };
            mPlace += bytes;
            return first;
        }

        MKT_NODISCARD auto GetRest() const -> usize {
            return mSize - mPlace;
        }

    private:
        const u8 *mData{};
        usize mSize{};
        usize mPlace{};
    };

    enum class AsepriteBlend : u16 {
        eNormal,
        eMultiply,
        eScreen,
        eOverlay,
        eDarken,
        eLighten,
        eColorDodge,
        eColorBurn,
        eHardLight,
        eSoftLight,
        eDifference,
        eExclusion,
        eHue,
        eSaturation,
        eColor,
        eLuminosity,
        eAddition,
        eSubtract,
        eDivide,
    };

    struct AsepriteLayer {
        bool mIsVisible{};
        bool mIsBackground{};
        AsepriteBlend mBlend{};
        f32 mOpacity{ 1.0f };
        u32 mTileset{};
    };

    /** A layer's picture in one frame, in the file's own pixels. */
    struct AsepriteCel {
        u32 mFrame{};
        u32 mLayer{};
        int2 mPosition{};
        f32 mOpacity{ 1.0f };
        i32 mOrder{}; /**< moves it before or behind other layers in this frame */
        uint2 mSize{};
        std::vector<u8> mPixels{};
    };

    struct AsepriteTileset {
        uint2 mTileSize{};
        u32 mCount{};
        std::vector<u8> mPixels{};
    };

    /** What has been read of a file so far. */
    struct AsepriteDrawing {
        uint2 mSize{};
        u32 mPixelBytes{};
        u32 mTransparentIndex{};
        bool mHasLayerOpacity{};

        std::array<glm::u8vec4, kPaletteSize> mPalette{};
        bool mHasPalette{};
        std::vector<AsepriteLayer> mLayers{};
        std::vector<bool> mGroups{}; /**< by level, whether the group there and all above it are visible */
        std::vector<AsepriteCel> mCels{};
        std::vector<eastl::pair<u32, AsepriteTileset>> mTilesets{};

        // The chunk before says what user data belongs to.
        u16 mLastChunk{};
    };

    static auto Inflate( const u8 *data, const usize size, const usize expected ) -> std::vector<u8> {
        if ( expected > kMostBytes || size > kMostBytes ) {
            MKT_THROW_RUNTIME_ERROR( "A picture in the file is too large." );
        }

        std::vector<u8> bytes( expected );
        const auto written{ stbi_zlib_decode_buffer( reinterpret_cast<char *>( bytes.data() ), static_cast<int>( expected ), reinterpret_cast<const char *>( data ), static_cast<int>( size ) ) };

        if ( written != static_cast<int>( expected ) ) {
            MKT_THROW_RUNTIME_ERROR( "A picture in the file is damaged." );
        }

        return bytes;
    }

    static auto GetPictureBytes( const uint2 &size, const u32 pixelBytes ) -> usize {
        if ( size.x > kLargestSide || size.y > kLargestSide ) {
            MKT_THROW_RUNTIME_ERROR( "A picture in the file is too large." );
        }

        return usize{ size.x } * size.y * pixelBytes;
    }

    static auto ReadLayer( AsepriteReader &chunk, AsepriteDrawing &drawing ) -> void {
        static constexpr u16 kVisible{ 1 };
        static constexpr u16 kBackground{ 8 };
        static constexpr u16 kReference{ 64 };
        static constexpr u16 kGroupLayer{ 1 };
        static constexpr u16 kTilemapLayer{ 2 };

        const auto flags{ chunk.Read<u16>() };
        const auto type{ chunk.Read<u16>() };
        const usize level{ chunk.Read<u16>() };
        chunk.Skip( 2 * sizeof( u16 ) );
        const auto blend{ chunk.Read<u16>() };
        const auto opacity{ chunk.Read<u8>() };
        chunk.Skip( 3 );
        ( void )chunk.ReadString();

        const bool isParentVisible{ level == 0 || level > drawing.mGroups.size() || drawing.mGroups[level - 1] };
        const bool isVisible{ isParentVisible && ( flags & kVisible ) != 0 && ( flags & kReference ) == 0 };

        // Groups below this one's level are over.
        drawing.mGroups.resize( level + 1, isParentVisible );
        drawing.mGroups[level] = isVisible;

        drawing.mLayers.push_back( {
            .mIsVisible = isVisible && type != kGroupLayer,
            .mIsBackground = ( flags & kBackground ) != 0,
            .mBlend = static_cast<AsepriteBlend>( blend ),
            .mOpacity = drawing.mHasLayerOpacity ? opacity / 255.0f : 1.0f,
            .mTileset = type == kTilemapLayer ? chunk.Read<u32>() : 0,
        } );
    }

    static auto ReadTileset( AsepriteReader &chunk, AsepriteDrawing &drawing ) -> void {
        static constexpr u32 kIsInFile{ 2 };
        static constexpr u32 kIsElsewhere{ 1 };

        const auto id{ chunk.Read<u32>() };
        const auto flags{ chunk.Read<u32>() };
        AsepriteTileset tileset{ .mCount = chunk.Read<u32>() };
        tileset.mTileSize.x = chunk.Read<u16>();
        tileset.mTileSize.y = chunk.Read<u16>();
        chunk.Skip( sizeof( i16 ) + 14 );
        ( void )chunk.ReadString();

        if ( ( flags & kIsElsewhere ) != 0 ) {
            chunk.Skip( 2 * sizeof( u32 ) );
        }

        if ( ( flags & kIsInFile ) != 0 ) {
            const usize size{ chunk.Read<u32>() };
            const auto *data{ chunk.Take( size ) };
            tileset.mPixels = Inflate( data, size, GetPictureBytes( tileset.mTileSize, drawing.mPixelBytes ) * tileset.mCount );
        }

        drawing.mTilesets.emplace_back( id, std::move( tileset ) );
    }

    // Puts a tile map's tiles together to the picture that they show.
    static auto ReadTilemap( AsepriteReader &chunk, const AsepriteDrawing &drawing, AsepriteCel &cel ) -> void {
        const uint2 tiles{ chunk.Read<u16>(), chunk.Read<u16>() };
        const auto bits{ chunk.Read<u16>() };
        const auto idMask{ chunk.Read<u32>() };
        const auto flipX{ chunk.Read<u32>() };
        const auto flipY{ chunk.Read<u32>() };
        const auto flipDiagonal{ chunk.Read<u32>() };
        chunk.Skip( 10 );

        const auto wanted{ cel.mLayer < drawing.mLayers.size() ? drawing.mLayers[cel.mLayer].mTileset : 0 };
        const auto found{ std::find_if( drawing.mTilesets.begin(), drawing.mTilesets.end(), [&]( const auto &entry ) { return entry.first == wanted; } ) };

        if ( bits != 32 || found == drawing.mTilesets.end() || found->second.mPixels.empty() ) {
            return;
        }

        const auto &tileset{ found->second };
        const auto size{ tileset.mTileSize };
        const auto packed{ chunk.GetRest() };
        const auto ids{ Inflate( chunk.Take( packed ), packed, GetPictureBytes( tiles, sizeof( u32 ) ) ) };
        cel.mSize = tiles * size;
        cel.mPixels.assign( GetPictureBytes( cel.mSize, drawing.mPixelBytes ), drawing.mPixelBytes == 1 ? static_cast<u8>( drawing.mTransparentIndex ) : u8{} );

        for ( u32 row{}; row < tiles.y; ++row ) {
            for ( u32 column{}; column < tiles.x; ++column ) {
                u32 tile{};
                std::memcpy( &tile, ids.data() + ( usize{ row } * tiles.x + column ) * sizeof( u32 ), sizeof( u32 ) );
                const auto id{ tile & idMask };

                if ( id >= tileset.mCount ) {
                    continue;
                }

                for ( u32 y{}; y < size.y; ++y ) {
                    for ( u32 x{}; x < size.x; ++x ) {
                        // Turning a tile swaps its sides, which only square ones can do.
                        uint2 source{ x, y };
                        source.x = ( tile & flipX ) != 0 ? size.x - 1 - source.x : source.x;
                        source.y = ( tile & flipY ) != 0 ? size.y - 1 - source.y : source.y;
                        source = ( tile & flipDiagonal ) != 0 && size.x == size.y ? uint2{ source.y, source.x } : source;

                        const auto from{ ( ( usize{ id } * size.y + source.y ) * size.x + source.x ) * drawing.mPixelBytes };
                        const auto to{ ( usize{ row * size.y + y } * cel.mSize.x + column * size.x + x ) * drawing.mPixelBytes };
                        std::memcpy( cel.mPixels.data() + to, tileset.mPixels.data() + from, drawing.mPixelBytes );
                    }
                }
            }
        }
    }

    static auto ReadCel( AsepriteReader &chunk, AsepriteDrawing &drawing, const u32 frame ) -> void {
        static constexpr u16 kRaw{ 0 };
        static constexpr u16 kLinked{ 1 };
        static constexpr u16 kCompressed{ 2 };
        static constexpr u16 kTilemap{ 3 };

        AsepriteCel cel{ .mFrame = frame, .mLayer = chunk.Read<u16>() };
        cel.mPosition.x = chunk.Read<i16>();
        cel.mPosition.y = chunk.Read<i16>();
        cel.mOpacity = chunk.Read<u8>() / 255.0f;
        const auto type{ chunk.Read<u16>() };
        cel.mOrder = chunk.Read<i16>();
        chunk.Skip( 5 );

        if ( type == kLinked ) {
            const u32 source{ chunk.Read<u16>() };
            const auto found{ std::find_if( drawing.mCels.begin(), drawing.mCels.end(), [&]( const AsepriteCel &other ) { return other.mFrame == source && other.mLayer == cel.mLayer; } ) };

            if ( found != drawing.mCels.end() ) {
                cel.mSize = found->mSize;
                cel.mPixels = found->mPixels;
            }
        }
        else if ( type == kRaw || type == kCompressed ) {
            cel.mSize.x = chunk.Read<u16>();
            cel.mSize.y = chunk.Read<u16>();
            const auto expected{ GetPictureBytes( cel.mSize, drawing.mPixelBytes ) };
            const auto size{ type == kRaw ? expected : chunk.GetRest() };
            const auto *data{ chunk.Take( size ) };
            cel.mPixels = type == kRaw ? std::vector<u8>( data, data + size ) : Inflate( data, size, expected );
        }
        else if ( type == kTilemap ) {
            ReadTilemap( chunk, drawing, cel );
        }

        drawing.mCels.push_back( std::move( cel ) );
    }

    static auto ReadPalette( AsepriteReader &chunk, AsepriteDrawing &drawing ) -> void {
        static constexpr u16 kHasName{ 1 };

        chunk.Skip( sizeof( u32 ) );
        const auto first{ chunk.Read<u32>() };
        const auto last{ chunk.Read<u32>() };
        chunk.Skip( 8 );

        for ( u32 index{ first }; index <= last && index < kPaletteSize; ++index ) {
            const auto flags{ chunk.Read<u16>() };
            drawing.mPalette[index] = chunk.Read<glm::u8vec4>();

            if ( ( flags & kHasName ) != 0 ) {
                ( void )chunk.ReadString();
            }
        }

        drawing.mHasPalette = true;
    }

    // Files have it for older programs, beside the newer one.
    static auto ReadOldPalette( AsepriteReader &chunk, AsepriteDrawing &drawing, const bool isSixBits ) -> void {
        if ( drawing.mHasPalette ) {
            return;
        }

        u32 index{};

        for ( auto packets{ chunk.Read<u16>() }; packets > 0; --packets ) {
            index += chunk.Read<u8>();
            const u32 stored{ chunk.Read<u8>() };

            for ( u32 count{ stored == 0 ? kPaletteSize : stored }; count > 0; --count, ++index ) {
                const auto color{ chunk.Read<glm::u8vec3>() };

                if ( index < kPaletteSize ) {
                    const auto widen{ [isSixBits]( const u8 value ) { return static_cast<u8>( isSixBits ? ( value << 2 ) | ( value >> 4 ) : value ); } };
                    drawing.mPalette[index] = { widen( color.r ), widen( color.g ), widen( color.b ), u8{ 255 } };
                }
            }
        }
    }

    static auto ReadTags( AsepriteReader &chunk, const u32 frameCount, AsepriteFile &file ) -> void {
        static constexpr u8 kReverse{ 1 };
        static constexpr u8 kThereAndBack{ 2 };
        static constexpr u8 kBackAndThere{ 3 };

        const auto count{ chunk.Read<u16>() };
        chunk.Skip( 8 );

        for ( u32 index{}; index < count; ++index ) {
            AsepriteTag tag{};
            const u32 first{ chunk.Read<u16>() };
            const u32 last{ std::min<u32>( chunk.Read<u16>(), frameCount - 1 ) };
            const auto direction{ chunk.Read<u8>() };
            tag.mRepeat = chunk.Read<u16>();
            chunk.Skip( 6 + 3 + 1 );
            tag.mName = chunk.ReadString();

            for ( u32 frame{ first }; frame <= last; ++frame ) {
                tag.mFrames.push_back( frame );
            }

            if ( direction == kReverse || direction == kBackAndThere ) {
                std::reverse( tag.mFrames.begin(), tag.mFrames.end() );
            }

            // The turning points show once.
            if ( ( direction == kThereAndBack || direction == kBackAndThere ) && tag.mFrames.size() > 2 ) {
                for ( auto frame{ tag.mFrames.size() - 2 }; frame > 0; --frame ) {
                    tag.mFrames.push_back( tag.mFrames[frame] );
                }
            }

            if ( !tag.mFrames.empty() ) {
                file.mTags.push_back( eastl::move( tag ) );
            }
        }
    }

    static auto ReadUserData( AsepriteReader &chunk, const u32 frame, AsepriteFile &file ) -> void {
        static constexpr u32 kHasText{ 1 };

        if ( ( chunk.Read<u32>() & kHasText ) != 0 ) {
            if ( auto text{ chunk.ReadString() }; !text.empty() ) {
                file.mEvents.push_back( { .mFrame = frame, .mName = eastl::move( text ) } );
            }
        }
    }

    static auto ReadChunk( AsepriteReader &chunk, const u16 type, const u32 frame, const u32 frameCount, AsepriteDrawing &drawing, AsepriteFile &file ) -> void {
        switch ( type ) {
            case kLayerChunk: ReadLayer( chunk, drawing ); break;
            case kCelChunk: ReadCel( chunk, drawing, frame ); break;
            case kTilesetChunk: ReadTileset( chunk, drawing ); break;
            case kPaletteChunk: ReadPalette( chunk, drawing ); break;
            case kOldPaletteChunk: ReadOldPalette( chunk, drawing, false ); break;
            case kOlderPaletteChunk: ReadOldPalette( chunk, drawing, true ); break;
            case kTagsChunk: ReadTags( chunk, frameCount, file ); break;
            case kUserDataChunk:
                if ( drawing.mLastChunk == kCelChunk ) {
                    ReadUserData( chunk, frame, file );
                }

                break;
            default: break;
        }

        // More about the cel, which stays the one that user data belongs to.
        if ( type != kCelExtraChunk ) {
            drawing.mLastChunk = type;
        }
    }

    // ---------------------------------------------------------------- Putting layers together

    static auto GetColor( const AsepriteDrawing &drawing, const AsepriteLayer &layer, const u8 *pixel ) -> float4 {
        static constexpr u32 kGrayBytes{ 2 };

        if ( drawing.mPixelBytes == kChannels ) {
            return float4{ pixel[0], pixel[1], pixel[2], pixel[3] } / 255.0f;
        }

        if ( drawing.mPixelBytes == kGrayBytes ) {
            return float4{ glm::u8vec4{ pixel[0], pixel[0], pixel[0], pixel[1] } } / 255.0f;
        }

        const bool isTransparent{ pixel[0] == drawing.mTransparentIndex && !layer.mIsBackground };
        return isTransparent ? float4{} : float4{ drawing.mPalette[pixel[0]] } / 255.0f;
    }

    static auto BlendChannel( const AsepriteBlend blend, const f32 below, const f32 above ) -> f32 {
        switch ( blend ) {
            case AsepriteBlend::eMultiply: return below * above;
            case AsepriteBlend::eScreen: return below + above - below * above;
            case AsepriteBlend::eOverlay: return BlendChannel( AsepriteBlend::eHardLight, above, below );
            case AsepriteBlend::eDarken: return glm::min( below, above );
            case AsepriteBlend::eLighten: return glm::max( below, above );
            case AsepriteBlend::eColorDodge: return below <= 0.0f ? 0.0f : above >= 1.0f ? 1.0f : glm::min( below / ( 1.0f - above ), 1.0f );
            case AsepriteBlend::eColorBurn: return below >= 1.0f ? 1.0f : above <= 0.0f ? 0.0f : 1.0f - glm::min( ( 1.0f - below ) / above, 1.0f );
            case AsepriteBlend::eHardLight: return above <= 0.5f ? 2.0f * below * above : 1.0f - 2.0f * ( 1.0f - below ) * ( 1.0f - above );
            case AsepriteBlend::eSoftLight: {
                const auto root{ below <= 0.25f ? ( ( 16.0f * below - 12.0f ) * below + 4.0f ) * below : std::sqrt( below ) };
                return above <= 0.5f ? below - ( 1.0f - 2.0f * above ) * below * ( 1.0f - below ) : below + ( 2.0f * above - 1.0f ) * ( root - below );
            }
            case AsepriteBlend::eDifference: return std::abs( below - above );
            case AsepriteBlend::eExclusion: return below + above - 2.0f * below * above;
            case AsepriteBlend::eAddition: return glm::min( below + above, 1.0f );
            case AsepriteBlend::eSubtract: return glm::max( below - above, 0.0f );
            case AsepriteBlend::eDivide: return below <= 0.0f ? 0.0f : below >= above ? 1.0f : below / above;

            // The four that work on a whole color are rare in pixel art: as normal.
            default: return above;
        }
    }

    // The one compositing formula all modes share: https://www.w3.org/TR/compositing-1/#blending
    static auto Composite( const AsepriteBlend blend, const float4 &below, const float4 &above ) -> float4 {
        const auto alpha{ above.a + below.a * ( 1.0f - above.a ) };

        if ( alpha <= 0.0f ) {
            return {};
        }

        float4 result{ 0.0f, 0.0f, 0.0f, alpha };

        for ( i32 channel{}; channel < 3; ++channel ) {
            const auto mixed{ glm::mix( above[channel], BlendChannel( blend, below[channel], above[channel] ), below.a ) };
            result[channel] = ( above.a * mixed + ( 1.0f - above.a ) * below.a * below[channel] ) / alpha;
        }

        return result;
    }

    static auto DrawCel( const AsepriteDrawing &drawing, const AsepriteCel &cel, std::vector<float4> &picture ) -> void {
        const auto &layer{ drawing.mLayers[cel.mLayer] };
        const auto opacity{ layer.mOpacity * cel.mOpacity };
        const int2 size{ drawing.mSize };

        for ( i32 y{ std::max( 0, -cel.mPosition.y ) }; y < static_cast<i32>( cel.mSize.y ) && y + cel.mPosition.y < size.y; ++y ) {
            for ( i32 x{ std::max( 0, -cel.mPosition.x ) }; x < static_cast<i32>( cel.mSize.x ) && x + cel.mPosition.x < size.x; ++x ) {
                auto above{ GetColor( drawing, layer, cel.mPixels.data() + ( static_cast<usize>( y ) * cel.mSize.x + static_cast<usize>( x ) ) * drawing.mPixelBytes ) };
                above.a *= opacity;

                if ( above.a > 0.0f ) {
                    auto &pixel{ picture[static_cast<usize>( y + cel.mPosition.y ) * drawing.mSize.x + static_cast<usize>( x + cel.mPosition.x )] };
                    pixel = Composite( layer.mBlend, pixel, above );
                }
            }
        }
    }

    static auto DrawFrame( const AsepriteDrawing &drawing, const u32 frame, u8 *target ) -> void {
        std::vector<const AsepriteCel *> cels{};

        for ( const auto &cel: drawing.mCels ) {
            if ( cel.mFrame == frame && !cel.mPixels.empty() && cel.mLayer < drawing.mLayers.size() && drawing.mLayers[cel.mLayer].mIsVisible ) {
                cels.push_back( &cel );
            }
        }

        // The file's own rule: by layer and offset together, and the offset decides between equals.
        std::stable_sort( cels.begin(), cels.end(), []( const AsepriteCel *left, const AsepriteCel *right ) {
            const auto first{ static_cast<i32>( left->mLayer ) + left->mOrder };
            const auto second{ static_cast<i32>( right->mLayer ) + right->mOrder };
            return first != second ? first < second : left->mOrder < right->mOrder;
        } );

        std::vector<float4> picture( usize{ drawing.mSize.x } * drawing.mSize.y );

        for ( const auto *cel: cels ) {
            DrawCel( drawing, *cel, picture );
        }

        for ( const auto &color: picture ) {
            for ( i32 channel{}; channel < static_cast<i32>( kChannels ); ++channel ) {
                *target++ = static_cast<u8>( std::lround( glm::clamp( color[channel], 0.0f, 1.0f ) * 255.0f ) );
            }
        }
    }

    auto AsepriteFile::Load( const filesystem::Path &path ) -> AsepriteFile {
        MKT_BEGIN_PROFILER();
        static constexpr u32 kLayerOpacityFlag{ 1 };
        static constexpr u32 kBitsPerByte{ 8 };

        std::ifstream stream{ path.GetPathTyped<std::filesystem::path>(), std::ios::binary };
        const std::vector<char> bytes{ std::istreambuf_iterator<char>{ stream }, std::istreambuf_iterator<char>{} };
        AsepriteReader reader{ reinterpret_cast<const u8 *>( bytes.data() ), bytes.size() };
        auto header{ reader.ReadPart( kFileHeaderBytes ) };
        header.Skip( sizeof( u32 ) );

        if ( header.Read<u16>() != kFileMagic ) {
            MKT_THROW_RUNTIME_ERROR( "This is not a file of Aseprite." );
        }

        AsepriteFile file{};
        AsepriteDrawing drawing{};
        const u32 frameCount{ header.Read<u16>() };
        drawing.mSize.x = header.Read<u16>();
        drawing.mSize.y = header.Read<u16>();
        drawing.mPixelBytes = header.Read<u16>() / kBitsPerByte;
        drawing.mHasLayerOpacity = ( header.Read<u32>() & kLayerOpacityFlag ) != 0;
        header.Skip( sizeof( u16 ) + 2 * sizeof( u32 ) );
        drawing.mTransparentIndex = header.Read<u8>();
        file.mSize = drawing.mSize;

        const auto frameBytes{ GetPictureBytes( drawing.mSize, kChannels ) };
        const bool isKnown{ drawing.mPixelBytes == 1 || drawing.mPixelBytes == 2 || drawing.mPixelBytes == kChannels };

        if ( frameCount == 0 || frameBytes == 0 || !isKnown || frameBytes * frameCount > kMostBytes ) {
            MKT_THROW_RUNTIME_ERROR( "The drawing is empty, too large or of an unknown kind." );
        }

        for ( u32 frame{}; frame < frameCount; ++frame ) {
            const usize size{ reader.Read<u32>() };

            if ( size < kFrameHeaderBytes ) {
                MKT_THROW_RUNTIME_ERROR( "A frame of the file is damaged." );
            }

            auto part{ reader.ReadPart( size - sizeof( u32 ) ) };

            if ( part.Read<u16>() != kFrameMagic ) {
                MKT_THROW_RUNTIME_ERROR( "A frame of the file is damaged." );
            }

            const u32 oldCount{ part.Read<u16>() };
            file.mSeconds.push_back( part.Read<u16>() / kMillisecondsPerSecond );
            part.Skip( 2 );
            const auto newCount{ part.Read<u32>() };

            for ( u32 chunk{ newCount == 0 ? oldCount : newCount }; chunk > 0; --chunk ) {
                const usize chunkSize{ part.Read<u32>() };

                if ( chunkSize < kChunkHeaderBytes ) {
                    MKT_THROW_RUNTIME_ERROR( "A part of the file is damaged." );
                }

                const auto type{ part.Read<u16>() };
                auto data{ part.ReadPart( chunkSize - kChunkHeaderBytes ) };
                ReadChunk( data, type, frame, frameCount, drawing, file );
            }
        }

        file.mPixels.resize( frameBytes * frameCount );

        for ( u32 frame{}; frame < frameCount; ++frame ) {
            DrawFrame( drawing, frame, file.mPixels.data() + frame * frameBytes );
        }

        return file;
    }

    auto IsAsepriteFile( const filesystem::Path &path ) -> bool {
        const auto extension{ path.GetPathTyped<std::filesystem::path>().extension() };
        return extension == ".aseprite" || extension == ".ase";
    }

}// namespace mikoto::asset
