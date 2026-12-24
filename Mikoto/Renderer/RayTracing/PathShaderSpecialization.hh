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

// =================================================
// The path tracer specialized for its scene, as vk_gltf_renderer's "Optimize Shader": the
// path-tracing pipelines are built again in the background with MKT_PATH_FEATURES set to the
// features the scene uses ( kPathFeature*, PathTracing_Constants.slang ), and the code behind the
// others folds away. The graph keeps tracing with what it binds until a variant is ready; a
// variant that lacks a feature the scene starts using gives way to the universal path tracer at
// once. A variant draws the same image, so swapping one in keeps the accumulation.
// https://github.com/nvpro-samples/vk_gltf_renderer/blob/main/docs/user-guide.md
// =================================================

#ifndef MIKOTO_RENDERER_RAY_TRACING_PATH_SHADER_SPECIALIZATION_HH
#define MIKOTO_RENDERER_RAY_TRACING_PATH_SHADER_SPECIALIZATION_HH

#include <future>

#include <EASTL/fixed_vector.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraphTypes.hh>
#include <Renderer/RayTracing/RayTracing.hh>
#include <Renderer/Rhi/Pipeline.hh>

namespace mikoto::renderer {
    class FrameGraph;

    /** Which shaders run now, and how a build is going. */
    enum class PathShaderState : core::u8 {
        eUniversal,  /**< every feature compiled */
        eBuilding,   /**< the universal path tracer traces while the specialized one builds */
        eSpecialized, /**< the scene's own path tracer traces */
        eFailed,     /**< the specialized build failed; the universal path tracer traces */
    };

    /** Compiles path-tracing shaders for just the features a scene uses, in the background. */
    class PathShaderSpecialization final {
    public:
        /** Path-tracing pipelines of one view: the beauty pass and DLSS's guides. */
        static constexpr core::usize kMaxPipelines{ 2 };

        /**
         * Frames the scene's features stay the same before a variant builds, so loading or editing
         * a scene does not start a build for every step on the way.
         */
        static constexpr core::u32 kSettleFrames{ 30 };

        /** Variants kept, so switching back ( undoing an edit ) needs no new build. */
        static constexpr core::usize kMaxVariants{ 4 };

        /** The pipelines to specialize, created in @p graph; forgets the variants of earlier ones. */
        auto Attach( FrameGraph &graph, eastl::span<const FGPipelineHandle> pipelines ) -> void;

        /** Once per frame, before the graph executes. @p features are those the scene uses now. */
        auto Update( core::u32 features, bool enabled ) -> void;

        MKT_NODISCARD auto GetState() const -> PathShaderState;

    private:
        // [Internal types]
        struct Variant {
            core::u32 mFeatures{};
            eastl::fixed_vector<std::shared_future<rhi::PipelineHandle>, kMaxPipelines> mBuilds{};
            bool mFailed{};
        };

    private:
        // [Internal usage]
        auto Bind( core::u32 features, const Variant *variant ) -> void;

        MKT_NODISCARD auto IsReady( Variant &variant ) -> bool;
        MKT_NODISCARD auto FindOrBuild( core::u32 features ) -> Variant &;

    private:
        FrameGraph *mGraph{};
        eastl::fixed_vector<FGPipelineHandle, kMaxPipelines> mPipelines{};
        eastl::vector<Variant> mVariants{};

        core::u32 mBound{ kPathFeaturesAll };// the features of the pipelines bound
        core::u32 mWanted{ kPathFeaturesAll };
        core::u32 mFeatures{ kPathFeaturesAll };// the scene's, and the frames they have held
        core::u32 mSettledFrames{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_RAY_TRACING_PATH_SHADER_SPECIALIZATION_HH
