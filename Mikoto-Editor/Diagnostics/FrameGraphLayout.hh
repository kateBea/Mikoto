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

#ifndef MIKOTO_EDITOR_DIAGNOSTICS_FRAME_GRAPH_LAYOUT_HH
#define MIKOTO_EDITOR_DIAGNOSTICS_FRAME_GRAPH_LAYOUT_HH

#include <ankerl/unordered_dense.h>

#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraphSnapshot.hh>

namespace mikoto::editor {

    /** How much of a frame graph is drawn. */
    struct FrameGraphView {
        ankerl::unordered_dense::set<eastl::string> mOpenGroups{}; /**< Their passes show one by one. */
        eastl::optional<core::u32> mOnlyFor{};                     /**< Only this pass and what leads to it. */
        bool mShowsPictures{ true };
        bool mShowsBuffers{};
        bool mShowsSkipped{};
    };

    /** A pass, or all passes of a group that isn't open. Sizes and places are in font sizes. */
    struct FrameGraphBox {
        eastl::string mName{};
        bool mIsGroup{};
        eastl::vector<core::u32> mPasses{}; /**< by their place in the snapshot, in order */

        // What it makes that others read, as places in the snapshot. A box has room for the largest ones.
        eastl::vector<core::u32> mResources{};
        core::u32 mLeftOut{};
        core::f32 mPictureHeight{}; /**< Zero for a box that makes no image. */

        core::u32 mLayer{};
        core::float2 mPosition{};
        core::float2 mSize{};
    };

    /** From the box that made a resource to one that reads it. */
    struct FrameGraphLine {
        core::u32 mFrom{};
        core::u32 mTo{};
        core::u32 mResource{};
        bool mIsFromLastFrame{};
    };

    /** The boxes from left to right, each after the ones it reads from. */
    struct FrameGraphLayout {
        // In font sizes.
        static constexpr core::f32 kBoxWidth{ 14.0f };
        static constexpr core::f32 kHeadHeight{ 2.1f };
        static constexpr core::f32 kRowHeight{ 1.5f };
        static constexpr core::f32 kBoxPadding{ 0.5f };
        static constexpr core::f32 kPictureHeight{ kBoxWidth * 9.0f / 16.0f };

        eastl::vector<FrameGraphBox> mBoxes{};
        eastl::vector<FrameGraphLine> mLines{};

        MKT_NODISCARD auto FindBox( core::u32 pass ) const -> const FrameGraphBox *;

        /** The height of a resource's row in its box, from the box's upper edge; the middle of the head for one without a row. */
        MKT_NODISCARD static auto GetRow( const FrameGraphBox &box, core::u32 resource ) -> core::f32;
    };

    /** The same for a box each time the graph is laid out. A group and a pass may share a name. */
    MKT_NODISCARD auto GetBoxKey( const FrameGraphBox &box ) -> eastl::string;

    MKT_NODISCARD auto LayOutFrameGraph( const renderer::FrameGraphSnapshot &graph, const FrameGraphView &view ) -> FrameGraphLayout;

    /** The passes that this one can't do without, itself included. */
    MKT_NODISCARD auto FindSources( const renderer::FrameGraphSnapshot &graph, core::u32 pass ) -> eastl::vector<bool>;

    /** The graph as Graphviz text, with the resources that lead from one pass to the next. */
    MKT_NODISCARD auto ToDot( const renderer::FrameGraphSnapshot &graph ) -> eastl::string;
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_DIAGNOSTICS_FRAME_GRAPH_LAYOUT_HH
