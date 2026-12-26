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
#include <cmath>

#include <Multiplayer/ByteStream.hh>

namespace mikoto::multiplayer {

    using namespace mikoto::core;

    static constexpr u32 kBitsPerByte{ 8 };
    static constexpr u32 kNumberBits{ 7 };
    static constexpr u8 kNumberMask{ 0x7f };
    static constexpr u8 kMoreFollows{ 0x80 };
    static constexpr u32 kMostNumberBytes{ 10 };

    // ---------------------------------------------------------------- Writing

    auto ByteWriter::WriteByte( const u8 value ) -> void {
        mBytes.push_back( value );
    }

    auto ByteWriter::WriteUnsigned( u64 value ) -> void {
        while ( value > kNumberMask ) {
            mBytes.push_back( static_cast<u8>( value ) | kMoreFollows );
            value >>= kNumberBits;
        }

        mBytes.push_back( static_cast<u8>( value ) );
    }

    // Small numbers stay short whatever their sign: 0, -1, 1, -2 become 0, 1, 2, 3.
    auto ByteWriter::WriteSigned( const i64 value ) -> void {
        WriteUnsigned( ( static_cast<u64>( value ) << 1 ) ^ static_cast<u64>( value >> 63 ) );
    }

    auto ByteWriter::WriteFixed32( const u32 value ) -> void {
        for ( u32 shift{}; shift < 32; shift += kBitsPerByte ) {
            mBytes.push_back( static_cast<u8>( value >> shift ) );
        }
    }

    auto ByteWriter::WriteFixed64( const u64 value ) -> void {
        for ( u32 shift{}; shift < 64; shift += kBitsPerByte ) {
            mBytes.push_back( static_cast<u8>( value >> shift ) );
        }
    }

    auto ByteWriter::WriteFloat( const f32 value ) -> void {
        WriteFixed32( std::bit_cast<u32>( value ) );
    }

    auto ByteWriter::WriteText( const eastl::string_view value ) -> void {
        WriteBlock( { reinterpret_cast<const u8 *>( value.data() ), value.size() } );
    }

    auto ByteWriter::WriteBlock( const ByteView value ) -> void {
        WriteUnsigned( value.size() );
        Append( value );
    }

    auto ByteWriter::Append( const ByteView value ) -> void {
        mBytes.insert( mBytes.end(), value.begin(), value.end() );
    }

    auto ByteWriter::Clear() -> void {
        mBytes.clear();
    }

    auto ByteWriter::GetBytes() const -> const Bytes & {
        return mBytes;
    }

    auto ByteWriter::GetSize() const -> usize {
        return mBytes.size();
    }

    // ---------------------------------------------------------------- Reading

    ByteReader::ByteReader( const ByteView bytes )
        : mBytes{ bytes } {
    }

    auto ByteReader::Fail() -> void {
        mHasFailed = true;
        mPosition = mBytes.size();
    }

    auto ByteReader::ReadByte() -> u8 {
        if ( mPosition >= mBytes.size() ) {
            Fail();
            return 0;
        }

        return mBytes[mPosition++];
    }

    auto ByteReader::ReadUnsigned() -> u64 {
        u64 value{};

        for ( u32 index{}; index < kMostNumberBytes; ++index ) {
            const auto byte{ ReadByte() };
            value |= static_cast<u64>( byte & kNumberMask ) << ( index * kNumberBits );

            if ( ( byte & kMoreFollows ) == 0 ) {
                return mHasFailed ? 0 : value;
            }
        }

        Fail();
        return 0;
    }

    auto ByteReader::ReadSigned() -> i64 {
        const auto value{ ReadUnsigned() };
        return static_cast<i64>( value >> 1 ) ^ -static_cast<i64>( value & 1 );
    }

    auto ByteReader::ReadFixed32() -> u32 {
        const auto bytes{ ReadBytes( sizeof( u32 ) ) };
        u32 value{};

        for ( usize index{}; index < bytes.size(); ++index ) {
            value |= static_cast<u32>( bytes[index] ) << ( index * kBitsPerByte );
        }

        return value;
    }

    auto ByteReader::ReadFixed64() -> u64 {
        const auto bytes{ ReadBytes( sizeof( u64 ) ) };
        u64 value{};

        for ( usize index{}; index < bytes.size(); ++index ) {
            value |= static_cast<u64>( bytes[index] ) << ( index * kBitsPerByte );
        }

        return value;
    }

    auto ByteReader::ReadFloat() -> f32 {
        const auto value{ std::bit_cast<f32>( ReadFixed32() ) };

        if ( !std::isfinite( value ) ) {
            Fail();
            return 0.0f;
        }

        return value;
    }

    auto ByteReader::ReadText( const usize mostBytes ) -> eastl::string_view {
        const auto bytes{ ReadBlock( mostBytes ) };
        return { reinterpret_cast<const char *>( bytes.data() ), bytes.size() };
    }

    auto ByteReader::ReadBlock( const usize mostBytes ) -> ByteView {
        const auto size{ ReadUnsigned() };

        if ( size > mostBytes ) {
            Fail();
            return {};
        }

        return ReadBytes( static_cast<usize>( size ) );
    }

    auto ByteReader::ReadBytes( const usize count ) -> ByteView {
        if ( count > mBytes.size() - mPosition ) {
            Fail();
            return {};
        }

        const auto bytes{ mBytes.subspan( mPosition, count ) };
        mPosition += count;
        return bytes;
    }

    auto ByteReader::ReadRest() -> ByteView {
        return ReadBytes( mBytes.size() - mPosition );
    }

    auto ByteReader::ReadCount() -> usize {
        const auto count{ ReadUnsigned() };

        if ( count > mBytes.size() - mPosition ) {
            Fail();
            return 0;
        }

        return static_cast<usize>( count );
    }

    auto ByteReader::HasFailed() const -> bool {
        return mHasFailed;
    }

    auto ByteReader::IsAtEnd() const -> bool {
        return mPosition >= mBytes.size();
    }

}// namespace mikoto::multiplayer
