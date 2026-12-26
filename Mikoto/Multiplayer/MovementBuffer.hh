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


#ifndef MIKOTO_MULTIPLAYER_MOVEMENT_BUFFER_HH
#define MIKOTO_MULTIPLAYER_MOVEMENT_BUFFER_HH

#include <EASTL/deque.h>
#include <EASTL/optional.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::multiplayer {

    /** Where an actor is and how it is turned. */
    struct Movement {
        core::double3 mPosition{};
        core::quat mRotation{ 1.0f, 0.0f, 0.0f, 0.0f };
    };

    /** Where an actor was at some ticks, to see it at any time in between. */
    class MovementBuffer final {
    public:
        explicit MovementBuffer() = default;

        /** @param usualGap Ticks between two states of something that keeps moving. After a longer break it had been standing. */
        auto Add( core::f64 tick, const Movement &movement, core::f64 usualGap ) -> void;

        auto Clear() -> void;

        /** Between the two states around @p tick; the first or the last one outside of them. A jump isn't walked. */
        MKT_NODISCARD auto Sample( core::f64 tick ) const -> eastl::optional<Movement>;

        MKT_NODISCARD auto GetLatest() const -> eastl::optional<Movement>;

    private:
        // [Internal types]
        struct State {
            core::f64 mTick{};
            Movement mMovement{};
        };

    private:
        eastl::deque<State> mStates{};
    };

}// namespace mikoto::multiplayer

#endif// MIKOTO_MULTIPLAYER_MOVEMENT_BUFFER_HH
