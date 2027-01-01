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

#ifndef MIKOTO_GRAPHICS_PRESENTATION_MODULE_HH
#define MIKOTO_GRAPHICS_PRESENTATION_MODULE_HH

#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <FrameGraph/FrameGraph.hh>

#include <Rhi/Types.hh>

#include <Scene/Camera.hh>

namespace mikoto::graphics {

    struct ViewFrame;

    // =================================================
    // Effects of the display
    // =================================================

    /** The vignette's resources in the graph. */
    struct DisplayEffectsModuleInfo {
        /** Camera vignette: shape mask followed by the color composite. */
        FGTextureHandle mVignetteShapeTarget{};
        FGTextureHandle mVignetteCompositeTarget{};
        FGPipelineHandle mVignetteShapePipeline{};
        FGPipelineHandle mVignetteCompositePipeline{};
        bool mVignetteEnabled{};
    };

    /** Effects of a lens and a screen, such as the vignette. */
    class DisplayEffectsModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Post processing" };

        explicit DisplayEffectsModule( rhi::RenderResolution resolution );

        auto Prepare( const ViewFrame &frame ) -> void;

        auto SetMultisampling( rhi::Multisampling multisampling ) -> void;

        auto RegisterVignetteShapeRenderPass( FrameGraph& graph ) -> void;
        auto RegisterVignetteShapeCompositePass( FrameGraph& graph ) -> void;

    private:
        const scene::World* mScene{};
        const scene::Camera* mCamera{};
        rhi::RenderResolution mResolution { rhi::RenderResolution::e1080P };
    };

    // =================================================
    // Helpers
    // =================================================

    /** Resources of the pass that copies a picture. */
    struct ImageBlitModuleInfo {
        FGTextureHandle mInputImageHandle{};
        FGTextureHandle mOutputImageHandle{};

        FGPipelineHandle mPipelineHandle{};
    };

    /** Small passes that others share. */
    class HelperModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Output" };

        auto RegisterImageBlitPass( FrameGraph& graph ) -> void;
    };

    // =================================================
    // The finished picture
    // =================================================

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
        eDenoiserColor,
        eDenoiserDiffuseAlbedo,
        eDenoiserSpecularAlbedo,
        eDenoiserNormalRoughness,
        eDenoiserDepth,
        eDenoiserMotion,
        eDenoiserRoughness,
        eOverdraw,
        eClusterGrid,
        eMeshlets,
        eMeshletsIndexed,
        ePostProcessVolumes,
        eDecalClusterHeatmap,
        eDecalClusterHeatmapOverlay,
        eLightContribution,       /**< per pixel: the cluster's lights that reach the surface */
        eLightContributionOverlay,
        eLuminance,               /**< the grey of each pixel's luminance */
        eLightness,               /**< the grey that looks as bright as its colour ( Lightness.slang ) */
        eLightnessDifference,     /**< stops between the two */
        eReflectionProbes,        /**< every surface a mirror that sees only the reflection probes */
        eReflectionProbeCoverage, /**< which probes cover each pixel, a colour each */
        eVisibilityBuffer,        /**< a color per object, a shade per triangle */
        eLevelsOfDetail,          /**< the level each mesh is drawn at: grey is full, then green to violet */
        eMotion,                  /**< how far each pixel's surface moved since the last frame ( TemporalModule ) */
        eTextureStreaming,        /**< green where the textures are as large as the picture needs, red where levels are missing */
        eAmbientLight,            /**< the light around each surface, as glass, fog and hair see it ( AmbientLightModule ) */
        eRadianceCache,           /**< what the radiance cache holds at each surface */
        eRadianceCacheState,      /**< which bounce found it, and for how long */

        // Virtual geometry; the last one shows every mesh.
        eVirtualClusters,         /**< a color per cluster */
        eVirtualGroups,           /**< a color per group of clusters that change together */
        eVirtualLevels,           /**< the level each cluster is of, in the colors of eLevelsOfDetail */
        eTriangleSize,            /**< pixels per triangle: red is one or less, blue many */

        eShadowPages,             /**< the pages of the sun's virtual shadow map: a color per level, red where drawn this frame */
        eShadowTexels,            /**< how large a shadow map's texels look: green is a pixel or less, red four or more */
        eShadowKept,              /**< orange where a shadow map was drawn this frame, blue where it was kept */
        eShadowTiles,             /**< the maps of all lamps, in the texture that they share */
        eShadingRate,             /**< green where one pixel of four was lit, red where each was */
        eExposureColors,          /**< a color per stop around middle grey, as film monitors have */
        eDepthOfField,            /**< black where the camera is in focus, green before it, blue behind it */
        eCount,
    };

    /** Resources of the pass that shows a view's result. */
    struct PresentationPassData {
        FGTextureHandle mColorImage{};
        FGPipelineHandle mPipeline{};
    };

    /** Turns a view's result, or one of its render outputs, into the final picture. */
    class PresentationModule {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Output" };

        explicit PresentationModule( rhi::RenderResolution resolution );

        /** Shows the finished image, or in a graph with debug resources the one that SetFinalImageTarget chose. */
        auto RegisterFullQuadRender( FrameGraph& graph ) -> void;

        /** Register after editor overlays have finished writing to the final image. */
        auto RegisterTransition( FrameGraph& graph, bool rayTracingConsumers = false ) -> void;

        /** Capture views: the scene's linear HDR radiance before tone mapping ( RGBA16F ) becomes
         * the final image, for reflection probe faces. After every pass that writes it. */
        auto RegisterRadianceExport( FrameGraph& graph ) -> void;

        auto Prepare( const ViewFrame &frame ) -> void;

        /** Set the final image, because there is a resolve if needed when using multisampling */
        auto GetFinalImage( FrameGraph& graph ) -> rhi::TextureHandle;

    private:
        // [Internal usage]
        auto RegisterFinishedImage( FrameGraph& graph ) -> void;
        auto RegisterChosenImage( FrameGraph& graph ) -> void;

        /** The parameters of FullQuad_Frag. */
        auto SetImage( RasterContext& ctx, const core::Blackboard& b, FGTextureHandle image ) const -> void;
        auto Draw( RasterContext& ctx, const core::Blackboard& b, FGPipelineHandle pipeline ) const -> void;

        auto GetTargetImage( const core::Blackboard& ctx ) -> FGTextureHandle;

    private:
        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };

        FGTextureHandle mFinalImageHandle{ FGResources::kInvalidResourceHandle };

        rhi::TextureHandle mRadianceTarget{};
        bool mRadianceTargetInitialized{};
        FinalImageType mPresentTarget{ FinalImageType::eTonemap_Output };
    };

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_PRESENTATION_MODULE_HH
