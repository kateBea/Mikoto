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

#ifndef MIKOTO_RENDERER_DENOISING_FRAME_DENOISER_HH
#define MIKOTO_RENDERER_DENOISING_FRAME_DENOISER_HH

#include <EASTL/string.h>

#include <Core/Types.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Denoising/Denoiser.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}

namespace mikoto::renderer {
    class RayTracingModule;

    /** The images a denoiser works on. Every denoiser of a view gets the same ones. */
    struct DenoiserFrame {
        DenoiserSignals mSignals{};
        DenoiserGuides mGuides{};

        /** The mean of the noisy picture since the view last changed; empty when no denoiser asks for it. */
        FGTextureHandle mAccumulated{};

        /** Where light changed, a pixel per kLightProbeBlock pixels; empty without ray queries. */
        FGTextureHandle mLightChange{};

        core::uint2 mInputSize{};
        core::uint2 mOutputSize{};
        bool mIsPathTracing{};
    };

    /** What changes from frame to frame. */
    struct DenoiserView {
        const scene::World *mWorld{};
        const scene::Camera *mCamera{};
        const RayTracingModule *mRays{};

        /** What light is multiplied by before tone mapping. */
        core::f32 mExposure{ 1.0f };
        /** Where the raster picture lies on the film, in pixels. */
        core::float2 mFilmShift{};
        /** This frame's share of mAccumulated. */
        core::f32 mAccumulationWeight{ 1.0f };
        /** Whether the denoiser of still pictures is wanted. */
        bool mFiltersStillPicture{};
    };

    /** Turns a noisy frame into a clean one. */
    class IFrameDenoiser {
    public:
        /** Adds the denoiser's images and passes to the graph. */
        virtual auto Initialize( FrameGraph &graph, rhi::IGpuDevice &device, const DenoiserFrame &frame ) -> void = 0;
        virtual auto Shutdown() -> void = 0;

        virtual auto SetSettings( const DenoiserSettings &settings ) -> void = 0;
        virtual auto Prepare( const DenoiserView &view ) -> void = 0;

        /** The clean picture. Passes recorded after the denoiser may read it when HasOutput says so. */
        MKT_NODISCARD virtual auto GetOutput() const -> FGTextureHandle = 0;
        MKT_NODISCARD virtual auto HasOutput() const -> bool = 0;
        MKT_NODISCARD virtual auto GetError() const -> const eastl::string & = 0;

        virtual ~IFrameDenoiser() = default;
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_DENOISING_FRAME_DENOISER_HH
