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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_PRESENTATION_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_PRESENTATION_MODULE_HH

#include <EASTL/vector.h>

#include <Renderer/Rhi/Types.hh>
#include <Renderer/Core/FrameGraph.hh>

namespace mikoto::renderer {

    /** Which picture a view shows. */
    enum class FinalImageType {
        eGBuffer_Color,
        eGBuffer_Emissive,
        eGBuffer_Normals,
        eGBuffer_Position,
        eWireframe,
        eDepthPrepass,
        ePBRadiance_Output,
        eTonemap_Output,
        eClusterHeatmap,
        eClusterHeatmapOverlay,
        ePostProcessBeforeToneMapping,
        ePostProcessAfterToneMapping,
        eSsao,
        eRayTracedAmbientOcclusion,
        eDenoiserValidation,
        eDlssNoisyColor,
        eDlssDiffuseAlbedo,
        eDlssSpecularAlbedo,
        eDlssNormalRoughness,
        eDlssDepth,
        eDlssMotion,
        eDlssRoughness,
        eOverdraw,
        eClusterGrid,
        eMeshlets,
        eMeshletsIndexed,
        ePostProcessVolumes,
        eDecalClusterHeatmap,
        eDecalClusterHeatmapOverlay,
        eLightContribution,       /**< per pixel: the cluster's lights that reach the surface */
        eLightContributionOverlay,
        eShadowPath,              /**< per pixel: why the directional shadow did or did not read the visibility image */
        eLuminance,               /**< the grey of each pixel's luminance */
        eLightness,               /**< the grey that looks as bright as its colour ( Lightness.slang ) */
        eLightnessDifference,     /**< stops between the two */
        eReflectionProbes,        /**< every surface a mirror that sees only the reflection probes */
        eReflectionProbeCoverage, /**< which probes cover each pixel, a colour each */
        eVisibilityBuffer,        /**< a color per object, a shade per triangle */
        eCount,
    };

    /** Resources of the pass that shows a view's result. */
    struct PresentationPassData {
        /** Textures we will render the final image into */
        eastl::vector<FGTextureHandle> mPresentTextures{};

        FGTextureHandle mColorImage{};
        FGPipelineHandle mPipeline{};
        FGPipelineHandle mClusterHeatmapPipeline{};
    };

    /** Turns a view's result, or one of its render outputs, into the final picture. */
    class PresentationModule {
    public:
        explicit PresentationModule( renderer::rhi::RenderResolution resolution );

        /** A supplied display-color source bypasses raster debug-view selection. */
        auto RegisterFullQuadRender( FrameGraph& graph, FGTextureHandle source = {} ) -> void;
        /** Register after editor overlays have finished writing to the final image. */
        auto RegisterTransition( FrameGraph& graph, bool rayTracingConsumers = false ) -> void;

        /** Capture views: the scene's linear HDR radiance before tone mapping ( RGBA16F ) becomes
         * the final image, for reflection probe faces. After every pass that writes it. */
        auto RegisterRadianceExport( FrameGraph& graph ) -> void;

        /** A texture this frame's exported radiance is also copied into ( RGBA16F, the view's size ),
         * left sampled-ready; empty for none. @p initialized: it was left sampled-ready before. */
        auto SetRadianceTarget( rhi::TextureHandle target, bool initialized ) -> void;

        /** Set the final image, because there is a resolve if needed when using multisampling */
        auto GetFinalImage( FrameGraph& graph ) -> rhi::TextureHandle;
        auto SetFinalImageTarget( FinalImageType type ) -> void;

    private:
        // [Internal usage]
        auto GetTargetImage( const core::Blackboard& ctx ) -> FGTextureHandle;

    private:
        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };

        FGTextureHandle mFinalImageHandle{ FGResourceManager::kInvalidResourceHandle };

        rhi::TextureHandle mRadianceTarget{};
        bool mRadianceTargetInitialized{};
        FGTextureHandle mRadianceTargetHandle{};// this frame's import
        FinalImageType mPresentTarget{ FinalImageType::eTonemap_Output };
    };

}// namespace mikoto

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_PRESENTATION_MODULE_HH

