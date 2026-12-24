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

#ifndef MIKOTO_RENDERER_RAY_TRACING_OPACITY_MICROMAP_BAKER_HH
#define MIKOTO_RENDERER_RAY_TRACING_OPACITY_MICROMAP_BAKER_HH

#include <EASTL/array.h>
#include <EASTL/optional.h>
#include <EASTL/span.h>

#include <Core/Types.hh>

#include <Assets/Image.hh>
#include <Renderer/Rhi/AccelerationStructure.hh>

namespace mikoto::renderer {

    /**
     * What decides an alpha-tested surface's coverage in the path tracer ( IntersectSurface in
     * PathTracing_Surface ): geometry_opacity times the base colour's alpha and the vertex colour's,
     * rejected below the cutoff ( mask ) or stochastically ( blend ).
     */
    struct OpacityMicromapInputs {
        // The triangles.
        eastl::span<const core::float2> mUvs{};   /**< Per vertex: the base colour's UV set, untransformed. */
        eastl::span<const core::float4> mColors{}; /**< Per vertex: alpha scales coverage. Empty: one. */
        eastl::span<const core::u32> mIndices{};  /**< Triangles, in the bottom level's order. */

        // The alpha to test.
        const asset::Image *mImage{};             /**< The base colour's image ( mip zero ); null: untextured. */
        core::float4 mUvTransform{ 1.0f, 1.0f, 0.0f, 0.0f }; /**< The material's: uv * xy + zw. */
        eastl::array<core::float4, 2> mTextureTransform{ core::float4{ 1.0f, 0.0f, 0.0f, 0.0f }, core::float4{ 0.0f, 1.0f, 0.0f, 0.0f } };

        core::f32 mOpacity{ 1.0f };
        core::f32 mCutoff{};
        bool mBlend{}; /**< Blend rejects only where coverage is zero; mask below the cutoff. */
    };

    /**
     * A two-state micromap that marks transparent only the micro-triangles no hit can be
     * accepted on: every texel a bilinear lookup inside them could read, widened by a margin for
     * the coarser mips ray cones sample, stays rejected. Everything else is opaque, as the
     * triangle was without a micromap, so the image does not change; traversal only skips the
     * transparent parts instead of retracing them.
     *
     * Micro-triangles follow the bird curve of VK_EXT_opacity_micromap and DXR 1.2. Empty when no
     * triangle has a transparent part, or the image cannot be read on the CPU.
     */
    MKT_NODISCARD auto BakeOpacityMicromap( const OpacityMicromapInputs &inputs ) -> eastl::optional<rhi::OpacityMicromapCreateDescription>;

}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_RAY_TRACING_OPACITY_MICROMAP_BAKER_HH
