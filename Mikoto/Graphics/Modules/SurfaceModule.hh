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

#ifndef MIKOTO_GRAPHICS_SURFACE_MODULE_HH
#define MIKOTO_GRAPHICS_SURFACE_MODULE_HH

#include <EASTL/array.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <FrameGraph/CommandContext.hh>
#include <FrameGraph/FrameGraph.hh>

#include <Material/OpenPbrTables.hh>

#include <Rhi/Types.hh>

namespace mikoto::graphics {

    class GeometryShadingModule;
    struct ViewFrame;

    // =================================================
    // Tables of OpenPBR
    // =================================================

    /** OpenPBR's tables on the GPU ( material::OpenPbrTable order ), for every shading path. */
    struct OpenPbrTablesInfo {
        /** R32F 1D ( as a row ), 2D and 3D textures; the fuzz LTC table is RGBA32F. */
        eastl::array<FGTextureHandle, material::kOpenPbrTableCount> mTables{};
        FGSamplerHandle mSampler{}; /**< linear, clamped: the tables' axes end at their edge texels' centres */
        FGBufferHandle mSource{};
        FGPipelineHandle mPipeline{};
    };

    /**
     * Puts OpenPBR's energy and fuzz tables ( material::LoadOpenPbrTables ) on the GPU once per
     * graph: one buffer of floats, unpacked into textures by OpenPbrTables_Comp.slang.
     * Shared by raster, the path tracer and thumbnails, like SheenModule. The data never
     * changes, so the unpacking runs once ( FGTask::RunsOnce ).
     */
    class OpenPbrTablesModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Lookup tables" };

        auto RegisterPasses( FrameGraph &graph ) -> void;
    };

    // =================================================
    // Colors as wavelengths
    // =================================================

    /**
     * The RGB-to-spectrum table of spectral path tracing; mirrors pbrt/Spectrum.slang. One table of
     * resolution^3 cells per largest colour component, three sigmoid coefficients per cell, then
     * the CIE rows ( x_bar, y_bar, z_bar, D65 ) at 5 nm.
     */
    inline constexpr core::u32 kRgbToSpectrumResolution{ 64 };
    inline constexpr core::u32 kRgbToSpectrumTables{ 3 };
    inline constexpr core::u32 kSigmoidCoefficientCount{ 3 };
    inline constexpr core::u32 kCieTableSamples{ 95 };
    inline constexpr core::u32 kCieRowFloats{ 4 };
    inline constexpr core::usize kRgbToSpectrumTableBytes{
        ( static_cast<core::usize>( kRgbToSpectrumTables ) * kRgbToSpectrumResolution * kRgbToSpectrumResolution * kRgbToSpectrumResolution *
                kSigmoidCoefficientCount +
            static_cast<core::usize>( kCieTableSamples ) * kCieRowFloats ) *
        sizeof( core::f32 )
    };

    /** The table that turns colors into spectra, in the graph. */
    struct SpectrumModuleInfo {
        FGBufferHandle mTable{};
        FGPipelineHandle mPipeline{};
    };

    /** Prepares rendering with wavelengths. */
    class SpectrumModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Lookup tables" };

        /**
         * Builds the table once per graph on the GPU ( RgbToSpectrumTable_Comp, PBRT 4.6.6 ); it
         * depends on nothing the scene or the settings change.
         */
        auto RegisterPasses( FrameGraph &graph ) -> void;
    };

    // =================================================
    // Tiles by kind of surface
    // =================================================

    /**
     * The picture in tiles of 8 x 8 pixels, sorted into lists by what their pixels need, so that each
     * list gets a shader of its own ( base/SurfaceTiles.slang ). One pass looks at every tile and fills
     * the lists; then each list is dispatched, with a size only the GPU knows.
     */
    class SurfaceTiles final {
    public:
        static constexpr core::u32 kTileSize{ 8 };

        /** What shaders find the lists with ( SurfaceTileLists ). */
        struct Lists {
            core::u64 mTiles{};
            core::u64 mArguments{};
            core::u32 mListCount{};
            core::u32 mCapacity{};
        };

        auto CreateResources( FrameGraph &graph, eastl::string_view name, core::u32 listCount, core::uint2 viewSize ) -> void;

        /** Empties the lists, before the pass that fills them. */
        auto DeclareReset( FGTask &task ) const -> void;
        auto Reset( TransferContext &context ) const -> void;

        /** The pass that fills them: one group per tile of the view. */
        auto DeclareSort( FGTask &task ) const -> void;
        MKT_NODISCARD auto GetSortLists( ComputeContext &context ) const -> Lists;
        auto DispatchSort( ComputeContext &context ) const -> void;

        /** A pass that works on one of them. */
        auto DeclareDispatch( FGTask &task ) const -> void;
        MKT_NODISCARD auto GetLists( ComputeContext &context ) const -> Lists;
        auto Dispatch( ComputeContext &context, core::u32 list ) const -> void;

    private:
        FGBufferHandle mTiles{};
        FGBufferHandle mArguments{};

        core::u32 mListCount{};
        core::uint2 mTileCount{};
    };

    // =================================================
    // What surfaces store
    // =================================================

    /** The surface the deferred path lights ( base/DeferredSurface.slang ). */
    struct SurfaceModuleInfo {
        FGTextureHandle mSurface{}; /**< 16 bytes a pixel */
        FGBufferHandle mLayers{};   /**< 64 bytes for each pixel with a coat, fuzz and the like */
        FGBufferHandle mLayerCount{}; /**< how many pixels asked for them */
        core::u32 mLayerCapacity{};   /**< how many there is room for this frame */
    };

    /** The pixels with layers of the last frame read back. */
    struct SurfaceStatistics {
        core::u32 mLayeredPixels{};
        core::u32 mLayerCapacity{}; /**< 0 without the deferred path */
    };

    /**
     * Works out each pixel's material from the visibility buffer, once. It leaves the distance, normal
     * and emission that ambient occlusion, reflections, contours and bloom read, and for the deferred
     * path the packed surface. Tiles are sorted first: materials without a graph get a shader that
     * doesn't know graphs.
     */
    class SurfaceModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Materials" };

        explicit SurfaceModule( rhi::RenderResolution resolution );

        /** After every pass that writes the visibility buffer, and the decals. */
        auto RegisterPasses( FrameGraph &graph, bool isDeferred ) -> void;

        /** Once everything that has a surface is in: how many pixels asked for layers. */
        auto RegisterStatistics( FrameGraph &graph ) -> void;

        MKT_NODISCARD auto GetStatistics() const -> const SurfaceStatistics &;

    private:
        // [Internal usage]
        auto RegisterReset( FrameGraph &graph ) -> void;
        auto RegisterStage( FrameGraph &graph, core::cstr name, core::cstr shader, core::u32 list ) -> void;

    private:
        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };

        SurfaceTiles mTiles{};
        FGBufferHandle mLayerCountReadback{};
        SurfaceStatistics mStatistics{};
    };

    /** Whether opaque meshes are lit from the packed surface. */
    MKT_NODISCARD auto IsDeferred( const FrameGraph &graph ) -> bool;

    /** Declares that a drawing pass adds what is no mesh, like the ground, to the surface: the first color targets. */
    auto DrawIntoSurface( FGTask &task, const FrameGraph &graph ) -> void;
    auto AddSurfaceTargets( RenderBeginDescription &description, const core::Blackboard &blackboard ) -> void;
    auto AddSurfaceFormats( FGPipelineDescription &pipeline ) -> void;

    // =================================================
    // Light under the skin
    // =================================================

    /** Resources of the blur that lets light through skin and wax. */
    struct SubsurfaceScatteringInfo {
        // Lighting of the marked pixels.
        FGTextureHandle mDiffuse{};
        FGTextureHandle mSpecular{};
        FGTextureHandle mAmbient{};
        FGTextureHandle mIdentityDepth{};

        FGTextureHandle mScattered{};
        FGTextureHandle mComposite{};
    };

    /**
     * Light under the surface of skin and wax in the raster renderer: diffuse light is captured apart from the rest
     * ( Subsurface_Lighting ), spread by the material's own profile ( Subsurface_Scatter ) and put back ( Subsurface_Composite ).
     * The path tracer traces it instead.
     */
    class SubsurfaceScatteringModule {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Shading" };

        auto Prepare( const ViewFrame &frame ) -> void;

        /** After the lighting, before the composition. @param isTemporal The picture is averaged over time: fewer samples, others each frame. */
        auto RegisterScatterPass( FrameGraph& graph, rhi::RenderResolution resolution, bool isTemporal ) -> void;
        auto RegisterCompositePass( FrameGraph& graph,
            rhi::RenderResolution resolution, rhi::Multisampling multisampling ) -> void;
        auto RegisterStorePass( FrameGraph& graph, rhi::RenderResolution resolution,
            rhi::Multisampling multisampling ) -> void;

    private:
        // [Internal usage]
        auto RegisterMultisampleComposite( FrameGraph& graph, core::u32 width, core::u32 height,
            rhi::Multisampling multisampling ) -> void;

    private:
        core::u64 mFrameIndex{};
    };

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_SURFACE_MODULE_HH
