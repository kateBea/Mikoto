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
#include <ctime>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

#include <zlib.h>

#include <Core/Exception.hh>
#include <Core/String.hh>

#include <Filesystem/Archive.hh>

namespace mikoto::filesystem {

    namespace fs = std::filesystem;
    using namespace mikoto::core;

    static constexpr usize kBlockBytes{ 1u << 16 };

    // What may be started, and what may not.
    static constexpr u32 kProgramMode{ 0755 };
    static constexpr u32 kFileMode{ 0644 };

    struct ArchiveEntry {
        fs::path mFile{};
        std::string mName{};
        u64 mSize{};
        u32 mMode{ kFileMode };
    };

    static auto ToUtf8( const fs::path &path ) -> std::string {
        const auto text{ path.generic_u8string() };
        return { reinterpret_cast<const char *>( text.data() ), text.size() };
    }

    // Windows keeps no such mark, so the first bytes say it: a Linux program, or a script that names its interpreter.
    static auto IsProgram( const fs::path &file ) -> bool {
        std::array<char, 4> start{};
        std::ifstream stream{ file, std::ios::binary };
        stream.read( start.data(), start.size() );
        return std::string_view{ start.data(), start.size() } == "\x7F" "ELF" || ( start[0] == '#' && start[1] == '!' );
    }

    static auto FindEntries( const fs::path &folder, const std::string_view root ) -> std::vector<ArchiveEntry> {
        std::vector<ArchiveEntry> entries{};

        for ( const auto &item: fs::recursive_directory_iterator{ folder } ) {
            if ( item.is_regular_file() ) {
                entries.push_back( {
                    .mFile = item.path(),
                    .mName = std::string{ root } + "/" + ToUtf8( fs::relative( item.path(), folder ) ),
                    .mSize = item.file_size(),
                    .mMode = IsProgram( item.path() ) ? kProgramMode : kFileMode,
                } );
            }
        }

        // The same archive for the same files.
        std::sort( entries.begin(), entries.end(), []( const ArchiveEntry &left, const ArchiveEntry &right ) { return left.mName < right.mName; } );
        return entries;
    }

    // Counts what was read, and asks whether to go on.
    class ArchiveCount {
    public:
        explicit ArchiveCount( const ArchiveProgress &progress )
            : mProgress{ progress } {
        }

        auto Add( const usize bytes ) -> bool {
            mBytes += bytes;
            return !mProgress || mProgress( mBytes );
        }

    private:
        const ArchiveProgress &mProgress;
        u64 mBytes{};
    };

    // Deflate, with what the format puts around it.
    class Deflater {
    public:
        static constexpr int kRaw{ -MAX_WBITS };
        static constexpr int kGzip{ MAX_WBITS + 16 };

        Deflater( std::ofstream &output, const int window )
            : mOutput{ output } {
            static constexpr int kMemoryLevel{ 8 };

            if ( deflateInit2( &mStream, Z_DEFAULT_COMPRESSION, Z_DEFLATED, window, kMemoryLevel, Z_DEFAULT_STRATEGY ) != Z_OK ) {
                MKT_THROW_RUNTIME_ERROR( "Not enough memory to pack." );
            }
        }

        Deflater( const Deflater & ) = delete;
        auto operator=( const Deflater & ) -> Deflater & = delete;

        ~Deflater() { deflateEnd( &mStream ); }

        auto Write( const void *data, const usize size ) -> void {
            mStream.next_in = static_cast<Bytef *>( const_cast<void *>( data ) );
            mStream.avail_in = static_cast<uInt>( size );
            Drain( Z_NO_FLUSH );
        }

        /** @return The bytes that came out. */
        auto Finish() -> u64 {
            Drain( Z_FINISH );
            return mWritten;
        }

    private:
        auto Drain( const int flush ) -> void {
            do {
                mStream.next_out = mBlock.data();
                mStream.avail_out = static_cast<uInt>( mBlock.size() );
                deflate( &mStream, flush );
                const auto size{ mBlock.size() - mStream.avail_out };
                mOutput.write( reinterpret_cast<const char *>( mBlock.data() ), static_cast<std::streamsize>( size ) );
                mWritten += size;
            } while ( mStream.avail_out == 0 );
        }

    private:
        std::ofstream &mOutput;
        z_stream mStream{};
        std::array<Bytef, kBlockBytes> mBlock{};
        u64 mWritten{};
    };

    // Reads a file block by block. @return False if it was told to stop.
    template<typename Visitor>
    static auto ReadBlocks( const ArchiveEntry &entry, ArchiveCount &count, Visitor &&visit ) -> bool {
        std::ifstream input{ entry.mFile, std::ios::binary };
        std::vector<char> block( kBlockBytes );
        u64 left{ entry.mSize };

        while ( left > 0 ) {
            const auto size{ static_cast<usize>( std::min<u64>( left, block.size() ) ) };
            input.read( block.data(), static_cast<std::streamsize>( size ) );

            if ( !input ) {
                MKT_THROW_RUNTIME_ERROR( string::Format( "{} can't be read.", entry.mName ) );
            }

            visit( block.data(), size );
            left -= size;

            if ( !count.Add( size ) ) {
                return false;
            }
        }

        return true;
    }

    // ---------------------------------------------------------------- zip

    // Little endian, whatever the computer.
    template<typename T>
    static auto Put( std::string &text, const T value ) -> void {
        for ( usize byte{}; byte < sizeof( T ); ++byte ) {
            text += static_cast<char>( static_cast<u64>( value ) >> byte * 8 & 0xFFu );
        }
    }

    static constexpr u16 kZipVersion{ 20 };      // the first that deflates
    static constexpr u16 kZipLargeVersion{ 45 }; // the first with 64-bit sizes
    static constexpr u16 kZipMadeOnUnix{ 3 << 8 | kZipVersion };
    static constexpr u16 kZipUtf8Names{ 1 << 11 };
    static constexpr u16 kZipDeflated{ 8 };
    static constexpr u32 kZipIsElsewhere{ std::numeric_limits<u32>::max() }; // the real number is in the 64-bit field
    static constexpr u64 kZipMostPlain{ 0xFFF0'0000 }; // below the largest 32-bit number, as deflating may make a file larger

    struct ZipTime {
        u16 mTime{};
        u16 mDate{};
    };

    static auto GetZipTime() -> ZipTime {
        const auto now{ std::time( nullptr ) };
        std::tm local{};
#if defined( _WIN32 )
        localtime_s( &local, &now );
#else
        localtime_r( &now, &local );
#endif
        static constexpr int kFirstYear{ 80 };
        return {
            .mTime = static_cast<u16>( local.tm_hour << 11 | local.tm_min << 5 | local.tm_sec / 2 ),
            .mDate = static_cast<u16>( ( local.tm_year - kFirstYear ) << 9 | ( local.tm_mon + 1 ) << 5 | local.tm_mday ),
        };
    }

    struct ZipPlace {
        u64 mOffset{};
        u64 mPacked{};
        u32 mChecksum{};
    };

    // Plain as long as they can be: every program reads those.
    static auto IsLargeForZip( const ArchiveEntry &entry, const ZipPlace &place ) -> bool {
        return entry.mSize > kZipMostPlain || place.mOffset > kZipMostPlain;
    }

    static auto MakeZipHeader( const ArchiveEntry &entry, const ZipPlace &place, const ZipTime &time ) -> std::string {
        const bool isLarge{ IsLargeForZip( entry, place ) };
        std::string header{};
        Put( header, u32{ 0x04034B50 } );
        Put( header, isLarge ? kZipLargeVersion : kZipVersion );
        Put( header, kZipUtf8Names );
        Put( header, kZipDeflated );
        Put( header, time.mTime );
        Put( header, time.mDate );
        Put( header, place.mChecksum );
        Put( header, isLarge ? kZipIsElsewhere : static_cast<u32>( place.mPacked ) );
        Put( header, isLarge ? kZipIsElsewhere : static_cast<u32>( entry.mSize ) );
        Put( header, static_cast<u16>( entry.mName.size() ) );
        Put( header, isLarge ? u16{ 20 } : u16{} );
        header += entry.mName;

        if ( isLarge ) {
            Put( header, u16{ 1 } );
            Put( header, u16{ 16 } );
            Put( header, entry.mSize );
            Put( header, place.mPacked );
        }

        return header;
    }

    static auto MakeZipListing( const ArchiveEntry &entry, const ZipPlace &place, const ZipTime &time ) -> std::string {
        static constexpr u32 kIsFile{ 0100000 };
        const bool isLarge{ IsLargeForZip( entry, place ) };
        std::string listing{};
        Put( listing, u32{ 0x02014B50 } );
        Put( listing, kZipMadeOnUnix );
        Put( listing, isLarge ? kZipLargeVersion : kZipVersion );
        Put( listing, kZipUtf8Names );
        Put( listing, kZipDeflated );
        Put( listing, time.mTime );
        Put( listing, time.mDate );
        Put( listing, place.mChecksum );
        Put( listing, isLarge ? kZipIsElsewhere : static_cast<u32>( place.mPacked ) );
        Put( listing, isLarge ? kZipIsElsewhere : static_cast<u32>( entry.mSize ) );
        Put( listing, static_cast<u16>( entry.mName.size() ) );
        Put( listing, isLarge ? u16{ 28 } : u16{} );
        Put( listing, u16{} ); // a comment
        Put( listing, u16{} ); // the disk
        Put( listing, u16{} );
        Put( listing, ( kIsFile | entry.mMode ) << 16 );
        Put( listing, isLarge ? kZipIsElsewhere : static_cast<u32>( place.mOffset ) );
        listing += entry.mName;

        if ( isLarge ) {
            Put( listing, u16{ 1 } );
            Put( listing, u16{ 24 } );
            Put( listing, entry.mSize );
            Put( listing, place.mPacked );
            Put( listing, place.mOffset );
        }

        return listing;
    }

    static auto MakeZipEnd( const u64 count, const u64 listingSize, const u64 listingOffset ) -> std::string {
        std::string end{};

        if ( count >= std::numeric_limits<u16>::max() || listingOffset + listingSize >= kZipIsElsewhere ) {
            Put( end, u32{ 0x06064B50 } );
            Put( end, u64{ 44 } );
            Put( end, kZipMadeOnUnix );
            Put( end, kZipLargeVersion );
            Put( end, u32{} );
            Put( end, u32{} );
            Put( end, count );
            Put( end, count );
            Put( end, listingSize );
            Put( end, listingOffset );

            Put( end, u32{ 0x07064B50 } );
            Put( end, u32{} );
            Put( end, listingOffset + listingSize );
            Put( end, u32{ 1 } );
        }

        // Programs that know nothing of large archives read this alone.
        const auto fits{ []( const u64 value, const u64 most ) { return std::min( value, most ); } };
        Put( end, u32{ 0x06054B50 } );
        Put( end, u16{} );
        Put( end, u16{} );
        Put( end, static_cast<u16>( fits( count, std::numeric_limits<u16>::max() ) ) );
        Put( end, static_cast<u16>( fits( count, std::numeric_limits<u16>::max() ) ) );
        Put( end, static_cast<u32>( fits( listingSize, std::numeric_limits<u32>::max() ) ) );
        Put( end, static_cast<u32>( fits( listingOffset, std::numeric_limits<u32>::max() ) ) );
        Put( end, u16{} );
        return end;
    }

    static auto WriteZip( std::ofstream &output, const std::vector<ArchiveEntry> &entries, ArchiveCount &count ) -> bool {
        const auto time{ GetZipTime() };
        const auto write{ [&output]( const std::string &text ) { output.write( text.data(), static_cast<std::streamsize>( text.size() ) ); } };
        std::string listing{};

        for ( const auto &entry: entries ) {
            ZipPlace place{ .mOffset = static_cast<u64>( output.tellp() ) };
            write( MakeZipHeader( entry, place, time ) );
            auto checksum{ crc32( 0, nullptr, 0 ) };
            Deflater deflater{ output, Deflater::kRaw };

            const bool goesOn{ ReadBlocks( entry, count, [&]( const char *data, const usize size ) {
                checksum = crc32( checksum, reinterpret_cast<const Bytef *>( data ), static_cast<uInt>( size ) );
                deflater.Write( data, size );
            } ) };

            if ( !goesOn ) {
                return false;
            }

            place.mPacked = deflater.Finish();
            place.mChecksum = static_cast<u32>( checksum );

            // Only now its size is known.
            const auto end{ output.tellp() };
            output.seekp( static_cast<std::streamoff>( place.mOffset ) );
            write( MakeZipHeader( entry, place, time ) );
            output.seekp( end );
            listing += MakeZipListing( entry, place, time );
        }

        const auto offset{ static_cast<u64>( output.tellp() ) };
        write( listing );
        write( MakeZipEnd( entries.size(), listing.size(), offset ) );
        return true;
    }

    // ---------------------------------------------------------------- tar

    static constexpr usize kTarBlock{ 512 };
    static constexpr char kTarFile{ '0' };
    static constexpr char kTarLongName{ 'L' }; // GNU's: the next entry's name is this one's contents

    static auto MakeTarHeader( const std::string_view name, const u64 size, const u32 mode, const char type ) -> std::string {
        static constexpr usize kMostName{ 100 };
        std::string header( kTarBlock, '\0' );

        const auto put{ [&header]( const usize place, const std::string_view text ) { std::copy( text.begin(), text.end(), header.begin() + static_cast<std::ptrdiff_t>( place ) ); } };

        // Octal digits, and a zero at their end.
        const auto putNumber{ [&put]( const usize place, const usize width, u64 value ) {
            std::string digits( width - 1, '0' );

            for ( auto digit{ digits.rbegin() }; digit != digits.rend() && value != 0; ++digit, value >>= 3 ) {
                *digit = static_cast<char>( '0' + ( value & 7 ) );
            }

            put( place, digits );
        } };

        put( 0, name.substr( 0, kMostName ) );
        putNumber( 100, 8, mode );
        putNumber( 108, 8, 0 );
        putNumber( 116, 8, 0 );
        putNumber( 124, 12, size );
        putNumber( 136, 12, static_cast<u64>( std::time( nullptr ) ) );
        put( 148, "        " );
        header[156] = type;
        put( 257, "ustar  " );

        u64 sum{};

        for ( const auto byte: header ) {
            sum += static_cast<ubyte>( byte );
        }

        putNumber( 148, 7, sum );
        return header;
    }

    static auto WriteTar( std::ofstream &output, const std::vector<ArchiveEntry> &entries, ArchiveCount &count ) -> bool {
        static constexpr usize kLongestShortName{ 99 };
        Deflater deflater{ output, Deflater::kGzip };
        const std::string zeros( kTarBlock * 2, '\0' );
        const auto pad{ [&]( const u64 size ) { deflater.Write( zeros.data(), static_cast<usize>( ( kTarBlock - size % kTarBlock ) % kTarBlock ) ); } };

        for ( const auto &entry: entries ) {
            if ( entry.mName.size() > kLongestShortName ) {
                const auto size{ entry.mName.size() + 1 };
                const auto header{ MakeTarHeader( "././@LongLink", size, kFileMode, kTarLongName ) };
                deflater.Write( header.data(), header.size() );
                deflater.Write( entry.mName.c_str(), size );
                pad( size );
            }

            const auto header{ MakeTarHeader( entry.mName, entry.mSize, entry.mMode, kTarFile ) };
            deflater.Write( header.data(), header.size() );

            if ( !ReadBlocks( entry, count, [&]( const char *data, const usize size ) { deflater.Write( data, size ); } ) ) {
                return false;
            }

            pad( entry.mSize );
        }

        deflater.Write( zeros.data(), zeros.size() );
        deflater.Finish();
        return true;
    }

    // ---------------------------------------------------------------- Both

    auto WriteArchive( const fs::path &folder, const std::string_view root, const fs::path &file, const ArchiveKind kind, const ArchiveProgress &progress ) -> bool {
        const auto entries{ FindEntries( folder, root ) };
        auto temporary{ file };
        temporary += ".part";
        ArchiveCount count{ progress };
        bool isWhole{};

        const auto discard{ [&temporary] {
            std::error_code error{};
            fs::remove( temporary, error );
        } };

        try {
            std::ofstream output{ temporary, std::ios::binary | std::ios::trunc };
            isWhole = kind == ArchiveKind::eZip ? WriteZip( output, entries, count ) : WriteTar( output, entries, count );

            if ( isWhole && !output.flush() ) {
                MKT_THROW_RUNTIME_ERROR( string::Format( "{} can't be written. Is the disk full?", ToUtf8( file ) ) );
            }
        } catch ( ... ) {
            discard();
            throw;
        }

        if ( !isWhole ) {
            discard();
            return false;
        }

        fs::rename( temporary, file );
        return true;
    }
}// namespace mikoto::filesystem
