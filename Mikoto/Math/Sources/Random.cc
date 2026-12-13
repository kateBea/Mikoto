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

#include <Core/Profiler.hh>

#include <Math/Math.hh>
#include <Math/Random.hh>

namespace mikoto::math {

    random::Guid::Guid()
        : mId{ math::random::GetRandomUInt32() } {
    }

    random::Guid::Guid( const core::u32 id )
        : mId{ id } {
    }

    random::Guid::operator core::u32() const {
        return mId;
    }

    auto random::Guid::Recreate() -> void {
        mId = math::random::GetRandomUInt32();
    }
}// namespace mikoto::math

namespace mikoto::math::random {

}
