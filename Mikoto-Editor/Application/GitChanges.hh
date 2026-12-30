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

#ifndef MIKOTO_APPLICATION_GIT_CHANGES_HH
#define MIKOTO_APPLICATION_GIT_CHANGES_HH

#include <filesystem>
#include <string>

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Application/GitCommands.hh>

namespace mikoto::editor {

    /** How the change of a file is shown. */
    enum class GitChangeKind : core::u8 {
        eNote,     /**< one sentence, for everything that has no better view */
        eValues,   /**< scenes, materials and the editor's other files: what each value was and is */
        eLines,
        ePictures,
    };

    /** The sentence for a file without a view of its own. */
    enum class GitChangeNote : core::u8 {
        eNew,
        eChanged,
        eDeleted,
        eTooLarge,
        eConflict,
        eSame, /**< only its line endings or how it is written */
    };

    struct GitValueChange {
        eastl::string mActor{}; /**< empty for what belongs to the whole file */
        core::u64 mActorID{};
        eastl::string mName{};  /**< of the value; empty when the actor itself is new or gone */
        eastl::string mBefore{};
        eastl::string mAfter{};
        GitFileState mState{};
    };

    struct GitLine {
        core::u32 mNumber{}; /**< zero between two parts of the file */
        char mSign{ ' ' };   /**< '+', '-' or a space */
        eastl::string mText{};
    };

    /** One version of a picture, as a file that can be loaded. */
    struct GitPicture {
        std::filesystem::path mFile{}; /**< empty when there was none */
        core::u64 mBytes{};
    };

    /** What happened to a file between two versions of it. */
    struct GitFileChange {
        GitFile mFile{};
        GitChangeKind mKind{};
        GitChangeNote mNote{};
        core::u64 mBytes{};

        eastl::vector<GitValueChange> mValues{};
        core::usize mChangedActors{};
        core::usize mNewActors{};
        core::usize mDeletedActors{};

        eastl::vector<GitLine> mLines{};
        bool mIsCut{}; /**< there is more than is listed */

        GitPicture mBefore{};
        GitPicture mAfter{};

        core::u64 mRevision{}; /**< another one means that it was read again */
    };

    /** Which versions of which file to compare. */
    struct GitComparison {
        GitFile mFile{};
        eastl::string mBefore{};
        eastl::string mAfter{}; /**< empty for what lies on the disk */

        auto operator==( const GitComparison & ) const -> bool = default;
    };

    /**
     * Finds out what changed. It blocks and belongs on a worker.
     * @param folder Where older versions of pictures are put.
     */
    MKT_NODISCARD auto CompareGitFile( const GitStatus &status, const GitComparison &comparison, const std::filesystem::path &folder ) -> GitFileChange;

    /** Compares two versions of a scene, a material or another file that the editor writes. Throws when one can't be read. */
    auto CompareDocuments( const std::string &before, const std::string &after, GitFileChange &change ) -> void;

    /** Reads what `git diff` prints. */
    MKT_NODISCARD auto ParseGitLines( std::string_view text, core::usize limit ) -> eastl::vector<GitLine>;

}// namespace mikoto::editor

#endif// MIKOTO_APPLICATION_GIT_CHANGES_HH
