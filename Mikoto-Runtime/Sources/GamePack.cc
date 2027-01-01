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
#include <bit>
#include <fstream>
#include <span>
#include <string>
#include <vector>

#include <Core/Exception.hh>
#include <Core/String.hh>

#include <Application/GamePack.hh>

namespace mikoto::runtime {

    namespace fs = std::filesystem;
    using namespace core;

    // The pack begins with kMagic, the hash of everything behind it and the number of files. Each file is the length of
    // its path, its size, the path in UTF-8 with slashes, and its bytes. Numbers are little-endian, as all systems are.
    static constexpr std::array<char, 8> kMagic{ 'M', 'K', 'T', 'P', 'A', 'C', 'K', '1' };
    static_assert( std::endian::native == std::endian::little );

    // In the unpacked folder: the hash of the pack it came from.
    static constexpr cstr kStampFile{ ".pack" };
    static constexpr usize kChunkBytes{ 1024 * 1024 };
    static constexpr u32 kLongestPath{ 4096 };

    // FNV-1a, 64-bit, over eight bytes at a time: it only tells packs apart.
    // https://www.ietf.org/archive/id/draft-eastlake-fnv-25.html
    class PackHash {
    public:
        auto Add( const void *data, const usize size ) -> void {
            const auto *bytes{ static_cast<const char *>( data ) };

            for ( usize place{}; place < size; place += sizeof( u64 ) ) {
                u64 word{};
                std::copy_n( bytes + place, std::min( size - place, sizeof( word ) ), reinterpret_cast<char *>( &word ) );
                mValue = ( mValue ^ word ) * kPrime;
            }
        }

        MKT_NODISCARD auto Get() const -> u64 { return mValue; }

    private:
        static constexpr u64 kPrime{ 1099511628211ull };

    private:
        u64 mValue{ 14695981039346656037ull };
    };

    struct PackHeader {
        std::array<char, 8> mMagic{ kMagic };
        u64 mHash{};
        u32 mFileCount{};
        u32 mPadding{};
    };

    struct PackEntry {
        u64 mSize{};
        u32 mPathLength{};
        u32 mPadding{};
    };

    static auto ToText( const fs::path &path ) -> std::string {
        const auto text{ path.generic_u8string() };
        return { reinterpret_cast<const char *>( text.data() ), text.size() };
    }

    auto WriteGamePack( const fs::path &folder, const fs::path &file ) -> void {
        std::vector<fs::path> files{};

        for ( const auto &entry: fs::recursive_directory_iterator{ folder } ) {
            if ( entry.is_regular_file() ) {
                files.push_back( entry.path() );
            }
        }

        // The same game gives the same pack.
        std::ranges::sort( files );

        std::ofstream out{ file, std::ios::binary | std::ios::trunc };
        PackHeader header{ .mFileCount = static_cast<u32>( files.size() ) };
        PackHash hash{};
        out.write( reinterpret_cast<const char *>( &header ), sizeof( header ) );

        const auto write{ [&]( const void *data, const usize size ) {
            hash.Add( data, size );
            out.write( static_cast<const char *>( data ), static_cast<std::streamsize>( size ) );
        } };

        std::vector<char> chunk( kChunkBytes );

        for ( const auto &path: files ) {
            const auto name{ ToText( path.lexically_relative( folder ) ) };
            const PackEntry entry{ .mSize = fs::file_size( path ), .mPathLength = static_cast<u32>( name.size() ) };
            write( &entry, sizeof( entry ) );
            write( name.data(), name.size() );

            std::ifstream in{ path, std::ios::binary };
            u64 left{ entry.mSize };

            while ( left > 0 && in.read( chunk.data(), static_cast<std::streamsize>( std::min<u64>( left, chunk.size() ) ) ) ) {
                write( chunk.data(), static_cast<usize>( in.gcount() ) );
                left -= static_cast<u64>( in.gcount() );
            }

            if ( left > 0 ) {
                MKT_THROW_RUNTIME_ERROR( string::Format( "{} can't be read.", ToText( path ) ) );
            }
        }

        header.mHash = hash.Get();
        out.seekp( 0 );
        out.write( reinterpret_cast<const char *>( &header ), sizeof( header ) );
        out.close();

        if ( !out ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "{} can't be written. Maybe the disk is full.", ToText( file ) ) );
        }
    }

    // A path of the pack, which must stay in the folder.
    static auto ReadPath( const std::string &name ) -> fs::path {
        const auto path{ fs::u8path( name ) };
        const bool isInside{ path.is_relative() && !path.empty() && std::ranges::none_of( path, []( const fs::path &part ) { return part == ".."; } ) };

        if ( !isInside ) {
            MKT_THROW_RUNTIME_ERROR( "The game's package is damaged." );
        }

        return path;
    }

    static auto HasStamp( const fs::path &folder, const u64 hash ) -> bool {
        u64 stamp{};
        std::ifstream{ folder / kStampFile, std::ios::binary }.read( reinterpret_cast<char *>( &stamp ), sizeof( stamp ) );
        return stamp == hash;
    }

    auto UnpackGame( const PackReader &read, const fs::path &folder ) -> bool {
        PackHash hash{};
        const auto readAll{ [&]( void *data, const usize size ) {
            usize done{};

            while ( done < size ) {
                const auto count{ read( static_cast<char *>( data ) + done, size - done ) };

                if ( count == 0 ) {
                    MKT_THROW_RUNTIME_ERROR( "The game's package is damaged." );
                }

                done += count;
            }

            hash.Add( data, size );
        } };

        PackHeader header{};
        readAll( &header, sizeof( header ) );
        hash = {};

        if ( header.mMagic != kMagic ) {
            MKT_THROW_RUNTIME_ERROR( "The game's package is damaged." );
        }

        if ( HasStamp( folder, header.mHash ) ) {
            return false;
        }

        const auto unfinished{ fs::path{ folder } += ".new" };
        fs::remove_all( unfinished );
        fs::create_directories( unfinished );
        std::vector<char> chunk( kChunkBytes );

        for ( u32 index{}; index < header.mFileCount; ++index ) {
            PackEntry entry{};
            readAll( &entry, sizeof( entry ) );

            if ( entry.mPathLength > kLongestPath ) {
                MKT_THROW_RUNTIME_ERROR( "The game's package is damaged." );
            }

            std::string name( entry.mPathLength, '\0' );
            readAll( name.data(), name.size() );

            const auto path{ unfinished / ReadPath( name ) };
            fs::create_directories( path.parent_path() );
            std::ofstream out{ path, std::ios::binary };

            for ( u64 left{ entry.mSize }; left > 0; ) {
                const auto size{ static_cast<usize>( std::min<u64>( left, chunk.size() ) ) };
                readAll( chunk.data(), size );
                out.write( chunk.data(), static_cast<std::streamsize>( size ) );
                left -= size;
            }

            out.close();

            if ( !out ) {
                fs::remove_all( unfinished );
                MKT_THROW_RUNTIME_ERROR( "The game needs more free space on this device." );
            }
        }

        if ( hash.Get() != header.mHash ) {
            fs::remove_all( unfinished );
            MKT_THROW_RUNTIME_ERROR( "The game's package is damaged." );
        }

        std::ofstream{ unfinished / kStampFile, std::ios::binary }.write( reinterpret_cast<const char *>( &header.mHash ), sizeof( header.mHash ) );
        fs::remove_all( folder );
        fs::rename( unfinished, folder );
        return true;
    }
}// namespace mikoto::runtime
