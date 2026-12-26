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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_DLSS_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_DLSS_MODULE_HH

#include <EASTL/string.h>

#include <EASTL/unique_ptr.h>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Denoising/Denoiser.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}

namespace mikoto::renderer {
    class OidnModule;
    class RayTracingModule;

    // Each view owns its feature and output. Transport uses input resolution;
    // editor depth, picking, overlays and display passes use viewport resolution.
    /** Runs DLSS Ray Reconstruction: denoises and scales up the path tracer's picture. */
    class DlssModule final {
    public:
        DlssModule( rhi::RenderResolution inputResolution, rhi::RenderResolution viewportResolution );
        DlssModule( core::uint2 inputSize, core::uint2 outputSize );

        auto SetSettings( const DenoiserSettings &settings ) -> void;
        auto Prepare( const scene::World *scene, const scene::Camera *camera, const RayTracingModule &rays ) -> void;
        /** With handOff, a still view hands off to it ( DenoiserSettings::mHandOffSamples ): this
         *  module accumulates RR's input, handOff filters that, and the resolve blends it in. */
        auto RegisterPasses( FrameGraph &graph, OidnModule *handOff ) -> void;

        /** Whether this frame's still view has gathered enough samples to hand off to OIDN. */
        MKT_NODISCARD auto IsHandingOff() const -> bool;

        MKT_NODISCARD auto IsActive() const -> bool;
        MKT_NODISCARD auto GetOutput() const -> FGTextureHandle;
        MKT_NODISCARD auto GetError() const -> const eastl::string &;

        ~DlssModule();

    private:
        // [Internal types]
        struct State;

    private:
        eastl::unique_ptr<State> mState{};
        const RayTracingModule *mRays{};
        DenoiserSettings mSettings{};
        core::uint2 mInputSize{};
        core::uint2 mOutputSize{};
    };
}

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_DLSS_MODULE_HH
