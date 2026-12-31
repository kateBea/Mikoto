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

#ifndef MIKOTO_RENDERER_RHI_UTILITY_HH
#define MIKOTO_RENDERER_RHI_UTILITY_HH

#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Resource.hh>

#include <Memory/BufferSpan.hh>

#include <Renderer/Rhi/Types.hh>

namespace mikoto::renderer::rhi {

    /**
     * Returns the value produced by InferAPI.
     */
    MKT_NODISCARD auto InferAPI( eastl::string_view apiName ) -> GraphicsAPI;

    /** Returns the API display name, or null for an unknown backend. */
    MKT_NODISCARD auto GetGraphicsApiName( GraphicsAPI api ) -> core::cstr;

    /** Returns the API's name in files, which InferAPI reads, or null for an unknown backend. */
    MKT_NODISCARD auto GetGraphicsApiKey( GraphicsAPI api ) -> core::cstr;

    /** Whether this platform has the API at all. The driver may still refuse it. */
    MKT_NODISCARD auto IsGraphicsApiAvailable( GraphicsAPI api ) -> bool;

    /**
     * Returns the value produced by GetFormatInfo.
     */
    MKT_NODISCARD auto GetFormatInfo( Format format ) -> const FormatInfo&;

    class ITexture;
    struct TextureBarrierDescription;

    /** Builds a fine-grained barrier from caller-owned source and destination usages. */
    MKT_NODISCARD auto GetTextureBarrier( ITexture* texture, const ResourceUsage& before,
        const ResourceUsage& after, const TextureSubresourceSet& range = kAllSubResources ) -> TextureBarrierDescription;

    /** A mip level of a texture and where its data is in an upload buffer. */
    struct TextureUploadRegion {
        core::u32 mMip{};
        core::u32 mLayer{};

        core::u32 mWidth{};
        core::u32 mHeight{};
        core::u32 mDepth{};

        // Where it is in the upload buffer.
        core::usize mOffset{};
        core::usize mRowPitch{};
        core::usize mSlicePitch{};
        core::usize mSize{};
    };

    /** Returns a format without its sRGB curve; other formats come back as they are. */
    MKT_NODISCARD auto GetLinearFormat( Format format ) -> Format;

    /**
     * Returns packed layer-major, then mip-major upload regions.
     * Accepts any number of mips counted from the largest; rejects other byte counts.
     * Row/slice pitches exclude backend staging alignment.
     */
    MKT_NODISCARD auto GetTextureUploadRegions( const ITexture &texture, core::usize byteSize ) -> eastl::vector<TextureUploadRegion>;

    /** Returns the packed row size for a valid color readback, or zero if the region does not fit. */
    MKT_NODISCARD auto GetTextureReadbackRowSize( const ITexture& texture, const Rect& region, core::usize capacity ) -> core::usize;

    /**
     * Returns the value produced by InferDimensions.
     */
    MKT_NODISCARD auto InferDimensions( RenderResolution resolution ) -> eastl::pair<float, float>;

    /** Returns integer pixel dimensions for graph resource sizing. */
    MKT_NODISCARD auto GetRenderDimensions( RenderResolution resolution ) -> core::uint2;

    /**
     * Returns the value produced by InferDimensions.
     */
    MKT_NODISCARD auto InferDimensions( RenderResolution resolution, core::u32 mipLevel ) -> eastl::pair<core::u32, core::u32>;

    /**
     * Returns the value produced by InferDimensions.
     */
    MKT_NODISCARD auto InferDimensions( float width, float height, core::u32 mipLevel ) -> eastl::pair<core::u32, core::u32>;

    /**
     * Infers the number of format-sized elements contained in a byte count.
     */
    MKT_NODISCARD auto InferElementCount( Format dataType, core::usize sizeBytes ) -> core::usize;

    /**
     * Returns the value produced by IsBuffer.
     */
    MKT_NODISCARD auto IsBuffer( ResourceType type ) noexcept -> bool;

    /**
     * Returns the value produced by IsTexture.
     */
    MKT_NODISCARD auto IsTexture( ResourceType type ) noexcept -> bool;

    /**
     * Compares a queue type against a list of queue types.
     *
     * @param target Target queue types we are looking for.
     * @param comp List of queue types to compare against.
     * @returns True if any of queue types matches the given one.
     */
    MKT_NODISCARD auto IsQueueAny( QueueType target, std::initializer_list<QueueType> comp ) noexcept -> bool;

    /**
     * Returns the value produced by IsSampler.
     */
    MKT_NODISCARD auto IsSampler( ResourceType type ) noexcept -> bool;

    /**
     * Returns the value produced by IsMultiple.
     */
    MKT_NODISCARD auto IsMultiple( core::usize value, core::usize compare ) -> bool;

    /**
     * Performs the operation represented by NextMultiple.
     */
    MKT_NODISCARD auto NextMultiple( core::usize value, core::usize multiple ) -> core::usize;

    /**
     * Returns the type of the device based of description
     *     Discrete -> eDiscrete
     *     Integrated -> eIntegrated
     *     SoftwareRasterizer -> eSoftwareRasterizer
     *
     * @param type Description of the type od device
     */
    MKT_NODISCARD auto InferGpuDeviceType( eastl::string_view type ) -> GpuDeviceType;

    enum class QueryType : core::u32;
    enum class PipelineStatistic : core::u32;

    /**
     * Retrieves a GPU query kind's diagnostic name.
     * @param type GPU query kind to name.
     * @returns Static query-kind name.
     */
    auto GetQueryTypeName( QueryType type ) -> core::cstr;

    /**
     * Retrieves a pipeline statistic's diagnostic name.
     * @param statistic Pipeline statistic to name.
     * @returns Static pipeline-statistic name.
     */
    auto GetPipelineStatisticName( PipelineStatistic statistic ) -> core::cstr;

}// namespace mikoto::renderer::rhi

#endif// MIKOTO_RENDERER_RHI_UTILITY_HH
