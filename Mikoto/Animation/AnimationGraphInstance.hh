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

#ifndef MIKOTO_ANIMATION_ANIMATION_GRAPH_INSTANCE_HH
#define MIKOTO_ANIMATION_ANIMATION_GRAPH_INSTANCE_HH

#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Animation/AnimationGraph.hh>
#include <Animation/AnimationNodes.hh>
#include <Animation/ClipPlayer.hh>

namespace mikoto::animation {

    /** An animation graph as one character runs it. */
    class AnimationGraphInstance final : public core::INonCopyable {
    public:
        explicit AnimationGraphInstance( eastl::shared_ptr<const AnimationGraph> graph, eastl::shared_ptr<CharacterClips> clips );

        /** Keeps parameters, states and times over an edit of the graph. */
        auto Continue( const AnimationGraphInstance &previous ) -> void;

        /** Moves everything on. @p output gets what the clips had to say. */
        auto Update( core::f32 seconds, AnimationOutput &output ) -> void;
        auto Evaluate( const PoseContext &context, PoseView output ) -> void;

        /** Parameters, by name; false when the graph has none of it. */
        auto SetParameter( eastl::string_view name, core::f32 value ) -> bool;
        /** Follows @p value: most of the way takes @p damping seconds. */
        auto SetParameter( eastl::string_view name, core::f32 value, core::f32 damping, core::f32 seconds ) -> bool;
        auto SetParameter( GraphID parameter, core::f32 value ) -> void;
        /** Puts a trigger back after a transition went by it. */
        auto ConsumeTrigger( GraphID parameter ) -> void;

        MKT_NODISCARD auto GetParameter( GraphID parameter, core::f32 fallback ) const -> core::f32;
        MKT_NODISCARD auto FindParameter( eastl::string_view name ) const -> const core::f32 *;

        /** Every parameter's value, in the graph's order. For a trigger, how often it was set: a trigger can be used up in the
         * frame it is set in, so a value alone would hide it. */
        MKT_NODISCARD auto CaptureParameters() const -> eastl::vector<core::f32>;

        MKT_NODISCARD auto GetGraph() const -> const eastl::shared_ptr<const AnimationGraph> &;
        MKT_NODISCARD auto GetMachines() const -> eastl::span<const MachineStatus>;
        /** How much @p node counted in the last update, for the editor. */
        MKT_NODISCARD auto GetNodeWeight( GraphID node ) const -> core::f32;

    public:
        /** For the nodes. */
        auto KeepNode( GraphID node, IAnimationNode &handle ) -> void;
        auto CountNode( GraphID node, core::f32 weight ) -> void;
        auto Report( const MachineStatus &status ) -> void;

        MKT_NODISCARD auto GetClips() -> CharacterClips &;
        MKT_NODISCARD auto GetOutput() -> AnimationOutput &;

        /** Whether the graph has a node that runs the rig; without one it runs at the end. */
        MKT_NODISCARD auto RunsRig() const -> bool;

    private:
        eastl::shared_ptr<const AnimationGraph> mGraph{};
        eastl::shared_ptr<CharacterClips> mClips{};
        eastl::vector<core::f32> mParameters{};
        eastl::vector<core::u32> mTriggerCounts{}; /**< by parameter */
        AnimationNodeHandle mRoot{};
        AnimationOutput *mOutput{};
        eastl::vector<MachineStatus> mMachines{};
        ankerl::unordered_dense::map<GraphID, IAnimationNode *> mNodes{};
        /** By id. */
        eastl::vector<core::f32> mNodeWeights{};
        bool mRunsRig{};
    };
}// namespace mikoto::animation

#endif// MIKOTO_ANIMATION_ANIMATION_GRAPH_INSTANCE_HH
