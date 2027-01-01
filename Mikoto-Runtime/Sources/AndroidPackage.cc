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
#include <charconv>
#include <fstream>
#include <limits>

#include <openssl/evp.h>

#include <zlib.h>

#include <Core/Exception.hh>
#include <Core/String.hh>

#include <Application/AndroidManifest.hh>
#include <Application/AndroidPackage.hh>
#include <Application/ByteWriter.hh>

namespace mikoto::runtime {

    namespace fs = std::filesystem;
    using namespace core;

    static constexpr usize kChunkBytes{ 1024 * 1024 }; /**< also what the signature is made of */

    // ---------------------------------------------------------------- The archive
    // https://pkware.cachefly.net/webdocs/casestudies/APPNOTE.TXT

    // Libraries are loaded right from the package, by pages of up to 16 KiB.
    static constexpr u32 kLibraryAlignment{ 16 * 1024 };
    static constexpr u32 kAlignment{ 4 };
    static constexpr u32 kLocalHeadBytes{ 30 };
    static constexpr u16 kAlignmentExtra{ 0xD935 };
    static constexpr u32 kSmallestExtra{ 6 };

    // The first day that the format knows, so that the same game gives the same package.
    static constexpr u16 kDate{ 1 << 5 | 1 };

    class PackageWriter final {
    public:
        explicit PackageWriter( const fs::path &file, const AndroidPackageProgress &progress )
            : mStream{ file, std::ios::binary | std::ios::trunc },
              mProgress{ progress } {
        }

        auto Add( const std::string &name, const std::span<const ubyte> bytes ) -> void {
            StartFile( name, bytes.size(), static_cast<u32>( crc32_z( 0, bytes.data(), bytes.size() ) ) );
            Write( bytes );
        }

        auto Add( const AndroidPackageFile &file ) -> void {
            const auto bytes{ fs::file_size( file.mFile ) };
            u32 checksum{};
            ReadFile( file.mFile, bytes, [&checksum]( const std::span<const ubyte> chunk ) { checksum = static_cast<u32>( crc32_z( checksum, chunk.data(), chunk.size() ) ); } );
            StartFile( file.mName, bytes, checksum );
            ReadFile( file.mFile, bytes, [this]( const std::span<const ubyte> chunk ) { Write( chunk ); } );
        }

        auto Write( const std::span<const ubyte> bytes ) -> void {
            mStream.write( reinterpret_cast<const char *>( bytes.data() ), static_cast<std::streamsize>( bytes.size() ) );
            mSize += bytes.size();

            if ( !mStream ) {
                MKT_THROW_RUNTIME_ERROR( "The app can't be written. Maybe the disk is full." );
            }

            // With 32 bits for every place, and some room for the end.
            if ( mSize > std::numeric_limits<i32>::max() ) {
                MKT_THROW_RUNTIME_ERROR( "The game is larger than 2 GB, and phones don't install larger apps." );
            }

            if ( mProgress ) {
                mProgress( mSize );
            }
        }

        auto Close() -> void {
            mStream.close();
        }

        MKT_NODISCARD auto GetSize() const -> u64 { return mSize; }
        /** The list of the files, which goes behind them. */
        MKT_NODISCARD auto GetDirectory() const -> const std::vector<ubyte> & { return mDirectory.GetBytes(); }

        /** The end of the archive, for a list that starts at a place. */
        MKT_NODISCARD auto MakeEnd( const u64 directoryPlace ) const -> std::vector<ubyte> {
            static constexpr u32 kSignature{ 0x0605'4B50 };
            ByteWriter out{};
            out.Put( kSignature ).Put( u16{} ).Put( u16{} ).Put( mCount ).Put( mCount );
            out.Put( static_cast<u32>( mDirectory.GetSize() ) ).Put( static_cast<u32>( directoryPlace ) ).Put( u16{} );
            return out.GetBytes();
        }

    private:
        template<typename Listener>
        static auto ReadFile( const fs::path &file, u64 left, const Listener listener ) -> void {
            std::ifstream stream{ file, std::ios::binary };
            std::vector<ubyte> chunk( kChunkBytes );

            while ( left > 0 ) {
                const auto size{ static_cast<usize>( std::min<u64>( left, chunk.size() ) ) };

                if ( !stream.read( reinterpret_cast<char *>( chunk.data() ), static_cast<std::streamsize>( size ) ) ) {
                    MKT_THROW_RUNTIME_ERROR( "A file of the game can't be read." );
                }

                listener( std::span{ chunk.data(), size } );
                left -= size;
            }
        }

        // Nothing is compressed: Android wants some files as they are, and most of a game is compressed already.
        auto StartFile( const std::string &name, const u64 bytes, const u32 checksum ) -> void {
            static constexpr u32 kLocalSignature{ 0x0403'4B50 };
            static constexpr u32 kDirectorySignature{ 0x0201'4B50 };
            static constexpr u16 kVersion{ 20 };
            static constexpr u16 kUtf8Names{ 1 << 11 };

            const bool isLibrary{ name.ends_with( ".so" ) };
            const auto alignment{ isLibrary ? kLibraryAlignment : kAlignment };
            const auto place{ static_cast<u32>( mSize ) };
            const auto least{ place + kLocalHeadBytes + static_cast<u32>( name.size() ) + kSmallestExtra };
            const auto extra{ kSmallestExtra + ( alignment - least % alignment ) % alignment };

            // What both of its heads say.
            ByteWriter common{};
            common.Put( kVersion ).Put( kUtf8Names ).Put( u16{} ).Put( u16{} ).Put( kDate ).Put( checksum );
            common.Put( static_cast<u32>( bytes ) ).Put( static_cast<u32>( bytes ) ).Put( static_cast<u16>( name.size() ) );

            ByteWriter head{};
            head.Put( kLocalSignature ).Put( common.GetBytes() ).Put( static_cast<u16>( extra ) ).Put( std::string_view{ name } );
            head.Put( kAlignmentExtra ).Put( static_cast<u16>( extra - 4 ) ).Put( static_cast<u16>( alignment ) ).Put( std::vector<ubyte>( extra - kSmallestExtra ) );
            Write( head.GetBytes() );

            mDirectory.Put( kDirectorySignature ).Put( kVersion ).Put( common.GetBytes() );
            mDirectory.Put( u16{} ).Put( u16{} ).Put( u16{} ).Put( u16{} ).Put( u32{} ).Put( place ).Put( std::string_view{ name } );
            ++mCount;
        }

    private:
        std::ofstream mStream{};
        const AndroidPackageProgress &mProgress;
        u64 mSize{};
        u16 mCount{};
        ByteWriter mDirectory{};
    };

    // ---------------------------------------------------------------- The signature
    // https://source.android.com/docs/security/features/apksigning/v2

    using HashPointer = std::unique_ptr<EVP_MD_CTX, decltype( &EVP_MD_CTX_free )>;

    static auto Hash( const std::initializer_list<std::span<const ubyte>> parts ) -> std::vector<ubyte> {
        const HashPointer context{ EVP_MD_CTX_new(), &EVP_MD_CTX_free };
        std::vector<ubyte> digest( static_cast<usize>( EVP_MD_get_size( EVP_sha256() ) ) );
        bool isWell{ context && EVP_DigestInit_ex( context.get(), EVP_sha256(), nullptr ) == 1 };

        for ( const auto part: parts ) {
            isWell = isWell && EVP_DigestUpdate( context.get(), part.data(), part.size() ) == 1;
        }

        if ( !isWell || EVP_DigestFinal_ex( context.get(), digest.data(), nullptr ) != 1 ) {
            MKT_THROW_RUNTIME_ERROR( "The app can't be signed." );
        }

        return digest;
    }

    // The hash of the hashes of every megabyte. The three parts of the package are cut each on its own.
    class PackageHash final {
    public:
        auto AddPart( const std::span<const ubyte> part ) -> void {
            for ( usize place{}; place < part.size(); place += kChunkBytes ) {
                AddChunk( part.subspan( place, std::min( kChunkBytes, part.size() - place ) ) );
            }
        }

        auto AddFile( const fs::path &file ) -> void {
            std::ifstream stream{ file, std::ios::binary };
            std::vector<ubyte> chunk( kChunkBytes );

            while ( stream.read( reinterpret_cast<char *>( chunk.data() ), static_cast<std::streamsize>( chunk.size() ) ), stream.gcount() > 0 ) {
                AddChunk( { chunk.data(), static_cast<usize>( stream.gcount() ) } );
            }
        }

        MKT_NODISCARD auto Finish() const -> std::vector<ubyte> {
            ByteWriter head{};
            head.Put( u8{ 0x5A } ).Put( mCount );
            return Hash( { head.GetBytes(), mHashes.GetBytes() } );
        }

    private:
        auto AddChunk( const std::span<const ubyte> chunk ) -> void {
            ByteWriter head{};
            head.Put( u8{ 0xA5 } ).Put( static_cast<u32>( chunk.size() ) );
            mHashes.Put( Hash( { head.GetBytes(), chunk } ) );
            ++mCount;
        }

    private:
        ByteWriter mHashes{};
        u32 mCount{};
    };

    static auto MakeSignatureBlock( const AndroidKey &key, const std::vector<ubyte> &hash ) -> std::vector<ubyte> {
        static constexpr u32 kRsaWithSha256{ 0x0103 };
        static constexpr u32 kEcdsaWithSha256{ 0x0201 };
        static constexpr u32 kSchemeId{ 0x7109'871A };
        static constexpr std::string_view kMagic{ "APK Sig Block 42" };

        const auto algorithm{ key.IsRsa() ? kRsaWithSha256 : kEcdsaWithSha256 };
        const auto wrap{ []( const std::vector<ubyte> &bytes ) { return ByteWriter{}.PutSized( bytes ).GetBytes(); } };
        const auto withAlgorithm{ [&]( const std::vector<ubyte> &bytes ) { return ByteWriter{}.Put( algorithm ).PutSized( bytes ).GetBytes(); } };

        // Everything here is a list, or something in one, behind its size.
        const auto data{ ByteWriter{}.PutSized( wrap( withAlgorithm( hash ) ) ).PutSized( wrap( key.GetCertificate() ) ).PutSized( {} ).GetBytes() };
        const auto signer{ ByteWriter{}.PutSized( data ).PutSized( wrap( withAlgorithm( key.Sign( data ) ) ) ).PutSized( key.GetPublicKey() ).GetBytes() };
        const auto scheme{ wrap( wrap( signer ) ) };

        ByteWriter block{};
        const auto pairBytes{ static_cast<u64>( sizeof( u32 ) + scheme.size() ) };
        const auto blockBytes{ static_cast<u64>( sizeof( u64 ) + pairBytes + sizeof( u64 ) + kMagic.size() ) };
        block.Put( blockBytes ).Put( pairBytes ).Put( kSchemeId ).Put( scheme ).Put( blockBytes ).Put( kMagic );
        return block.GetBytes();
    }

    // ---------------------------------------------------------------- Together

    auto WriteAndroidPackage( const AndroidApp &app, const std::span<const AndroidPackageFile> files, const AndroidKey &key, const fs::path &package, const AndroidPackageProgress &progress ) -> void {
        PackageWriter writer{ package, progress };
        writer.Add( "AndroidManifest.xml", MakeAndroidManifest( app ) );

        if ( !app.mIcon.empty() ) {
            writer.Add( "resources.arsc", MakeAndroidResources( app ) );
            writer.Add( kAndroidIconFile, app.mIcon );
        }

        for ( const auto &file: files ) {
            writer.Add( file );
        }

        writer.Close();

        // The signature goes between the files and their list, and isn't part of what is signed.
        const auto signaturePlace{ writer.GetSize() };
        PackageHash hash{};
        hash.AddFile( package );
        hash.AddPart( writer.GetDirectory() );
        hash.AddPart( writer.MakeEnd( signaturePlace ) );

        const auto signature{ MakeSignatureBlock( key, hash.Finish() ) };
        std::ofstream stream{ package, std::ios::binary | std::ios::app };

        for ( const auto &part: { signature, writer.GetDirectory(), writer.MakeEnd( signaturePlace + signature.size() ) } ) {
            stream.write( reinterpret_cast<const char *>( part.data() ), static_cast<std::streamsize>( part.size() ) );
        }

        stream.close();

        if ( !stream ) {
            MKT_THROW_RUNTIME_ERROR( "The app can't be written. Maybe the disk is full." );
        }
    }

    auto MakeVersionCode( const std::string_view version ) -> u32 {
        static constexpr u32 kMostOfPart{ 999 };
        static constexpr u32 kPartCount{ 3 };
        u32 code{};
        const auto *place{ version.data() };
        const auto *end{ version.data() + version.size() };

        for ( u32 part{}; part < kPartCount; ++part ) {
            u32 number{};
            place = std::find_if( place, end, []( const char character ) { return character >= '0' && character <= '9'; } );
            place = std::from_chars( place, end, number ).ptr;
            code = code * ( kMostOfPart + 1 ) + std::min( number, kMostOfPart );
        }

        // Zero isn't a version.
        return std::max( code, 1u );
    }
}// namespace mikoto::runtime
