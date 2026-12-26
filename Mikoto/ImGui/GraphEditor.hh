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

#ifndef MIKOTO_IMGUI_GRAPH_EDITOR_HH
#define MIKOTO_IMGUI_GRAPH_EDITOR_HH

#include <EASTL/string.h>
#include <EASTL/vector.h>
#include <EASTL/string_view.h>

#include <ankerl/unordered_dense.h>

#include <imgui_node_editor.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Profiler.hh>

#include <ImGui/ImGuiWidget.hh>

namespace mikoto::imgui {

    /** Searchable node menu shared by authoring canvases; draw after NodeEditor::End(). */
    class GraphNodeSearch final {
    public:
        /** Requests a menu at the screen-space cursor, retaining a canvas-space spawn position. */
        auto Open( core::u64 originPin, ImVec2 position ) -> void;
        auto Reset() -> void;
        auto Begin( core::cstr id ) -> bool;
        auto End() -> void;

        MKT_NODISCARD auto GetPosition() const -> ImVec2;
        MKT_NODISCARD auto GetOriginPin() const -> core::u64;
        MKT_NODISCARD auto IsMatch( core::cstr label ) const -> bool;

    private:
        ImGuiTextFilter mFilter{};
        core::u64 mOriginPin{};
        ImVec2 mPosition{};
        ImVec2 mPopupPosition{};
        bool mRequested{};
    };

    /** Separate camera, selection and layout for every dockable graph. */
    class NodeEditorContext final : public core::INonCopyable {
    public:
        NodeEditorContext() = default;

        auto Reset() -> void;

        MKT_NODISCARD auto Get() -> ax::NodeEditor::EditorContext *;

        ~NodeEditorContext();

    private:
        ax::NodeEditor::EditorContext* mContext{};
    };

    /** Makes a node editor the current one until the end of the scope. */
    class NodeEditorScope final : public core::INonCopyable {
    public:
        explicit NodeEditorScope( NodeEditorContext& context );

        ~NodeEditorScope();

    private:
        ax::NodeEditor::EditorContext* mPrevious{};
    };

    /** A texture or buffer as a pass uses it, for the frame graph's view. */
    struct GraphResourceUsage {
        eastl::string mName{};
        eastl::string mDetails{};
        eastl::string mStage{};

        core::u32 mHandle{};

        // How the pass uses it.
        bool mRead{};
        bool mWrite{};
        bool mImported{};
    };

    /** A pass as the frame graph's view shows it, with its times. */
    struct GraphNode {
        core::u32 mID{};

        // Shown on the node.
        eastl::string mKey{};
        eastl::string mDisplayName{};
        eastl::string mType{};
        eastl::string mPolicy{};

        // What it waits for, reads and writes.
        eastl::vector<eastl::string> mDependencies{};
        eastl::vector<GraphResourceUsage> mResources{};

        bool mEnabled{ true };
        bool mExecuted{};

        // Timings over the captured frames.
        core::u64 mSamples{};
        double mLastMs{};
        double mMinMs{};
        double mMaxMs{};
    };

    /** Collects the nodes of a graph and draws them. */
    class GraphEditorBuilder {
    public:
        auto PushNode( eastl::string_view name ) -> GraphNode&;

    private:
        friend class GraphEditor;

    private:
        eastl::vector<GraphNode> mNodes{};
    };

    /** Read-only snapshots; no pointers into renderer-owned data survive Build(). */
    class GraphEditor final {
    public:
        explicit GraphEditor( eastl::string_view name );

        auto RenderContents() -> void;
        auto IsPaused() const -> bool;
        auto Render( bool& open ) -> void;
        auto GetName() const -> const eastl::string&;
        auto Build( GraphEditorBuilder& builder ) -> void;

        /** Selects a node of the graph by its name, and moves the view there. */
        auto Select( eastl::string_view name ) -> void;

        /** The nodes that are shown as Graphviz text, with the resources that lead from one to the next. */
        MKT_NODISCARD auto ToDot() const -> eastl::string;

    private:
        // [Internal usage]
        auto Layout() -> void;
        auto DrawGraph() -> void;
        auto DrawPassList() -> void;
        auto DrawInspector() -> void;
        auto DrawNode( const GraphNode& node ) -> void;
        auto Matches( const GraphNode& node ) const -> bool;

    private:
        eastl::string mName{};
        NodeEditorContext mContext{};

        // Nodes, with an identifier that lasts across updates.
        eastl::vector<GraphNode> mNodes{};
        ankerl::unordered_dense::map<eastl::string, core::u32> mNodeIDs{};
        core::u32 mNextID{ 1 };

        core::u32 mSelectedID{};
        eastl::string mWantedNode{}; /**< Selected as soon as it is drawn. */
        ImGuiTextFilter mFilter{};

        // Toolbar options.
        bool mPaused{};
        bool mShowResources{ true };
        bool mShowInactive{ true };

        // Layout requests, done over the next frames.
        bool mLayoutRequested{ true };
        bool mFitRequested{ true };
        int mFitDelay{ 2 };
    };
}// namespace mikoto::imgui

#endif// MIKOTO_IMGUI_GRAPH_EDITOR_HH
