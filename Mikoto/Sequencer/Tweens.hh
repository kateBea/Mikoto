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


#ifndef MIKOTO_SEQUENCER_TWEENS_HH
#define MIKOTO_SEQUENCER_TWEENS_HH

#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <glm/ext/vector_double4.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Scripting/Api/AnimatableProperties.hh>

namespace mikoto::scene {
    class Actor;
    class World;
}// namespace mikoto::scene

namespace mikoto::sequencer {

    /** How a tween goes from its start to its end. */
    enum class TweenEase : core::u8 {
        eLinear,
        eIn,    /**< starts slowly */
        eOut,   /**< ends slowly */
        eInOut, /**< both */
        eBack,  /**< goes a little too far, then settles */
        eBounce,
        eElastic,
    };

    /** 0 at the start and 1 at the end of a tween, @p share of the way through its time. */
    MKT_NODISCARD auto Ease( TweenEase ease, core::f32 share ) -> core::f32;

    /** What a tween moves. */
    enum class TweenTarget : core::u8 {
        ePosition,
        eRotation,
        eScale,
        eProperty,
    };

    /** Positions, scales and channels as they are; a rotation as a quaternion's x, y, z and w. */
    using TweenValue = glm::dvec4;

    /** A value on its way to another, from what it is when the tween starts. */
    struct Tween {
        core::u64 mActor{};
        TweenTarget mTarget{};
        const scripting::api::AnimatableProperty *mProperty{};
        TweenValue mTo{};
        core::f32 mSeconds{};
        TweenEase mEase{};
    };

    /** The values of a world that scripts have sent on their way ( Tween.Move, Tween.Property ). */
    class Tweens final {
    public:
        /** A number for it, never 0. It replaces another one of the same value. */
        auto Start( const Tween &tween ) -> core::u32;

        auto Stop( core::u32 id ) -> void;
        auto StopActor( core::u64 actor ) -> void;
        auto Update( scene::World &world, core::f32 seconds ) -> void;
        auto Clear() -> void;

        MKT_NODISCARD auto IsRunning( core::u32 id ) const -> bool;

    private:
        // [Internal types]
        struct Running {
            core::u32 mID{};
            Tween mTween{};
            TweenValue mFrom{};
            core::f32 mElapsed{};
            bool mStarted{};
        };

    private:
        eastl::vector<Running> mRunning{};
        core::u32 mNextID{ 1 };
    };

}// namespace mikoto::sequencer

#endif// MIKOTO_SEQUENCER_TWEENS_HH
