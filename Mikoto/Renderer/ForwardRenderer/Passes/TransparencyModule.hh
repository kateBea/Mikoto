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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_TRANSPARENCY_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_TRANSPARENCY_MODULE_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Rhi/Types.hh>

#include <Scene/Camera.hh>

namespace mikoto::renderer {

    /** How blended surfaces combine. */
    enum class TransparencyMethod : core::u32 {
        eSorted,          /**< back to front per draw ( meshes ) or per billboard ( particles ) */
        eOrderIndependent, /**< adaptive voxel-based OIT ( Drobot 2025 ): any draw order */
        eCount
    };

    /** What transparency shows instead of its look. */
    enum class TransparencyDebugView : core::u32 {
        eNone,
        eTransmittance, /**< light the grid lets through to the opaque surface, with cell borders */
        eSlices,       /**< the physical slice at the opaque surface's depth */
        eCount
    };

    inline constexpr core::u32 kTransparencyMinimumCellSize{ 4 };
    inline constexpr core::u32 kTransparencyMaximumCellSize{ 32 };
    inline constexpr core::u32 kTransparencyMinimumSlices{ 16 };
    inline constexpr core::u32 kTransparencyMaximumSlices{ 256 };

    /** Renderer settings of transparency ( saved with the project ). Method, cell size, slices and
     * colour change the graph; distance and the debug view apply every frame. */
    struct TransparencySettings {
        TransparencyMethod mMethod{ TransparencyMethod::eSorted };
        core::u32 mCellSize{ 8 };    /**< pixels per grid cell side ( Unreal's r.AVBOIT.PixelSize ) */
        core::u32 mSlices{ 128 };    /**< physical depth slices: the grid's memory budget */
        core::f32 mMaxDistance{ 200.0f }; /**< metres covered by the slices; farther falls in the last */
        bool mColored{};             /**< tinted transparency filters light per channel */
        TransparencyDebugView mDebugView{ TransparencyDebugView::eNone };

        MKT_NODISCARD auto operator==( const TransparencySettings &other ) const -> bool = default;
    };

    /** The part of the settings the graph is built for ( RenderGraphKey ). */
    struct TransparencyLayout {
        bool mOrderIndependent{};
        core::u32 mCellSize{ 8 };
        core::u32 mSlices{ 128 };
        bool mColored{};

        MKT_NODISCARD auto operator==( const TransparencyLayout &other ) const -> bool = default;
    };

    /** GPU record of one view's grid ( base/Transparency_Helpers.slang ). */
    struct TransparencyFrame {
        // Buffer addresses.
        core::u64 mOccupancy{};
        core::u64 mWarp{};
        core::u64 mExtinction{};
        core::u64 mTransmittance{};
        core::u64 mOpaque{};

        // The grid.
        core::uint2 mCells{};
        core::u32 mCellSize{};
        core::u32 mSlices{};
        core::u32 mChannels{ 1 };

        core::f32 mNear{};
        core::f32 mFar{};
        core::u32 mEnabled{};
    };

    /** Resources of order-independent transparency in the graph. */
    struct TransparencyModuleInfo {
        FGBufferHandle mFrame{};
        FGBufferHandle mOccupancy{};
        FGBufferHandle mWarp{};
        FGBufferHandle mExtinction{};
        FGBufferHandle mTransmittance{};
        FGBufferHandle mOpaque{};

        /** The accumulation targets every client adds to: ( sum w C, sum w ) and sum sigma. */
        FGTextureHandle mAccumulation{};
        FGTextureHandle mExtinctionTarget{};
        rhi::Format mExtinctionFormat{ rhi::Format::eR32_FLOAT };

        FGPipelineHandle mGridPipeline{};
        FGPipelineHandle mMeshPipeline{};
        FGPipelineHandle mResolveFilterPipeline{};
        FGPipelineHandle mResolveAddPipeline{};
        FGPipelineHandle mDebugPipeline{};

        /** The grid is in use: blended meshes and particles draw order-independent. */
        bool mOrderIndependent{};
    };

    /** Grid memory of a view at @p resolution with @p layout, in bytes; zero when sorted. */
    MKT_NODISCARD auto GetTransparencyGridBytes( rhi::RenderResolution resolution, const TransparencyLayout &layout ) -> core::u64;

    /** Formats of the accumulation targets, for client pipelines. */
    inline constexpr rhi::Format kTransparencyAccumulationFormat{ rhi::Format::eRGBA32_FLOAT };

    /**
     * Order-independent transparency of one view: adaptive voxel-based OIT ( Michał
     * Drobot, "Adaptive Voxel-Based Order-Independent Transparency", SIGGRAPH 2025 Advances in
     * Real-Time Rendering; Unreal 5.9's r.OIT.Method 1 ). Clients are blended meshes, particles
     * and strand hair. A frame runs:
     *
     *   1. clear: the grid ( when order-independent ) and the accumulation targets ( always: hair
     *      accumulates into them in either method );
     *   2. occupancy: every client marks the virtual depth slices its fragments fall in;
     *   3. warp: the occupied virtual slices are packed onto the physical slice budget;
     *   4. splat: every client adds its extinction to its voxel;
     *   5. integrate: each cell's column turns into the transmittance in front of each slice;
     *   6. clients shade, weighting their colour by coverage times that transmittance, into the
     *      accumulation targets;
     *   7. resolve: the weighted average is laid over the scene ( TransparencyResolve_Frag ).
     *
     * With the sorted method only hair uses the targets and the resolve, with its own depth
     * weight ( Hair_Frag ). Under MSAA and in the compatibility renderer transparency stays sorted.
     * The grid's memory is cells x slices x channels x 4 bytes for the extinction plus cells x
     * slices x 4 bytes of transmittance; the slice budget bounds it ( a sparse store would
     * need less ).
     */
    class TransparencyModule {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Transparency" };

        explicit TransparencyModule( rhi::RenderResolution resolution );

        /** The graph's layout; call before registering. */
        auto SetLayout( const TransparencyLayout &layout ) -> void;
        /** Per-frame settings: distance and debug view. */
        auto SetSettings( const TransparencySettings &settings ) -> void;
        auto SetCamera( const scene::Camera *camera ) -> void;

        /** Buffers, targets, pipelines and the frame record; before the camera, which carries the
         * record's address to every surface pass. */
        auto RegisterResources( FrameGraph &graph ) -> void;

        /** Step 1. */
        auto RegisterClear( FrameGraph &graph ) -> void;
        /** Steps 2 and 4 for blended meshes ( stage: kTransparencyStageOccupancy or Splat ). */
        auto RegisterMeshes( FrameGraph &graph, core::u32 stage ) -> void;
        /** Step 3. */
        auto RegisterWarp( FrameGraph &graph ) -> void;
        /** Step 5. */
        auto RegisterIntegrate( FrameGraph &graph ) -> void;
        /** Step 7, then the debug view when one is chosen. */
        auto RegisterResolve( FrameGraph &graph ) -> void;

        MKT_NODISCARD auto IsOrderIndependent() const -> bool { return mLayout.mOrderIndependent; }

        /** Grid memory of this view in bytes; zero with the sorted method. */
        MKT_NODISCARD auto GetGridBytes() const -> core::u64;

    private:
        // [Internal usage]
        MKT_NODISCARD auto GetVoxelCount() const -> core::u64;
        MKT_NODISCARD auto GetCellCount() const -> core::uint2;
        MKT_NODISCARD auto GetChannelCount() const -> core::u32;

    private:
        TransparencyLayout mLayout{};
        TransparencySettings mSettings{};
        const scene::Camera *mCamera{};
        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };
    };

    /** Client stages ( push constants of meshes, particles and hair; base/Transparency_Helpers ). */
    inline constexpr core::u32 kTransparencyStageShade{ 0 };
    inline constexpr core::u32 kTransparencyStageOccupancy{ 1 };
    inline constexpr core::u32 kTransparencyStageSplat{ 2 };

}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_TRANSPARENCY_MODULE_HH
