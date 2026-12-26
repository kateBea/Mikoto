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


#ifndef MIKOTO_RENDERER_VIRTUAL_GEOMETRY_RANGE_ALLOCATOR_HH
#define MIKOTO_RENDERER_VIRTUAL_GEOMETRY_RANGE_ALLOCATOR_HH

#include <EASTL/optional.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::renderer {

    /** Hands out ranges of a table or buffer whose contents live elsewhere, in whatever unit the owner counts. */
    class RangeAllocator final {
    public:
        /** Forgets every range. */
        auto Reset( core::u32 capacity ) -> void;

        /** Adds room at the end. */
        auto Grow( core::u32 capacity ) -> void;

        auto Free( core::u32 first, core::u32 count ) -> void;

        /** The first range that is large enough. */
        MKT_NODISCARD auto Allocate( core::u32 count ) -> eastl::optional<core::u32>;

        /** As Allocate, with room added when there is none, up to @p limit. */
        MKT_NODISCARD auto AllocateGrowing( core::u32 count, core::u32 limit = ~core::u32{} ) -> eastl::optional<core::u32>;

        MKT_NODISCARD auto GetCapacity() const -> core::u32 { return mCapacity; }
        MKT_NODISCARD auto GetUsed() const -> core::u32 { return mUsed; }

    private:
        struct Range {
            core::u32 mFirst{};
            core::u32 mCount{};
        };

    private:
        eastl::vector<Range> mFree{}; /**< in order, never touching */
        core::u32 mCapacity{};
        core::u32 mUsed{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_VIRTUAL_GEOMETRY_RANGE_ALLOCATOR_HH
