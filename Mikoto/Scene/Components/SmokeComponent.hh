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


#ifndef MIKOTO_SCENE_COMPONENTS_SMOKE_COMPONENT_HH
#define MIKOTO_SCENE_COMPONENTS_SMOKE_COMPONENT_HH

#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::scene {

    inline constexpr core::usize kMaxSmokeSources{ 16 };
    inline constexpr core::f32 kMinSmokeVoxelSize{ 0.01f };
    inline constexpr core::u32 kMaxSmokeIterations{ 40 };

    /** Where a smoke's movement comes from. */
    enum class SmokeMode : core::u8 {
        eSimulated, /**< worked out while the game runs: wind, moving things and scripts change it */
        eClip,      /**< played from a file ( asset::SmokeClip ) */
    };

    /** Blows smoke into the box. */
    struct SmokeSource {
        core::float3 mPosition{}; /**< in metres from the middle of the box, along its axes */
        core::f32 mRadius{ 0.4f };
        core::float3 mVelocity{ 0.0f, 1.0f, 0.0f }; /**< metres per second */
        core::f32 mSpread{};           /**< speed away from its middle: explosions */
        core::f32 mDensity{ 0.8f };    /**< 0 to 1; 0 only pushes what is there */
        core::f32 mHeat{ 1.0f };       /**< 0 to 1: hot smoke rises, and glows with fire */
        core::f32 mUnevenness{ 0.3f }; /**< 0 to 1 */

        MKT_NODISCARD auto operator==( const SmokeSource & ) const -> bool = default;
    };

    /** A source that a script added for a while. */
    struct SmokeBurst {
        SmokeSource mSource{};
        core::f32 mSeconds{}; /**< left */

        MKT_NODISCARD auto operator==( const SmokeBurst & ) const -> bool = default;
    };

    /** What smoke looks like. */
    struct SmokeLook {
        core::float3 mColor{ 0.75f }; /**< the share of light it scatters instead of swallowing it */
        core::f32 mDensity{ 6.0f };   /**< how much light the densest smoke takes per metre: 6 hides what is half a metre behind */
        core::f32 mAnisotropy{ 0.3f }; /**< -0.9 to 0.9; above 0 it is brighter towards the light */
        core::f32 mFire{};            /**< how bright the hottest smoke glows; 0 for smoke without fire */
        bool mCastsShadows{ true };
        bool mReceivesShadows{ true };

        MKT_NODISCARD auto operator==( const SmokeLook & ) const -> bool = default;
    };

    /** How smoke moves by itself. */
    struct SmokeMotion {
        core::f32 mLift{ 4.0f };       /**< how fast the hottest smoke speeds up, in m/s^2 */
        core::f32 mSwirl{ 0.3f };      /**< gives back the small swirls that the voxels blur */
        core::f32 mTurbulence{ 1.0f }; /**< a push that changes over time and place, in m/s^2 */
        core::f32 mWind{ 1.0f };       /**< how fast the world's wind takes hold of it, per second */
        core::f32 mCooling{ 0.4f };    /**< the share of its heat it loses per second */
        core::f32 mFading{ 0.05f };    /**< the share of itself it loses per second */
        core::u32 mIterations{ 8 };    /**< more keep its volume better and cost time */

        MKT_NODISCARD auto operator==( const SmokeMotion & ) const -> bool = default;
    };

    /**
     * Smoke, steam, dust or fire in a box: simulated on the graphics card, or played from a clip that was simulated
     * elsewhere. It has light and shadow like fog, but much finer: use it for what one can walk up to.
     */
    struct SmokeComponent {
        SmokeMode mMode{ SmokeMode::eSimulated };
        SmokeLook mLook{};

        // A simulation.
        core::float3 mSize{ 6.4f, 12.8f, 6.4f }; /**< metres; the actor's scale applies */
        core::f32 mVoxelSize{ 0.1f };           /**< metres; larger ones are used where the box would have too many */
        SmokeMotion mMotion{};
        eastl::vector<SmokeSource> mSources{ SmokeSource{ .mPosition = { 0.0f, -5.4f, 0.0f } } };

        // A clip. Its box comes from the file.
        filesystem::Path mClip{};
        core::f32 mSpeed{ 1.0f };
        bool mIsLooping{ true };

        // Runtime only.
        eastl::vector<SmokeBurst> mBursts{};
        core::f64 mClipTime{};
        core::u32 mRestarts{}; /**< each one empties the simulation */
        bool mIsPaused{};

        /** Adds a source for a while; a very short one is an explosion. */
        auto Burst( const SmokeSource &source, core::f32 seconds ) -> void;

        /** Empties the simulation, or starts the clip again. */
        auto Restart() -> void;

        auto Sanitize() -> void;

        /** Settings only. */
        MKT_NODISCARD auto HasSameSettings( const SmokeComponent &other ) const -> bool;
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_SMOKE_COMPONENT_HH
