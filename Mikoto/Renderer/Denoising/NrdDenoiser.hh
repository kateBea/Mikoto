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

#ifndef MIKOTO_RENDERER_DENOISING_NRD_DENOISER_HH
#define MIKOTO_RENDERER_DENOISING_NRD_DENOISER_HH

#include <EASTL/unique_ptr.h>

#include <Renderer/Denoising/FrameDenoiser.hh>

namespace mikoto::renderer {
    /** NVIDIA's Real-Time Denoisers: filters diffuse and specular light apart, over time. Works on every card and API. */
    class NrdDenoiser final : public IFrameDenoiser {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Denoising" };

        NrdDenoiser();

        auto Initialize( FrameGraph &graph, rhi::IGpuDevice &device, const DenoiserFrame &frame ) -> void override;
        auto Shutdown() -> void override;

        auto SetSettings( const DenoiserSettings &settings ) -> void override;
        auto Prepare( const DenoiserView &view ) -> void override;

        MKT_NODISCARD auto GetOutput() const -> FGTextureHandle override;
        MKT_NODISCARD auto HasOutput() const -> bool override;
        MKT_NODISCARD auto GetError() const -> const eastl::string & override;

        ~NrdDenoiser() override;

    private:
        // [Internal types]
        struct State;

    private:
        // [Internal usage]
        auto CreateImages( FrameGraph &graph, const DenoiserFrame &frame ) -> void;
        auto CreatePipelines( FrameGraph &graph, rhi::IGpuDevice &device ) -> void;
        auto RegisterPack( FrameGraph &graph ) -> void;
        auto RegisterConfidence( FrameGraph &graph ) -> void;
        auto RegisterFilter( FrameGraph &graph, rhi::IGpuDevice &device ) -> void;
        auto RegisterComposite( FrameGraph &graph ) -> void;

        /** Averages the pictures of moving pixel samples, so edges come out smooth. */
        auto RegisterResolve( FrameGraph &graph ) -> void;

        /** Turns the library's dispatch list for this frame into the graph's own images. */
        auto CollectDispatches() -> void;

    private:
        eastl::unique_ptr<State> mState{};
        DenoiserSettings mSettings{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_DENOISING_NRD_DENOISER_HH
