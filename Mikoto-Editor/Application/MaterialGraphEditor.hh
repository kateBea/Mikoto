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
#ifndef MIKOTO_EDITOR_MATERIAL_GRAPH_EDITOR_HH
#define MIKOTO_EDITOR_MATERIAL_GRAPH_EDITOR_HH

#include <EASTL/functional.h>
#include <EASTL/string.h>
#include <EASTL/unordered_map.h>

#include <Assets/AssetLoadRegistry.hh>
#include <Assets/AssetTexture.hh>

#include <Material/Material.hh>
#include <Material/Graph/MaterialGraphState.hh>

#include <Renderer/Rhi/Texture.hh>

#include <ImGui/GraphEditor.hh>
#include <ImGui/TextEditor.hh>

namespace mikoto::editor {
    /** The material node canvas ( UE5 material editor, Blender shader nodes ): nodes from
     * the library by category, typed pins with inline values, frames, and per-node errors.
     * The owner applies the graph after an edit.
     */
    class MaterialGraphEditor final {
    public:
        /** Forgets selection, layout and previews when switching assets. */
        auto Reset() -> void;

        /** Toolbar actions: add node, frame the selection, show everything.
         * @return True when the document changed.
         */
        auto DrawToolbar( material::graph::MaterialGraphState &graph ) -> bool;

        /** The code a compiled version of the graph runs, in the selected shading language, read only.
         * Regenerated when the graph's revision or the language changes.
         */
        auto DrawCode( const material::graph::MaterialGraphState &graph, eastl::string_view functionName = {} ) -> void;

        /** A material function's code is regenerated after this: its graph keeps no program to
         * track, so the owner calls this whenever the function changes.
         */
        auto InvalidateCode() -> void { mFunctionCodeStale = true; }

        /** Draws and edits the canvas.
         * @param surfaceLabel Title for the OpenPBR Surface node ( the material's shading model ).
         * @return True when the document changed.
         */
        auto Render( material::graph::MaterialGraphState &graph, core::cstr surfaceLabel = nullptr ) -> bool;

        /** The graph's parameters by group, with this material's values over the defaults.
         * @return True when a value changed.
         */
        auto DrawParameters( material::graph::MaterialGraphState &graph ) -> bool;

        /** A material function's inputs and outputs and the domain its body is checked in.
         * Renaming or retyping a pin drops the links that no longer fit.
         * @return True when the document changed.
         */
        auto DrawInterface( material::graph::MaterialGraphState &graph ) -> bool;

        /** What Function Call nodes' "Open" button does with the function's path ( opens it in the
         * Material Function panel ); the button is hidden while unset. */
        auto SetFunctionOpener( eastl::function<void( const filesystem::Path & )> opener ) -> void { mOpenFunction = eastl::move( opener ); }

        /** Whether the toolbar's "Code" toggle is on; the owner then calls DrawCode beside the canvas. */
        MKT_NODISCARD auto IsCodeVisible() const -> bool { return mShowCode; }

    private:
        // [Internal types]
        struct PinAddress {
            material::graph::NodeID mNode{ material::graph::kInvalidNodeID };
            core::u32 mIndex{};
            bool mOutput{};
        };

        struct TexturePreview {
            filesystem::Path mPath{};
            asset::AssetHandle<asset::Texture> mRequest{};
            eastl::string mError{};
        };

        // Color pickers run outside the canvas: they edit a node setting or an input value.
        struct ColorTarget {
            material::graph::NodeID mNode{ material::graph::kInvalidNodeID };
            eastl::string mPin{};// Empty: the node's own value.
        };

        // ImGui popups and tooltips cannot open inside the node canvas: its transform offsets and
        // scales them. Nodes draw a button or record the text; both open after ed::End().
        /** The language the generated-code view shows. Only Slang has a generator yet. */
        enum class ShadingLanguage : core::u8 {
            eSlang,
            eHlsl,
            eGlsl,
            eCount,
        };

        enum class ChoiceField : core::u8 {
            eUvSet,
            eTransformFrom,
            eTransformTo,
            eCollectionEntry,
        };

        struct CanvasChoice {
            material::graph::NodeID mNode{ material::graph::kInvalidNodeID };
            ChoiceField mField{};
            eastl::vector<eastl::string> mOptions{};
            eastl::string mSelected{};
        };

    private:
        // [Internal usage]
        auto DrawChoicePopup( material::graph::MaterialDocument &document ) -> bool;
        auto EditCollectionEntry( material::graph::GraphNode &node, material::graph::ValueType type ) -> bool;
        auto ChoiceButton( core::cstr label, material::graph::NodeID node, ChoiceField field,
            eastl::vector<eastl::string> options, eastl::string_view selected ) -> void;

        auto EditLinks( material::graph::MaterialDocument &document ) -> bool;
        auto DrawFrames( material::graph::MaterialDocument &document ) -> bool;
        auto DrawNodeSearch( material::graph::MaterialDocument &document ) -> bool;
        auto DrawColorPopup( material::graph::MaterialDocument &document ) -> bool;
        auto DrawSettings( material::graph::MaterialDocument &document, material::graph::GraphNode &node ) -> bool;
        auto DrawTexturePreview( material::graph::NodeID node, const filesystem::Path &path, bool committed ) -> void;
        auto DrawInputValue( material::graph::MaterialDocument &document, material::graph::GraphNode &node,
            const material::graph::PinInfo &pin ) -> bool;
        auto DrawNode( material::graph::MaterialDocument &document, material::graph::GraphNode &node, core::cstr surfaceLabel,
            const eastl::string *error ) -> bool;

        MKT_NODISCARD static auto DecodePin( core::u64 id ) -> PinAddress;
        MKT_NODISCARD static auto GetPinID( material::graph::NodeID node, core::u32 index, bool output ) -> core::u64;

    private:
        eastl::function<void( const filesystem::Path & )> mOpenFunction{};

        // Node canvas and its search menu.
        imgui::NodeEditorContext mContext{};
        imgui::GraphNodeSearch mNodeSearch{};

        // Textures shown on nodes.
        eastl::unordered_map<material::graph::NodeID, TexturePreview> mTextures{};

        // Popups, opened after the canvas ends.
        ColorTarget mColorTarget{};
        bool mOpenColorPopup{};
        CanvasChoice mChoice{};
        bool mOpenChoicePopup{};

        eastl::string mCanvasTooltip{};// Hovered node error, shown after the canvas.

        bool mRestoreLayout{ true };
        material::graph::NodeID mRenamingNode{ material::graph::kInvalidNodeID };

        ShadingLanguage mShadingLanguage{ ShadingLanguage::eSlang };
        bool mShowCode{};
        imgui::TextEditor mCodeView{};
        // What mCodeView holds: the graph revision and language it was generated for.
        core::u64 mCodeRevision{};
        ShadingLanguage mCodeLanguage{ ShadingLanguage::eCount };
        bool mCodeReady{};
        bool mFunctionCodeStale{ true };
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_MATERIAL_GRAPH_EDITOR_HH
