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

#ifndef MIKOTO_RENDERER_REFLECTION_PROBES_REFLECTION_CAPTURE_VIEWS_HH
#define MIKOTO_RENDERER_REFLECTION_PROBES_REFLECTION_CAPTURE_VIEWS_HH

// The scene renderers that capture a world's reflection probe faces ( WorldRenderState owns them ).
// A view records once per frame ( its command lists are submitted with the frame ), so there is one
// per face size and face slot: slot 0 for time-sliced captures, slots 0 to 5 for a capture of all
// six faces in one frame. Acquire hands out each view at most once per frame. A view holds a whole
// renderer's targets, sky cubes and shadow maps, so a world that stops updating ( the editor's
// during Play ) shuts its views down until its next capture.

#include <EASTL/unique_ptr.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/Types.hh>

namespace mikoto::renderer {
    class ISceneRenderer;

    /** The scene renderers that capture probes, one per resolution, shared by every world. */
    class ReflectionCaptureViews final : public core::INonCopyable {
    public:
        ReflectionCaptureViews();

        /** Keeps @p view for @p resolution and @p slot. */
        auto Add( rhi::RenderResolution resolution, core::u32 slot, eastl::unique_ptr<ISceneRenderer> view ) -> void;

        auto Shutdown() -> void;

        /** Whether a view for @p resolution and @p slot was added. */
        MKT_NODISCARD auto Contains( rhi::RenderResolution resolution, core::u32 slot ) const -> bool;

        /** The view for @p resolution and @p slot to render with this frame; null when there is none
         * or it already rendered this frame ( another world's capture, say ). */
        MKT_NODISCARD auto Acquire( rhi::RenderResolution resolution, core::u32 slot ) -> ISceneRenderer *;

        ~ReflectionCaptureViews();

    private:
        // [Internal types]
        struct Entry {
            eastl::unique_ptr<ISceneRenderer> mView;
            core::u64 mFrame;// the render system frame it last rendered in
            bool mRendered;  // whether it rendered at all
        };

    private:
        // [Internal usage]
        MKT_NODISCARD static auto GetKey( rhi::RenderResolution resolution, core::u32 slot ) -> core::u64;

    private:
        // No `{}`: a member initializer needs the views' destructor, and ISceneRenderer is incomplete here.
        ankerl::unordered_dense::map<core::u64, Entry> mViews;
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_REFLECTION_PROBES_REFLECTION_CAPTURE_VIEWS_HH
