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


#ifndef MIKOTO_MULTIPLAYER_HIT_HISTORY_HH
#define MIKOTO_MULTIPLAYER_HIT_HISTORY_HH

#include <EASTL/deque.h>
#include <EASTL/optional.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Multiplayer/MovementBuffer.hh>
#include <Multiplayer/NetworkTypes.hh>

namespace mikoto::scene {
    class Actor;
    class World;
}

namespace mikoto::multiplayer {

    /** A shot. */
    struct HitQuery {
        core::double3 mOrigin{};
        core::float3 mDirection{}; /**< as long as it reaches */
        core::u64 mIgnored{};      /**< an actor it goes through, such as the one who shoots */
        core::u32 mLayers{ ~0u };

        /** When it was: everybody else is put back to where they were. Nothing for now. */
        eastl::optional<core::f64> mTick{};
    };

    struct Hit {
        core::u64 mActor{};
        core::double3 mPosition{};
        core::float3 mNormal{};
        core::f32 mFraction{};
    };

    /** Where things were in the last moments, for shots at what a player sees: that is always a little old.
     * https://developer.valvesoftware.com/wiki/Lag_Compensation
     */
    class HitHistory final {
    public:
        explicit HitHistory( scene::World &world );

        auto Reset() -> void;

        /** Remembers where the characters and the moving bodies of the game's actors are. */
        auto Record( Tick tick ) -> void;

        /** The first thing the ray meets: bodies, and characters by their capsules. */
        MKT_NODISCARD auto Cast( const HitQuery &query ) -> eastl::optional<Hit>;

    private:
        // [Internal types]
        struct Place {
            core::u64 mActor{};
            Movement mMovement{};
        };

        struct Moment {
            Tick mTick{};
            eastl::vector<Place> mPlaces{};
        };

    private:
        // [Internal usage]
        MKT_NODISCARD auto FindMovement( core::u64 actor, core::f64 tick ) const -> eastl::optional<Movement>;
        MKT_NODISCARD auto CastBodies( const HitQuery &query ) const -> eastl::optional<Hit>;
        MKT_NODISCARD auto CastCharacters( const HitQuery &query ) const -> eastl::optional<Hit>;

    private:
        scene::World &mWorld;
        eastl::deque<Moment> mMoments{};
    };

}// namespace mikoto::multiplayer

#endif// MIKOTO_MULTIPLAYER_HIT_HISTORY_HH
