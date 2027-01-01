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

#ifndef MIKOTO_GRAPHICS_MESH_DETAIL_HH
#define MIKOTO_GRAPHICS_MESH_DETAIL_HH

#include <mutex>

#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Graphics/Core/GeometryTypes.hh>
#include <Graphics/Core/MeshRenderData.hh>

namespace mikoto::graphics {

    class GeometryArena;

    // =================================================
    // Size in the picture
    // =================================================

    /** How large things look in a view: a length of 1 covers mPixelScale pixels at distance 1, or anywhere without perspective. */
    struct ViewScale {
        core::float4 mEye{}; /**< position and 1, or the direction of a view without perspective and 0 */
        core::f32 mPixelScale{};
    };

    MKT_NODISCARD auto GetViewScale( const GeometryCullView &view ) -> ViewScale;

    // =================================================
    // Levels of detail
    // =================================================

    /**
     * How much of the meshes that have clusters the geometry arenas hold beside them, for everything that doesn't draw
     * clusters: rays, outlines, picking, the Forward path. Each is kept from the level on that its nearest view needs,
     * which is the level those would choose anyway, so nothing looks different. Finer ones come back as a view gets closer.
     *
     * Path tracing asks for full meshes and gets them at once.
     */
    class MeshDetail final {
    public:
        /** What @p view, named by whoever draws it, needs from now until it hasn't asked for a while. */
        auto Request( const void *view, const GeometryCullView &cullView ) -> void;

        /** Looks at some of the instances each time, and exchanges meshes. @return True when it did. */
        auto Update( GeometryArena &arena, eastl::span<const GeometryInstanceRecord> instances ) -> bool;

        auto Clear() -> void;

    private:
        // [Internal types]
        struct View {
            const void *mName{};
            ViewScale mScale{};
            core::f32 mAllowedPixels{};
            core::u64 mLastSeen{};
        };

        /** A mesh as a worker hands it back. */
        struct Version {
            core::u32 mSlot{};
            core::u32 mLevel{};
            MeshRenderDataHandle mFullMesh{};
            MeshRenderDataHandle mMesh{};
        };

        /** Outlives the world while workers still build for it. */
        struct Inbox {
            std::mutex mMutex{};
            eastl::vector<Version> mVersions{};
        };

    private:
        // [Internal usage]
        auto TakeVersions( GeometryArena &arena ) -> bool;
        auto UseFullMeshes( GeometryArena &arena ) const -> bool;
        auto Measure( const GeometryArena &arena, const GeometryInstanceRecord &instance ) -> void;

        /** Every instance has been measured: which level each mesh should start from. */
        auto Choose( GeometryArena &arena ) -> bool;

    private:
        eastl::vector<View> mViews{};
        core::u64 mFrame{};

        // One look at all instances, some each frame.
        core::u32 mCursor{};
        eastl::vector<core::f32> mAllowedErrors{}; /**< per arena slot: the smallest that any instance seen so far allows, in mesh units */

        eastl::vector<core::u8> mIsBuilding{}; /**< per arena slot */
        eastl::shared_ptr<Inbox> mInbox{ eastl::make_shared<Inbox>() };
    };

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_MESH_DETAIL_HH
