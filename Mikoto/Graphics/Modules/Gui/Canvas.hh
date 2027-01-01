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

#ifndef MIKOTO_GRAPHICS_CANVAS_HH
#define MIKOTO_GRAPHICS_CANVAS_HH

#include <ankerl/unordered_dense.h>

#include <EASTL/functional.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Assets/AssetTexture.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Graphics/Modules/Gui/Font.hh>

#include <Platform/TouchInput.hh>
#include <Platform/Windows/Windows.hh>

#include <Rhi/Texture.hh>
#include <Rhi/Types.hh>

#include <Scene/Camera.hh>

#include <Text/TextLayout.hh>
#include <Text/TextStyle.hh>

// This guy needs to go first to
// avoid Windows sneaking in stuff

namespace mikoto::graphics {

    // =================================================
    // The canvas
    // =================================================

    /** What a quad of the canvas shaders shows ( Canvas_Helpers.slang ). */
    enum class CanvasQuadKind : core::u32 {
        eSolid,
        eSprite,
        eGlyph,
        eColorGlyph,
        eBlurred,  /**< frosted glass: its texture, blurred */
        eSoftGlyph, /**< a letter's shadow or glow */
        ePixelSprite, /**< a sprite with hard edges between its pixels */
    };

    /** One quad of a CanvasStream, as the canvas shaders read it. */
    struct CanvasQuad {
        /** Corners in clip space: origin, right, opposite, down. */
        core::float4 mPositions[4]{};

        core::float4 mColor{};
        core::float4 mUV{ 0.0f, 0.0f, 1.0f, 1.0f }; /**< letters: the em rectangle */
        core::float2 mSize{};

        core::f32 mRounding{}; /**< corner radius; letters: the width of their outline */
        core::f32 mStroke{};  /**< border width, 0 fills; soft letters: how far the edge reaches out */

        core::u32 mTexture{}; /**< letters: their outline's colour, 8 bits a channel */
        CanvasQuadKind mKind{ CanvasQuadKind::eSolid };
        core::f32 mBlur{};   /**< blurred quads: radius in texels; soft letters: how far the edge reaches in */
        core::u32 mGlyph{};  /**< letters: their GlyphRecord; sprites: a color that is added, 8 bits a channel */
    };

    using CanvasElementId = core::u64;
    inline constexpr CanvasElementId kInvalidCanvasElement{};

    /** Menu navigation from keys or a gamepad. Decrease and Increase double as left and right:
     * a slider or a closed dropdown takes them, any other control moves the focus that way.
     */
    enum class CanvasNavigation : core::u8 {
        eNext,
        ePrevious,
        eActivate,
        eDecrease,
        eIncrease,
        eHome,
        eEnd,
        eUp,
        eDown,
        eCancel
    };

    /** The widgets. */
    enum class CanvasCommandType : core::u32 {
        eQuad,
        eRect,
        eSprite,
        eText,
        eLine,
        eButton,
        eToggle,
        eSlider,
        /**
         * A choice from options, the text's lines. A dropdown shows the chosen one and
         * opens a list below it; a list shows them all.
         */
        eDropdown,
        eList,
        eStick /**< a thumb stick for touch screens */
    };

    /** True for the widgets focus moves between: buttons, toggles, sliders, dropdowns, lists. */
    MKT_NODISCARD constexpr auto IsCanvasControl( CanvasCommandType type ) -> bool {
        return type >= CanvasCommandType::eButton && type != CanvasCommandType::eStick;
    }

    /** How a widget follows its parent's size. */
    enum class CanvasLayoutMode : core::u32 {
        eNone,
        eAnchored,
        eStretched
    };

    /** How a picture fits its rectangle. */
    enum class SpriteScaleMode : core::u8 {
        eNone,
        eStretch,
        eFit,
        eFill
    };

    /** How a picture mixes with what is behind it. */
    enum class SpriteBlendMode : core::u8 {
        eOpaque,
        eAlpha,
        ePremultipliedAlpha,
        eAdditive,
        eMultiply
    };

    /** Which stick of a gamepad one on the screen stands for. */
    enum class CanvasStickSide : core::i32 {
        eLeft,
        eRight
    };

    /** A widget that stands for nothing of a gamepad ( CanvasCommand::mGamepadControl ). */
    inline constexpr core::i32 kNoGamepadControl{ -1 };

    /** A finger on a canvas, or the held mouse button. */
    struct CanvasFinger {
        core::u64 mId{};
        core::float2 mPosition{}; /**< in the game's picture from 0 to 1, or in canvas pixels ( Canvas::HoldControls ) */
        bool mIsNew{};            /**< since this frame; only these take hold of something */
    };

    /** / Rectangle in its parent's reference pixels; positive Y points down. */
    struct CanvasRect {
        core::float2 mPosition{};
        core::float2 mSize{};
    };

    /** / Insets used by stretched layout, measured in parent-local pixels. */
    struct CanvasEdges {
        core::f32 mLeft{};
        core::f32 mTop{};
        core::f32 mRight{};
        core::f32 mBottom{};
    };

    /** Where a widget is, relative to its parent. It works as Unity's RectTransform does. */
    struct CanvasRectTransform {
        core::float2 mAnchorMin{ 0.0f, 0.0f };
        core::float2 mAnchorMax{ 0.0f, 0.0f };

        CanvasEdges mEdges{};
        core::float2 mPivot{ 0.5f, 0.5f };

        core::float2 mAnchoredPosition{};
        core::float2 mSizeDelta{};

        core::f32 mRotation{};
        core::float2 mScale{ 1.0f, 1.0f };

        CanvasLayoutMode mLayoutMode{ CanvasLayoutMode::eNone };
        /** Preserve proportions when editing image dimensions or scale in the Inspector. */
        bool mUniformResize{};

        MKT_NODISCARD auto Resolve( core::float2 parentSize ) const -> CanvasRect;
        /**
         * Sets the resolved rectangle size without changing its layout mode or anchors.
         * @param size Unscaled dimensions in parent-local canvas pixels.
         * @param parentSize Resolved parent dimensions in canvas pixels.
         * Updates size delta for absolute/anchored layouts, or the right and bottom
         * insets for stretched layouts while retaining their top-left position.
         */
        auto SetSize( core::float2 size, core::float2 parentSize ) -> void;
    };

    /** A picture in an interface. */
    struct Sprite {
        core::float2 mUv0{ 0.0f, 0.0f };
        core::float2 mUv1{ 0.0f, 0.0f };

        // Origin, relevant for rotation
        core::float2 mPivot{ 0.0f, 0.0f };
        core::float3 mColor{ 0.0f, 0.0f, 0.0f };

        rhi::TextureHandle mImageHandle{};

        SpriteScaleMode mScaleMode{};
        SpriteBlendMode mBlendMode{};

        /** For roundness */
        core::f32 mCornerRadius{};
    };

    /** A widget of a canvas. */
    struct CanvasCommand {
    public:
        /** File-backed sprites retain identity; generated images use the raw overload. */
        auto SetTexture( asset::AssetHandle<asset::Texture> texture ) -> void;
        auto SetTexture( rhi::TextureHandle texture ) -> void;

        MKT_NODISCARD auto GetTexture() const -> rhi::TextureHandle;
        MKT_NODISCARD auto GetTextureAsset() const -> const asset::AssetHandle<asset::Texture>&;

        /** A dropdown or list's options: the text's lines. */
        MKT_NODISCARD auto GetOptionCount() const -> core::i32;
        MKT_NODISCARD auto GetOption( core::i32 index ) const -> eastl::string_view;
        /** The height of one option's row, in canvas pixels. */
        MKT_NODISCARD auto GetRowHeight() const -> core::f32;
        /** The rows a list shows at once. */
        MKT_NODISCARD auto GetVisibleRows( core::f32 height ) const -> core::i32;

    public:
        /**
         * Identity belongs to the canvas, not the scene registry. Reordering
         * widgets must not redirect input or script references to another widget.
         */
        mutable CanvasElementId mId{};
        CanvasElementId mParentId{};
        eastl::string mName{};
        CanvasCommandType mType{};

        CanvasRectTransform mTransform{};
        core::float2 mStart{};
        core::float2 mEnd{};

        graphics::FontHandle mFont{};

        eastl::string mText{};
        rhi::Color mColor{};

        core::f32 mThickness{};
        core::f32 mRounding{};
        core::f32 mFontSize{ 24.0f };

        /** A line outside the letters, in render-target pixels; zero draws none. */
        core::f32 mOutlineWidth{};
        core::float4 mOutlineColor{ 0.0f, 0.0f, 0.0f, 1.0f };
        core::f32 mValue{};
        /** The actor whose screen an image shows instead of a file: a camera's view or a video. 0 for none. */
        core::u64 mPictureActor{};
        /** An image with hard edges between its pixels, for pixel art. */
        bool mIsPixelArt{};
        /** The chosen option of a dropdown or list, an index into the text's lines. */
        core::i32 mSelected{};

        bool mEnabled{ true };
        bool mVisible{ true };
        bool mInteractable{ true };

        /**
         * What a finger on it holds of a gamepad: a button's platform::GamepadButton, a stick's CanvasStickSide, or
         * kNoGamepadControl. Several fingers can hold several widgets.
         */
        core::i32 mGamepadControl{ kNoGamepadControl };
        /** Shown only where there is a screen that feels fingers. */
        bool mIsForTouch{};

        // What the pointer did this frame.
        bool mHovered{};
        bool mPressed{};
        bool mFocused{};
        bool mClicked{};
        bool mValueChanged{};
        /** An open dropdown, and the option its arrows or the pointer point at ( transient ). */
        bool mExpanded{};
        core::i32 mHighlighted{};
        /** The first option a list shows ( transient ). */
        core::i32 mScroll{};
        /** Where a stick is pushed, from -1 to 1 with +Y down, and the finger that holds the widget ( transient ). */
        core::float2 mStick{};
        core::u64 mFinger{};

    private:
        asset::AssetHandle<asset::Texture> mTextureAsset{};
        rhi::TextureHandle mGeneratedTexture{};
    };

    /** A widget after layout, with its rectangle on the canvas. */
    struct CanvasResolvedElement {
        core::usize mCommandIndex{};
        core::u32 mDepth{};
        CanvasRect mRect{};
        core::float4x4 mLocalToCanvas{ 1.0f };
        bool mVisible{};
        bool mEnabled{};
    };

    /**
     * Owns a retained widget hierarchy inside a single scene entity.
     *
     * Widget IDs are local to this canvas and survive reordering and scene
     * serialization. Parent layouts, visibility and enabled state are inherited.
     * Rendering and pointer input consume the same resolved layout in painter
     * order. Capture/focus/events are transient and are reset when copying a scene.
     */
    class Canvas {
    public:
        Canvas() = default;
        Canvas( const Canvas& other );
        Canvas( Canvas&& other ) noexcept = default;

        auto operator=( const Canvas& other ) -> Canvas&;
        auto operator=( Canvas&& other ) noexcept -> Canvas& = default;

        /** / Clear authored widgets for rebuilding an immediate-mode canvas. */
        auto Begin() -> void;
        auto End() -> void;
        auto SetReferenceSize( core::float2 size ) -> void;
        auto SetWorldScale( core::f32 value ) -> void;
        auto SetSortOrder( core::i32 value ) -> void;
        /**
         * Legacy indexed editing remains available. Prefer the identity-based
         * APIs for structural changes; pointers/references expire on insertion.
         */
        auto GetEditableCommands() -> eastl::vector<CanvasCommand>&;
        /** / Remove a widget and its descendants; IDs of surviving widgets are unchanged. */
        auto RemoveElement( CanvasElementId id ) -> bool;
        /** / Change painter order among siblings; negative moves earlier, positive later. */
        auto MoveElement( CanvasElementId id, core::i32 direction ) -> bool;
        /** / Reparent without changing local layout values. Reject missing parents and cycles. */
        auto SetParent( CanvasElementId id, CanvasElementId parent ) -> bool;
        /**
         * Updates pointer interaction against the same root layout used for rendering.
         * @param position Pointer position in canvas reference pixels.
         * @param down Whether the pointer button is held.
         * @param pressed Whether the pointer button was pressed this frame.
         * @param released Whether the pointer button was released this frame.
         * @param rootSize Root dimensions used for drawing; zero uses the authored reference resolution.
         * @returns True for a hit or active pointer capture.
         */
        auto HandlePointer( core::float2 position, bool down, bool pressed, bool released, core::float2 rootSize = {} ) -> bool;
        auto CancelPointer() -> void;
        /**
         * Lets fingers hold sticks, and buttons that stand for a gamepad's. Call it after HandlePointer.
         * @param fingers In canvas reference pixels.
         * @param gamepad What they hold is added to it.
         * @returns Whether the canvas shows such widgets.
         */
        auto HoldControls( eastl::span<const CanvasFinger> fingers, core::float2 rootSize, platform::TouchGamepad& gamepad ) -> bool;
        /** / Whether widgets for touch screens show; they do until this is called. */
        auto SetTouchShown( bool isShown ) -> void;
        auto ClearFocus() -> void;
        auto HandleNavigation( CanvasNavigation action ) -> bool;
        auto ConsumeClick( core::usize command ) -> bool;
        /** / Read and clear the latched activation event (pointer release or keyboard activation). */
        auto ConsumeElementClick( CanvasElementId id ) -> bool;
        /** / Read and clear a value-change event; scripts need not poll floating-point values. */
        auto ConsumeValueChange( CanvasElementId id ) -> bool;
        /** / Clamp values to [0,1] and latch a change only when the value differs. */
        auto SetValue( CanvasElementId id, core::f32 value ) -> void;
        /** / Choose a dropdown's or list's option ( clamped ); latches a value change when it differs. */
        auto SetSelected( CanvasElementId id, core::i32 index ) -> void;
        /** / Give a control the navigation focus, as arrows or a gamepad would ( zero clears it ). */
        auto Focus( CanvasElementId id ) -> void;
        /** / Read and clear the latched cancel ( Escape or the gamepad's back button ) a menu goes back on. */
        auto ConsumeCancel() -> bool;

        auto SetOverlay( bool isOverlay ) -> void;
        auto SetCamera( const scene::Camera* camera ) -> void;

        auto DrawQuad( const CanvasRectTransform& rect, const rhi::Color& color ) -> void;
        auto DrawRect( const CanvasRectTransform& rect, const rhi::Color& color, core::f32 rounding = 0.0f, core::f32 thickness = 1.0f ) -> void;

        auto DrawSprite( rhi::TextureHandle texture, const CanvasRectTransform& rect, const rhi::Color& color = rhi::Color{ 1, 1, 1, 1 } ) -> void;
        auto DrawSprite( asset::AssetHandle<asset::Texture> texture, const CanvasRectTransform& rect, const rhi::Color& color = rhi::Color{ 1, 1, 1, 1 } ) -> void;

        auto DrawText( graphics::FontHandle font, eastl::string_view text, core::float2 position, const rhi::Color& color ) -> void;

        auto DrawLine( core::float2 start, core::float2 end, core::f32 thickness, const rhi::Color& color ) -> void;
        /** Retained controls: the returned zero-based index is used by ConsumeClick. */
        auto AddButton( const CanvasRectTransform& rect, eastl::string_view label, const rhi::Color& color ) -> core::usize;
        auto AddToggle( const CanvasRectTransform& rect, eastl::string_view label, bool checked, const rhi::Color& color ) -> core::usize;
        auto AddSlider( const CanvasRectTransform& rect, float value, const rhi::Color& color ) -> core::usize;

        MKT_NODISCARD auto GetReferenceSize() const -> core::float2;
        /**
         * Resolves the root canvas dimensions without stretching its reference pixels.
         * @param viewportSize Displayed image dimensions in pixels, excluding letterboxing.
         * @returns Root dimensions in reference pixels. Overlay canvases keep the reference height
         * and adjust the width to the viewport aspect ratio; world canvases retain their reference size.
         */
        MKT_NODISCARD auto GetLayoutSize( core::float2 viewportSize ) const -> core::float2;
        MKT_NODISCARD auto GetWorldScale() const -> core::f32;
        MKT_NODISCARD auto GetSortOrder() const -> core::i32;
        /** / Own a widget beneath parent (zero means canvas root). Returns zero for an invalid parent. */
        MKT_NODISCARD auto AddElement( CanvasCommand command, CanvasElementId parent = kInvalidCanvasElement ) -> CanvasElementId;
        MKT_NODISCARD auto FindElement( CanvasElementId id ) -> CanvasCommand*;
        MKT_NODISCARD auto FindElement( CanvasElementId id ) const -> const CanvasCommand*;
        /** / Find the first named widget. Prefer unique names when scripts bind by name. */
        MKT_NODISCARD auto FindElement( eastl::string_view name ) const -> CanvasElementId;
        /**
         * Resolves the widget hierarchy in painter order using the supplied root dimensions.
         * @param rootSize Root dimensions in reference pixels, normally obtained from GetLayoutSize.
         * Zero dimensions use the authored reference resolution.
         * @returns Resolved elements; the view expires on the next layout resolution or structural edit.
         */
        MKT_NODISCARD auto GetResolvedElements( core::float2 rootSize = {} ) const -> eastl::span<const CanvasResolvedElement>;
        MKT_NODISCARD auto IsHierarchyValid() const -> bool;
        MKT_NODISCARD auto HasPointerCapture() const -> bool;
        MKT_NODISCARD auto HasFocus() const -> bool;
        /**
         * Indicates whether keyboard navigation should display a focus outline.
         * @returns True when a widget has keyboard navigation focus; mouse clicks retain logical
         * focus for subsequent key input without displaying the outline.
         */
        MKT_NODISCARD auto HasNavigationFocus() const -> bool;
        MKT_NODISCARD auto GetFocusedElement() const -> CanvasElementId;

        MKT_NODISCARD auto IsOverlay() const -> bool;
        MKT_NODISCARD auto GetCamera() const -> const scene::Camera*;

        MKT_NODISCARD auto GetCommands() const -> eastl::span<const CanvasCommand>;

    private:
        // [Internal types]
        struct HierarchyLink {
            core::usize mParent{ ~core::usize{} };
            core::usize mFirstChild{ ~core::usize{} };
            core::usize mNextSibling{ ~core::usize{} };
            core::usize mLastChild{ ~core::usize{} };
            core::usize mResolvedIndex{ ~core::usize{} };
        };

    private:
        // [Internal usage]
        auto CloseDropdowns() -> void;
        auto RebuildIndex() const -> void;
        auto Activate( CanvasCommand& command ) -> void;
        auto SetFocus( CanvasElementId id, bool navigation = false ) -> void;
        auto ScrollToSelection( CanvasCommand& command, core::f32 height ) const -> void;

        /** The control nearest the focused one in a direction ( x, y in canvas pixels, +Y down ). */
        MKT_NODISCARD auto FindNeighbour( eastl::span<const CanvasResolvedElement> elements, core::float2 direction ) const -> CanvasElementId;
        /** The option row of a dropdown's open list or a list under a local position; -1 for none. */
        MKT_NODISCARD auto FindRow( const CanvasResolvedElement& element, core::float2 local ) const -> core::i32;
        MKT_NODISCARD auto HitTest( const CanvasResolvedElement& element, core::float2 position ) const -> bool;
        MKT_NODISCARD auto ToLocal( const CanvasResolvedElement& element, core::float2 position ) const -> core::float2;

    private:
        const scene::Camera* mCamera{ nullptr };

        eastl::vector<CanvasCommand> mCommands{};

        // Rebuilt on demand from the commands.
        mutable ankerl::unordered_dense::map<CanvasElementId, core::usize> mElementIndices{};
        mutable eastl::vector<HierarchyLink> mHierarchy{};
        mutable eastl::vector<CanvasResolvedElement> mResolvedElements{};
        mutable eastl::vector<core::usize> mTraversal{};

        mutable CanvasElementId mNextElementId{ 1 };
        mutable bool mIndexDirty{ true };

        // This is only here because we can visualize the canvas in 3D
        // or have it as an overlay
        bool mIsOverlay{ true };

        core::float2 mReferenceSize{ 1920, 1080 };
        core::f32 mWorldScale{ 0.001f };
        core::i32 mSortOrder{};

        bool mIsTouchShown{ true };

        // Pointer and keyboard focus.
        CanvasElementId mPressedElement{};
        CanvasElementId mFocusedElement{};
        bool mNavigationFocus{};
        bool mCancelled{};
    };

    // =================================================
    // Text on a canvas
    // =================================================

    /** CanvasQuad::mKind holds a text's record above the kind ( Canvas_Helpers.slang ). */
    inline constexpr core::u32 kCanvasRecordShift{ 8 };

    /** A laid-out text to draw. */
    struct CanvasText {
        const Font *mFont{};
        const text::TextLayout *mLayout{};

        /** The layout's space to clip space. */
        core::float4x4 mTransform{ 1.0f };

        // As the text was laid out.
        core::f32 mSize{};
        bool mIsYDown{ true };

        text::TextStyle mStyle{};
        core::u32 mRecord{}; /**< 1 + its CanvasTextRecord, or 0 */
    };

    /**
     * Takes one quad of a text, with the page and glyph it shows. It completes what depends on how the
     * renderer binds textures: a colour glyph's mTexture, a letter's mGlyph.
     * @return False to leave out the rest of the text.
     */
    using CanvasTextSink = eastl::function<bool( CanvasQuad &quad, const GlyphPage &page, const FontGlyph &glyph )>;

    /** Gives shadows, glows and letters, in that order, so no letter's shadow falls on its neighbour. */
    auto AddTextQuads( const CanvasText &text, const CanvasTextSink &sink ) -> void;

    /** A rectangle of a flat space. */
    MKT_NODISCARD auto MakeCanvasRectangle( const core::float4x4 &transform, const CanvasRect &rectangle, const core::float4 &color ) -> CanvasQuad;

    // =================================================
    // Where triangles go
    // =================================================

    /**
     * Takes the quads of canvases, sprites and text in the order they are drawn. What paints them doesn't know how a renderer hands
     * textures to its shaders: through tables of descriptors ( CanvasStream ), or a few slots for each draw ( FixedCanvasStream ).
     */
    class ICanvasSink {
    public:
        /**
         * Adds a quad that holds no letter.
         * @param picture What a sprite shows; empty for shapes.
         * @return False when there is no more room.
         */
        virtual auto AddQuad( const CanvasQuad &quad, const rhi::TextureHandle &picture ) -> bool = 0;

        /** Adds a text's quads ( AddTextQuads ). */
        virtual auto AddText( const CanvasText &text ) -> void = 0;

        /** How many quads still fit. */
        MKT_NODISCARD virtual auto GetFreeCount() const -> core::usize = 0;

        virtual ~ICanvasSink() = default;
    };

    // =================================================
    // Painting
    // =================================================

    /** Turns a canvas's widgets into quads, in painter order. */
    class CanvasPainter final {
    public:
        /** Gives what an actor's screen shows ( CanvasCommand::mPictureActor ); empty for nothing. */
        using PictureFinder = eastl::function<rhi::TextureHandle( core::u64 )>;

        /**
         * Adds what the canvas shows to the sink.
         * @param projection From canvas pixels to clip space.
         * @param rootSize The canvas's size in its own pixels ( Canvas::GetLayoutSize ).
         * @param findPicture Without it, images that show an actor's screen stay empty.
         */
        auto Paint( ICanvasSink &sink, const Canvas &canvas, const core::float4x4 &projection, const core::float2 &rootSize, const PictureFinder &findPicture = {} ) -> void;

    private:
        // [Internal types]
        enum class TextPlacement : core::u8 {
            eTopLeft,
            eCentred,
            eLeft /**< after the padding, vertically centred: options */
        };

        /** One widget while it is painted. */
        struct Widget {
            ICanvasSink &mSink;
            const CanvasCommand &mCommand;

            CanvasRect mRect{};
            core::float4x4 mTransform{ 1.0f };
            core::float4 mColor{};
            core::f32 mOpacity{ 1.0f };
            rhi::TextureHandle mPicture{}; /**< of an image */
        };

    private:
        // [Internal usage]
        auto PaintWidget( const Widget &widget ) -> void;
        auto PaintSlider( const Widget &widget ) const -> void;
        auto PaintStick( const Widget &widget ) const -> void;
        auto PaintLine( const Widget &widget ) const -> void;
        auto PaintDropdown( const Widget &widget ) -> void;
        auto PaintList( const Widget &widget ) -> void;

        /** An open dropdown's options, in a list hanging below its box. */
        auto PaintOptions( const Widget &widget ) -> void;

        static auto AddBox( const Widget &widget, const CanvasRect &box, core::float4 color, core::f32 rounding = 0.0f, core::f32 stroke = 0.0f ) -> void;
        static auto AddPicture( const Widget &widget, const rhi::TextureHandle &picture ) -> void;
        auto AddText( const Widget &widget, eastl::string_view text, const CanvasRect &box, TextPlacement placement, core::float4 color ) -> void;

    private:
        FontHandle mDefaultFont{};
    };

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_CANVAS_HH
