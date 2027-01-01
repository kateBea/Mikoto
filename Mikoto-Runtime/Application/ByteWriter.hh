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

#ifndef MIKOTO_RUNTIME_BYTE_WRITER_HH
#define MIKOTO_RUNTIME_BYTE_WRITER_HH

#include <bit>
#include <cstring>
#include <span>
#include <string_view>
#include <type_traits>
#include <vector>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::runtime {

    /** Puts numbers and texts behind one another, as file formats want them: little-endian, without gaps. */
    class ByteWriter final {
    public:
        static_assert( std::endian::native == std::endian::little );

        template<typename Number>
            requires std::is_arithmetic_v<Number>
        auto Put( const Number number ) -> ByteWriter & {
            const auto *bytes{ reinterpret_cast<const core::ubyte *>( &number ) };
            mBytes.insert( mBytes.end(), bytes, bytes + sizeof( Number ) );
            return *this;
        }

        auto Put( const std::span<const core::ubyte> bytes ) -> ByteWriter & {
            mBytes.insert( mBytes.end(), bytes.begin(), bytes.end() );
            return *this;
        }

        auto Put( const std::string_view text ) -> ByteWriter & {
            mBytes.insert( mBytes.end(), text.begin(), text.end() );
            return *this;
        }

        /** The bytes behind their number, which has 32 bits. */
        auto PutSized( const std::span<const core::ubyte> bytes ) -> ByteWriter & {
            return Put( static_cast<core::u32>( bytes.size() ) ).Put( bytes );
        }

        /** Zeros up to the next multiple. */
        auto Align( const core::usize alignment ) -> ByteWriter & {
            mBytes.resize( ( mBytes.size() + alignment - 1 ) / alignment * alignment );
            return *this;
        }

        /** Over what is there already, such as a size that is known only later. */
        auto Replace( const core::usize place, const core::u32 number ) -> void {
            std::memcpy( mBytes.data() + place, &number, sizeof( number ) );
        }

        MKT_NODISCARD auto GetSize() const -> core::usize { return mBytes.size(); }
        MKT_NODISCARD auto GetBytes() const -> const std::vector<core::ubyte> & { return mBytes; }

    private:
        std::vector<core::ubyte> mBytes{};
    };
}// namespace mikoto::runtime

#endif// MIKOTO_RUNTIME_BYTE_WRITER_HH
