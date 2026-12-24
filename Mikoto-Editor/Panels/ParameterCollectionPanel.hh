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

#ifndef MIKOTO_PANELS_PARAMETER_COLLECTION_PANEL_HH
#define MIKOTO_PANELS_PARAMETER_COLLECTION_PANEL_HH

#include <EASTL/string.h>

#include <Filesystem/Path.hh>

#include <Material/Graph/MaterialParameterCollection.hh>

#include <Application/UndoGestureTracker.hh>

#include <Panels/Panel.hh>

namespace mikoto::editor {
    struct EditorState;

    /** What the Parameter Collection panel is made with. */
    struct ParameterCollectionPanelCreateInfo {
        EditorState *mState{};
        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** Edits material parameter collections ( .mpc ): named scalars and vectors that every
     * material using them reads. Saving updates those materials.
     */
    class ParameterCollectionPanel final : public Panel {
    public:
        explicit ParameterCollectionPanel( const ParameterCollectionPanelCreateInfo &info );

        auto OnRender( core::f32 timeStep ) -> void override;

    private:
        // [Internal types]

        // The collection with its file: one undo step per finished edit.
        struct UndoState {
            filesystem::Path mPath{};
            material::graph::ParameterCollection mCollection{};

            MKT_NODISCARD friend auto operator==( const UndoState &left, const UndoState &right ) -> bool {
                return left.mPath.GetPath() == right.mPath.GetPath() && left.mCollection == right.mCollection;
            }
        };

    private:
        // [Internal usage]
        auto DrawToolbar() -> void;
        auto DrawEntries() -> void;
        auto DrawDiscardPrompt() -> void;
        auto Save( bool choosePath ) -> void;
        auto Open( const filesystem::Path &path ) -> void;
        auto RequestOpen( const filesystem::Path &path ) -> void;

        auto ApplyUndoState( const UndoState &state ) -> void;

    private:
        EditorState *mState{};
        material::graph::ParameterCollection mCollection{};
        filesystem::Path mPath{};

        // Set when an open or new would drop unsaved edits; an empty path means New.
        filesystem::Path mPendingPath{};
        bool mPendingOpen{};

        bool mUnsaved{};
        eastl::string mMessage{};

        UndoGestureTracker<UndoState> mUndoGesture{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_PARAMETER_COLLECTION_PANEL_HH
