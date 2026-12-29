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
#ifndef MIKOTO_MATERIAL_GRAPH_MATERIAL_DOCUMENT_HH
#define MIKOTO_MATERIAL_GRAPH_MATERIAL_DOCUMENT_HH

#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/YamlParser.hh>

#include <Material/Graph/MaterialNodeLibrary.hh>

namespace mikoto::material::graph {
    /** One pin of a function interface ( the document's own, or a call's copy of it ). */
    struct InterfacePin {
        eastl::string mName{};
        ValueType mType{ ValueType::eFloat };
        Value mDefault{};

        MKT_NODISCARD auto operator==( const InterfacePin &other ) const -> bool = default;
    };

    /** Blender's group interface, UE5's function inputs and outputs. */
    struct MaterialInterface {
        eastl::vector<InterfacePin> mInputs{};
        eastl::vector<InterfacePin> mOutputs{};

        MKT_NODISCARD auto operator==( const MaterialInterface &other ) const -> bool = default;
    };

    /** A node as the file stores it. Its type names a NodeDescriptor. */
    struct GraphNode {
        NodeID mID{ kInvalidNodeID };
        eastl::string mType{}; /**< NodeLibrary key. */
        eastl::string mLabel{}; /**< Title shown instead of the type's label, when set. */

        core::float2 mPosition{};

        NodeSettings mSettings{};
        eastl::vector<eastl::pair<eastl::string, Value>> mDefaults{}; /**< Input values that differ from the pin's default. */
        MaterialInterface mInterface{}; /**< Function calls: the callee's interface, refreshed when it changes. */
    };

    /** A link from an output pin to an input pin, both addressed by node and pin name. */
    struct GraphLink {
        NodeID mFromNode{ kInvalidNodeID };
        eastl::string mFromPin{};
        NodeID mToNode{ kInvalidNodeID };
        eastl::string mToPin{};
    };

    /** A titled box; nodes inside it move with it in the editor. */
    struct GraphFrame {
        NodeID mID{ kInvalidNodeID };
        eastl::string mName{ "Frame" };
        core::float2 mPosition{};
        core::float2 mSize{ 400.0f, 240.0f };
    };

    /** A resolved pin: the descriptor's, or a function interface pin's. */
    struct PinInfo {
        eastl::string_view mName{};
        ValueType mType{ ValueType::eNone };
        Value mDefault{};
        eastl::optional<MaterialInput> mDefaultInput{};
    };

    /** The editable graph of a material or material function. Edits are validated: a
     * rejected edit leaves the document unchanged. Incomplete graphs can still be saved.
     */
    class MaterialDocument {
    public:
        static constexpr core::u32 kFormatVersion{ 3 };

        MaterialDocument() = default;
        explicit MaterialDocument( MaterialDomain domain );

        /** Material functions only: the domain the body is checked against. A material's
         * domain is fixed by its output node.
         */
        auto SetCheckDomain( MaterialDomain domain ) -> void {
            if ( mFunction ) {
                mDomain = domain;
            }
        }

        auto SetCompiled( bool compiled ) -> void { mCompiled = compiled; }
        auto SetFunction( bool function ) -> void { mFunction = function; }

        auto SetInterface( MaterialInterface pins ) -> void;

        /** The new node, or kInvalidNodeID for an unknown type, a node the domain
         * does not allow, or a second output node.
         */
        auto AddNode( eastl::string_view type, core::float2 position ) -> NodeID;
        auto RemoveNode( NodeID id ) -> void;
        auto SetInputValue( NodeID node, eastl::string_view pin, const Value &value ) -> bool;

        /** Points a Function Call node at a function: takes its path and interface, and drops
         * links to pins the interface no longer has.
         */
        auto SetCall( NodeID node, eastl::string_view path, const MaterialInterface &callee ) -> bool;

        /** Links an output to an input, replacing the input's link.
         * @return False when the types cannot convert or the link would close a cycle.
         */
        auto Connect( NodeID fromNode, eastl::string_view fromPin, NodeID toNode, eastl::string_view toPin ) -> bool;
        auto Disconnect( NodeID toNode, eastl::string_view toPin ) -> void;

        auto RemoveFrame( NodeID id ) -> void;
        auto AddFrame( eastl::string_view name, core::float2 position ) -> NodeID;

        MKT_NODISCARD auto GetDomain() const -> MaterialDomain { return mDomain; }

        MKT_NODISCARD auto IsFunction() const -> bool { return mFunction; }

        /** Compiled materials also run as generated shader code. */
        MKT_NODISCARD auto IsCompiled() const -> bool { return mCompiled; }

        MKT_NODISCARD auto GetInterface() const -> const MaterialInterface & { return mInterface; }

        MKT_NODISCARD auto GetNodes() const -> const eastl::vector<GraphNode> & { return mNodes; }
        MKT_NODISCARD auto GetLinks() const -> const eastl::vector<GraphLink> & { return mLinks; }
        MKT_NODISCARD auto GetFrames() const -> const eastl::vector<GraphFrame> & { return mFrames; }

        MKT_NODISCARD auto FindNode( NodeID id ) -> GraphNode *;
        MKT_NODISCARD auto FindOutputNode() const -> const GraphNode *;
        MKT_NODISCARD auto FindNode( NodeID id ) const -> const GraphNode *;

        MKT_NODISCARD auto GetInputs( const GraphNode &node ) const -> eastl::vector<PinInfo>;
        MKT_NODISCARD auto GetOutputs( const GraphNode &node ) const -> eastl::vector<PinInfo>;

        /** The value an unlinked input uses: its override, else the pin's default. */
        MKT_NODISCARD auto GetInputValue( const GraphNode &node, const PinInfo &pin ) const -> Value;
        MKT_NODISCARD auto FindLinkTo( NodeID node, eastl::string_view pin ) const -> const GraphLink *;

        MKT_NODISCARD auto GetFrames() -> eastl::vector<GraphFrame> & { return mFrames; }

        /** Mutable access for editor moves and renames; pins and links go through the edits above. */
        MKT_NODISCARD auto GetNodes() -> eastl::vector<GraphNode> & { return mNodes; }

        MKT_NODISCARD auto Write() const -> yaml::Node;

        /** A new material: just the domain's output node. */
        MKT_NODISCARD static auto CreateDefault( MaterialDomain domain ) -> MaterialDocument;

        /** A new material function: one float passing from Group Input to Group Output.
         * @param domain The domain its body is checked against while editing.
         */
        MKT_NODISCARD static auto CreateFunction( MaterialDomain domain = MaterialDomain::eSurface ) -> MaterialDocument;

        /** Reads a document of this format; older material graphs go through ConvertLegacyGraph. */
        MKT_NODISCARD static auto Read( const yaml::Node &data ) -> eastl::optional<MaterialDocument>;

    private:
        // [Internal usage]
        MKT_NODISCARD auto Reaches( NodeID from, NodeID to ) const -> bool;
        MKT_NODISCARD auto FindPin( const eastl::vector<PinInfo> &pins, eastl::string_view name ) const -> const PinInfo *;

    private:
        // What the document is.
        MaterialDomain mDomain{ MaterialDomain::eSurface };
        bool mFunction{};
        bool mCompiled{};

        MaterialInterface mInterface{};

        // The graph.
        eastl::vector<GraphNode> mNodes{};
        eastl::vector<GraphLink> mLinks{};
        eastl::vector<GraphFrame> mFrames{};

        NodeID mNextID{ 1 };
    };

    /** An old ( version 1 ) material graph converted to a document. Its native-feature
     * nodes carried material settings as YAML; they come back in mProperties for the
     * material to take as properties.
     */
    struct LegacyConversion {
        MaterialDocument mDocument{};
        eastl::vector<yaml::Node> mProperties{};
        eastl::vector<eastl::string> mWarnings{};
        bool mNativeMaterial{}; /**< A built-in material fed the output: the graph only mirrored native settings. */
    };

    MKT_NODISCARD auto IsLegacyGraph( const yaml::Node &data ) -> bool;
    MKT_NODISCARD auto ConvertLegacyGraph( const yaml::Node &data ) -> LegacyConversion;
}// namespace mikoto::material::graph

#endif// MIKOTO_MATERIAL_GRAPH_MATERIAL_DOCUMENT_HH
