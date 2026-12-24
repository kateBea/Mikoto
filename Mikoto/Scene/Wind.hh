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

#ifndef MIKOTO_SCENE_WIND_HH
#define MIKOTO_SCENE_WIND_HH

#include <EASTL/vector.h>

#include <entt/entity/fwd.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scene {

    // Wind after Rockenbeck, "Blowing from the West: Simulating Wind in Ghost of Tsushima"
    // (GDC 2021): a prevailing flow from the directional areas, gusts as noise that travels
    // with the wind, local areas, and short-lived emitters (explosions, the player, guiding
    // wind). One field is sampled the same way on the CPU (cloth, particles, debug) and on the
    // GPU (base/Wind_Helpers.slang: grass, foliage, clouds), so both agree.

    /** Where a wind blows. */
    enum class WindAreaShape : core::u32 {
        eDirectional, /**< Everywhere: the prevailing wind. */
        eBox,
        eSphere
    };

    /** How air leaves a source. */
    enum class WindEmitterKind : core::u32 {
        eRadial,     /**< Pushes outward from its centre: blasts, footsteps. */
        eVortex,     /**< Swirls around its direction axis: dust devils, helicopters. */
        eDirectional /**< Blows along its direction inside its radius: guiding wind. */
    };

    inline constexpr core::u32 kMaxWindAreas{ 64 };
    inline constexpr core::u32 kMaxWindEmitters{ 32 };

    /** GPU record of one area. Velocity is metres per second in world space. */
    struct WindAreaData {
        core::float4x4 mWorldToLocal{ 1.0f }; /**< Area volume to the unit cube or sphere. */
        core::float4 mVelocityFalloff{};     /**< xyz velocity, w edge falloff in [0, 1]. */
        core::float4 mGusts{};               /**< Strength in [0, 1], evolution rate (Hz), size (m), turbulence (m/s). */
        core::uint4 mControl{};              /**< Shape, seed. */
    };

    /** GPU record of one emitter. */
    struct WindEmitterData {
        core::float4 mPositionRadius{};   /**< Centre (m), radius (m). */
        core::float4 mDirectionStrength{}; /**< Unit direction or axis, peak speed (m/s). */
        core::float4 mTiming{};           /**< Age (s), duration (s). */
        core::uint4 mControl{};           /**< Kind. */
    };

    /** The header the GPU buffer starts with; area records follow, then emitter records. */
    struct WindFieldHeader {
        core::f32 mTime{};
        core::u32 mAreaCount{};
        core::u32 mEmitterCount{};
        core::u32 mReserved{};
    };

    inline constexpr core::usize kWindFieldAreasOffset{ sizeof( WindFieldHeader ) };
    inline constexpr core::usize kWindFieldEmittersOffset{ kWindFieldAreasOffset + kMaxWindAreas * sizeof( WindAreaData ) };
    inline constexpr core::usize kWindFieldBytes{ kWindFieldEmittersOffset + kMaxWindEmitters * sizeof( WindEmitterData ) };

    /** A gameplay request for local wind. */
    struct WindEmitter {
        WindEmitterKind mKind{ WindEmitterKind::eRadial };
        core::float3 mPosition{};
        core::f32 mRadius{ 5.0f };
        core::float3 mDirection{ 0.0f, 1.0f, 0.0f };
        core::f32 mStrength{ 10.0f };
        core::f32 mDuration{ 1.0f };
    };

    /** The wind of one world. The world's wind system refreshes the areas from the components
     * and advances time every update; gameplay adds emitters.
     */
    class WindField {
    public:
        auto SetAreas( eastl::vector<WindAreaData> areas ) -> void;

        /** Adds an emitter; when the field is full, the oldest one is replaced. */
        auto AddEmitter( const WindEmitter &emitter ) -> void;

        /** Moves the clock to time and ages emitters by delta, dropping expired ones. */
        auto Advance( core::f32 time, core::f32 delta ) -> void;
        auto Clear() -> void;

        /** Wind velocity in metres per second at a world position, at the field's time. */
        MKT_NODISCARD auto Sample( const core::float3 &position ) const -> core::float3;

        /** Wind velocity at a world position at another time, for sub-steps between two updates
         * of the field. Emitters keep their current age.
         */
        MKT_NODISCARD auto Sample( const core::float3 &position, core::f32 time ) const -> core::float3;

        /** Whether any area or emitter blows inside the world box from boundsMin to boundsMax.
         * False means Sample is zero everywhere in it; true may include a box that only touches
         * the corner region of a tilted area.
         */
        MKT_NODISCARD auto Reaches( const core::float3 &boundsMin, const core::float3 &boundsMax ) const -> bool;

        /** The steady part of the wind: area velocities and falloff, without gusts, turbulence
         * or emitters. For things that integrate motion over long times (cloud weather drift).
         */
        MKT_NODISCARD auto SamplePrevailing( const core::float3 &position ) const -> core::float3;

        MKT_NODISCARD auto GetTime() const -> core::f32;
        MKT_NODISCARD auto GetHeader() const -> WindFieldHeader;
        MKT_NODISCARD auto GetAreas() const -> const eastl::vector<WindAreaData> &;
        MKT_NODISCARD auto GetEmitters() const -> const eastl::vector<WindEmitterData> &;

        /** True when nothing blows: no areas and no emitters. */
        MKT_NODISCARD auto IsCalm() const -> bool;

    private:
        core::f32 mTime{};
        eastl::vector<WindAreaData> mAreas{};
        eastl::vector<WindEmitterData> mEmitters{};
    };

    /** Builds area records from the enabled wind area components, ordered by actor GUID. */
    MKT_NODISCARD auto CollectWindAreas( const entt::registry &registry ) -> eastl::vector<WindAreaData>;

}// namespace mikoto::scene

#endif// MIKOTO_SCENE_WIND_HH
