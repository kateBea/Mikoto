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

#ifndef MIKOTO_RENDERER_WORLD_RENDER_STATE_HH
#define MIKOTO_RENDERER_WORLD_RENDER_STATE_HH

#include <EASTL/optional.h>

#include <Core/Core.hh>
#include <Core/ReferenceCounted.hh>
#include <Core/Types.hh>

#include <Renderer/ForwardRenderer/Passes/GeometryCullModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/RayTracingModule.hh>
#include <Renderer/ForwardRenderer/Passes/WaterSimulationModule.hh>

namespace mikoto::renderer {

    /** World-owned render data retained by its independently scheduled views.
     * GPU buffers are allocated on first use; access history follows their backing
     * allocation across graph-local handles. Cameras and rendered poses stay per view.
     */
    class WorldRenderState final : public core::ReferenceCounted<WorldRenderState>,
                                   public core::INonCopyable,
                                   public core::INonMoveable,
                                   public core::RevisionTracked {
    public:
        explicit WorldRenderState( const scene::World *world = nullptr );

        /** Invalidates extracted membership after an external world reset. */
        auto Invalidate() -> void;

        /** Retrieves mutable world preparation data; used only on the render thread.
         *
         * @return Persistent geometry slots, arenas and deformation storage.
         */
        MKT_NODISCARD auto GetGeometry() -> WorldGeometryData &;

        MKT_NODISCARD auto GetGeometry() const -> const WorldGeometryData &;

        /** Retrieves shared world-space light parameters before graph-local binding.
         *
         * @return Light extraction cache for the current prepared world revision.
         */
        MKT_NODISCARD auto GetLights() -> WorldLightData &;

        /** Creates the CPU tracing cache on first use; GPU storage stays lazy.
         *
         * @return Shared packing, upload and acceleration-structure caches.
         */
        MKT_NODISCARD auto GetRayTracing() -> WorldRayTracingData &;

        /** Retrieves lazily created FFT backing shared by every view of this world.
         * @return Ocean spectra, displacement and gradient storage; no view history.
         */
        MKT_NODISCARD auto GetWater() -> WorldWaterData &;

        ~WorldRenderState() override;

    private:
        eastl::optional<WorldWaterData> mWater{};
        WorldLightData mLights{};
        WorldGeometryData mGeometry{};
        eastl::optional<WorldRayTracingData> mRayTracing{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_WORLD_RENDER_STATE_HH
