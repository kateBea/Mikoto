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


#ifndef MIKOTO_RENDERER_RAY_TRACING_LIGHT_TREE_HH
#define MIKOTO_RENDERER_RAY_TRACING_LIGHT_TREE_HH

#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::renderer {

    /** A light's bounds for importance sampling ( PBRT v4 12.6.1, LightBounds ): where it is, its
     *  power phi, and the cones that bound its emission. Every point of the light emits around
     *  directions within mCosThetaO of mDirection, and each such direction spreads over a further
     *  mCosThetaE ( a diffuse surface: theta_e = pi / 2 ). */
    struct LightBounds {
        core::float3 mMinimum{};
        core::float3 mMaximum{};

        core::f32 mPhi{};

        // Cone its normals and emission stay in.
        core::float3 mDirection{ 0.0f, 0.0f, 1.0f };
        core::f32 mCosThetaO{ 1.0f };
        core::f32 mCosThetaE{ 1.0f };

        bool mTwoSided{};
    };

    /**
     * Mirrors LightTreeNode in pbrt/LightSampler.slang ( PBRT's LightBVHNode with CompactLightBounds,
     * 12.6.3 ): power, child or light, octahedral direction, quantized cone cosines and bounds.
     */
    struct LightTreeNode {
        core::f32 mPhi{};
        core::u32 mChildOrLight{};  /**< kLightTreeLeafBit | payload, or the second child's index */
        core::u32 mDirection{};     /**< octahedral, 16 bits per coordinate */
        core::u32 mCosines{};       /**< cos theta_o ( bits 0-14 ), cos theta_e ( 15-29 ), two-sided ( 30 ) */
        core::u32 mBounds[3]{};     /**< 16-bit minimum and maximum per axis, relative to the tree's bounds */
        core::u32 mPadding{};
    };

    /** Mirrors LightTreeHeader in pbrt/LightSampler.slang; the nodes follow it. */
    struct LightTreeHeader {
        core::float3 mMinimum{};
        core::u32 mNodeCount{};
        core::float3 mMaximum{};
        core::u32 mPadding{};
    };

    inline constexpr core::u32 kLightTreeLeafBit{ 1u << 31 };

    /**
     * The path tracer's leaf payloads: an emissive triangle's EmitterRecord index with this bit, a
     * point or spot light's LightRecord index without it ( pbrt/LightSampler.slang ).
     */
    inline constexpr core::u32 kLightTreeEmitterBit{ 1u << 30 };

    /** Bit trails record the child taken at each level in one bit, so a tree is at most this deep. */
    inline constexpr core::u32 kMaxLightTreeDepth{ 32 };

    /** A tree over the lights, so that a path picks those that matter where it is. */
    struct LightTree {
        LightTreeHeader mHeader{};
        eastl::vector<LightTreeNode> mNodes{};
        eastl::vector<core::u32> mBitTrails{}; /**< per input light, in input order */
    };

    /** Builds PBRT's light BVH ( BVHLightSampler, 12.6.3 ) over lights with positive power. A leaf
     *  stores the light's payload ( below kLightTreeLeafBit ). A light's bit trail holds, from the
     *  root down, a one wherever it lies under the second child. */
    MKT_NODISCARD auto BuildLightTree( eastl::span<const LightBounds> lights, eastl::span<const core::u32> payloads ) -> LightTree;

}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_RAY_TRACING_LIGHT_TREE_HH
