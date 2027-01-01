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

#ifndef MIKOTO_SCENE_PREFAB_FILES_HH
#define MIKOTO_SCENE_PREFAB_FILES_HH

#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <EASTL/optional.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/YamlParser.hh>

#include <Filesystem/Path.hh>

namespace mikoto::scene {

    /** A prefab as its file says, with the prefabs in it put in place. Nobody changes it any more. */
    struct PrefabFile {
        filesystem::Path mPath{};
        std::string mName{};
        core::u32 mRevision{}; /**< another one each time the file is read again */

        yaml::Node mRoot{}; /**< the root's record, with those of its children; files are named with their whole paths */
        core::u64 mRootID{};
        std::vector<std::string> mMaterials{}; /**< the files that MaterialComponent's numbers mean */

        /** The files it was made from: itself, and the prefabs in it. */
        std::vector<std::filesystem::path> mParts{};
    };

    using PrefabFileHandle = std::shared_ptr<const PrefabFile>;

    /**
     * Reads each prefab once, for the many places that have it. Older readings stay, because actors that were made from
     * one have to be compared with that one ( PrefabLinks ). Any thread may ask.
     */
    class PrefabFiles final : public core::INonCopyable, public core::INonMoveable {
    public:
        MKT_NODISCARD static auto Get() -> PrefabFiles &;

        /** Throws when it can't be read, or is a part of itself. */
        MKT_NODISCARD auto Load( const filesystem::Path &path ) -> PrefabFileHandle;

        /** An earlier reading, or the latest if there is none with this number. Throws as Load does. */
        MKT_NODISCARD auto Find( const filesystem::Path &path, core::u32 revision ) -> PrefabFileHandle;

        /**
         * The same as today's editor would write it, to compare actors with: a file that an older one wrote lacks what was
         * added since. It makes the prefab once, in a world of its own. Only for the main thread.
         */
        MKT_NODISCARD auto GetAsWritten( const PrefabFileHandle &prefab ) -> PrefabFileHandle;

        /** Forgets the latest readings of prefabs whose files were written since. @returns True if there were any. */
        auto ForgetChanged() -> bool;
        /** The same for one file, whenever it was written, and for those that have it in them. */
        auto Forget( const filesystem::Path &path ) -> void;

        /** Whether @p part is the prefab @p whole, or in it. False for files that can't be read. */
        MKT_NODISCARD auto Contains( const filesystem::Path &whole, const filesystem::Path &part ) -> bool;

    private:
        // [Internal types]
        struct Part {
            std::filesystem::path mFile{};
            std::filesystem::file_time_type mWritten{};
        };

        struct Entry {
            PrefabFileHandle mLatest{};
            std::vector<Part> mParts{};
            std::vector<PrefabFileHandle> mReadings{};
        };

    private:
        // [Internal usage]
        PrefabFiles() = default;

        auto LoadLocked( const std::filesystem::path &file ) -> PrefabFileHandle;
        MKT_NODISCARD auto Read( const std::filesystem::path &file ) -> std::shared_ptr<PrefabFile>;
        MKT_NODISCARD static auto GetKey( const filesystem::Path &path ) -> std::filesystem::path;

    private:
        std::recursive_mutex mMutex{}; // a prefab in a prefab
        std::map<std::filesystem::path, Entry> mEntries{};
        std::map<const PrefabFile *, PrefabFileHandle> mAsWritten{};
        std::vector<std::filesystem::path> mOpen{}; // that are being read
        core::u32 mRevision{};
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_PREFAB_FILES_HH
