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

#ifndef MIKOTO_EDITOR_FACE_SHADOW_PANEL_HH
#define MIKOTO_EDITOR_FACE_SHADOW_PANEL_HH

#include <EASTL/array.h>
#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Application/FaceShadowDocument.hh>
#include <Application/FaceShadowView.hh>
#include <Application/UndoHistory.hh>

#include <Assets/AssetTexture.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Material/SurfaceMaterial.hh>

#include <Panels/Panel.hh>

#include <Renderer/Rhi/Texture.hh>

namespace mikoto::editor {
    class BackgroundTasks;
    class SettingsForm;
    struct EditorState;

    /** What the Face shadow panel is made with. */
    struct FaceShadowPanelCreateInfo {
        EditorState *mState{};
        BackgroundTasks *mTasks{};

        eastl::string mGroup{ "Rendering" };
        bool mIsToggleable{ true };
    };

    /**
     * Paints where a drawn face is in the shade while the light goes around the head: one picture for each of a few angles, on
     * the character itself. Saving blends them into the face shadow map of its material ( MapType::eFaceShadow ).
     */
    class FaceShadowPanel final : public Panel {
    public:
        explicit FaceShadowPanel( const FaceShadowPanelCreateInfo &info );

        auto OnRender( float timeStep ) -> void override;

    private:
        // [Internal types]
        enum class Show : core::u32 {
            ePaint,
            eFinished,
            eMap,
        };

        enum class Tool : core::u32 {
            eBrush,
            eLasso,
        };

        /** A stroke that isn't finished: where the brush was, and the way of the lasso. */
        struct Gesture {
            FaceShadowDocument::State mBefore{};
            core::float2 mBrush{ 0.0f };
            eastl::vector<core::float2> mLasso{};
        };

        /** A picture made on the processor, and what it was made from. */
        struct Picture {
            renderer::rhi::TextureHandle mTexture{};
            core::u64 mRevision{};
        };

    private:
        // [Internal usage]

        // Opening and closing.
        auto OpenActor( core::u64 actor ) -> void;
        auto OpenRequested() -> void;
        auto DrawUnsaved() -> void;
        auto Close() -> void;
        auto Save() -> void;

        // The parts of the window.
        auto DrawHeader() -> void;
        auto DrawStage( const core::float2 &size ) -> void;
        auto DrawAngles() -> void;
        /** Each says whether the painter shall close without saving. */
        MKT_NODISCARD auto DrawSettings() -> bool;
        auto DrawMapSettings( SettingsForm &form ) -> void;
        MKT_NODISCARD auto DrawFooter() -> bool;

        // Over the picture.
        auto DrawReference( const core::float2 &corner, core::f32 room ) -> void;
        auto DrawLightDial( const core::float2 &center, core::f32 radius ) -> void;
        auto DrawBrush( const core::float2 &corner ) const -> void;

        // Input over the picture.
        auto MoveCamera( const core::float2 &size ) -> void;
        auto UpdateStroke( const core::float2 &mouse ) -> void;
        auto PaintAlong( const core::float2 &from, const core::float2 &to ) -> void;
        auto FillLasso() -> void;

        // Pictures.
        auto UpdateStagePicture( const core::float2 &size ) -> void;
        auto UpdateThumbnails( const core::float2 &size ) -> void;

        /** Records what @p change does as one undo step. */
        template<typename Change>
        auto Edit( core::cstr labelKey, Change &&change ) -> void;
        auto PushStep( core::cstr labelKey, FaceShadowDocument::State before ) -> void;

        auto SetAngle( core::f32 degrees ) -> void;
        MKT_NODISCARD auto GetNearestAngle() const -> core::u32;
        MKT_NODISCARD auto GetAngleDegrees( core::u32 index ) const -> core::f32;
        MKT_NODISCARD auto GetCamera( const core::float2 &size ) const -> FaceShadowCamera;
        MKT_NODISCARD auto GetStroke() const -> FaceShadowMap::Stroke;
        MKT_NODISCARD auto CanPaint() const -> bool;
        MKT_NODISCARD auto IsUnsaved() const -> bool;

        /** For painting the left side of a mirrored map, whose spots are kept on the right. */
        MKT_NODISCARD auto PaintsReflected() const -> bool;

    private:
        EditorState *mState{};
        BackgroundTasks *mTasks{};

        // What is painted.
        eastl::shared_ptr<FaceShadowDocument> mDocument{};
        material::SurfaceMaterialHandle mMaterial{};
        core::u64 mActor{};
        eastl::optional<core::u64> mNextActor{}; /**< waits until the open map is saved or dropped */
        filesystem::Path mFile{};
        eastl::string mError{};
        bool mIsLoading{};

        /** Strokes have a history of their own: Ctrl+Z reaches it while the panel has the focus. */
        UndoHistory mUndo{};

        // How it is shown.
        Show mShow{ Show::ePaint };
        FaceLightSide mSide{ FaceLightSide::eRight };
        core::f32 mAngle{ 90.0f }; /**< in degrees */
        bool mIsPlaying{};
        core::f32 mPlayDirection{ 1.0f };
        bool mShowsEdgeBefore{ true };
        bool mShowsAll{ true };

        // From where: the zoom is 1 where the head fills the picture.
        FaceShadowCamera mCamera{};
        core::f32 mZoom{ 1.0f };
        core::f32 mSideWidth{}; /**< of the switch at the header's right end, as it was drawn last */

        // The brush.
        Tool mTool{ Tool::eBrush };
        bool mPaintsLight{};
        bool mPaintsAllAngles{};
        core::f32 mBrushSize{};
        core::f32 mSteadiness{};
        eastl::optional<Gesture> mGesture{};
        core::float2 mHover{ 0.0f };
        bool mIsHovered{};

        // Pictures.
        FaceShadowView mView{};
        FaceShadowView mThumbnailView{};
        Picture mStage{};
        Picture mThumbnails{};
        bool mIsViewCurrent{};
        bool mArePlacesCurrent{};
        bool mIsStageCurrent{};
        asset::AssetHandle<asset::Texture> mReference{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_FACE_SHADOW_PANEL_HH
