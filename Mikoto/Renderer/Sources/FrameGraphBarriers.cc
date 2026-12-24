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

#include <EASTL/fixed_vector.h>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Logging/Assert.hh>

#include <Renderer/Core/FrameGraphBarriers.hh>
#include <Renderer/Rhi/Denoiser.hh>
#include <Renderer/Rhi/Texture.hh>

namespace mikoto::renderer {

    /**
     * @brief Maps a graph stage to synchronization stages.
     * @param state Frame-graph pipeline stage.
     * @returns Participating RHI pipeline-stage flags.
     */
    MKT_NODISCARD static constexpr auto GetPipelineStages( const FGPipelineStage state ) -> renderer::rhi::PipelineStageFlags {
        switch ( state ) {
            case FGPipelineStage::eUnknown:
                return renderer::rhi::PipelineStageFlagsBits::None;

            case FGPipelineStage::eConstantBuffer:
                return renderer::rhi::PipelineStageFlagsBits::AllGraphics | renderer::rhi::PipelineStageFlagsBits::ComputeShader;
            case FGPipelineStage::eVertexBuffer:
                return renderer::rhi::PipelineStageFlagsBits::VertexInput;
            case FGPipelineStage::eIndexBuffer:
                return renderer::rhi::PipelineStageFlagsBits::IndexInput;
            case FGPipelineStage::eIndirectArgument:
                return renderer::rhi::PipelineStageFlagsBits::DrawIndirect;

            case FGPipelineStage::eTaskShader:
                return rhi::PipelineStageFlagsBits::TaskShader;
            case FGPipelineStage::eMeshShader:
                return rhi::PipelineStageFlagsBits::MeshShader;
            case FGPipelineStage::eVertexShader:
                return renderer::rhi::PipelineStageFlagsBits::VertexShader;
            case FGPipelineStage::eHullShader:
                return renderer::rhi::PipelineStageFlagsBits::HullShader;
            case FGPipelineStage::eDomainShader:
                return renderer::rhi::PipelineStageFlagsBits::DomainShader;
            case FGPipelineStage::eGeometryShader:
                return renderer::rhi::PipelineStageFlagsBits::GeometryShader;
            case FGPipelineStage::eComputeShader:
                return renderer::rhi::PipelineStageFlagsBits::ComputeShader;
            case FGPipelineStage::eRayTracingShader:
                return renderer::rhi::PipelineStageFlagsBits::RayTracingShader;
            case FGPipelineStage::ePixelShader:
                return renderer::rhi::PipelineStageFlagsBits::PixelShader;

            case FGPipelineStage::eRenderTarget:
                return renderer::rhi::PipelineStageFlagsBits::RenderTarget;
            case FGPipelineStage::eDepthTarget:
                return renderer::rhi::PipelineStageFlagsBits::EarlyFragmentTests | renderer::rhi::PipelineStageFlagsBits::LateFragmentTests;

            // Small Copy uploads use vkCmdUpdateBuffer (CLEAR stage);
            // larger uploads use vkCmdCopyBuffer (COPY stage).
            case FGPipelineStage::eCopy:
                return renderer::rhi::PipelineStageFlagsBits::Copy | renderer::rhi::PipelineStageFlagsBits::Clear;
            case FGPipelineStage::eResolve:
                return renderer::rhi::PipelineStageFlagsBits::Resolve;
            case FGPipelineStage::ePresent:
                return renderer::rhi::PipelineStageFlagsBits::Bottom;
            case FGPipelineStage::eVideoDecodeSource:
            case FGPipelineStage::eVideoDecodeOutput:
            case FGPipelineStage::eVideoDecodeReference:
                return rhi::PipelineStageFlagsBits::VideoDecode;
            case FGPipelineStage::eVideoEncodeSource:
                return rhi::PipelineStageFlagsBits::VideoEncode;

            case FGPipelineStage::eAccelStructRead:
            case FGPipelineStage::eAccelStructWrite:
            case FGPipelineStage::eAccelStructBuildInput:
            case FGPipelineStage::eAccelStructBuildBlas:
                return renderer::rhi::PipelineStageFlagsBits::AccelerationStructureBuild;
        }

        return renderer::rhi::PipelineStageFlagsBits::AllCommands;
    }

    /**
     * @brief Derives a barrier-access mask from a declared resource use.
     * @param stage Frame-graph pipeline stage declaring the use.
     * @param access Read or write access declared by the pass.
     * @param type Texture or buffer resource kind.
     * @returns Access flags for the stage, mode and resource kind.
     */
    MKT_NODISCARD static constexpr auto GetBarrierAccess( FGPipelineStage stage, FGResourceAccess access, FGResourceType type ) -> renderer::rhi::BarrierAccessFlags {
        using BAccessFlags = renderer::rhi::BarrierAccessFlagsBits;

        if ( access == FGResourceAccess::eNone ) {
            return BAccessFlags::None;
        }

        const bool writes{ IsWriteAccess( access ) };

        switch ( stage ) {
            case FGPipelineStage::eConstantBuffer:
                return BAccessFlags::ConstantBuffer;
            case FGPipelineStage::eVertexBuffer:
                return BAccessFlags::VertexAttributeRead;
            case FGPipelineStage::eIndexBuffer:
                return BAccessFlags::IndexRead;
            case FGPipelineStage::eIndirectArgument:
                return BAccessFlags::IndirectCommandRead;
            // Load operations, blending, and depth testing can read attachments
            // even when the graph declaration describes a render-target write.
            case FGPipelineStage::eRenderTarget:
                return BAccessFlags::ColorAttachmentRead | BAccessFlags::ColorAttachmentWrite;
            case FGPipelineStage::eDepthTarget:
                // Read-only depth attachments test existing depth without writing it.
                // Their access mask must agree with DepthStencilReadOnly layout.
                return writes ? BAccessFlags::DepthStencilRead | BAccessFlags::DepthStencilWrite : BAccessFlags::DepthStencilRead;
            case FGPipelineStage::eCopy:
                return writes ? BAccessFlags::TransferWrite : BAccessFlags::TransferRead;
            case FGPipelineStage::eResolve:
                return writes ? BAccessFlags::ResolveWrite : BAccessFlags::ResolveRead;
            case FGPipelineStage::eVideoDecodeSource:
                return BAccessFlags::VideoDecodeRead;
            case FGPipelineStage::eVideoDecodeOutput:
                return BAccessFlags::VideoDecodeWrite;
            case FGPipelineStage::eVideoDecodeReference:
                return writes ? BAccessFlags::VideoDecodeRead | BAccessFlags::VideoDecodeWrite : BAccessFlags::VideoDecodeRead;
            case FGPipelineStage::eVideoEncodeSource:
                return BAccessFlags::VideoEncodeRead;
            case FGPipelineStage::ePresent:
            case FGPipelineStage::eUnknown:
                return BAccessFlags::None;
            case FGPipelineStage::eAccelStructRead:
                return BAccessFlags::AccelerationStructureRead;
            case FGPipelineStage::eAccelStructWrite:
            case FGPipelineStage::eAccelStructBuildBlas:
                return BAccessFlags::AccelerationStructureRead | BAccessFlags::AccelerationStructureWrite;
            case FGPipelineStage::eAccelStructBuildInput:
                return BAccessFlags::AccelerationStructureBuildInputRead;
            default:
                if ( writes ) {
                    // Shader writes can be read-modify-write operations.
                    return BAccessFlags::ShaderStorageRead | BAccessFlags::ShaderStorageWrite;
                }

                if ( access == FGResourceAccess::eReadStorage ) {
                    return BAccessFlags::ShaderStorageRead;
                }
                return type == FGResourceType::eTexture ? BAccessFlags::ShaderSampledRead : BAccessFlags::StructuredBufferRead;
        }
    }

    // Synchronization scope on one side of a resource barrier.
    struct BarrierScope {
        renderer::rhi::TextureLayoutFlags mLayout{ renderer::rhi::TextureLayoutBits::Unknown };
        renderer::rhi::PipelineStageFlags mStages{ renderer::rhi::PipelineStageFlagsBits::None };
        renderer::rhi::BarrierAccessFlags mAccess{ renderer::rhi::BarrierAccessFlagsBits::None };
    };

    /**
     * @brief Tells whether a read-after-read barrier adds no dependency.
     * Graph history accumulates every reader scope since the last write. When a new
     * read uses the same layout and its stages and accesses are already part of
     * that accumulated scope, the earlier barrier already made the write visible to
     * it, so emitting another one only adds a pipeline stall.
     * https://docs.vulkan.org/guide/latest/synchronization_examples.html
     * @param type Only textures and buffers are eligible; denoisers keep global barriers.
     * @param beforeKnown False for first uses, which must always transition.
     * @param before Accumulated scope recorded for the resource.
     * @param after Scope required by the consuming pass.
     * @returns True when the barrier can be skipped without changing history.
     */
    MKT_NODISCARD static auto IsBarrierRedundant( FGResourceType type, bool beforeKnown,
        const BarrierScope &before, const BarrierScope &after, bool concurrentWrites ) -> bool {
        using BAccessFlags = renderer::rhi::BarrierAccessFlagsBits;
        using BStageFlags = renderer::rhi::PipelineStageFlagsBits;

        if ( type != FGResourceType::eTexture && type != FGResourceType::eBuffer ) {
            return false;
        }

        if ( !beforeKnown || before.mLayout != after.mLayout ) {
            return false;
        }

        // Within a run of concurrent writes, the barrier before the run already covers a writer
        // whose stages and accesses it named; the writers need no ordering among themselves.
        if ( !concurrentWrites && ( ( before.mAccess & BAccessFlags::Writes ) || ( after.mAccess & BAccessFlags::Writes ) ) ) {
            return false;
        }

        const bool stagesCovered{ !( after.mStages & ~before.mStages ) };
        const bool accessCovered{ !( after.mAccess & ~before.mAccess ) };

        // An empty "before" scope carries no availability from the writer.
        const bool beforeHasScope{ before.mStages != BStageFlags::None };

        return beforeHasScope && stagesCovered && accessCovered;
    }

    auto GetUseScope( FGResourceType type, const FGResourceTrack &usage ) -> FGBarrierHistory {
        FGBarrierHistory scope{
            .mStages = rhi::PipelineStageFlagsBits::None,
            .mAccess = rhi::BarrierAccessFlagsBits::None,
            .mLayout = type == FGResourceType::eTexture ? GetTextureLayout( usage.mStages.front(), usage.mAccess ) : rhi::TextureLayoutBits::Unknown,
            .mIsValid = true,
            .mConcurrentWrite = usage.mAccess == FGResourceAccess::eWriteConcurrent,
        };

        for ( const auto stage: usage.mStages ) {
            scope.mStages |= GetPipelineStages( stage );
            scope.mAccess |= GetBarrierAccess( stage, usage.mAccess, type );
        }

        return scope;
    }

    auto AreSharedReads( const FGBarrierHistory &first, const FGBarrierHistory &second ) -> bool {
        const bool writes{ static_cast<bool>( ( first.mAccess | second.mAccess ) & rhi::BarrierAccessFlagsBits::Writes ) };
        const bool concurrent{ first.mConcurrentWrite && second.mConcurrentWrite };

        return ( !writes || concurrent ) && first.mLayout == second.mLayout;
    }

    auto RecordPassBarriers( rhi::ICommandList &commands, eastl::span<const FGPassBarrier> barriers, bool skipCoveredReads ) -> void {
        MKT_BEGIN_PROFILER();

        if ( barriers.empty() ) {
            return;
        }

        struct PendingState {
            FGResource *mResource{};
            FGBarrierHistory mHistory{};
        };

        renderer::rhi::BarrierDescription description{};
        eastl::fixed_vector<PendingState, 20> pendingStates{};
        pendingStates.reserve( barriers.size() );

        for ( const auto &[entry, required]: barriers ) {
            FGResource &resource{ *entry };

            if ( resource.mType == FGResourceType::eAccelerationStructure ) {
                // Graph edges order build and trace passes. Native Build records the
                // AS-write to AS-read barrier, including BLAS-to-TLAS visibility.
                continue;
            }

            auto *deviceResource{ core::checked_cast<renderer::rhi::DeviceObject *>( resource.mResource.GetPtr() ) };
            const auto &history{ resource.GetBarrierHistory() };
            auto layoutBefore{ history.mLayout };
            auto stageBefore{ history.mStages };
            auto accessBefore{ history.mAccess };

            if ( !history.mIsValid && resource.mIsTransient ) {
                // Aliased memory: discard whatever the previous occupant left, after
                // all earlier work in the submission has finished with that memory.
                layoutBefore = rhi::TextureLayoutBits::Unknown;
                stageBefore = rhi::PipelineStageFlagsBits::AllCommands;
                accessBefore = rhi::BarrierAccessFlagsBits::MemoryRead | rhi::BarrierAccessFlagsBits::MemoryWrite;
            }
            else if ( !history.mIsValid ) {
                // Creation metadata describes only first use. Imported producers
                // seed graph history explicitly; buffers require no image layout.
                if ( resource.mType == FGResourceType::eTexture ) {
                    layoutBefore = core::checked_cast<rhi::ITexture *>( deviceResource )->GetInitialLayout();
                }
                if ( resource.mType != FGResourceType::eTexture || layoutBefore != rhi::TextureLayoutBits::Unknown ) {
                    stageBefore = rhi::PipelineStageFlagsBits::AllCommands;
                    accessBefore = rhi::BarrierAccessFlagsBits::MemoryRead | rhi::BarrierAccessFlagsBits::MemoryWrite;
                }
            }
            // Queue acquisitions and earlier intra-pass copies are more recent
            // than persistent graph history (notably newly decoded video images).
            const auto recorded{ commands.GetResourceUsage( deviceResource ) };

            if ( recorded ) {
                layoutBefore = recorded->mLayout;
                stageBefore = recorded->mStages;
                accessBefore = recorded->mAccess;
            }

            // The scope may cover more than one use: the reads of a read group, and the
            // passes of a barrier group reading the same resource.
            const auto layoutAfter{ required.mLayout };
            const auto stageAfter{ required.mStages };
            const auto accessAfter{ required.mAccess };

            const BarrierScope before{
                .mLayout = layoutBefore,
                .mStages = stageBefore,
                .mAccess = accessBefore,
            };
            const BarrierScope after{
                .mLayout = layoutAfter,
                .mStages = stageAfter,
                .mAccess = accessAfter,
            };

            const bool concurrentWrites{ history.mConcurrentWrite && required.mConcurrentWrite };

            if ( skipCoveredReads && IsBarrierRedundant( resource.mType, history.mIsValid || recorded.has_value(), before, after, concurrentWrites ) ) {
                // An earlier barrier already made the last write visible to these
                // stages and accesses, in this layout. Re-emitting it only stalls.
                continue;
            }

            switch ( resource.mType ) {
                case FGResourceType::eDenoiser: {
                    if ( !core::checked_cast<rhi::DenoiserBase *>( deviceResource )->IsReady() ) {
                        break;
                    }
                    // The SDK owns hidden weights/scratch/history allocations.
                    // Cover those allocations with graph-generated global visibility.
                    description.mMemory.push_back( rhi::MemoryBarrierDescription{
                        .mStageBefore = stageBefore,
                        .mAccessBefore = accessBefore,
                        .mStageAfter = stageAfter,
                        .mAccessAfter = accessAfter,
                    } );
                    break;
                }
                case FGResourceType::eTexture: {
                    description.AddTexture( renderer::rhi::TextureBarrierDescription{}
                            .SetTexture( core::checked_cast<renderer::rhi::ITexture *>( resource.mResource.GetPtr() ) )
                            .SetBeforeLayout( layoutBefore )
                            .SetBeforeStage( stageBefore )
                            .SetBeforeAccess( accessBefore )
                            .SetAfterLayout( layoutAfter )
                            .SetAfterStage( stageAfter )
                            .SetAfterAccess( accessAfter ) );
                    break;
                }

                case FGResourceType::eBuffer: {
                    description.AddBuffer( renderer::rhi::BufferBarrierDescription{}
                            .SetBuffer( core::checked_cast<renderer::rhi::IBuffer *>( resource.mResource.GetPtr() ) )
                            .SetBeforeStage( stageBefore )
                            .SetBeforeAccess( accessBefore )
                            .SetAfterStage( stageAfter )
                            .SetAfterAccess( accessAfter ) );
                    break;
                }

                default:
                    MKT_ASSERT( false, "Unknown resource type" );
                    continue;
            }

            // Keep all outstanding reader scopes until a write or layout change.
            // A barrier is still emitted between reads: it carries availability
            // from the preceding writer to consumers at a different shader stage.
            const auto nextHistory{ history.Next( layoutAfter, stageAfter, accessAfter, required.mConcurrentWrite ) };
            pendingStates.push_back( PendingState{ .mResource = &resource, .mHistory = nextHistory } );
        }

        commands.SetBarrier( description );

        // Publish only after recording. Compilation and skipped passes must not
        // advance either the layout or its access history.
        for ( auto &pending: pendingStates ) {
            pending.mResource->GetBarrierHistory() = pending.mHistory;
        }
    }
}// namespace mikoto::renderer
