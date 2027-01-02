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

#include <EASTL/array.h>

#include <FrameGraph/FGTypes.hh>

#include <Logging/Assert.hh>

namespace mikoto::graphics {

    /** What one kind of access at a stage means to the GPU Device. */
    struct StageAccess {
        rhi::BarrierAccessFlags mAccess{ rhi::BarrierAccessFlagsBits::None };
        rhi::TextureLayoutFlags mLayout{ rhi::TextureLayoutBits::General };
        rhi::TextureUsageFlags mTextureUsage{ rhi::TextureUsageFlagsBits::None }; /**< What a texture must be created with. */
    };

    /** Everything the graph knows about a stage. */
    struct StageDescription {
        FGPipelineStage mStage{};
        core::cstr mName{};
        rhi::PipelineStageFlags mStages{};

        StageAccess mRead{};
        StageAccess mReadStorage{};
        StageAccess mWrite{};

        core::u32 mPassTypes{};    /**< A bit for each FGPassType that may declare it. */
        bool mIsOnComputeQueue{};  /**< A compute queue has it. */
        bool mHasOwnLayout{};      /**< Also where textures otherwise keep the general layout. */
    };

    // The kinds of passes, after Daxa's validate_attachment_stages:
    // https://github.com/Ipotrick/Daxa/blob/master/src/utils/impl_task_graph.cpp
    // Passes that record nothing ( FGPassType::eGeneric ) may declare any stage.
    static constexpr core::u32 kNoPass{ 0 };
    static constexpr core::u32 kRaster{ BIT_SET( static_cast<core::u32>( FGPassType::eGraphics ) ) };
    static constexpr core::u32 kCompute{ BIT_SET( static_cast<core::u32>( FGPassType::eCompute ) ) };
    static constexpr core::u32 kRays{ BIT_SET( static_cast<core::u32>( FGPassType::eRayTracing ) ) };
    static constexpr core::u32 kTransfer{ BIT_SET( static_cast<core::u32>( FGPassType::eTransfer ) ) };
    static constexpr core::u32 kDecode{ BIT_SET( static_cast<core::u32>( FGPassType::eVideoDecode ) ) };
    static constexpr core::u32 kEncode{ BIT_SET( static_cast<core::u32>( FGPassType::eVideoEncode ) ) };

    static constexpr bool kOnComputeQueue{ true };
    static constexpr bool kOwnLayout{ true };

    using StageBits = rhi::PipelineStageFlagsBits;
    using AccessBits = rhi::BarrierAccessFlagsBits;
    using LayoutBits = rhi::TextureLayoutBits;
    using UsageBits = rhi::TextureUsageFlagsBits;

    /** The same for reads and writes. */
    static constexpr auto DescribeStage( const FGPipelineStage stage, const core::cstr name, const rhi::PipelineStageFlags stages, const StageAccess &access,
        const core::u32 passTypes, const bool isOnComputeQueue = false, const bool hasOwnLayout = false ) -> StageDescription {
        return { stage, name, stages, access, access, access, passTypes, isOnComputeQueue, hasOwnLayout };
    }

    static constexpr auto DescribeStage( const FGPipelineStage stage, const core::cstr name, const rhi::PipelineStageFlags stages, const StageAccess &read,
        const StageAccess &write, const core::u32 passTypes, const bool isOnComputeQueue = false, const bool hasOwnLayout = false ) -> StageDescription {
        return { stage, name, stages, read, read, write, passTypes, isOnComputeQueue, hasOwnLayout };
    }

    static constexpr auto DescribeShader( const FGPipelineStage stage, const core::cstr name, const rhi::PipelineStageFlags stages,
        const core::u32 passTypes, const bool isOnComputeQueue = false ) -> StageDescription {
        constexpr StageAccess read{ AccessBits::ShaderSampledRead, LayoutBits::ShaderResource, UsageBits::ShaderResource };
        constexpr StageAccess readStorage{ AccessBits::ShaderStorageRead, LayoutBits::UnorderedAccess, UsageBits::UnorderedAccess };

        // Shader writes can be read-modify-write operations.
        constexpr StageAccess write{ AccessBits::ShaderStorageRead | AccessBits::ShaderStorageWrite, LayoutBits::UnorderedAccess, UsageBits::UnorderedAccess };

        return { stage, name, stages, read, readStorage, write, passTypes, isOnComputeQueue, false };
    }

    // In the order of FGPipelineStage. Notes:
    // - A small copy uses vkCmdUpdateBuffer, which belongs to the clear stage. Vendor denoisers and upscalers copy inside of their dispatches.
    // - Load operations and blending read a color target that a pass writes. Depth that is only tested is read, in a layout for that.
    // - Structures for rays can be read wherever shaders run ( ray queries ). Uploads may write their descriptors, after they were built.
    static constexpr eastl::array<StageDescription, static_cast<core::usize>( FGPipelineStage::eCount )> kStages{ {
        DescribeStage( FGPipelineStage::eUnknown, "Unknown", StageBits::None, { AccessBits::None, LayoutBits::Unknown }, kNoPass, false, kOwnLayout ),
        DescribeStage( FGPipelineStage::eConstantBuffer, "ConstantBuffer", StageBits::AllGraphics | StageBits::ComputeShader, { AccessBits::ConstantBuffer },
            kRaster | kCompute | kRays, kOnComputeQueue ),
        DescribeStage( FGPipelineStage::eVertexBuffer, "VertexBuffer", StageBits::VertexInput, { AccessBits::VertexAttributeRead }, kRaster ),
        DescribeStage( FGPipelineStage::eIndexBuffer, "IndexBuffer", StageBits::IndexInput, { AccessBits::IndexRead }, kRaster ),
        DescribeStage( FGPipelineStage::eIndirectArgument, "IndirectArgument", StageBits::DrawIndirect, { AccessBits::IndirectCommandRead },
            kRaster | kCompute | kRays, kOnComputeQueue ),

        DescribeShader( FGPipelineStage::eVertexShader, "VertexShader", StageBits::VertexShader, kRaster ),
        DescribeShader( FGPipelineStage::eTaskShader, "TaskShader", StageBits::TaskShader, kRaster ),
        DescribeShader( FGPipelineStage::eMeshShader, "MeshShader", StageBits::MeshShader, kRaster ),
        DescribeShader( FGPipelineStage::ePixelShader, "PixelShader", StageBits::PixelShader, kRaster ),
        DescribeShader( FGPipelineStage::eHullShader, "HullShader", StageBits::HullShader, kRaster ),
        DescribeShader( FGPipelineStage::eDomainShader, "DomainShader", StageBits::DomainShader, kRaster ),
        DescribeShader( FGPipelineStage::eGeometryShader, "GeometryShader", StageBits::GeometryShader, kRaster ),
        DescribeShader( FGPipelineStage::eComputeShader, "ComputeShader", StageBits::ComputeShader, kCompute, kOnComputeQueue ),
        DescribeShader( FGPipelineStage::eRayTracingShader, "RayTracingShader", StageBits::RayTracingShader, kRays, kOnComputeQueue ),

        DescribeStage( FGPipelineStage::eRenderTarget, "RenderTarget", StageBits::RenderTarget,
            { AccessBits::ColorAttachmentRead | AccessBits::ColorAttachmentWrite, LayoutBits::RenderTarget, UsageBits::RenderTarget }, kRaster ),
        DescribeStage( FGPipelineStage::eDepthTarget, "DepthTarget", StageBits::EarlyFragmentTests | StageBits::LateFragmentTests,
            { AccessBits::DepthStencilRead, LayoutBits::DepthStencilReadOnly, UsageBits::DepthTarget },
            { AccessBits::DepthStencilRead | AccessBits::DepthStencilWrite, LayoutBits::DepthStencil, UsageBits::DepthTarget }, kRaster ),
        DescribeStage( FGPipelineStage::eCopy, "Copy", StageBits::Copy | StageBits::Clear,
            { AccessBits::TransferRead, LayoutBits::CopySource, UsageBits::CopySource },
            { AccessBits::TransferWrite, LayoutBits::CopyDest, UsageBits::CopyDest }, kCompute | kTransfer, kOnComputeQueue ),
        DescribeStage( FGPipelineStage::eResolve, "Resolve", StageBits::Resolve,
            { AccessBits::ResolveRead, LayoutBits::ResolveSource, UsageBits::CopySource },
            { AccessBits::ResolveWrite, LayoutBits::ResolveDest, UsageBits::CopyDest }, kRaster | kTransfer ),
        DescribeStage( FGPipelineStage::ePresent, "Present", StageBits::Bottom, { AccessBits::None, LayoutBits::Present }, kNoPass, false, kOwnLayout ),

        DescribeStage( FGPipelineStage::eVideoDecodeSource, "VideoDecodeSource", StageBits::VideoDecode, { AccessBits::VideoDecodeRead }, kDecode ),
        DescribeStage( FGPipelineStage::eVideoDecodeOutput, "VideoDecodeOutput", StageBits::VideoDecode,
            { AccessBits::VideoDecodeWrite, LayoutBits::VideoDecodeOutput }, kDecode, false, kOwnLayout ),
        DescribeStage( FGPipelineStage::eVideoDecodeReference, "VideoDecodeReference", StageBits::VideoDecode,
            { AccessBits::VideoDecodeRead, LayoutBits::VideoDecodeReference },
            { AccessBits::VideoDecodeRead | AccessBits::VideoDecodeWrite, LayoutBits::VideoDecodeReference }, kDecode, false, kOwnLayout ),
        DescribeStage( FGPipelineStage::eVideoEncodeSource, "VideoEncodeSource", StageBits::VideoEncode,
            { AccessBits::VideoEncodeRead, LayoutBits::VideoEncodeSource }, kEncode, false, kOwnLayout ),

        DescribeStage( FGPipelineStage::eAccelStructRead, "AccelStructRead", StageBits::AccelerationStructureBuild,
            { AccessBits::AccelerationStructureRead }, kRaster | kCompute | kRays | kTransfer ),
        DescribeStage( FGPipelineStage::eAccelStructWrite, "AccelStructWrite", StageBits::AccelerationStructureBuild,
            { AccessBits::AccelerationStructureRead | AccessBits::AccelerationStructureWrite }, kRays ),
        DescribeStage( FGPipelineStage::eAccelStructBuildInput, "AccelStructBuildInput", StageBits::AccelerationStructureBuild,
            { AccessBits::AccelerationStructureBuildInputRead }, kRays ),
        DescribeStage( FGPipelineStage::eAccelStructBuildBlas, "AccelStructBuildBlas", StageBits::AccelerationStructureBuild,
            { AccessBits::AccelerationStructureRead | AccessBits::AccelerationStructureWrite }, kRays ),
    } };

    static constexpr auto AreStagesInOrder() -> bool {
        for ( core::usize index{}; index < kStages.size(); ++index ) {
            if ( static_cast<core::usize>( kStages[index].mStage ) != index ) {
                return false;
            }
        }

        return true;
    }

    MKT_STATIC_ASSERT( AreStagesInOrder(), "A stage is found by its place in the table." );

    static auto GetStage( const FGPipelineStage stage ) -> const StageDescription & {
        return kStages[static_cast<core::usize>( stage )];
    }

    static auto GetStageAccess( const FGPipelineStage stage, const FGResourceAccess access ) -> const StageAccess & {
        const auto &description{ GetStage( stage ) };

        if ( IsWriteAccess( access ) ) {
            return description.mWrite;
        }

        return access == FGResourceAccess::eReadStorage ? description.mReadStorage : description.mRead;
    }

    // TODO: Move somewhere else
    static bool gGeneralTextureLayout{};

    auto SetGeneralTextureLayout( bool enabled ) -> void {
        gGeneralTextureLayout = enabled;
    }

    auto GetTextureLayout( const FGPipelineStage stage, const FGResourceAccess access ) -> rhi::TextureLayoutFlags {
        const bool isGeneral{ gGeneralTextureLayout && !GetStage( stage ).mHasOwnLayout };
        return isGeneral ? rhi::TextureLayoutBits::General : GetStageAccess( stage, access ).mLayout;
    }

    auto GetTextureUsage( const FGPipelineStage stage, const FGResourceAccess access ) -> rhi::TextureUsageFlags {
        return GetStageAccess( stage, access ).mTextureUsage;
    }

    auto GetResourceUsage( const FGResourceType type, const FGPipelineStage stage, const FGResourceAccess access ) -> rhi::ResourceUsage {
        const bool isTexture{ type == FGResourceType::eTexture };
        auto barrierAccess{ access == FGResourceAccess::eNone ? rhi::BarrierAccessFlagsBits::None : GetStageAccess( stage, access ).mAccess };

        // Shaders sample textures. What they read from buffers has a name of its own.
        if ( !isTexture && barrierAccess == rhi::BarrierAccessFlagsBits::ShaderSampledRead ) {
            barrierAccess = rhi::BarrierAccessFlagsBits::StructuredBufferRead;
        }

        return {
            .mStages = GetStage( stage ).mStages,
            .mAccess = barrierAccess,
            .mLayout = isTexture ? GetTextureLayout( stage, access ) : rhi::TextureLayoutBits::Unknown,
        };
    }

    auto IsComputeQueueStage( const FGPipelineStage stage ) -> bool {
        return GetStage( stage ).mIsOnComputeQueue;
    }

    auto IsStageAllowed( const FGPassType type, const FGPipelineStage stage ) -> bool {
        return type == FGPassType::eGeneric || ( GetStage( stage ).mPassTypes & BIT_SET( static_cast<core::u32>( type ) ) ) != 0;
    }

    auto GetPipelineStageName( const FGPipelineStage stage ) -> core::cstr {
        return GetStage( stage ).mName;
    }

    auto GetPassTypeName( FGPassType type ) -> core::cstr {
        switch ( type ) {
            case FGPassType::eGraphics:
                return "Raster";
            case FGPassType::eCompute:
                return "Compute";
            case FGPassType::eRayTracing:
                return "RayTracing";
            case FGPassType::eTransfer:
                return "Transfer";
            case FGPassType::eVideoDecode:
                return "VideoDecode";
            case FGPassType::eVideoEncode:
                return "VideoEncode";
            case FGPassType::eGeneric:
                return "General";
        }

        return "Unknown";
    }

    auto GetDefaultQueue( FGPassType type ) -> rhi::QueueType {
        switch ( type ) {
            case FGPassType::eVideoDecode:
                return rhi::QueueType::eVideoDecode;
            case FGPassType::eVideoEncode:
                return rhi::QueueType::eVideoEncode;
            default:
                return rhi::QueueType::eGraphics;
        }
    }

}// namespace mikoto::graphics
