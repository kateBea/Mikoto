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

#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Assets/AssetModel.hh>
#include <Assets/GLTFImporter.hh>
#include <Core/Types.hh>
#include <Filesystem/Path.hh>

namespace mikoto::editor {

    /** Whether the import window takes the file: models, pictures, sounds and videos. */
    MKT_NODISCARD auto IsImportable( const filesystem::Path &file ) -> bool;

    /** Where an import goes in the scene. */
    enum class ImportPlace : core::u8 {
        eDrop,   /**< where the files were dropped */
        eView,   /**< before the camera */
        eOrigin, /**< of the world */
        eCount,
    };

    /** Work done in the background before the dialog can open. */
    struct AssetImportPreparation {
        std::mutex mMutex{};
        eastl::vector<filesystem::Path> mPaths{};
        eastl::string mError{};
        bool mReady{};
        asset::AssetCopyProgress mCopy{};
    };

    /** What the glTF files in the dialog hold, found out by a worker. */
    struct ModelInspection {
        struct Entry {
            filesystem::Path mModel{};
            asset::ModelSize mSize{};
            core::u64 mCopyBytes{};        /**< of all its files; 0 when it lies in the project's Assets */
            core::u64 mFreeBytes{};        /**< on the drive its clusters go to when it stays where it is */
            core::u64 mProjectFreeBytes{}; /**< on the project's drive */
            bool mIsInsideProject{};       /**< else its clusters go to the user's folder, unless it is copied */
        };

        std::mutex mMutex{};
        eastl::vector<Entry> mEntries{};
        bool mIsReady{};
    };

    /** The state of the import dialog. */
    struct EditorUploadContext {
        // Progress of the import and its dialog.
        bool mUploadOnGoing{};
        bool mPopupOpened{};
        bool mIsReimport{};       /**< a model that is there already: only its settings, nothing is copied or placed */
        bool mMakeProjectLocal{}; /**< on by default, as long as a project is open */
        filesystem::Path mProjectAssets{}; /**< empty without a project */

        /** The model is read ahead on a worker, so the options can show what it holds. */
        bool mLocalPrepared{};
        eastl::shared_ptr<AssetImportPreparation> mPreparation{};
        asset::ImportConfiguration mSettings{};

        /** Started when the dialog opens; the entries are the dialog's own copy once it is ready. */
        eastl::shared_ptr<ModelInspection> mInspection{};
        eastl::vector<ModelInspection::Entry> mModels{};
        bool mIsAdjusted{}; /**< the settings were changed to fit a very large model */

        ImportPlace mPlace{ ImportPlace::eView };
        eastl::optional<core::double3> mDropPlace{}; /**< empty when they weren't dropped on the scene */
        bool mPlacesPictures{};                      /**< in the scene as cards, instead of only loading them */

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

    /** Starts looking into the models of the dialog. */
    auto InspectModels( EditorUploadContext &upload ) -> void;

    /** Draws the shared Other options section, with a help tooltip and a right-aligned checkbox. */
    auto DrawProjectLocalImportOption( bool &enabled ) -> void;

    /** Draws the source queue, shared model options and action footer inside an open modal.
     * Removing a source changes only the pending queue. File imports and modal lifetime
     * remain with the caller so an import failure can keep the dialog and error visible.
     */
    MKT_NODISCARD auto DrawAssetImportContents( EditorUploadContext &upload, bool hasScene ) -> AssetImportDialogAction;

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_ASSET_IMPORT_DIALOG_HH
