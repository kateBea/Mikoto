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


#ifndef MIKOTO_RENDERER_CORE_MEMORY_SHARES_HH
#define MIKOTO_RENDERER_CORE_MEMORY_SHARES_HH

#include <EASTL/array.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::renderer {

    /** Who fills as much graphics memory as it gets. */
    enum class MemoryUser : core::u8 {
        eRayClusters,
        eTextures,
        eCount,
    };

    /**
     * Divides what is free on the graphics card. Each user has a share that it can count on. What one doesn't need of
     * its share the others may borrow, and give back when it does.
     *
     * Everything else ( render targets, meshes, other programs ) comes first: it is what the shares are left with.
     */
    class MemoryShares final {
    public:
        /** Once per frame, with what the graphics card says. Takes over what was reported since the last time. */
        auto Update( core::usize total, core::usize available ) -> void;

        /**
         * What a user holds, and what it would like to. Every frame, from every part that belongs to the user; one that
         * says nothing counts as everything else.
         */
        auto Report( MemoryUser user, core::usize held, core::usize wanted ) -> void;

        /** Whether a user may take that much more. */
        MKT_NODISCARD auto CanTake( MemoryUser user, core::usize bytes ) const -> bool;

        /** Counts what was taken since the last report. */
        auto Take( MemoryUser user, core::usize bytes ) -> void;

        /** What all parts of a user may hold together. */
        MKT_NODISCARD auto GetLimit( MemoryUser user ) const -> core::usize;
        MKT_NODISCARD auto GetHeld( MemoryUser user ) const -> core::usize;

        /** Whether less is free than should always be. */
        MKT_NODISCARD auto IsShort() const -> bool;

    private:
        // [Internal types]
        struct Use {
            core::usize mHeld{};
            core::usize mWanted{};
        };

        using Uses = eastl::array<Use, static_cast<core::usize>( MemoryUser::eCount )>;

    private:
        // [Internal usage]

        /** What a user can count on: its share, or less if it doesn't want that much. */
        MKT_NODISCARD auto GetClaim( core::usize user ) const -> core::usize;

    private:
        core::usize mTotal{};
        core::usize mAvailable{};
        Uses mUses{};
        Uses mReports{}; /**< for the next frame */
    };
}

#endif// MIKOTO_RENDERER_CORE_MEMORY_SHARES_HH
