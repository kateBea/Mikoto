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

#ifndef MIKOTO_FILESYSTEM_ARCHIVE_HH
#define MIKOTO_FILESYSTEM_ARCHIVE_HH

#include <filesystem>
#include <string_view>

#include <EASTL/functional.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::filesystem {

    /** What a folder is packed as. */
    enum class ArchiveKind : core::u8 {
        eZip,   /**< for Windows */
        eTarGz, /**< for Linux: it says which files are programs */
    };

    /** Hears how many bytes of the files were packed so far. False stops it. */
    using ArchiveProgress = eastl::function<bool( core::u64 bytes )>;

    /**
     * Packs everything in a folder into one file, which takes the place of one that is there. Programs and scripts for
     * Unix may be started once they are unpacked, wherever they were packed.
     * https://pkware.cachefly.net/webdocs/casestudies/APPNOTE.TXT
     * https://www.gnu.org/software/tar/manual/html_node/Standard.html
     * @param root What the folder is called in the archive, in UTF-8.
     * @return False if the progress stopped it; then there is no file. Throws if something can't be read or written.
     */
    auto WriteArchive( const std::filesystem::path &folder, std::string_view root, const std::filesystem::path &file, ArchiveKind kind, const ArchiveProgress &progress = {} ) -> bool;
}// namespace mikoto::filesystem

#endif// MIKOTO_FILESYSTEM_ARCHIVE_HH
