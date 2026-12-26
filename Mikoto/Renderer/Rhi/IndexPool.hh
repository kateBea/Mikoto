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

#ifndef MIKOTO_RENDERER_RHI_INDEX_POOL_HH
#define MIKOTO_RENDERER_RHI_INDEX_POOL_HH

#include <EASTL/numeric_limits.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::renderer::rhi {

    /** Hands out numbers below a capacity, and takes them back. The caller brings the lock. */
    class IndexPool final {
    public:
        static constexpr core::u32 kNone{ eastl::numeric_limits<core::u32>::max() };

        explicit IndexPool( core::u32 capacity = kNone )
            : mCapacity{ capacity } {
        }

        /** @returns A free number, the last one that came back first; kNone when all are taken. */
        MKT_NODISCARD auto Allocate() -> core::u32 {
            if ( !mFree.empty() ) {
                const auto index{ mFree.back() };
                mFree.pop_back();
                return index;
            }

            return mNext < mCapacity ? mNext++ : kNone;
        }

        auto Release( const core::u32 index ) -> void {
            mFree.push_back( index );
        }

        MKT_NODISCARD auto GetCapacity() const -> core::u32 {
            return mCapacity;
        }

    private:
        core::u32 mCapacity{};
        core::u32 mNext{};// never handed out from here on
        eastl::vector<core::u32> mFree{};
    };
}

#endif// MIKOTO_RENDERER_RHI_INDEX_POOL_HH
