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

#ifndef MIKOTO_PANELS_CANVAS_EDITOR_PANEL_HH
#define MIKOTO_PANELS_CANVAS_EDITOR_PANEL_HH

#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <imgui.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Application/EditorState.hh>
#include <Application/SceneUndo.hh>
#include <Application/UndoGestureTracker.hh>

#include <Panels/Panel.hh>

#include <Graphics/Modules/Gui/Canvas.hh>
#include <Graphics/Modules/Gui/CanvasStream.hh>

namespace mikoto::editor {

    /** What the Canvas Editor panel is made with. */
    struct CanvasEditorPanelCreateInfo {
        EditorState *mState{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /**
     * The current canvas at a chosen screen size, as the game draws it. Its elements are picked,
     * moved, resized, turned and anchored with the mouse; each drag is one undo step.
     */
    class CanvasEditorPanel final : public Panel {
    public:
        explicit CanvasEditorPanel( const CanvasEditorPanelCreateInfo &info );

        auto OnRender( core::f32 timeStep ) -> void override;

        ~CanvasEditorPanel() override;

    private:
        // [Internal types]
        enum class GestureType : core::u8 {
            eNone,
            ePan,
            ePick, /**< on the element that is picked already: moves it once the mouse moves */
            eMove,
            eResize,
            eRotate,
            eLinePoint,
            eAnchors,
        };

        struct Gesture {
            GestureType mType{};
            core::i32 mHandle{};           /**< of the corners and sides, the line's ends or the anchors */
            core::float2 mStart{};         /**< the mouse on the canvas */
            core::float2 mPan{};           /**< where the view was */
            graphics::CanvasCommand mElement{}; /**< as it was */
            core::float2 mParentSize{};
            core::float4x4 mParentToCanvas{ 1.0f };
            core::float4x4 mLocalToCanvas{ 1.0f };
        };

        /** A line that something snapped to, on the canvas. */
        struct Guide {
            core::float2 mFrom{};
            core::float2 mTo{};
        };

        /** One axis of what is dragged: the places on it that snap, and by how much they moved. */
        struct Snap {
            core::f32 mOffset{};
            core::f32 mLine{};
            bool mIsFound{};
        };

    private:
        // [Internal usage]
        auto DrawContents() -> void;
        auto DrawToolbar( scene::Actor &actor, graphics::Canvas &canvas ) -> void;
        auto DrawCanvases( const scene::Actor &current ) -> void;
        auto DrawAnchorMenu( graphics::Canvas &canvas ) -> void;
        auto DrawScreens( const graphics::Canvas &canvas ) -> void;
        auto DrawView( graphics::Canvas &canvas ) -> void;

        auto UpdateLayout( const graphics::Canvas &canvas ) -> void;
        auto UpdateNavigation() -> void;
        auto UpdateMouse( graphics::Canvas &canvas ) -> void;
        auto UpdateKeys( graphics::Canvas &canvas ) -> void;
        auto AcceptImage( graphics::Canvas &canvas ) -> void;

        auto Begin( GestureType type, core::i32 handle, const graphics::Canvas &canvas ) -> void;
        auto Apply( graphics::Canvas &canvas ) -> void;
        auto ApplyMove( graphics::Canvas &canvas, graphics::CanvasCommand &element ) -> void;
        auto ApplyResize( graphics::Canvas &canvas, graphics::CanvasCommand &element ) -> void;
        auto ApplyRotation( graphics::CanvasCommand &element ) const -> void;
        auto ApplyLinePoint( graphics::CanvasCommand &element ) const -> void;
        auto ApplyAnchors( graphics::CanvasCommand &element ) const -> void;
        auto Cancel( graphics::Canvas &canvas ) -> void;

        /** The offset that brings one of @p places to an edge or middle of the parent or of what lies beside the element. */
        MKT_NODISCARD auto FindSnap( const graphics::Canvas &canvas, core::i32 axis, eastl::span<const core::f32> places ) const -> Snap;
        auto AddGuide( core::i32 axis, core::f32 line ) -> void;

        auto DrawPicture( const graphics::Canvas &canvas ) -> void;
        /** The widgets in plain shapes, where the graphics API draws no canvases and until its shaders are ready. */
        auto DrawStandIn( const graphics::Canvas &canvas ) const -> void;
        auto DrawOutlines( const graphics::Canvas &canvas ) const -> void;
        auto DrawHandles( const graphics::Canvas &canvas ) const -> void;
        auto DrawAnchors( const graphics::Canvas &canvas, const graphics::CanvasCommand &element ) const -> void;
        auto DrawElementBox( const graphics::CanvasResolvedElement &element, ImU32 color, core::f32 width ) const -> void;

        MKT_NODISCARD auto ToScreen( const core::float2 &place ) const -> ImVec2;
        MKT_NODISCARD auto ToCanvas( const ImVec2 &place ) const -> core::float2;
        MKT_NODISCARD auto FindLayout( const graphics::Canvas &canvas, graphics::CanvasElementId id ) const -> const graphics::CanvasResolvedElement *;
        MKT_NODISCARD auto FindElementAt( const graphics::Canvas &canvas, const core::float2 &place ) const -> graphics::CanvasElementId;
        MKT_NODISCARD auto IsAt( const graphics::Canvas &canvas, const graphics::CanvasResolvedElement &element, const core::float2 &place ) const -> bool;

        /** The handle of the picked element under the mouse. */
        MKT_NODISCARD auto FindHandle( const graphics::Canvas &canvas ) const -> eastl::optional<eastl::pair<GestureType, core::i32>>;
        MKT_NODISCARD auto GetRotationHandle( const graphics::CanvasResolvedElement &element ) const -> ImVec2;
        MKT_NODISCARD auto GetParentSize( const graphics::Canvas &canvas, const graphics::CanvasCommand &element ) const -> core::float2;
        MKT_NODISCARD auto GetParentTransform( const graphics::Canvas &canvas, const graphics::CanvasCommand &element ) const -> core::float4x4;

    private:
        EditorState *mState{};
        eastl::unique_ptr<graphics::CanvasRenderer> mRenderer{};

        // The view: where it is in the window, and the canvas in it.
        ImVec2 mCorner{};
        ImVec2 mSize{};
        core::f32 mZoom{ 1.0f }; /**< screen pixels for a canvas pixel */
        core::float2 mPan{};     /**< from the view's middle to the canvas's, on the screen */
        bool mFits{ true };
        bool mIsHovered{};

        core::usize mScreen{}; /**< in the list of screen sizes; the first is the canvas's own */
        bool mHasOutlines{ true };
        core::float2 mRootSize{};
        eastl::vector<graphics::CanvasResolvedElement> mElements{};

        Gesture mGesture{};
        eastl::vector<Guide> mGuides{};

        core::u64 mEditedCanvas{};
        UndoGestureTracker<ActorSnapshot> mUndoGesture{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_CANVAS_EDITOR_PANEL_HH
