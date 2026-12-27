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

#include <EASTL/hash_map.h>
#include <EASTL/optional.h>
#include <EASTL/unique_ptr.h>

#include <Core/Core.hh>
#include <Core/ReferenceCounted.hh>
#include <Core/Types.hh>

#include <Renderer/ForwardRenderer/Passes/GeometryScene.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/RayTracingModule.hh>
#include <Renderer/ForwardRenderer/Passes/WaterSimulationModule.hh>
#include <Renderer/Core/WorldRenderExtension.hh>
#include <Renderer/Core/WorldRenderGraph.hh>
#include <Renderer/Hair/HairWorld.hh>
#include <Renderer/ReflectionProbes/ReflectionCaptureViews.hh>
#include <Renderer/ReflectionProbes/ReflectionProbeWorld.hh>
#include <Renderer/Water/WaterWorld.hh>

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

        /** After the world's origin moved: world-space caches that do not follow
         * transforms are rebuilt once, whichever view sees the new revision first.
         */
        auto SynchronizeOrigin( core::u64 revision ) -> void;

        /** Shuts the capture views down while the world isn't updated ( the editor's world during
         * Play ); they come back on the next capture. */
        auto ReleaseReflectionCaptureViews() -> void;

        /** Retrieves mutable world preparation data; used only on the render thread.
         *
         * @return Persistent geometry slots, arenas and deformation storage.
         */
        MKT_NODISCARD auto GetGeometry() -> GeometryWorld &;

        MKT_NODISCARD auto GetGeometry() const -> const GeometryWorld &;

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

        /** The ocean FFT simulation shared by every view of this world, created on first use. */
        MKT_NODISCARD auto GetWater() -> WaterWorld &;

        /** A feature module's state for this world ( IWorldRenderExtension ), made with
         * T( *this ) on first use. */
        template<typename T>
        MKT_NODISCARD auto GetExtension() -> T & {
            auto &extension{ mExtensions[&T::kExtensionKey] };

            if ( !extension ) {
                extension = eastl::make_unique<T>( *this );
            }

            return static_cast<T &>( *extension );
        }

        /** The extension of type T, or null before its first use. */
        template<typename T>
        MKT_NODISCARD auto FindExtension() -> T * {
            const auto found{ mExtensions.find( &T::kExtensionKey ) };
            return found != mExtensions.end() ? static_cast<T *>( found->second.get() ) : nullptr;
        }

        /** Strand hair, created when the scene first has a groom. */
        MKT_NODISCARD auto GetHair() -> HairWorld &;

        /** Strand hair, or null before the scene had a groom. */
        MKT_NODISCARD auto FindHair() -> HairWorld *;

        /** The reflection probe cubes, created when a probe is first captured. */
        MKT_NODISCARD auto GetReflectionProbes() -> ReflectionProbeWorld &;

        /** The reflection probe cubes, or null before the first capture. */
        MKT_NODISCARD auto FindReflectionProbes() -> ReflectionProbeWorld *;

        /** The scene renderers that capture this world's probe faces, created on first use. */
        MKT_NODISCARD auto GetReflectionCaptureViews() -> ReflectionCaptureViews &;

        /** The exposure the world was last shown with ( SceneRenderer ), 0 before that. Reflections are captured for it. */
        auto SetExposure( core::f32 exposure ) -> void { mExposure = exposure; }
        MKT_NODISCARD auto GetExposure() const -> core::f32 { return mExposure; }

        /** The world's own frame graph, run once a frame before its views. */
        MKT_NODISCARD auto GetRenderGraph() -> WorldRenderGraph & { return mGraph; }

        ~WorldRenderState() override;

    private:
        // Data every world has.
        eastl::unique_ptr<WaterWorld> mWater{};
        WorldLightData mLights{};
        GeometryWorld mGeometry{};
        WorldRenderGraph mGraph{};

        // Data of features the world uses.
        eastl::optional<WorldRayTracingData> mRayTracing{};
        eastl::hash_map<const void *, eastl::unique_ptr<IWorldRenderExtension>> mExtensions{};
        eastl::unique_ptr<HairWorld> mHair{};
        eastl::unique_ptr<ReflectionProbeWorld> mReflectionProbes{};
        eastl::unique_ptr<ReflectionCaptureViews> mReflectionCaptureViews{};

        core::u64 mOriginRevision{};
        core::f32 mExposure{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_WORLD_RENDER_STATE_HH
