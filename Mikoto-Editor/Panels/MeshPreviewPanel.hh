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

#ifndef MIKOTO_PANELS_MESH_PREVIEW_PANEL_HH
#define MIKOTO_PANELS_MESH_PREVIEW_PANEL_HH

#include <EASTL/string.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <entt/entt.hpp>

#include <Assets/AssetModel.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Application/CharacterPreview.hh>
#include <Application/EditorState.hh>

#include <Panels/Panel.hh>

namespace mikoto::editor {

    /** What the Mesh Preview panel is made with. */
    struct MeshPreviewPanelCreateInfo {
        EditorState *mState{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** A model by itself: how it looks, what it is made of, and its clips. A double click in the Content Browser opens it. */
    class MeshPreviewPanel final : public Panel {
    public:
        explicit MeshPreviewPanel( const MeshPreviewPanelCreateInfo &info );

        auto OnRender( core::f32 timeStep ) -> void override;

    private:
        // [Internal types]
        enum class View : core::u8 {
            eLit,
            eWireframe,
            eNormals,
            eTextureCoordinates,
            eSkeleton,
            eCount
        };

        enum class Tab : core::u8 {
            eModel,
            eParts,
            eMaterials,
            eCount
        };

        struct Part {
            entt::entity mEntity{ entt::null };
            eastl::string mName{};
            core::u64 mTriangles{};
        };

        /** All parts at one level of detail. */
        struct Level {
            core::u64 mTriangles{};
            core::f32 mError{};       /**< how far the largest part's surface may be off, in meters */
            core::f32 mHeight{ 1.0f }; /**< the share of the view's height below which the largest part is drawn like this */
        };

        /** What the model is made of, counted once its parts are there. */
        struct Facts {
            eastl::vector<Part> mParts{};
            eastl::vector<Level> mLevels{}; /**< the full model first */

            core::u64 mTriangles{};
            core::u64 mVertices{};
            core::u64 mMeshBytes{}; /**< on the GPU Device */
            core::u32 mBones{};
            core::u32 mBonesPerVertex{};
        };

    private:
        // [Internal usage]
        auto Open( const filesystem::Path &model ) -> void;
        auto ReadImportSettings() -> void;
        auto UpdateFacts() -> void;
        auto UpdateBorders() -> void;
        auto UpdateAnimation( core::f32 seconds ) -> void;

        auto DrawPicture( const ImVec2 &size, core::f32 seconds ) -> void;
        auto DrawViews( const ImVec2 &origin, core::f32 width ) -> void;
        auto DrawSkeleton( const ImVec2 &origin, const ImVec2 &size ) const -> void;
        auto DrawAnimationBar() -> void;

        auto DrawSide( core::f32 height ) -> void;
        auto DrawModelPage() -> void;
        auto DrawDetail() -> void;
        auto DrawImport() const -> void;
        auto DrawPartsPage() -> void;
        auto DrawMaterialsPage() -> void;
        auto DrawMaterial( const material::MaterialHandle &material ) const -> void;
        auto DrawActions() const -> void;

        /** How many textures its materials have, and their bytes on the GPU Device. */
        MKT_NODISCARD auto MeasureTextures() const -> eastl::pair<core::u32, core::u64>;
        MKT_NODISCARD auto CollectMaterials() const -> eastl::vector<material::MaterialHandle>;
        MKT_NODISCARD auto MakeTitle() const -> eastl::string;
        MKT_NODISCARD auto FormatSize() const -> eastl::string;

    private:
        EditorState *mState{};
        CharacterPreview mPreview{};

        // The file.
        filesystem::Path mModel{};
        eastl::string mShownPath{};
        bool mIsInProject{};
        core::u64 mBytes{};
        core::u64 mImportRevision{}; /**< EditorState::mImportSettingsRevision it was shown at */

        asset::ImportConfiguration mImport{};
        Facts mFacts{};
        core::u64 mFactsRevision{};

        // How it is shown.
        PreviewLook mLook{ .mHasFillLights = true };
        View mView{ View::eLit };
        Tab mTab{ Tab::eModel };
        bool mShowsBox{};
        bool mTurns{};

        // The clip.
        eastl::string mClip{};
        core::f64 mTime{};
        bool mPlays{ true };
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_MESH_PREVIEW_PANEL_HH
