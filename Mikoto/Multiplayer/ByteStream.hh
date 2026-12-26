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


#ifndef MIKOTO_MULTIPLAYER_BYTE_STREAM_HH
#define MIKOTO_MULTIPLAYER_BYTE_STREAM_HH

#include <EASTL/span.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::multiplayer {

    using Bytes = eastl::vector<core::u8>;
    using ByteView = eastl::span<const core::u8>;

    /** Puts a message together. Numbers take as many bytes as they need: 7 bits in each. */
    class ByteWriter final {
    public:
        explicit ByteWriter() = default;

        auto WriteByte( core::u8 value ) -> void;
        auto WriteUnsigned( core::u64 value ) -> void;
        auto WriteSigned( core::i64 value ) -> void;
        auto WriteFixed32( core::u32 value ) -> void;
        auto WriteFixed64( core::u64 value ) -> void;
        auto WriteFloat( core::f32 value ) -> void;

        /** The length, then what it counts. */
        auto WriteText( eastl::string_view value ) -> void;
        auto WriteBlock( ByteView value ) -> void;

        /** Without a length. */
        auto Append( ByteView value ) -> void;

        auto Clear() -> void;

        MKT_NODISCARD auto GetBytes() const -> const Bytes &;
        MKT_NODISCARD auto GetSize() const -> core::usize;

    private:
        Bytes mBytes{};
    };

    /** Takes a message from another machine apart. Nothing in it is believed: a read past the end, or of a length that
     * can't be, gives nothing and fails the reader for good. */
    class ByteReader final {
    public:
        explicit ByteReader( ByteView bytes );

        MKT_NODISCARD auto ReadByte() -> core::u8;
        MKT_NODISCARD auto ReadUnsigned() -> core::u64;
        MKT_NODISCARD auto ReadSigned() -> core::i64;
        MKT_NODISCARD auto ReadFixed32() -> core::u32;
        MKT_NODISCARD auto ReadFixed64() -> core::u64;

        /** Fails on infinity and on what is no number. */
        MKT_NODISCARD auto ReadFloat() -> core::f32;

        /** What they give stays in the message. */
        MKT_NODISCARD auto ReadText( core::usize mostBytes ) -> eastl::string_view;
        MKT_NODISCARD auto ReadBlock( core::usize mostBytes ) -> ByteView;
        MKT_NODISCARD auto ReadBytes( core::usize count ) -> ByteView;

        /** Everything that is left. */
        MKT_NODISCARD auto ReadRest() -> ByteView;

        /** A count of things of which each takes a byte or more, so a small message can't ask for a big list. */
        MKT_NODISCARD auto ReadCount() -> core::usize;

        MKT_NODISCARD auto HasFailed() const -> bool;
        MKT_NODISCARD auto IsAtEnd() const -> bool;

    private:
        auto Fail() -> void;

    private:
        ByteView mBytes{};
        core::usize mPosition{};
        bool mHasFailed{};
    };

}// namespace mikoto::multiplayer

#endif// MIKOTO_MULTIPLAYER_BYTE_STREAM_HH
