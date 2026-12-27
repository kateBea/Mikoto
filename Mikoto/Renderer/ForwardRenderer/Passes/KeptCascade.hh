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


#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_KEPT_CASCADE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_KEPT_CASCADE_HH

#include <EASTL/array.h>
#include <EASTL/fixed_vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/ForwardRenderer/Passes/GeometryScene.hh>

namespace mikoto::renderer {

    /** Texels of a square map from its first to behind its last. */
    struct ShadowArea {
        glm::ivec2 mFirst{};
        glm::ivec2 mLast{};

        MKT_NODISCARD auto IsEmpty() const -> bool;
        MKT_NODISCARD auto GetSize() const -> core::u64;
    };

    /** Where a part of the light's view lies in the texture that keeps it: the view starts at mShift, which may be outside. */
    struct ShadowPiece {
        ShadowArea mArea{};
        glm::ivec2 mShift{};
    };

    /** What a sun's cascade should cover. */
    struct CascadeFit {
        core::float4x4 mRotation{ 1.0f }; /**< the light's view, without its place */
        core::float3 mCenter{};          /**< in the world */
        core::f32 mRadius{};
        core::f32 mPadding{};            /**< meters in front of and behind the sphere */
        core::u32 mSize{};               /**< texels across */
        bool mIsNear{}; /**< right around the camera, where every step shows: it follows a turning sun at once, and finer clusters soon */
    };

    /**
     * A cascade whose map of what stands still is kept from frame to frame.
     *
     * The texture repeats like a tiled floor: a texel always holds the same place in the world as long as it is in view.
     * When the camera moves on, only the edge that has come into view is drawn, and where a caster changed, only that
     * place. What moves is drawn into a copy.
     * After M. Acton, "CSM Scrolling", SIGGRAPH 2012.
     */
    class KeptCascade final {
    public:
        static constexpr core::usize kMostAreas{ 4 };
        using Pieces = eastl::fixed_vector<ShadowPiece, 4, false>;

        /** Everything has to be drawn again. */
        auto Reset() -> void;

        /** Works out this frame's view and what of it has to be drawn.
         * @param geometry Whose changes count.
         * @param mayRefresh Whether it may be drawn anew for a sun that has turned a little, or because it is old. */
        auto Update( const CascadeFit &fit, const GeometryWorld &geometry, bool mayRefresh ) -> void;

        MKT_NODISCARD auto GetMatrix() const -> const core::float4x4 &;
        /** Areas of the light's view to draw again; none when the map still holds. */
        MKT_NODISCARD auto GetAreas() const -> const eastl::fixed_vector<ShadowArea, kMostAreas, false> &;
        /** The view of an area alone, for culling. */
        MKT_NODISCARD auto GetAreaMatrix( const ShadowArea &area ) const -> core::float4x4;
        MKT_NODISCARD auto GetPieces( const ShadowArea &area ) const -> Pieces;
        /** The texture's texel that the light's view starts at. */
        MKT_NODISCARD auto GetShift() const -> core::uint2;

        /** Texels that the view may lie beside the camera, which the fit has to leave room for. */
        MKT_NODISCARD static auto GetBorder() -> core::u32;

    private:
        // [Internal usage]
        auto AddArea( ShadowArea area ) -> void;

    private:
        CascadeFit mFit{};
        core::float4x4 mMatrix{ 1.0f };
        glm::ivec2 mOrigin{}; /**< the view's first texel, counted from the world's origin */
        core::f32 mDepthCenter{};

        bool mIsReset{ true };
        core::u64 mChangeFrame{};
        core::u64 mAge{};
        core::u64 mClusterRevision{}; /**< of the clusters it was last drawn whole with */
        eastl::fixed_vector<ShadowArea, kMostAreas, false> mAreas{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_KEPT_CASCADE_HH
