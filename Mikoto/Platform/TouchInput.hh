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

#ifndef MIKOTO_PLATFORM_TOUCH_INPUT_HH
#define MIKOTO_PLATFORM_TOUCH_INPUT_HH

#include <EASTL/array.h>
#include <EASTL/bitset.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Platform/GamepadCodes.hh>

namespace mikoto::platform {

    /** What a finger did since the last frame. */
    enum class TouchPhase : core::u8 {
        eBegan,
        eMoved,
        eStationary,
        eEnded,    /**< lifted; gone in the next frame */
        eCanceled, /**< taken away by the system */
    };

    /** A finger on the screen. */
    struct Touch {
        core::u64 mFinger{}; /**< the system's number of it */
        core::i32 mId{};     /**< the smallest number that no other finger has */
        core::float2 mPosition{}; /**< in the window's pixels, from the top left */
        core::float2 mDelta{};    /**< since the last frame */
        TouchPhase mPhase{ TouchPhase::eBegan };

        MKT_NODISCARD auto IsDown() const -> bool {
            return mPhase != TouchPhase::eEnded && mPhase != TouchPhase::eCanceled;
        }
    };

    /** Something that a finger did, as the system reports it. */
    struct FingerEvent {
        enum class Kind : core::u8 {
            eDown,
            eMove,
            eUp,
            eCancel,
        };

        core::u64 mFinger{};
        Kind mKind{ Kind::eDown };
        core::float2 mPosition{};
    };

    /**
     * Turns what fingers did at any time into what they do in a frame. A tap that is shorter than a frame still begins in
     * one frame and ends in the next, so that nobody misses it.
     */
    class TouchInput final {
    public:
        /** Counts from the next Advance. */
        auto Add( const FingerEvent &event ) -> void;

        /** The next frame. */
        auto Advance() -> void;

        /** Forgets every finger. */
        auto Clear() -> void;

        /** In the order they came. */
        MKT_NODISCARD auto GetTouches() const -> eastl::span<const Touch> { return mTouches; }

    private:
        // [Internal usage]

        // False when the event has to wait for the next frame.
        MKT_NODISCARD auto Apply( const FingerEvent &event ) -> bool;

        MKT_NODISCARD auto FindFreeId() const -> core::i32;

    private:
        eastl::vector<Touch> mTouches{};
        eastl::vector<FingerEvent> mEvents{};
    };

    /** What sticks and buttons on the screen hold of a gamepad. */
    struct TouchGamepad {
        eastl::bitset<static_cast<core::usize>( GamepadButton::eCount )> mButtons{};
        eastl::array<core::f32, static_cast<core::usize>( GamepadAxis::eCount )> mAxes{}; /**< +Y down, as a gamepad's */
    };
}// namespace mikoto::platform

#endif// MIKOTO_PLATFORM_TOUCH_INPUT_HH
