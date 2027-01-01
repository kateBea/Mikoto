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

#ifndef MIKOTO_FRAME_GRAPH_FG_TYPES_HH
#define MIKOTO_FRAME_GRAPH_FG_TYPES_HH

#include <ankerl/unordered_dense.h>

#include <EASTL/fixed_vector.h>

#include <Core/Core.hh>
#include <Core/Flag.hh>
#include <Core/Types.hh>

#include <Rhi/Types.hh>

namespace mikoto::graphics {

    struct FrameGraphFlagsProperties {
        using Data = core::u32;
    };

    using FrameGraphFlags = core::Flags<FrameGraphFlagsProperties>;

    /** What a graph has besides what a picture needs. What isn't asked for isn't made. */
    struct FrameGraphFlagsBits {
        static constexpr FrameGraphFlags None{ 0 };

        /** Modules make the images, pipelines and passes that only debug outputs need. */
        static constexpr FrameGraphFlags EnableDebugResources{ BIT_SET( 0 ) };

        /** Times and draw calls of each pass, for the Stats and Frame Graph panels. */
        static constexpr FrameGraphFlags EnableStatistics{ BIT_SET( 1 ) };

        /** Labels of passes and names of pipelines in frame debuggers and validation messages. */
        static constexpr FrameGraphFlags EnableDebugNames{ BIT_SET( 2 ) };

        /** An IFrameGraphObserver may look at what each pass wrote, right after it. */
        static constexpr FrameGraphFlags EnableHooks{ BIT_SET( 3 ) };
    };

    struct FGOptimizationProperties {
        using Data = core::u32;
    };

    using FGOptimizations = core::Flags<FGOptimizationProperties>;

    /** What a graph does to its passes. The picture is the same with and without each of them. */
    struct FGOptimizationBits {
        static constexpr FGOptimizations None{ 0 };

        // Passes.

        /** Leaves out passes that lead to no output ( FrameGraph::MarkOutput ). */
        static constexpr FGOptimizations CullPasses{ BIT_SET( 0 ) };

        /** Puts passes side by side that don't wait for each other, so that they share barriers. */
        static constexpr FGOptimizations ReorderPasses{ BIT_SET( 1 ) };

        /** Keeps draws, dispatches and copies together among those. */
        static constexpr FGOptimizations GroupWorkloads{ BIT_SET( 2 ) };

        /** Lets passes that ask for it run on the compute queue, beside the graphics one. */
        static constexpr FGOptimizations AsyncCompute{ BIT_SET( 3 ) };

        // Barriers. Without these three each pass records its own.

        /** Records the barriers of passes that leave each other's resources alone in one call. */
        static constexpr FGOptimizations GroupBarriers{ BIT_SET( 4 ) };

        /** Has the first of several reads wait for the stages of all of them. */
        static constexpr FGOptimizations MergeReads{ BIT_SET( 5 ) };

        /** Leaves out barriers between reads that an earlier one covers. */
        static constexpr FGOptimizations SkipCoveredBarriers{ BIT_SET( 6 ) };

        // Memory.

        /** Transient textures that aren't needed at the same time share memory. */
        static constexpr FGOptimizations ShareMemory{ BIT_SET( 7 ) };

        /** All but culling and async compute, which a graph has to be made for. */
        static constexpr FGOptimizations Default{ BIT_SET( 1 ) | BIT_SET( 2 ) | BIT_SET( 4 ) | BIT_SET( 5 ) | BIT_SET( 6 ) | BIT_SET( 7 ) };
    };

    // Numbers as shaders have them.
    using SPointer = core::u64;
    using SArraySize = core::u64;

    /** Represents the handle for any resource */
    using FGResourceHandle = core::u32;

    /** Names a texture of a graph. */
    struct FGTextureHandle {
        FGResourceHandle mHandle{};
    };
    /** Names a buffer of a graph. */
    struct FGBufferHandle {
        FGResourceHandle mHandle{};
    };
    /** Names a denoiser of a graph. */
    struct FGDenoiserHandle {
        FGResourceHandle mHandle{};
    };
    /** Names a sampler of a graph. */
    struct FGSamplerHandle {
        FGResourceHandle mHandle{};
    };
    /** Names a pipeline of a graph. */
    struct FGPipelineHandle {
        FGResourceHandle mHandle{};
    };

    /** Names a shader table of a graph. */
    struct FGShaderTableHandle {
        FGResourceHandle mHandle{};
    };
    /** Names a ray-tracing scene of a graph. */
    struct FGAccelerationStructureHandle {
        FGResourceHandle mHandle{};
    };

    /** Names the textures that a source brings in each frame ( FrameGraph::ImportTextures ): none, one or many. */
    struct FGTextureListHandle {
        core::u32 mHandle{};
    };
    /** Names the buffers that a source brings in each frame ( FrameGraph::ImportBuffers ): none, one or many. */
    struct FGBufferListHandle {
        core::u32 mHandle{};
    };

    /** The shader stages of a graph's pipeline. */
    enum class FGStageType {
        eVertex,
        eHull,
        eDomain,
        eGeometry,
        ePixel,

        eTask,
        eMesh,

        eTransfer,

        eCompute,

        eRayGen,
        eIntersection,
        eAnyHit,
        eClosestHit,
        eMiss,
        eCount,
    };

    /** Where a pass uses a resource. Each has a row in the table of FrameGraphTypes.cc, with everything the graph knows about it. */
    enum class FGPipelineStage {
        eUnknown,
        eConstantBuffer,
        eVertexBuffer,
        eIndexBuffer,
        eIndirectArgument,

        eVertexShader,
        eTaskShader,
        eMeshShader,
        ePixelShader,
        eHullShader,
        eDomainShader,
        eGeometryShader,
        eComputeShader,
        eRayTracingShader,

        eRenderTarget,
        eDepthTarget,
        eCopy,
        eResolve,
        ePresent,

        eVideoDecodeSource,
        eVideoDecodeOutput,
        eVideoDecodeReference,
        eVideoEncodeSource,

        eAccelStructRead,
        eAccelStructWrite,
        eAccelStructBuildInput,
        eAccelStructBuildBlas,
        eCount,
    };

    /** This will represent resource access */
    enum class FGResourceAccess {
        eNone,
        eRead,
        /** Read-only shader storage access (GENERAL), still a dependency reader. */
        eReadStorage,
        eWrite,
        /**
         * A write that may overlap the other concurrent writes of the same resource next to it,
         * in any order and without a barrier between them: atomic accumulation ( adds, ors ) or
         * writes to disjoint parts. Like a read group, the run shares one barrier from what came
         * before, and whatever comes after waits for every writer of the run.
         */
        eWriteConcurrent,
    };

    /** Whether an access writes: plain or concurrent. */
    MKT_NODISCARD constexpr auto IsWriteAccess( FGResourceAccess access ) -> bool {
        return access == FGResourceAccess::eWrite || access == FGResourceAccess::eWriteConcurrent;
    }

    /** When a pass runs: in each frame, when it is woken, or once. */
    enum class FGExecutionPolicy {
        ePerFrame,
        eOnWake,
        eOnce,
    };

    /** What a resource is. */
    enum class FGResourceType {
        eInvalid = -1,
        eTexture,
        eBuffer,
        eSampler,
        ePipeline,
        eAccelerationStructure,
        eShaderTable,
        eDenoiser,
    };

    /** What a pass records. Each kind may only declare the stages its commands touch
     * ( IsStageAllowed ), following Daxa's task types:
     * https://github.com/Ipotrick/Daxa/blob/master/include/daxa/utils/task_graph_types.hpp */
    enum class FGPassType {
        eGraphics,  /**< draws */
        eCompute,   /**< dispatches, external compute and denoisers */
        eRayTracing, /**< ray dispatches and acceleration-structure builds */
        eTransfer,  /**< uploads, copies and resolves */
        eVideoDecode, /**< picture decoding, on the decode queue */
        eVideoEncode, /**< picture encoding, on the encode queue */
        eGeneric,   /**< records nothing; declares uses of any stage, e.g. layout transitions */
    };

    /** Kinds a compute queue can run: dispatches, ray dispatches and copies. */
    MKT_NODISCARD constexpr auto IsComputeQueuePass( FGPassType type ) -> bool {
        return type == FGPassType::eCompute || type == FGPassType::eRayTracing || type == FGPassType::eTransfer;
    }

    /** Kinds that run on a video queue of their own, never on the graphics queue. */
    MKT_NODISCARD constexpr auto IsVideoPass( FGPassType type ) -> bool {
        return type == FGPassType::eVideoDecode || type == FGPassType::eVideoEncode;
    }

    /** The kind of work a pass records on its queue. Changing kind on one queue is a subchannel
     * switch: the GPU waits for the queue to go idle first ( NVIDIA, "Advanced API Performance:
     * Async Compute and Overlap" ), so the frame order keeps each kind together where it can. */
    enum class FGWorkload : core::u8 {
        eNone,    /**< nothing recorded, or no GPU work ( generic passes ) */
        eGraphics, /**< draws */
        eCompute, /**< dispatches and ray dispatches */
        eCopy,    /**< copies and uploads */
        eCount
    };

    /** How a pass uses a resource. */
    struct FGResourceTrack {
        /** Keep each declared stage; a Vulkan barrier combines their stage masks. */
        eastl::fixed_vector<FGPipelineStage, 2> mStages{};
        FGResourceAccess mAccess{};
    };

    /** Resources by what a pass does to them. */
    using FGResourceUses = ankerl::unordered_dense::map<FGResourceHandle, FGResourceTrack>;

    /** Declares every use in the general layout, for a device that keeps its textures in it. */
    auto SetGeneralTextureLayout( bool enabled ) -> void;

    /** Resolves the layout for a graph-declared sampled/storage/attachment use. */
    MKT_NODISCARD auto GetTextureLayout( FGPipelineStage stage, FGResourceAccess access ) -> rhi::TextureLayoutFlags;

    /** The usage a texture must be created with for one declared access. */
    MKT_NODISCARD auto GetTextureUsage( FGPipelineStage stage, FGResourceAccess access ) -> rhi::TextureUsageFlags;

    /** What a barrier in front of a declared use has to reach. Only textures have a layout. */
    MKT_NODISCARD auto GetResourceUsage( FGResourceType type, FGPipelineStage stage, FGResourceAccess access ) -> rhi::ResourceUsage;

    /** Whether a compute queue has the stage: the dispatch itself and its inputs. */
    MKT_NODISCARD auto IsComputeQueueStage( FGPipelineStage stage ) -> bool;

    /** Whether a pass of this kind may declare a use at the stage. */
    MKT_NODISCARD auto IsStageAllowed( FGPassType type, FGPipelineStage stage ) -> bool;

    MKT_NODISCARD auto GetPassTypeName( FGPassType type ) -> core::cstr;

    /** The queue a pass runs on unless it asks for another: graphics, or the video queue of its kind. */
    MKT_NODISCARD auto GetDefaultQueue( FGPassType type ) -> rhi::QueueType;
    MKT_NODISCARD auto GetPipelineStageName( FGPipelineStage stage ) -> core::cstr;

}// namespace mikoto::graphics

#endif// MIKOTO_FRAME_GRAPH_FG_TYPES_HH
