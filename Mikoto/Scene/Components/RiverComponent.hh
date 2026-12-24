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

#ifndef MIKOTO_SCENE_COMPONENTS_RIVER_COMPONENT_HH
#define MIKOTO_SCENE_COMPONENTS_RIVER_COMPONENT_HH

#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/ReferenceCounted.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Scene/Components/SplineComponent.hh>

namespace mikoto::scene {
    class World;

    /**
     * How a river really flows, from the simulation the editor bakes ( RiverBake ): one record per place
     * on a grid that follows the river, rows along it and columns from its left bank to its right.
     */
    struct RiverFlow {
        static constexpr const char *kExtension{ ".mktriver" };

        core::u32 mRows{};
        core::u32 mColumns{};
        core::f32 mLength{}; /**< Metres of river the rows cover. */

        /**
         * Height over the river's own surface in metres, velocity along and across the river in
         * metres per second, foam from 0 to 1.
         */
        eastl::vector<core::float4> mCells{};

        /** @p along from 0 at the source to 1 at the end, @p across from 0 to 1. */
        MKT_NODISCARD auto Sample( core::f32 along, core::f32 across ) const -> core::float4;

        /** The flow in a file; null when there is none or it cannot be read. */
        MKT_NODISCARD static auto Load( const filesystem::Path &path ) -> eastl::shared_ptr<const RiverFlow>;
        MKT_NODISCARD static auto Save( const filesystem::Path &path, const RiverFlow &flow ) -> bool;
    };

    /** A river's width, depth and speed along its spline. */
    struct RiverSettings {
        core::f32 mWidth{ 8.0f }; /**< Metres, times the spline point's own width. */
        core::f32 mDepth{ 1.5f }; /**< Metres in the middle. */

        /**
         * Metres per second where the river is as wide as mWidth on a gentle slope. It runs faster
         * where it is narrower or steeper, as the same water passes everywhere.
         */
        core::f32 mSpeed{ 1.2f };

        core::f32 mBankFoam{ .5f };
        core::f32 mRapidsFoam{ .8f };
        core::f32 mJoinLength{ 12.0f }; /**< Metres at either end over which it turns into the water it meets. */
    };

    /**
     * Makes the actor's spline a river. The spline is the middle of the water's surface; the water's look
     * and ripples come from the actor's water components ( WaterShape::eRiver ).
     */
    class RiverComponent final : public core::RevisionTracked {
    public:
        auto SetSettings( const RiverSettings &settings ) -> void;
        /** The baked flow; an empty path goes back to the flow the settings give. */
        auto SetFlow( const filesystem::Path &path ) -> void;

        MKT_NODISCARD auto GetSettings() const -> const RiverSettings &;
        MKT_NODISCARD auto GetFlowPath() const -> const filesystem::Path &;
        MKT_NODISCARD auto GetFlow() const -> const eastl::shared_ptr<const RiverFlow> &;

    private:
        RiverSettings mSettings{};
        filesystem::Path mFlowPath{};
        eastl::shared_ptr<const RiverFlow> mFlow{};
    };

    /** One cut through the river, in the world. */
    struct RiverSection {
        core::float3 mPosition{}; /**< The middle of the surface. */
        core::float3 mAlong{ 0.0f, 0.0f, 1.0f }; /**< Downstream, unit length. */
        core::float3 mAcross{ 1.0f, 0.0f, 0.0f }; /**< Level, towards the right bank, unit length. */
        core::f32 mHalfWidth{};
        core::f32 mDepth{};
        core::f32 mSpeed{};
        core::f32 mDistance{}; /**< From the source, along the river. */
    };

    /** The river cut into sections: what its mesh, its buoyancy, scripts and the bake share. */
    class RiverCourse {
    public:
        /** Metres between two sections. */
        static constexpr core::f32 kSpacing{ 1.0f };
        /** The water reaches this much past its banks, so the ground cuts its edge. */
        static constexpr core::f32 kOverhang{ 1.25f };

        /** A place on the course: a section, and how far along it. */
        struct Place {
            RiverSection mSection{};
            core::f32 mOffset{}; /**< Metres from the middle, positive towards the right bank. */
        };

        explicit RiverCourse() = default;
        explicit RiverCourse( const SplineComponent &spline, const RiverSettings &settings, const core::float4x4 &world );

        MKT_NODISCARD auto GetSections() const -> const eastl::vector<RiverSection> &;
        MKT_NODISCARD auto GetLength() const -> core::f32;

        /** The cut through the river nearest to @p position seen from above, if it is over the water. */
        MKT_NODISCARD auto Find( const core::float3 &position ) const -> eastl::optional<Place>;

        /** The ground a river has without a terrain: a bed deepest in the middle. */
        MKT_NODISCARD static auto GetBedDepth( const RiverSection &section, core::f32 offset ) -> core::f32;

    private:
        eastl::vector<RiverSection> mSections{};
        core::float2 mLowest{};// What the river covers, seen from above.
        core::float2 mHighest{};
    };

    /** The course a river was found to have; kept by the water system. */
    struct RiverState {
        eastl::shared_ptr<const RiverCourse> mCourse{};
        core::RevisionTracked::Revision mRiverRevision{};
        core::RevisionTracked::Revision mSplineRevision{};
        core::float4x4 mWorld{ 1.0f };
    };

    auto UpdateRivers( World &world ) -> void;
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_RIVER_COMPONENT_HH
