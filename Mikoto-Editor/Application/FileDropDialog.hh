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

#ifndef MIKOTO_EDITOR_APPLICATION_FILE_DROP_DIALOG_HH
#define MIKOTO_EDITOR_APPLICATION_FILE_DROP_DIALOG_HH

#include <mutex>

#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Application/AssetImportDialog.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::editor {

    /** What happens with files that are dropped from outside of the editor. */
    enum class FileDropAnswer : core::u8 {
        eAsk,
        eCopy,   /**< they become part of the project, nothing else */
        eImport, /**< the import window opens, and they go into the scene */
        eCount,
    };

    /** How much a drop would copy, found out by a worker. */
    struct FileDropSize {
        std::mutex mMutex{};
        core::u64 mBytes{};
        core::u64 mFreeBytes{}; /**< on the project's drive */
        bool mIsReady{};
        eastl::string mError{};
    };

    /** Files dropped from outside, until it is decided what happens with them. */
    struct FileDrop {
        eastl::vector<filesystem::Path> mFiles{};
        eastl::optional<core::double3> mPlace{}; /**< in the scene, if they were dropped there */

        filesystem::Path mProject{};                /**< its folder, which the others are shown from */
        eastl::vector<filesystem::Path> mFolders{}; /**< that a copy could go to */
        core::usize mFolder{};

        bool mIsRemembered{};
        eastl::string mError{};

        eastl::shared_ptr<FileDropSize> mSize{};
        eastl::shared_ptr<AssetImportPreparation> mCopy{}; /**< while it runs */
    };

    enum class FileDropAction {
        eNone,
        eCopy,
        eImport,
        eCancel,
    };

    /** The tick under a question that makes its answer the rule. @param helpKey Says where that can be changed. */
    auto DrawRememberedAnswer( bool &isRemembered, core::cstr helpKey ) -> void;

    /** Starts to measure the files. */
    auto MeasureFileDrop( FileDrop &drop ) -> void;

    /** What the copy lacks on the project's drive, with some room left for the project itself; zero when it fits. */
    MKT_NODISCARD auto GetMissingBytes( const FileDrop &drop ) -> core::u64;

    /** Whether any of the files can go into the scene; the others can only be copied. */
    MKT_NODISCARD auto HasImportableFiles( const FileDrop &drop ) -> bool;

    /** Names the file, or says how many there are. */
    MKT_NODISCARD auto GetFileDropTitle( const FileDrop &drop ) -> eastl::string;

    /** Asks what happens with the files, inside an open modal window. */
    MKT_NODISCARD auto DrawFileDropContents( FileDrop &drop ) -> FileDropAction;

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_FILE_DROP_DIALOG_HH
