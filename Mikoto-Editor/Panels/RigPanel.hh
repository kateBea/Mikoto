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

#ifndef MIKOTO_PANELS_RIG_PANEL_HH
#define MIKOTO_PANELS_RIG_PANEL_HH

#include <EASTL/optional.h>
#include <EASTL/string.h>

#include <Animation/AnimationRig.hh>
#include <Animation/Animator.hh>

#include <Filesystem/Path.hh>

#include <Application/CharacterPreview.hh>
#include <Application/UndoGestureTracker.hh>

#include <Panels/Panel.hh>

namespace mikoto::editor {
    struct EditorState;

    /** What the Rig panel is made with. */
    struct RigPanelCreateInfo {
        EditorState *mState{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** Edits a character's rig: the skeleton and the solvers on the left, the character with its goals
     * as handles in the middle, what is selected on the right. A person's skeleton sets itself up; a
     * right click on a joint gives it a goal or a body. */
    class RigPanel final : public Panel {
    public:
        explicit RigPanel( const RigPanelCreateInfo &info );

        auto OnRender( core::f32 timeStep ) -> void override;

    private:
        // [Internal types]
        enum class ItemKind : core::u8 {
            eNone,
            eJoint,
            eGoal,
            eSolver,
            eChain,
            eMask,
            eBody
        };

        struct Item {
            ItemKind mKind{ ItemKind::eNone };
            /** Its place in the rig's list, or the joint. */
            core::usize mIndex{};
        };

        struct UndoState {
            filesystem::Path mPath{};
            animation::AnimationRig mRig{};

            MKT_NODISCARD friend auto operator==( const UndoState &left, const UndoState &right ) -> bool {
                return left.mPath.GetPath() == right.mPath.GetPath() && left.mRig == right.mRig;
            }
        };

    private:
        // [Internal usage]
        auto New() -> void;
        auto Save() -> void;
        auto Open( const filesystem::Path &path ) -> void;
        auto RequestOpen( const filesystem::Path &path ) -> void;
        auto ApplyUndoState( const UndoState &state ) -> void;
        auto Changed() -> void;

        auto DrawToolbar() -> void;
        auto DrawDiscardPrompt() -> void;
        auto DrawPreview( ImVec2 size, core::f32 seconds ) -> void;
        auto DrawGoalHandles() -> void;
        auto DrawBodies() -> void;

        auto DrawSkeleton() -> void;
        auto DrawJoint( const animation::Skeleton &skeleton, core::i32 joint ) -> void;
        auto DrawJointMenu( const animation::Skeleton &skeleton, core::i32 joint ) -> void;
        auto DrawSolvers() -> void;

        auto DrawLists() -> void;
        auto DrawDetails() -> void;
        auto DrawGoal( animation::RigGoal &goal ) -> void;
        auto DrawSolver( animation::RigSolver &solver ) -> void;
        MKT_NODISCARD auto DrawSolverGoals( animation::RigSolver &solver ) const -> bool;
        auto DrawChain( animation::RigChain &chain ) -> void;
        auto DrawMask( animation::RigMask &mask ) -> void;
        auto DrawBody( animation::RigBody &body ) -> void;

        /** A combo of joints; true when another one was chosen. */
        auto EditJoint( core::cstr label, eastl::string &joint ) -> bool;

        MKT_NODISCARD auto GetSkeleton() const -> const animation::Skeleton *;
        /** The mask whose weights the skeleton shows; null unless one is selected. */
        MKT_NODISCARD auto GetShownMask() -> animation::RigMask *;

    private:
        EditorState *mState{};
        CharacterPreview mPreview{};

        animation::AnimationRig mRig{};
        filesystem::Path mPath{};
        bool mUnsaved{};
        eastl::string mMessage{};

        filesystem::Path mPendingPath{};
        bool mAsksToDiscard{};

        Item mSelection{};
        eastl::string mClip{};
        bool mPlays{ true };
        bool mShowsBones{ true };
        bool mShowsBodies{};

        core::f32 mSideWidth{ 300.0f };
        core::f32 mDetailsWidth{ 320.0f };

        UndoGestureTracker<UndoState> mUndoGesture{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_RIG_PANEL_HH
