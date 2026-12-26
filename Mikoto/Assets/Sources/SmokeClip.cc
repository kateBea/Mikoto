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


#include <cmath>
#include <cstring>
#include <filesystem>

#include <EASTL/algorithm.h>

#include <zstd.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Logging/Assert.hh>

#include <Assets/SmokeClip.hh>

namespace mikoto::asset {

    using namespace core;

    static constexpr u32 kMagic{ 0x4B53'4B4Du };// "MKSK"
    static constexpr u32 kVersion{ 1 };
    static constexpr u32 kMaxFrames{ 100'000 };
    static constexpr int kCompressionLevel{ 6 };
    static constexpr f32 kByteMaximum{ 255.0f };

    static_assert( sizeof( SmokeClipHeader ) == 32 );

    // A file: the header, where its frames are, and the frames, each compressed on its own:
    //
    //   ubyte maxima[ bricks ], u32 count, u32 changed[ count ], u16 voxels[ count ][ kSmokeBrickVoxels ]

    static auto GetVoxelIndex( const uint3 &bricks, const uint3 &voxel ) -> usize {
        const auto brick{ voxel / kSmokeBrickSide };
        const auto local{ voxel % kSmokeBrickSide };
        return ( brick.x + usize{ bricks.x } * ( brick.y + usize{ bricks.y } * brick.z ) ) * kSmokeBrickVoxels +
               local.x + kSmokeBrickSide * ( local.y + kSmokeBrickSide * local.z );
    }

    auto SmokeClipHeader::GetBrickCount() const -> u32 {
        return mBricks.x * mBricks.y * mBricks.z;
    }

    auto SmokeClipHeader::GetSize() const -> float3 {
        return float3{ mBricks * kSmokeBrickSide } * mVoxelSize;
    }

    auto PackSmoke( const f32 density, const f32 heat ) -> u16 {
        const auto toByte{ []( const f32 value ) { return static_cast<u32>( std::lround( glm::clamp( value, 0.0f, 1.0f ) * kByteMaximum ) ); } };
        return static_cast<u16>( toByte( std::sqrt( glm::max( density, 0.0f ) ) ) | toByte( heat ) << 8u );
    }

    auto SmokeClip::Open( const filesystem::Path &path ) -> eastl::optional<SmokeClip> {
        MKT_BEGIN_PROFILER();

        std::ifstream input{ path.GetPathTyped<std::filesystem::path>(), std::ios::binary };
        SmokeClip clip{};
        auto &header{ clip.mHeader };

        if ( !input.read( reinterpret_cast<char *>( &header ), sizeof( header ) ) || header.mMagic != kMagic || header.mVersion != kVersion ||
             header.mFrameCount == 0 || header.mFrameCount > kMaxFrames || !( header.mVoxelSize > 0.0f ) || !( header.mFramesPerSecond > 0.0f ) ||
             glm::any( glm::equal( header.mBricks, uint3{ 0 } ) ) || glm::any( glm::greaterThan( header.mBricks, uint3{ kMaxSmokeSide / kSmokeBrickSide } ) ) ) {
            return eastl::nullopt;
        }

        clip.mEntries.resize( header.mFrameCount );

        if ( !input.read( reinterpret_cast<char *>( clip.mEntries.data() ), static_cast<std::streamsize>( clip.mEntries.size() * sizeof( Entry ) ) ) ) {
            return eastl::nullopt;
        }

        const usize largest{ usize{ header.GetBrickCount() } * ( 1 + sizeof( u32 ) + kSmokeBrickVoxels * sizeof( u16 ) ) + sizeof( u32 ) };

        for ( const auto &entry: clip.mEntries ) {
            if ( entry.mBytes > largest || entry.mStoredBytes > ZSTD_compressBound( largest ) ) {
                return eastl::nullopt;
            }
        }

        clip.mPath = path;
        clip.Rewind();
        return clip;
    }

    auto SmokeClip::Rewind() -> void {
        mFrame.reset();
        mVoxels.assign( usize{ mHeader.GetBrickCount() } * kSmokeBrickVoxels, 0 );
        mMaxima.assign( mHeader.GetBrickCount(), 0 );
    }

    auto SmokeClip::Decode( const u32 frame ) -> SmokeClipFrame {
        MKT_BEGIN_PROFILER();

        if ( frame >= mHeader.mFrameCount ) {
            MKT_THROW_RUNTIME_ERROR( "A smoke clip was asked for a frame it does not have." );
        }

        const auto keyFrame{ frame / kKeyFrameInterval * kKeyFrameInterval };
        const bool goesOn{ mFrame && *mFrame <= frame && *mFrame + 1 >= keyFrame };
        eastl::vector<bool> changed( mHeader.GetBrickCount(), false );

        // From a key frame on only what it holds is there: what was before it goes.
        if ( !goesOn ) {
            for ( u32 brick{}; brick < mHeader.GetBrickCount(); ++brick ) {
                changed[brick] = mMaxima[brick] != 0;
            }

            eastl::fill( mVoxels.begin(), mVoxels.end(), u16{} );
        }

        for ( auto next{ goesOn ? *mFrame + 1 : keyFrame }; next <= frame; ++next ) {
            ReadFrame( next, changed );
        }

        mFrame = frame;
        SmokeClipFrame result{ .mFrame = frame };
        result.mMaxima.reserve( mMaxima.size() );

        for ( const auto maximum: mMaxima ) {
            const auto root{ static_cast<f32>( maximum ) / kByteMaximum };
            result.mMaxima.push_back( root * root );
        }

        for ( u32 brick{}; brick < mHeader.GetBrickCount(); ++brick ) {
            if ( changed[brick] ) {
                result.mBricks.push_back( brick );
                const auto *voxels{ mVoxels.data() + usize{ brick } * kSmokeBrickVoxels };
                result.mVoxels.insert( result.mVoxels.end(), voxels, voxels + kSmokeBrickVoxels );
            }
        }

        return result;
    }

    auto SmokeClip::ReadFrame( const u32 frame, eastl::vector<bool> &changed ) -> void {
        const auto &entry{ mEntries[frame] };
        std::ifstream input{ mPath.GetPathTyped<std::filesystem::path>(), std::ios::binary };
        mStored.resize( entry.mStoredBytes );
        mPayload.resize( entry.mBytes );
        input.seekg( static_cast<std::streamoff>( entry.mOffset ) );

        if ( !input.read( reinterpret_cast<char *>( mStored.data() ), static_cast<std::streamsize>( mStored.size() ) ) ||
             ZSTD_decompress( mPayload.data(), mPayload.size(), mStored.data(), mStored.size() ) != mPayload.size() ) {
            MKT_THROW_RUNTIME_ERROR( "A frame of a smoke clip is damaged." );
        }

        const usize brickCount{ mHeader.GetBrickCount() };
        u32 count{};

        if ( mPayload.size() < brickCount + sizeof( count ) ) {
            MKT_THROW_RUNTIME_ERROR( "A frame of a smoke clip is damaged." );
        }

        std::memcpy( &count, mPayload.data() + brickCount, sizeof( count ) );
        const auto *indices{ mPayload.data() + brickCount + sizeof( count ) };
        const auto *voxels{ indices + usize{ count } * sizeof( u32 ) };

        if ( count > brickCount || mPayload.size() != brickCount + sizeof( count ) + count * ( sizeof( u32 ) + kSmokeBrickVoxels * sizeof( u16 ) ) ) {
            MKT_THROW_RUNTIME_ERROR( "A frame of a smoke clip is damaged." );
        }

        if ( frame % kKeyFrameInterval == 0 ) {
            for ( usize brick{}; brick < brickCount; ++brick ) {
                changed[brick] = changed[brick] || mMaxima[brick] != 0;
            }

            eastl::fill( mVoxels.begin(), mVoxels.end(), u16{} );
        }

        std::memcpy( mMaxima.data(), mPayload.data(), brickCount );

        for ( u32 index{}; index < count; ++index ) {
            u32 brick{};
            std::memcpy( &brick, indices + usize{ index } * sizeof( u32 ), sizeof( brick ) );

            if ( brick >= brickCount ) {
                MKT_THROW_RUNTIME_ERROR( "A frame of a smoke clip is damaged." );
            }

            constexpr usize kBrickBytes{ kSmokeBrickVoxels * sizeof( u16 ) };
            std::memcpy( mVoxels.data() + usize{ brick } * kSmokeBrickVoxels, voxels + index * kBrickBytes, kBrickBytes );
            changed[brick] = true;
        }
    }

    SmokeClipWriter::SmokeClipWriter( const filesystem::Path &path, const uint3 &bricks, const u32 frameCount, const f32 voxelSize, const f32 framesPerSecond )
        : mHeader{
              .mMagic = kMagic,
              .mVersion = kVersion,
              .mBricks = bricks,
              .mFrameCount = frameCount,
              .mVoxelSize = voxelSize,
              .mFramesPerSecond = framesPerSecond,
          },
          mOffset{ sizeof( SmokeClipHeader ) + usize{ frameCount } * sizeof( SmokeClip::Entry ) } {
        mFile.exceptions( std::ios::failbit | std::ios::badbit );
        mFile.open( path.GetPathTyped<std::filesystem::path>(), std::ios::binary | std::ios::trunc );
        mFile.seekp( static_cast<std::streamoff>( mOffset ) );
        mVoxels.assign( usize{ mHeader.GetBrickCount() } * kSmokeBrickVoxels, 0 );
    }

    auto SmokeClipWriter::AddFrame( const eastl::span<const f32> density, const eastl::span<const f32> heat ) -> void {
        MKT_BEGIN_PROFILER();

        const auto size{ mHeader.mBricks * kSmokeBrickSide };
        const usize brickCount{ mHeader.GetBrickCount() };
        const bool isKeyFrame{ mEntries.size() % SmokeClip::kKeyFrameInterval == 0 };
        MKT_ASSERT( density.size() == usize{ size.x } * size.y * size.z, "A frame of a smoke clip has another size than the clip." );

        eastl::vector<u16> voxels( mVoxels.size() );
        eastl::vector<ubyte> payload( brickCount + sizeof( u32 ), 0 );

        for ( u32 z{}; z < size.z; ++z ) {
            for ( u32 y{}; y < size.y; ++y ) {
                for ( u32 x{}; x < size.x; ++x ) {
                    const auto source{ x + usize{ size.x } * ( y + usize{ size.y } * z ) };
                    const auto voxel{ PackSmoke( density[source], heat.empty() ? 0.0f : heat[source] ) };
                    voxels[GetVoxelIndex( mHeader.mBricks, { x, y, z } )] = voxel;
                    const auto root{ static_cast<ubyte>( voxel & 0xffu ) };

                    if ( root == 0 ) {
                        continue;
                    }

                    // Filtering reaches a voxel far into the neighbours.
                    const auto first{ glm::max( uint3{ x, y, z }, uint3{ 1 } ) - 1u };
                    const auto last{ glm::min( uint3{ x, y, z } + 1u, size - 1u ) };

                    for ( auto brickZ{ first.z / kSmokeBrickSide }; brickZ <= last.z / kSmokeBrickSide; ++brickZ ) {
                        for ( auto brickY{ first.y / kSmokeBrickSide }; brickY <= last.y / kSmokeBrickSide; ++brickY ) {
                            for ( auto brickX{ first.x / kSmokeBrickSide }; brickX <= last.x / kSmokeBrickSide; ++brickX ) {
                                auto &maximum{ payload[brickX + usize{ mHeader.mBricks.x } * ( brickY + usize{ mHeader.mBricks.y } * brickZ )] };
                                maximum = eastl::max( maximum, root );
                            }
                        }
                    }
                }
            }
        }

        eastl::vector<u32> changed{};

        for ( u32 brick{}; brick < brickCount; ++brick ) {
            const auto *now{ voxels.data() + usize{ brick } * kSmokeBrickVoxels };
            const auto *before{ mVoxels.data() + usize{ brick } * kSmokeBrickVoxels };
            const bool isStored{ isKeyFrame ? eastl::any_of( now, now + kSmokeBrickVoxels, []( const u16 voxel ) { return voxel != 0; } )
                                            : std::memcmp( now, before, kSmokeBrickVoxels * sizeof( u16 ) ) != 0 };

            if ( isStored ) {
                changed.push_back( brick );
            }
        }

        const auto append{ [&payload]( const void *data, const usize bytes ) {
            const auto *begin{ static_cast<const ubyte *>( data ) };
            payload.insert( payload.end(), begin, begin + bytes );
        } };

        const auto count{ static_cast<u32>( changed.size() ) };
        std::memcpy( payload.data() + brickCount, &count, sizeof( count ) );
        append( changed.data(), changed.size() * sizeof( u32 ) );

        for ( const auto brick: changed ) {
            append( voxels.data() + usize{ brick } * kSmokeBrickVoxels, kSmokeBrickVoxels * sizeof( u16 ) );
        }

        eastl::vector<ubyte> stored( ZSTD_compressBound( payload.size() ) );
        const auto bytes{ ZSTD_compress( stored.data(), stored.size(), payload.data(), payload.size(), kCompressionLevel ) };

        if ( ZSTD_isError( bytes ) ) {
            MKT_THROW_RUNTIME_ERROR( "A frame of a smoke clip could not be compressed." );
        }

        mFile.write( reinterpret_cast<const char *>( stored.data() ), static_cast<std::streamsize>( bytes ) );
        mEntries.push_back( { .mOffset = mOffset, .mStoredBytes = static_cast<u32>( bytes ), .mBytes = static_cast<u32>( payload.size() ) } );
        mOffset += bytes;
        mVoxels.swap( voxels );
    }

    auto SmokeClipWriter::Finish() -> void {
        MKT_ASSERT( mEntries.size() == mHeader.mFrameCount, "A smoke clip was finished before all of its frames were there." );

        mFile.seekp( 0 );
        mFile.write( reinterpret_cast<const char *>( &mHeader ), sizeof( mHeader ) );
        mFile.write( reinterpret_cast<const char *>( mEntries.data() ), static_cast<std::streamsize>( mEntries.size() * sizeof( SmokeClip::Entry ) ) );
        mFile.close();
    }
}// namespace mikoto::asset
