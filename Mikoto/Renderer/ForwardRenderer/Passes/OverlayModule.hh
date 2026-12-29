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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_OVERLAY_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_OVERLAY_MODULE_HH

#include <chrono>

#include <EASTL/array.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/GpuProfileSummary.hh>
#include <Renderer/Gui/CanvasStream.hh>

#include <Text/TextLayout.hh>

namespace mikoto::renderer {

    /** The corner of the picture an overlay is pinned to. */
    enum class OverlayCorner : core::u8 {
        eTopLeft,
        eTopRight,
        eBottomLeft,
        eBottomRight,
        eCount,
    };

    /** How one info overlay row is drawn: its font, size and colour. */
    enum class InfoOverlayRowStyle : core::u8 {
        eTitle,
        eSubtitle,
        eHeading,
        eRow,    /**< Label left, value right. */
        eNote,
        eRule,   /**< A separator line. */
    };

    /** An optional highlight for a row's value: drawn bold, in its own colour. */
    enum class InfoOverlayAccent : core::u8 {
        eNone,
        eCpuBound,   /**< Blue. */
        eGpuBound,   /**< Green. */
    };

    /** The accents' colours, light enough for the overlay's dark panel and the editor's. */
    inline constexpr core::float4 kInfoCpuBoundColor{ .45f, .68f, 1.0f, 1.0f };// Light blue.
    inline constexpr core::float4 kInfoGpuBoundColor{ .42f, .9f, .55f, 1.0f };// Light green.

    /** A line of the overlay in the viewport's corner. */
    struct InfoOverlayRow {
        InfoOverlayRowStyle mStyle{};
        eastl::string mLabel{};
        eastl::string mValue{};
        InfoOverlayAccent mAccent{ InfoOverlayAccent::eNone };
    };

    /** How much the GPU overlay tells. */
    enum class GpuOverlayDetail : core::u8 {
        eOff,
        eTime,   /**< The frame against its budget, and the last frames. */
        eGroups, /**< And what each step of the pipeline costs. */
        ePasses, /**< And their costliest passes. */
        eCount,
    };

    /**
     * Panels of text over the finished picture: what the renderer is doing, and what the frame
     * costs on the graphics card. Drawn by the renderer, so they also work in built games and
     * are part of captured pictures if they should be.
     */
    class OverlayModule {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Overlays" };

        explicit OverlayModule( rhi::RenderResolution resolution );

        auto SetInfo( bool isShown, OverlayCorner corner ) -> void;
        auto SetGpu( GpuOverlayDetail detail, OverlayCorner corner ) -> void;

        /** Width over height of the viewport the image is shown in, which may differ from the
         * render target's: the panels lay out in that shape so they are not stretched. */
        auto SetDisplayAspect( core::f32 aspect ) -> void;

        /** Registered only while a panel is shown ( RenderGraphKey::mOverlays ): its upload follows every other pass. */
        auto RegisterPasses( FrameGraph &graph ) -> void;

        /** The info overlay's rows for a graph's last frame. */
        MKT_NODISCARD auto BuildInfoRows( const FrameGraph &graph ) const -> eastl::vector<InfoOverlayRow>;

    private:
        // [Internal types]
        enum class Font : core::u8 {
            eBody,
            eHeading,
            eCount,
        };

        struct TextStyle {
            Font mFont{ Font::eBody };
            core::f32 mSize{};
            core::float4 mColor{};
        };

        struct TextRun {
            text::TextLayout mLayout{};
            TextStyle mStyle{};
            core::float2 mOrigin{};
            bool mIsRight{}; /**< Ends at the content's right side. */
        };

        struct Box {
            core::float2 mOrigin{};
            core::float2 mSize{};
            core::float4 mColor{};
            core::f32 mRounding{};
        };

        /** A panel as last laid out, in pixels from its content's top left. */
        struct Panel {
            OverlayCorner mCorner{ OverlayCorner::eBottomRight };
            bool mIsShown{};

            eastl::vector<TextRun> mText{};
            eastl::vector<Box> mBoxes{};
            core::float2 mSize{};
        };

        /** The groups of a queue in the order they are shown. */
        using GroupOrder = eastl::vector<eastl::string_view>;

    private:
        // [Internal usage]
        auto LoadFonts() -> bool;
        auto Gather( TransferContext &context, const FrameGraph &graph ) -> void;
        auto DrawPanel( TransferContext &context, const Panel &panel, core::float2 origin, core::float2 screen, core::f32 scale ) -> void;

        auto LayoutInfo( const FrameGraph &graph, core::f32 scale ) -> void;
        auto LayoutGpu( core::f32 scale ) -> void;

        /** The last frames as bars, with a line at the budget. Returns the row below. */
        auto LayoutHistory( const GpuProfiler &profiler, core::f64 budget, core::f32 top, core::f32 scale ) -> core::f32;

        /** A queue's costliest groups. Returns the row below. */
        auto LayoutGroups( const GpuProfileSummary &summary, GpuQueue queue, core::f32 top, core::f32 scale ) -> core::f32;

        /** Adds a line of text to a panel; returns its width. */
        auto AddText( Panel &panel, const eastl::string &contents, const TextStyle &style, core::float2 origin, core::f32 scale, bool isRight = false ) -> core::f32;

        MKT_NODISCARD auto GetLineHeight( const TextStyle &style, core::f32 scale ) const -> core::f32;

        /** Costliest first, but a group only changes its place when it is clearly larger, or the list would jump. */
        static auto UpdateOrder( const GpuProfileSummary &summary, GpuQueue queue, GroupOrder &order ) -> void;

    private:
        static constexpr core::usize kMaximumQuads{ 8192 };

        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };
        core::f32 mDisplayAspect{}; /**< Zero: the render target's own. */

        Panel mInfo{};
        Panel mGpu{ .mCorner = OverlayCorner::eBottomLeft };
        GpuOverlayDetail mGpuDetail{ GpuOverlayDetail::eOff };
        eastl::array<GroupOrder, kGpuQueueCount> mGroupOrder{};

        // When the panels were laid out, and for what size.
        std::chrono::steady_clock::time_point mTime{};
        core::f32 mScale{};
        bool mIsLaidOut{};

        eastl::array<FontHandle, static_cast<core::usize>( Font::eCount )> mFonts{};
        CanvasStream mStream{ kMaximumQuads };
        FGTextureHandle mBackdrop{}; /**< The tone-mapped scene the frosted panels blur. */
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_OVERLAY_MODULE_HH
