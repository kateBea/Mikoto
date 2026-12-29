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
}// namespace mikoto::imgui

#endif// MIKOTO_IMGUI_GRAPH_EDITOR_HH
