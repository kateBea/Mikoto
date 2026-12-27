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


#ifndef MIKOTO_FILESYSTEM_MAPPED_FILE_HH
#define MIKOTO_FILESYSTEM_MAPPED_FILE_HH

#include <EASTL/span.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::filesystem {

    /**
     * A file as memory, to read only. What isn't read takes none, and the system drops what was read when it needs the
     * room. The file can't be replaced while it is open on Windows.
     */
    class MappedFile final {
    public:
        MappedFile() = default;
        explicit MappedFile( const Path &path );

        MappedFile( const MappedFile & ) = delete;
        MappedFile( MappedFile &&other ) noexcept;

        auto operator=( const MappedFile & ) -> MappedFile & = delete;
        auto operator=( MappedFile &&other ) noexcept -> MappedFile &;

        /** False for a file that is missing or empty. */
        MKT_NODISCARD auto IsOpen() const -> bool { return mBytes != nullptr; }

        /** Good for as long as this is open. Any thread may read. */
        MKT_NODISCARD auto GetBytes() const -> eastl::span<const core::ubyte> { return { mBytes, mSize }; }

        ~MappedFile();

    private:
        auto Close() -> void;

    private:
        const core::ubyte *mBytes{};
        core::usize mSize{};
    };
}// namespace mikoto::filesystem

#endif// MIKOTO_FILESYSTEM_MAPPED_FILE_HH
