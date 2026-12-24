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

#ifndef MIKOTO_EDITOR_APPLICATION_ANIMATION_GRAPH_CANVAS_HH
#define MIKOTO_EDITOR_APPLICATION_ANIMATION_GRAPH_CANVAS_HH

#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <imgui_internal.h>

#include <Animation/AnimationGraph.hh>
#include <Animation/AnimationGraphInstance.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <ImGui/GraphEditor.hh>

namespace mikoto::editor {

    /** Drag payload of a clip: its name, with the terminating zero. */
    inline constexpr core::cstr kAnimationClipPayload{ "MKT_ANIMATION_CLIP" };

    MKT_NODISCARD auto GetPoseNodeLabel( animation::PoseNodeType type ) -> eastl::string;

    /** Draws and edits one level of an animation graph: the nodes of a pose graph, or the states of a
     * machine. Double-clicking goes into a machine or a state, and the path above goes back out. While
     * the graph runs, what counts lights up.
     *
     * - Add: drag a pin into empty space, right-click, or drop a clip.
     * - Connect: drag from pin to pin. Between states that makes a transition; click it to edit its rule.
     * - Delete removes, Ctrl+C and Ctrl+V copy with everything inside. */
    class AnimationGraphCanvas final {
    public:
        // [Types]
        /** What kind of thing is selected. */
        enum class ItemKind : core::u8 {
            eNone,
            eNode,
            eState,
            eTransition
        };

        /** What is selected: a node, a state or a transition. */
        struct Item {
            ItemKind mKind{ ItemKind::eNone };
            /** The graph or machine it is in. */
            animation::GraphID mOwner{};
            animation::GraphID mID{};

            auto operator==( const Item & ) const -> bool = default;
        };

    public:
        /** Another document: from its top, nothing selected. */
        auto Reset() -> void;
        auto Fit() -> void;
        /** The document was replaced: places come from it again. */
        auto Refresh() -> void;

        /** Buttons from the whole character down to what is shown. */
        auto DrawPath( const animation::AnimationGraph &graph ) -> void;

        /** @param live The graph as a character runs it, or null.
         * @return Whether the graph changed. */
        MKT_NODISCARD auto Draw( animation::AnimationGraph &graph, const animation::AnimationGraphInstance *live ) -> bool;

        MKT_NODISCARD auto GetSelection() const -> const Item &;

        /** Goes into what @p item holds, if it holds anything. */
        auto Enter( const animation::AnimationGraph &graph, const Item &item ) -> void;

    private:
        // [Internal types]
        struct Level {
            bool mIsMachine{};
            animation::GraphID mID{};

            auto operator==( const Level & ) const -> bool = default;
        };

    private:
        // [Internal usage]
        auto CheckPath( const animation::AnimationGraph &graph ) -> void;
        auto DrawNode( const animation::AnimationGraph &graph, const animation::PoseNode &node, core::f32 weight ) -> void;
        auto DrawState( const animation::StateMachine &machine, const animation::MachineState &state, const animation::MachineStatus *status ) -> void;
        auto DrawMachineEnds( const animation::StateMachine &machine ) -> void;
        auto DrawTransitions( const animation::StateMachine &machine, const animation::MachineStatus *status ) -> void;
        auto UpdateSelection( const animation::AnimationGraph &graph ) -> void;

        MKT_NODISCARD auto EditLinks( animation::AnimationGraph &graph ) -> bool;
        MKT_NODISCARD auto DeleteItems( animation::AnimationGraph &graph ) -> bool;
        MKT_NODISCARD auto CommitPlaces( animation::AnimationGraph &graph ) -> bool;
        MKT_NODISCARD auto DrawSearch( animation::AnimationGraph &graph ) -> bool;
        MKT_NODISCARD auto DropClip( animation::AnimationGraph &graph, const ImRect &canvas ) -> bool;
        MKT_NODISCARD auto CopyAndPaste( animation::AnimationGraph &graph ) -> bool;
        MKT_NODISCARD auto GetLevel() const -> const Level &;
        MKT_NODISCARD auto GetSelectedIDs() const -> eastl::vector<animation::GraphID>;

    private:
        imgui::NodeEditorContext mContext{};
        imgui::GraphNodeSearch mSearch{};
        eastl::vector<Level> mPath{};
        Item mSelection{};

        /** Nodes copied with Ctrl+C, and where from. */
        Level mCopiedFrom{};
        eastl::vector<animation::GraphID> mCopied{};

        /** A new node to select, once it was drawn. */
        animation::GraphID mSelect{};
        /** Positions come from the document this frame. */
        bool mPlace{ true };
        core::i32 mFramesToFit{ 2 };
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_ANIMATION_GRAPH_CANVAS_HH
