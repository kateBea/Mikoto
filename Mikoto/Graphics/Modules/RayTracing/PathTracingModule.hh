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

#ifndef MIKOTO_GRAPHICS_PATH_TRACING_MODULE_HH
#define MIKOTO_GRAPHICS_PATH_TRACING_MODULE_HH

#include <EASTL/fixed_vector.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <FrameGraph/FrameGraph.hh>

#include <Graphics/Modules/RayTracing/Denoiser.hh>
#include <Graphics/Modules/RayTracing/RayTracing.hh>
#include <Graphics/Modules/RayTracing/RayTracingModule.hh>

// https://microsoft.github.io/DirectX-Specs/d3d/Raytracing.html
// https://developer.nvidia.com/rtx/raytracing/dxr/dx12-raytracing-tutorial-part-1

// https://docs.vulkan.org/tutorial/latest/courses/18_Ray_tracing/00_Overview.html
// https://github.com/KhronosGroup/Vulkan-Tutorial/blob/main/attachments/38_ray_tracing.cpp

namespace mikoto::graphics {

    class TemporalModule;
    struct ViewFrame;

    // =================================================
    // Denoising
    // =================================================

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

        auto RegisterPasses( FrameGraph &graph, rhi::IGpuDevice &device, bool pathTracing ) -> void;
        auto Prepare( const ViewFrame &frame, const TemporalModule &temporal, const RayTracingModule &rays ) -> void;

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

    // =================================================
    // Path tracing
    // =================================================

    /** The path tracer's picture in the graph. */
    struct PathTracingInfo {
        FGTextureHandle mOutput{};
        FGTextureHandle mSceneColor{};
        FGPipelineHandle mSceneComposite{};
        FGSamplerHandle mSceneSampler{};
    };

    /** Draws a view by tracing paths, gathering samples while nothing moves. */
    class PathTracingModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Ray tracing" };

        explicit PathTracingModule( rhi::RenderResolution resolution = rhi::RenderResolution::e1080P );
        explicit PathTracingModule( core::uint2 dimensions );

        auto Prepare( const ViewFrame &frame, const TemporalModule &temporal, const RayTracingSurroundings &surroundings ) -> void;

        /**
         * A viewport-sized HDR copy isolates hybrid overlays from transport and
         * denoiser history, including when DLSS traces at a smaller input size.
         */
        auto RegisterSceneComposite( FrameGraph &graph, FGTextureHandle source, rhi::RenderResolution viewportResolution ) -> void;

        auto ResetAccumulation() -> void;

        /** Exposes the transport module for explicit upload/build/trace/history registration. */
        MKT_NODISCARD auto GetRayTracingModule() -> RayTracingModule&;

        MKT_NODISCARD auto IsReady() const -> bool;
        MKT_NODISCARD auto GetSampleCount() const -> core::u32;
        MKT_NODISCARD auto GetError() const -> const eastl::string&;

    private:
        RayTracingModule mRayTracing{};
    };

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_PATH_TRACING_MODULE_HH
