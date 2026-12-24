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

#ifndef MIKOTO_EDITOR_APPLICATION_ASSET_IMPORT_DIALOG_HH
#define MIKOTO_EDITOR_APPLICATION_ASSET_IMPORT_DIALOG_HH

#include <mutex>

#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Assets/AssetModel.hh>
#include <Core/Types.hh>
#include <Filesystem/Path.hh>

namespace mikoto::editor {

    /** Work done in the background before the dialog can open. */
    struct AssetImportPreparation {
        std::mutex mMutex{};
        eastl::vector<filesystem::Path> mPaths{};
        eastl::string mError{};
        bool mReady{};
    };

    /** The state of the import dialog. */
    struct EditorUploadContext {
        // Progress of the import and its dialog.
        bool mUploadOnGoing{};
        bool mPopupOpened{};
        bool mMakeProjectLocal{};

        /** The model is read ahead on a worker, so the options can show what it holds. */
        bool mLocalPrepared{};
        eastl::shared_ptr<AssetImportPreparation> mPreparation{};
        asset::ImportConfiguration mSettings{};

        eastl::string mError{};

        /** Files dropped onto the editor, and the one being imported. */
        eastl::vector<filesystem::Path> mDroppedPaths{};
        core::usize mSelectedPath{};
    };

    /** What the user chose this frame. */
    enum class AssetImportDialogAction {
        eNone,
        eImport,
        eCancel,
    };

    /** Draws the shared Other options section, with a help tooltip and a right-aligned checkbox. */
    auto DrawProjectLocalImportOption( bool &enabled ) -> void;

    /** Draws the source queue, shared model options and action footer inside an open modal.
     * Removing a source changes only the pending queue. File imports and modal lifetime
     * remain with the caller so an import failure can keep the dialog and error visible.
     */
    MKT_NODISCARD auto DrawAssetImportContents( EditorUploadContext &upload, bool hasScene ) -> AssetImportDialogAction;

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_ASSET_IMPORT_DIALOG_HH
