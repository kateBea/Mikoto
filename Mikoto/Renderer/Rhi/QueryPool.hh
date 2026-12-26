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

#ifndef MIKOTO_RENDERER_RHI_QUERY_POOL_HH
#define MIKOTO_RENDERER_RHI_QUERY_POOL_HH

#include <EASTL/span.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/DeviceObject.hh>
#include <Renderer/Rhi/Types.hh>

namespace mikoto::renderer::rhi {

    /** What a query measures. Not every API has every kind: GetQueryCapabilities says so, and why. */
    enum class QueryType : core::u32 {
        eTimestamp,           /**< When the graphics card got here. One value in ticks. Every API. */
        eOcclusion,           /**< Samples that passed the depth and stencil tests. Vulkan, Direct3D 12 and OpenGL. */
        ePipelineStatistics,  /**< The counters of PipelineStatistic. Vulkan, Direct3D 12 and OpenGL. */
        eTransformFeedback,   /**< Primitives written to a stream output buffer, and those it had needed. Direct3D 12 and OpenGL. */
        eMeshShader,          /**< Task and mesh shader counters. Direct3D 12; ePipelineStatistics has them too, there and on Vulkan. */
        eResultStatus,        /**< Whether a video operation worked. Part of Vulkan's video queues, not exposed. */
        eVideoEncodeFeedback, /**< Where an encoded picture ended up. Used inside the Vulkan encoder, not exposed. */
        ePerformance,         /**< Hardware counters, VK_KHR_performance_query. Not exposed. */
        eIntelPerformance,    /**< Hardware counters, VK_INTEL_performance_query. Not exposed. */
        eElapsedTimer,        /**< The time between begin and end. One value in ticks. OpenGL. */
        eCompactedSize,       /**< How many bytes a compacted acceleration structure needs. Vulkan and Direct3D 12. */
        eCount
    };

    /** What the pipeline counts. */
    enum class PipelineStatistic : core::u32 {
        eInputVertices,
        eInputPrimitives,
        eVertexInvocations,
        eGeometryInvocations,
        eGeometryPrimitives,
        eClippingInvocations,
        eClippingPrimitives,
        ePixelInvocations,
        eHullPatches,
        eDomainInvocations,
        eComputeInvocations,
        eTaskInvocations,
        eMeshInvocations,
        eMeshPrimitives,
        eCount
    };

    /** What a queue can measure, and why not if it can't. */
    struct QueryCapabilities {
        bool mSupported{};
        core::cstr mReason{ "Not implemented by this backend." };
        core::u64 mStatisticsMask{};
        core::f64 mTimestampPeriodNs{};
        core::u32 mTimestampValidBits{};
        bool mPreciseOcclusion{};
    };

    /** What to measure, and how often in a frame. */
    struct QueryPoolDescription {
        QueryType mType{ QueryType::eTimestamp };
        QueueType mQueue{ QueueType::eGraphics };
        core::u32 mCount{ 2 };

        /** Bits of PipelineStatistic. Zero asks for every supported one. */
        core::u64 mStatisticsMask{};

        /** False returns binary visibility; true returns samples passing depth/stencil. */
        bool mPreciseOcclusion{};
        core::u32 mStream{};
    };

    /** The same moment on a queue's clock and on the CPU's, to put timestamps of any queue on one time line. */
    struct TimestampCalibration {
        core::u64 mGpuTicks{};
        core::f64 mCpuNanoseconds{};

        core::f64 mTickNanoseconds{}; /**< Zero while the clock isn't known. */
        core::u64 mValidMask{ ~core::u64{} };

        MKT_NODISCARD auto IsValid() const -> bool;

        /** When a timestamp was taken, on the CPU's clock. */
        MKT_NODISCARD auto GetNanoseconds( core::u64 ticks ) const -> core::f64;
    };

    /**
     * Slots the graphics card writes measurements into.
     *
     * Reset slots, write them with a command list, and read them once its submission is done.
     */
    class IQueryPool : public DeviceObject {
    public:
        /** Makes slots writable again. The graphics card has to be done with them. */
        virtual auto Reset( core::u32 first, core::u32 count ) -> void = 0;

        /**
         * Copies the values of queries, one query after another. Never waits.
         * @param first First query to read.
         * @param values Room for GetValueCount values per query. Counters come in the order of PipelineStatistic.
         * @returns False while one of the queries isn't written yet.
         * @pre The submissions that wrote the queries are done.
         */
        MKT_NODISCARD virtual auto Read( core::u32 first, eastl::span<core::u64> values ) const -> bool = 0;

        /** The description it was made from, with the statistics it really has. */
        MKT_NODISCARD virtual auto GetDescription() const -> const QueryPoolDescription& = 0;

        ~IQueryPool() override = default;
    };

    using QueryPoolHandle = core::Ref<IQueryPool>;

    /** How many values one query of a pool has. */
    MKT_NODISCARD auto GetValueCount( const QueryPoolDescription& description ) -> core::u32;

    /** Checks a description against the device, and fills in what it leaves open. Throws when it cannot be met. */
    MKT_NODISCARD auto ResolveQueryPool( QueryPoolDescription description, const QueryCapabilities& capabilities ) -> QueryPoolDescription;

    /** Checks that queries exist. Throws otherwise. */
    auto ValidateQueries( const QueryPoolDescription& description, core::u32 first, core::u32 count ) -> void;

}// namespace mikoto::renderer::rhi

#endif// MIKOTO_RENDERER_RHI_QUERY_POOL_HH
