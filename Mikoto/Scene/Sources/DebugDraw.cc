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

#include <EASTL/algorithm.h>

#include <Core/Profiler.hh>

#include <Scene/DebugDraw.hh>

namespace mikoto::scene {

    auto DebugDrawList::AddLine( const core::float3 &from, const core::float3 &to, const core::float4 &color, const core::f32 duration, const core::f64 now,
        const core::u64 frame ) -> void {
        if ( mLines.size() >= kMaxLines ) {
            return;
        }

        const bool timed{ duration > 0.0f };

        mLines.push_back( DebugDrawLine{
            .mColor = color,
            .mFrom = from,
            .mTo = to,
            .mExpiry = timed ? now + core::f64{ duration } : now,
            .mFrame = frame,
            .mTimed = timed,
        } );
    }

    auto DebugDrawList::Expire( const core::f64 now, const core::u64 frame ) -> void {
        MKT_BEGIN_PROFILER();
        const auto expired{ [now, frame]( const DebugDrawLine &line ) {
            return line.mTimed ? line.mExpiry <= now : line.mFrame < frame;
        } };

        mLines.erase( eastl::remove_if( mLines.begin(), mLines.end(), expired ), mLines.end() );
    }

    auto DebugDrawList::Clear() -> void {
        mLines.clear();
    }

    auto DebugDrawList::GetLines() const -> eastl::span<const DebugDrawLine> {
        return mLines;
    }
}// namespace mikoto::scene
