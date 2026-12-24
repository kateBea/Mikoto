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

#ifndef MIKOTO_LAYERS_EDITOR_ASSET_DROP_HH
#define MIKOTO_LAYERS_EDITOR_ASSET_DROP_HH

#include <Layers/EditorContext.hh>

namespace mikoto::editor {
    /** Imports files that are dropped on the editor. */
    class EditorAssetDrop {
    public:
        explicit EditorAssetDrop( EditorContext &context )
            : mContext{ context } {
        }

        /**
         * Opens a dropped workspace or queues the files for import in Edit mode.
         * @param event Batch of dropped paths.
         */
        auto HandleContentDropped( const platform::ContentDroppedEvent &event ) -> void;

        auto HandleUploadAsset() -> void;

        /**
         * Validates dropped assets, saves import policies and queues models or images.
         */
        auto ImportDroppedAssets() -> void;

        /**
         * Opens the first project or scene in a drop batch.
         * @param event Batch of dropped paths.
         * @returns True when the drop requested a workspace change.
         */
        MKT_NODISCARD auto OpenDroppedWorkspace( const platform::ContentDroppedEvent &event ) -> bool;

    private:
        EditorContext &mContext;
    };
}// namespace mikoto::editor

#endif// MIKOTO_LAYERS_EDITOR_ASSET_DROP_HH
