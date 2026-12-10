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

#include <EASTL/unordered_map.h>

#include <Assets/AssetTexture.hh>
#include <Assets/AssetLoadRegistry.hh>

#include <Material/Material.hh>
#include <Material/MaterialGraph.hh>

#include <Renderer/Rhi/Texture.hh>

#include <ImGui/GraphEditor.hh>


namespace mikoto::editor {
    /** Shared material authoring canvas; the owner applies semantic edits to its material. */
    class MaterialGraphEditor final {
    public:
        /** @brief Discards editor-only selection/layout/texture demand when switching assets. */
        auto Reset() -> void;
        /** Draws canvas actions in the owner's toolbar.
         * @param graph Document receiving comment groups and canvas commands.
         * @return True when an action changes the saved document.
         */
        auto DrawToolbar( material::MaterialGraph& graph ) -> bool;
        /** @brief Edits connections, values, texture previews and named comment groups. */
        auto Render( material::MaterialGraph& graph, core::cstr surfaceLabel = nullptr, const material::IMaterial* owner = nullptr ) -> bool;

    private:
        auto DrawNodeSearch( material::MaterialGraph& graph ) -> bool;
        auto DrawFeatureParameters( material::MaterialNode& node, const material::IMaterial* owner ) -> bool;
        auto DrawTexturePreview( material::NodeID node, eastl::string_view binding, const filesystem::Path& path,
            renderer::rhi::TextureHandle resident = {}, bool committed = true ) -> void;
        auto DrawFeatureTexturePreviews( material::NodeID node, const YAML::Node& values,
            const eastl::string& binding, const material::IMaterial* owner, bool committed ) -> void;
        auto DrawColorPopup( material::MaterialGraph& graph ) -> bool;

        imgui::NodeEditorContext mContext{};
        imgui::GraphNodeSearch mNodeSearch{};
        material::NodeID mColorNode{ material::kInvalidNodeID };
        material::PinID mColorPin{ material::kInvalidPinID };
        bool mOpenColorPopup{};
        eastl::vector<eastl::string> mColorPropertyPath{};
        struct FeatureParameters {
            eastl::string mSource{};
            YAML::Node mValues{};
        };
        eastl::unordered_map<material::NodeID, FeatureParameters> mFeatures{};
        struct TexturePreview {
            filesystem::Path mPath{};
            asset::AssetHandle<asset::Texture> mRequest{};
            eastl::string mError{};
        };
        eastl::unordered_map<material::NodeID, eastl::unordered_map<eastl::string, TexturePreview>> mTextures{};
        bool mRestoreLayout{ true };
        material::NodeID mRenamingNode{};
    };
}// namespace mikoto::editor
#endif

