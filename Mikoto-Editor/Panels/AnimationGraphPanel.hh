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

#ifndef MIKOTO_PANELS_ANIMATION_GRAPH_PANEL_HH
#define MIKOTO_PANELS_ANIMATION_GRAPH_PANEL_HH

#include <EASTL/optional.h>
#include <EASTL/string.h>

#include <Animation/AnimationGraph.hh>
#include <Animation/AnimationGraphInstance.hh>
#include <Animation/Animator.hh>

#include <Filesystem/Path.hh>

#include <Application/AnimationGraphCanvas.hh>
#include <Application/CharacterPreview.hh>
#include <Application/UndoGestureTracker.hh>

#include <Panels/Panel.hh>

namespace mikoto::editor {
    struct EditorState;

    /** What the Animation Graph panel is made with. */
    struct AnimationGraphPanelCreateInfo {
        EditorState *mState{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** Edits an animation graph: a character that shows it on the left with its clips, the graph in the
     * middle, what is selected and the parameters on the right. Edits show at once on every character
     * that uses the graph; Save writes them. In Play the graph follows the selected actor. */
    class AnimationGraphPanel final : public Panel {
    public:
        explicit AnimationGraphPanel( const AnimationGraphPanelCreateInfo &info );

        auto OnRender( core::f32 timeStep ) -> void override;

    private:
        // [Internal types]
        struct UndoState {
            filesystem::Path mPath{};
            animation::AnimationGraph mGraph{};

            MKT_NODISCARD friend auto operator==( const UndoState &left, const UndoState &right ) -> bool {
                return left.mPath.GetPath() == right.mPath.GetPath() && left.mGraph == right.mGraph;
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
        auto DrawPreview( core::f32 height, core::f32 seconds ) -> void;
        auto DrawClips() -> void;
        auto DrawParameters( animation::Animator *live ) -> void;

        // What is selected.
        auto DrawDetails() -> void;
        auto DrawNodeDetails( animation::PoseNode &node ) -> void;
        auto DrawBlendSpace( animation::PoseNode &node ) -> void;
        auto DrawStateDetails( animation::StateMachine &machine, animation::MachineState &state ) -> void;
        auto DrawTransitionDetails( animation::StateMachine &machine, animation::MachineTransition &transition ) -> void;

        // Fields that change the graph; true when they did.
        auto EditMask( eastl::string &mask ) -> bool;
        auto EditClip( core::cstr label, eastl::string &clip, core::cstr help = nullptr ) -> bool;
        auto EditParameter( core::cstr label, animation::GraphID &parameter ) -> bool;

        /** The actor that is watched, or else the character of the preview. */
        MKT_NODISCARD auto FindLive() -> animation::Animator *;

    private:
        EditorState *mState{};
        AnimationGraphCanvas mCanvas{};
        CharacterPreview mPreview{};

        animation::AnimationGraph mGraph{};
        filesystem::Path mPath{};
        bool mUnsaved{};
        eastl::string mMessage{};

        // Set when opening another file would drop edits.
        filesystem::Path mPendingPath{};
        bool mAsksToDiscard{};

        bool mPreviewPlays{ true };
        core::f32 mPreviewSpeed{ 1.0f };
        ImGuiTextFilter mClipFilter{};

        /** The blend space's point that is edited. */
        core::usize mPoint{};
        core::f32 mSideWidth{ 300.0f };
        core::f32 mDetailsWidth{ 320.0f };

        UndoGestureTracker<UndoState> mUndoGesture{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_ANIMATION_GRAPH_PANEL_HH
