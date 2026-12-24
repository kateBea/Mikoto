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

#ifndef MIKOTO_ANIMATION_ANIMATION_GRAPH_HH
#define MIKOTO_ANIMATION_ANIMATION_GRAPH_HH

#include <EASTL/array.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::animation {

    /** Names anything in one graph document: parameters, graphs, nodes, machines, states, transitions. */
    using GraphID = core::u32;

    inline constexpr GraphID kInvalidGraphID{ 0 };

    /** What a parameter holds. A trigger is a bool that goes back to false once a transition used it. */
    enum class GraphParameterType : core::u8 {
        eFloat,
        eInteger,
        eBool,
        eTrigger,
        eCount
    };

    /** Every value is a float: whole numbers stay exact, and true is 1. */
    struct GraphParameter {
        GraphID mID{};
        eastl::string mName{};
        GraphParameterType mType{ GraphParameterType::eFloat };
        core::f32 mDefault{};

        auto operator==( const GraphParameter & ) const -> bool = default;
    };

    /** What a node does with its inputs. */
    enum class PoseNodeType : core::u8 {
        eOutput,      /**< where its graph ends */
        eClip,        /**< plays a clip */
        eBlend,       /**< from the first input to the second */
        eBlendSpace,  /**< clips placed on a line or a plane, mixed by where the parameters point */
        eAdditive,    /**< adds what the second input does to the first */
        eLayer,       /**< the second input over the first, on the joints of a mask */
        eStateMachine, /**< one state at a time, each a graph of its own */
        eRig,         /**< the character's rig: feet on the ground, hands on their goals */
        eRestPose,
        eCount
    };

    /** A clip in a blend space and where it lies on the space's axes. */
    struct BlendPoint {
        eastl::string mClip{};
        core::float2 mPosition{};
        core::f32 mSpeed{ 1.0f };

        auto operator==( const BlendPoint & ) const -> bool = default;
    };

    inline constexpr core::usize kPoseNodeInputs{ 2 };

    /** A node of a pose graph: a clip, a blend or an operation on poses. Which fields count depends on its type. */
    struct PoseNode {
        GraphID mID{};
        PoseNodeType mType{ PoseNodeType::eClip };
        eastl::string mName{};
        core::float2 mPlace{};

        /** The nodes it takes poses from, in its own graph. */
        eastl::array<GraphID, kPoseNodeInputs> mInputs{};

        // Clip and blend space.
        eastl::string mClip{};
        core::f32 mSpeed{ 1.0f };
        GraphID mSpeedParameter{};
        bool mLoop{ true };

        /** Blend, additive, layer and rig: how much of the second input, or of the rig. */
        core::f32 mWeight{ 1.0f };
        GraphID mWeightParameter{};

        // Blend space.
        GraphID mParameterX{};
        GraphID mParameterY{};
        eastl::vector<BlendPoint> mPoints{};

        /** Seconds a parameter takes to be followed, so a stick's jump isn't a jump in the pose. */
        core::f32 mSmoothing{};

        /** Additive: the clip whose first frame the second input is compared with; empty for the rest pose. */
        eastl::string mReference{};

        /** Layer. */
        eastl::string mMask{};
        /** Keeps the masked joints turned as the second input has them, however the hips below them turn. */
        bool mKeepsDirection{};

        /** State machine. */
        GraphID mMachine{};

        /** How many inputs a node of @p type takes. */
        MKT_NODISCARD static auto GetInputCount( PoseNodeType type ) -> core::usize;

        auto operator==( const PoseNode & ) const -> bool = default;
    };

    /** Nodes that end in one pose. */
    struct PoseGraph {
        GraphID mID{};
        eastl::string mName{};
        eastl::vector<PoseNode> mNodes{};

        MKT_NODISCARD auto FindNode( GraphID node ) -> PoseNode *;
        MKT_NODISCARD auto FindNode( GraphID node ) const -> const PoseNode *;
        MKT_NODISCARD auto GetOutput() const -> const PoseNode *;

        auto operator==( const PoseGraph & ) const -> bool = default;
    };

    /** How a condition compares. */
    enum class ConditionOperator : core::u8 {
        eEqual,
        eNotEqual,
        eGreater,
        eLess,
        eGreaterEqual,
        eLessEqual,
        eCount
    };

    /** Compares one of the graph's parameters with a threshold. */
    struct TransitionCondition {
        GraphID mParameter{};
        ConditionOperator mComparison{ ConditionOperator::eEqual };
        core::f32 mThreshold{};

        auto operator==( const TransitionCondition & ) const -> bool = default;
    };

    /** A state of the machine. Its own pose graph says what the character does in it. */
    struct MachineState {
        GraphID mID{};
        eastl::string mName{};
        GraphID mGraph{};
        core::float2 mPlace{};

        auto operator==( const MachineState & ) const -> bool = default;
    };

    /** A way from one state to another. It is taken when all its conditions hold, and after the exit time if it has one. */
    struct MachineTransition {
        GraphID mID{};
        /** The state it leaves; none for one that can be taken from any other. */
        GraphID mFrom{};
        GraphID mTo{};
        bool mEnabled{ true };

        /** Waits until the state has played this often; 1 is once through. */
        bool mHasExitTime{};
        core::f32 mExitTime{ 1.0f };

        /** All of them have to hold. */
        eastl::vector<TransitionCondition> mConditions{};

        /** Seconds from one pose to the other. */
        core::f32 mBlendDuration{ 0.2f };

        auto operator==( const MachineTransition & ) const -> bool = default;
    };

    /** The first of its transitions that can be taken is. */
    struct StateMachine {
        GraphID mID{};
        eastl::string mName{};
        GraphID mEntry{};
        core::float2 mEntryPlace{};
        core::float2 mAnyPlace{};
        eastl::vector<MachineState> mStates{};
        eastl::vector<MachineTransition> mTransitions{};

        MKT_NODISCARD auto FindState( GraphID state ) -> MachineState *;
        MKT_NODISCARD auto FindState( GraphID state ) const -> const MachineState *;
        MKT_NODISCARD auto FindTransition( GraphID transition ) -> MachineTransition *;

        auto operator==( const StateMachine & ) const -> bool = default;
    };

    /** How a character animates: which clips play when, and how they mix. One file, used by any number
     * of characters. Graphs and machines lie side by side and name each other. */
    class AnimationGraph final {
    public:
        static constexpr const char *kExtension{ ".mktanimgraph" };

        /** An empty graph: an output with nothing to show. */
        MKT_NODISCARD static auto Create() -> AnimationGraph;

        /** The graph at @p path, shared; null when it can't be read. */
        MKT_NODISCARD static auto Load( const filesystem::Path &path ) -> eastl::shared_ptr<const AnimationGraph>;

        /** Has everything that uses @p path follow @p graph without writing it. */
        static auto Preview( const filesystem::Path &path, const AnimationGraph &graph ) -> void;

        /** Reads the file again the next time someone asks for the graph. */
        static auto Reload( const filesystem::Path &path ) -> void;
        MKT_NODISCARD static auto GetRevision() -> core::u64;

        MKT_NODISCARD auto Save( const filesystem::Path &path ) const -> bool;

        auto RemoveParameter( GraphID parameter ) -> void;
        /** Removes a node, and with a state machine everything inside it. The output stays. */
        auto RemoveNode( GraphID graph, GraphID node ) -> void;

        /** Removes a state with its pose graph and every transition from or to it. */
        auto RemoveState( GraphID machine, GraphID state ) -> void;
        auto RemoveTransition( GraphID machine, GraphID transition ) -> void;

        /** Feeds @p from into @p input of @p to; false when that would go round in a circle. */
        auto Connect( GraphID graph, GraphID from, GraphID to, core::usize input ) -> bool;
        auto Disconnect( GraphID graph, GraphID to, core::usize input ) -> void;

        MKT_NODISCARD auto AddParameter( eastl::string_view name, GraphParameterType type ) -> GraphParameter &;
        MKT_NODISCARD auto AddNode( GraphID graph, PoseNodeType type, const core::float2 &place ) -> PoseNode &;
        /** A state that plays @p clip, which may be empty. */
        MKT_NODISCARD auto AddState( GraphID machine, eastl::string_view name, eastl::string_view clip, const core::float2 &place ) -> MachineState &;
        /** Copies a node or a state with everything inside, into the same graph or machine or another. */
        auto CopyNode( GraphID graph, GraphID node, GraphID into, const core::float2 &place ) -> GraphID;

        /** Copies a state and its pose graph, also into another machine. Returns the copy, or kInvalidGraphID. */
        auto CopyState( GraphID machine, GraphID state, GraphID into, const core::float2 &place ) -> GraphID;
        MKT_NODISCARD auto AddTransition( GraphID machine, GraphID from, GraphID to ) -> MachineTransition &;

        MKT_NODISCARD auto FindParameter( GraphID parameter ) const -> const GraphParameter *;
        MKT_NODISCARD auto FindParameter( eastl::string_view name ) const -> const GraphParameter *;
        MKT_NODISCARD auto FindGraph( GraphID graph ) -> PoseGraph *;
        MKT_NODISCARD auto FindGraph( GraphID graph ) const -> const PoseGraph *;
        MKT_NODISCARD auto FindMachine( GraphID machine ) -> StateMachine *;
        MKT_NODISCARD auto FindMachine( GraphID machine ) const -> const StateMachine *;

        /** The first state machine on the way from the graph's output along first inputs; none without. */
        MKT_NODISCARD auto GetMainMachine() const -> GraphID;
        MKT_NODISCARD auto GetIDCount() const -> core::usize;

        auto operator==( const AnimationGraph & ) const -> bool = default;

    public:
        eastl::vector<GraphParameter> mParameters{};
        eastl::vector<PoseGraph> mGraphs{};
        eastl::vector<StateMachine> mMachines{};
        GraphID mRoot{};

        /** The character it was made with. Others play that one's clips where they have none of the name. */
        filesystem::Path mModel{};

    private:
        // [Internal usage]
        auto RemoveGraph( GraphID graph ) -> void;

        MKT_NODISCARD auto GetNewID() -> GraphID;
        MKT_NODISCARD auto AddGraph( eastl::string_view name ) -> GraphID;
        MKT_NODISCARD auto AddMachine( eastl::string_view name ) -> GraphID;
        MKT_NODISCARD auto CopyGraph( GraphID graph ) -> GraphID;
        MKT_NODISCARD auto CopyMachine( GraphID machine ) -> GraphID;
        /** Whether a pose of @p node goes, by any way, into @p into. */
        MKT_NODISCARD static auto Feeds( const PoseGraph &graph, GraphID node, GraphID into ) -> bool;
        MKT_NODISCARD static auto Read( const filesystem::Path &path ) -> eastl::shared_ptr<const AnimationGraph>;

    private:
        GraphID mNextID{ kInvalidGraphID + 1 };
    };
}// namespace mikoto::animation

#endif// MIKOTO_ANIMATION_ANIMATION_GRAPH_HH
