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

#ifndef MIKOTO_EDITOR_PARTICLE_GRAPH_EDITOR_HH
#define MIKOTO_EDITOR_PARTICLE_GRAPH_EDITOR_HH

#include <EASTL/optional.h>
#include <EASTL/vector.h>

#include <ImGui/GraphEditor.hh>

#include <Particles/ParticleEmitter.hh>

#include <Application/ParticleProperties.hh>

namespace mikoto::editor {

    /** The emitter as a node graph: the emitter, one head per stage with its modules chained
     * below it in execution order, and the sprite renderer. The graph is a view of the stacks,
     * so modules added anywhere ( the graph, the stack list, the inspector ) appear in it.
     *
     * - Add: drag a pin into empty space ( modules that fit there ), or right-click ( every module ).
     * - Move: connect a module's input to another node's output; the module runs after that node.
     * - Remove: select modules and press Delete. The fixed nodes and the links stay.
     */
    class ParticleGraphEditor final {
    public:
        /** A new emitter: lay it out again and frame it. */
        auto Reset() -> void;

        /** Add module, auto layout, frame all. @return True when the description changed. */
        auto DrawToolbar( particles::ParticleEmitterDescription &description ) -> bool;

        /** Draws and edits the canvas.
         * @param revision Changes whenever the description is replaced ( the emitter's address ):
         * node positions are then taken from the description again.
         * @return True when the description changed.
         */
        auto Render( particles::ParticleEmitterDescription &description, const void *revision ) -> bool;

        /** The node the user selected since the last call, once. */
        MKT_NODISCARD auto TakeSelection() -> eastl::optional<ParticleItem>;

    private:
        // [Internal types]

        // A node of the chain, in execution order.
        struct Node {
            ParticleItem mItem{};
            core::u64 mKey{};
        };

        // Where a new or moved module goes: the stage, and its index in the stack.
        struct Slot {
            particles::ParticleStage mStage{};
            core::u32 mIndex{};
        };

        static constexpr core::u64 kNoSelection{ ~core::u64{} };

    private:
        // [Internal usage]
        auto EditLinks( particles::ParticleEmitterDescription &description ) -> bool;
        auto Collect( const particles::ParticleEmitterDescription &description ) -> void;
        auto CommitPositions( particles::ParticleEmitterDescription &description ) -> bool;
        auto DrawModuleSearch( particles::ParticleEmitterDescription &description ) -> bool;
        auto DrawNode( particles::ParticleEmitterDescription &description, const Node &node, core::usize order ) -> bool;

        MKT_NODISCARD auto FindNode( core::u64 key ) const -> const Node *;
        MKT_NODISCARD auto SlotAfter( const ParticleItem &item, const particles::ParticleEmitterDescription &description ) const -> eastl::optional<Slot>;
        MKT_NODISCARD auto SlotBefore( const ParticleItem &item, const particles::ParticleEmitterDescription &description ) const -> eastl::optional<Slot>;

    private:
        imgui::NodeEditorContext mContext{};
        imgui::GraphNodeSearch mSearch{};

        // Nodes as last laid out, and what they were built from.
        eastl::vector<Node> mNodes{};
        const void *mRevision{};

        // Selection.
        eastl::optional<core::u64> mReselect{};// The node to select once it is laid out again.
        core::u64 mSelected{ kNoSelection };
        eastl::optional<ParticleItem> mSelection{};

        // Frames left until the view fits, and requests for the next one.
        core::i32 mFitFrame{};
        bool mSearchPlaced{};// Whether a module from the search goes where the search was opened.
        bool mFit{ true };
    };

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_PARTICLE_GRAPH_EDITOR_HH
