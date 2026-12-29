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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_DENOISER_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_DENOISER_MODULE_HH

#include <EASTL/fixed_vector.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Denoising/Denoiser.hh>
#include <Renderer/Denoising/FrameDenoiser.hh>
#include <Renderer/ForwardRenderer/Passes/RayTracingModule.hh>

namespace mikoto::renderer {
    /**
     * Cleans up a view's ray-traced picture with the denoiser its settings choose. A still view can hand over to
     * OIDN, and two denoisers can be compared: both then work on the same noisy frame.
     */
    class DenoiserModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Denoising" };

        explicit DenoiserModule( rhi::RenderResolution resolution );
        DenoiserModule( core::uint2 inputSize, core::uint2 outputSize );

        /** The backend must be a real one: ForwardRenderer resolves DenoiserBackend::eAutomatic. */
        auto SetSettings( DenoiserSettings settings ) -> void;
        /** What the view's light is multiplied by before tone mapping, for the next Prepare. */
        auto SetExposure( core::f32 exposure ) -> void;
        /** Where the raster picture lies on the film ( TemporalModule::GetFilmShift ), for the next Prepare. */
        auto SetFilmShift( core::float2 pixels ) -> void;

        auto RegisterPasses( FrameGraph &graph, rhi::IGpuDevice &device, bool pathTracing ) -> void;
        auto Prepare( const scene::World *world, const scene::Camera *camera, const RayTracingModule &rays ) -> void;

        /** Whether the last frame was denoised. */
        MKT_NODISCARD auto IsActive() const -> bool;
        MKT_NODISCARD auto GetOutput() const -> FGTextureHandle;
        MKT_NODISCARD auto GetError() const -> const eastl::string &;

        ~DenoiserModule() = default;

    private:
        // [Internal types]
        struct ActiveDenoiser {
            DenoiserBackend mBackend{};
            eastl::unique_ptr<IFrameDenoiser> mDenoiser{};
        };

    private:
        // [Internal usage]
        auto RegisterAccumulation( FrameGraph &graph ) -> void;

        /** Puts the picture together at the end: the denoiser's, the still view's, and the compared one. */
        auto RegisterCompose( FrameGraph &graph ) -> void;

        MKT_NODISCARD auto Find( DenoiserBackend backend ) const -> const IFrameDenoiser *;

        /** The picture left of the comparison's line; empty while it is not there. */
        MKT_NODISCARD auto GetComparedPicture() const -> FGTextureHandle;

    private:
        eastl::fixed_vector<ActiveDenoiser, kDenoiserBackendCount> mDenoisers{};
        DenoiserSettings mSettings{};
        DenoiserFrame mFrame{};
        DenoiserView mView{};
        FGTextureHandle mOutput{};
        core::uint2 mInputSize{};
        core::uint2 mOutputSize{};
        core::u32 mStillFrames{}; /**< since OIDN took over the still view */
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_DENOISER_MODULE_HH
