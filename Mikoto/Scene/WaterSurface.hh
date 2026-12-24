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

#ifndef MIKOTO_SCENE_WATER_SURFACE_HH
#define MIKOTO_SCENE_WATER_SURFACE_HH

#include <mutex>

#include <EASTL/fixed_vector.h>
#include <EASTL/hash_map.h>
#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/vector.h>

#include <entt/entt.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scene {
    class World;
    class WaterSimulationComponent;

    /** The water's surface at a point. */
    struct WaterSurfaceSample {
        core::float3 mPoint{}; /**< On the surface, straight above or below the query. */
        core::float3 mNormal{ 0.0f, 1.0f, 0.0f };
        core::float3 mFlow{}; /**< Metres per second: a river's current. */
        core::f32 mFoam{};   /**< 0 to 1. */
    };

    /** FFT water displacement and foam read back from the GPU for one water entity ( renderer → physics ).
     * Each cascade is a periodic grid of local displacements ( x, height, z ) over a square patch;
     * the surface at rest position p is p plus the sum of every cascade sampled at p / length.
     */
    struct WaterFftSnapshot {
        static constexpr core::u32 kMaxCascades{ 4 };

        /** A size of waves. Several sizes add up to the sea. */
        struct Cascade {
            core::f32 mInverseLength{}; /**< 1 / patch length, in the water's local units. */
        };

        core::f64 mTime{};                   /**< Ocean time the displacement belongs to. */
        core::u32 mResolution{};             /**< Samples per side of every cascade grid. */
        core::f32 mTexelOffset{};            /**< Grid origin shift of a filtered level, in samples. */
        eastl::fixed_vector<Cascade, kMaxCascades, false> mCascades{};
        eastl::vector<core::float4> mDisplacement{}; /**< Cascade-major, then row-major samples; foam in w. */
    };

    /** The latest FFT snapshots of a world, keyed by water entity. The renderer publishes from
     * its readback ( any thread ) and physics reads while it steps, so access is locked.
     */
    class WaterSurfaceSnapshots {
    public:
        /** Replaces the entity's snapshot. Const: a cache the renderer fills behind a const world. */
        auto Publish( entt::entity entity, eastl::shared_ptr<const WaterFftSnapshot> snapshot ) const -> void;

        auto Clear() const -> void;

        /** The entity's latest snapshot, or null before the first readback. */
        MKT_NODISCARD auto Find( entt::entity entity ) const -> eastl::shared_ptr<const WaterFftSnapshot>;

    private:
        mutable std::mutex mMutex{};
        mutable eastl::hash_map<entt::entity, eastl::shared_ptr<const WaterFftSnapshot>> mSnapshots{};
    };

    /** The simulated water surface at a world position, for physics and gameplay.
     *
     * Sum-of-sines and Gerstner water are evaluated exactly as the renderer does
     * ( EvaluateWater in base/Water_Helpers.slang; keep both in sync ). FFT water samples the
     * renderer's read-back displacement the way GetWaterFftDisplacement does; it is a few
     * frames old. Choppy and Gerstner waves move the surface sideways, so the rest position
     * under the query is found by fixed-point steps.
     *
     * @param world The water entity's world transform; its local XZ is the water plane.
     * @param fft The entity's FFT snapshot; FFT water without one returns nullopt ( use the plane ).
     */
    MKT_NODISCARD auto SampleWaterSurface( const WaterSimulationComponent &simulation, const core::float4x4 &world,
        const core::float3 &position, const WaterFftSnapshot *fft = nullptr ) -> eastl::optional<WaterSurfaceSample>;

    /** The surface of one water, whatever it is: a simulated plane, a still one or a river.
     * @return Nothing where @p position isn't above or below this water.
     */
    MKT_NODISCARD auto SampleWater( const World &world, entt::entity water, const core::float3 &position ) -> eastl::optional<WaterSurfaceSample>;

    /** The same for the water nearest to @p position's height; nothing in a dry area. */
    MKT_NODISCARD auto SampleWater( const World &world, const core::float3 &position, entt::entity body = entt::null ) -> eastl::optional<WaterSurfaceSample>;
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_WATER_SURFACE_HH
