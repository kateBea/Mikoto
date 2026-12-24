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

#ifndef MIKOTO_SCENE_DEBUG_DRAW_HH
#define MIKOTO_SCENE_DEBUG_DRAW_HH

#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scene {

    /** One line of a world's debug drawing, in world space. */
    struct DebugDrawLine {
        core::float4 mColor{};
        core::float3 mFrom{};
        core::float3 mTo{};
        core::f64 mExpiry{}; /**< gameplay time after which a timed line goes */
        core::u64 mFrame{}; /**< world frame an untimed line was drawn in */
        bool mTimed{};
    };

    /** Lines scripts draw while testing ( Unity's Debug.DrawLine ), kept per world and shown by
     * the editor's overlay, depth tested against the scene. A line with a duration lasts that
     * long in gameplay time ( so pausing keeps it ); a line without one lasts the frame it was
     * drawn in.
     */
    class DebugDrawList {
    public:
        /** The overlay draws at most this many; later lines are dropped until older ones expire. */
        static constexpr core::usize kMaxLines{ 64'000 };

        auto AddLine( const core::float3 &from, const core::float3 &to, const core::float4 &color, core::f32 duration, core::f64 now, core::u64 frame ) -> void;

        /** Drops timed lines whose time ran out by @p now, and untimed lines of earlier frames. */
        auto Expire( core::f64 now, core::u64 frame ) -> void;

        auto Clear() -> void;

        MKT_NODISCARD auto GetLines() const -> eastl::span<const DebugDrawLine>;

    private:
        eastl::vector<DebugDrawLine> mLines{};
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_DEBUG_DRAW_HH
