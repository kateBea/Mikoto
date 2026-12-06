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

#include <EASTL/algorithm.h>

#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryCullModule.hh>

namespace mikoto::renderer {

    static constexpr core::u32 kMeshletDispatchLimit{ 65'535 };
    static constexpr core::u32 kMeshletCullGroupSize{ 64 };
    // Three native indirect group counts followed by one alignment word.
    static constexpr core::u32 kMeshletDispatchHeaderBytes{ sizeof( core::u32 ) * 4 };
    static constexpr core::usize kMeshletDispatchAlignment{ 16 };
    static constexpr core::usize kMeshletVisibilityBudget{ 64 * 1024 * 1024 };

    struct MeshletCullFrame {
        eastl::array<core::float4, 6> mPlanes{};
        core::u64 mOcclusionFrame{};
        core::u32 mFrustumEnabled{};
        core::u32 mPadding{};
    };

    auto GeometryCullModule::RegisterMeshletCullPass( FrameGraph &graph, MeshletCullingMode mode ) -> void {
        auto &info{ graph.GetOrCreate<GeometryCullModuleInfo>() };
        info.mMeshletCullFrame = graph.Create( FGBufferDescription{}
            .SetName( "MeshletCull_Frame" )
            .SetSizeBytes( sizeof( MeshletCullFrame ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest ) );

        if ( mode == MeshletCullingMode::eCompute ) {
            info.mVisibleMeshlets = graph.Create( FGBufferDescription{}
                .SetName( "MeshletCull_Visible" )
                .SetSizeBytes( kMeshletDispatchHeaderBytes )
                .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::IndirectDraw ) );
            info.mMeshletDispatchOffsets = graph.Create( FGBufferDescription{}
                .SetName( "MeshletCull_DispatchOffsets" )
                .SetSizeBytes( sizeof( core::u32 ) )
                .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest ) );
        }

        graph.RegisterPass(
            "MeshletCull_Prepare",
            FGPassType::eTransfer,
            [mode]( FGNodeBuilder &builder, core::Blackboard &blackboard ) {
                const auto &data{ blackboard.Get<GeometryCullModuleInfo>() };
                // These dependencies also order CPU address/chunk preparation after
                // geometry growth and instance preparation, as in the water uploader.
                for ( auto buffer: { data.mGeometryBuffer, data.mAttributeBuffer, data.mMeshletBuffer, data.mIndirectBuffer } ) {
                    builder.UseResource( buffer, FGPipelineStage::eCopy, FGResourceAccess::eRead );
                }
                builder.UseResource( data.mMeshletCullFrame, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
                if ( mode == MeshletCullingMode::eCompute ) {
                    builder.UseResource( data.mMeshletDispatchOffsets, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
                }
            },
            [this, mode]( CommandContext &context, core::Blackboard &blackboard ) {
                auto &data{ blackboard.Get<GeometryCullModuleInfo>() };
                data.mMeshletCullBatches.clear();
                data.mMeshletDispatchCount = 0;
                const auto rows{ glm::transpose( mCamera ? mCamera->GetViewProjection() : core::float4x4{ 1.0f } ) };
                const MeshletCullFrame frame{
                    .mPlanes = { rows[3] + rows[0], rows[3] - rows[0], rows[3] + rows[1], rows[3] - rows[1], rows[2], rows[3] - rows[2] },
                    .mOcclusionFrame = data.mOcclusionFrameBuffer.mHandle ? context.GetDeviceBufferAddress( data.mOcclusionFrameBuffer ) : 0,
                    .mFrustumEnabled = mCamera && mFrustumCullingEnabled ? 1u : 0u,
                };
                context.Copy( data.mMeshletCullFrame, 0, &frame, sizeof( frame ) );
                MeshletDrawParameters parameters{
                    .mGeometry = context.GetDeviceBufferAddress( data.mGeometryBuffer ),
                    .mSkinning = context.GetDeviceBufferAddress( data.mSkinningBuffer ),
                    .mAttributes = context.GetDeviceBufferAddress( data.mAttributeBuffer ),
                    .mCamera = context.GetDeviceBufferAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mMaterials = context.GetDeviceBufferAddress( data.mMaterialsBuffer ),
                    .mDrawCommands = context.GetDeviceBufferAddress( data.mIndirectBuffer ),
                    .mSampler = context.PushSampler( data.mMaterialSampler ),
                    .mCullFrame = context.GetDeviceBufferAddress( data.mMeshletCullFrame ),
                    .mCullMode = core::as<core::u32>( mode ),
                };
                const auto arena{ context.GetDeviceBufferAddress( data.mMeshletBuffer ) };
                core::usize streamBytes{};
                eastl::vector<core::u32> dispatchOffsets{};

                for ( const auto &draw: GetMeshletDebugDraws() ) {
                    const auto meshBase{ arena + draw.mMeshletOffset };
                    parameters.mMeshlets = meshBase + draw.mMeshlets.mDescriptions;
                    parameters.mMeshletVertices = meshBase + draw.mMeshlets.mVertices;
                    parameters.mMeshletTriangles = meshBase + draw.mMeshlets.mTriangles;
                    parameters.mTriangleMeshletIds = meshBase + draw.mMeshlets.mTriangleMeshletIds;
                    parameters.mDrawIndex = draw.mDrawIndex;
                    parameters.mColorSeed = draw.mColorSeed;

                    for ( core::u32 meshlet{}; meshlet < draw.mMeshlets.mCount; ) {
                        const auto meshletCount{ eastl::min( kMeshletDispatchLimit, draw.mMeshlets.mCount - meshlet ) };
                        const auto instanceLimit{ kMeshletDispatchLimit / meshletCount };
                        for ( core::u32 instance{}; instance < draw.mInstanceCount; ) {
                            const auto instances{ eastl::min( instanceLimit, draw.mInstanceCount - instance ) };
                            parameters.mFirstInstance = draw.mFirstInstance + instance;
                            parameters.mMeshletOffset = meshlet;
                            parameters.mMeshletCount = meshletCount;
                            parameters.mJobCount = meshletCount * instances;
                            parameters.mCullMode = core::as<core::u32>( mode );
                            core::u32 streamOffset{};
                            if ( mode == MeshletCullingMode::eCompute ) {
                                const core::usize bytes{ kMeshletDispatchHeaderBytes + parameters.mJobCount * sizeof( core::u32 ) };
                                if ( bytes <= kMeshletVisibilityBudget - streamBytes ) {
                                    streamOffset = core::as<core::u32>( streamBytes );
                                    dispatchOffsets.push_back( streamOffset / sizeof( core::u32 ) );
                                    streamBytes += ( bytes + kMeshletDispatchAlignment - 1 ) & ~( kMeshletDispatchAlignment - 1 );
                                }
                                else {
                                    // Keep diagnostics bounded on extremely instanced scenes.
                                    // Uncompacted chunks remain visible rather than disappearing.
                                    parameters.mCullMode = core::as<core::u32>( MeshletCullingMode::eDisabled );
                                }
                            }
                            data.mMeshletCullBatches.push_back( MeshletCullBatch{ .mParameters = parameters, .mStreamOffset = streamOffset } );
                            instance += instances;
                        }
                        meshlet += meshletCount;
                    }
                }

                if ( mode == MeshletCullingMode::eCompute ) {
                    context.EnsureBufferCapacity( data.mVisibleMeshlets, eastl::max( streamBytes, core::usize{ kMeshletDispatchHeaderBytes } ) );
                    context.EnsureBufferCapacity( data.mMeshletDispatchOffsets, eastl::max( dispatchOffsets.size(), core::usize{ 1 } ) * sizeof( core::u32 ) );
                    data.mMeshletDispatchCount = core::as<core::u32>( dispatchOffsets.size() );
                    if ( !dispatchOffsets.empty() ) {
                        context.Copy( data.mMeshletDispatchOffsets, 0, dispatchOffsets.data(), dispatchOffsets.size() * sizeof( core::u32 ) );
                    }
                    const auto visible{ context.GetDeviceBufferAddress( data.mVisibleMeshlets ) };
                    for ( auto &batch: data.mMeshletCullBatches ) {
                        batch.mParameters.mVisibleMeshlets = visible + batch.mStreamOffset;
                    }
                }
            } );

        if ( mode != MeshletCullingMode::eCompute ) {
            return;
        }
        const auto resetPipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "MeshletCull_ResetPipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "MeshletCullReset_Comp.slang", FGStageType::eCompute ) ) };
        const auto cullPipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "MeshletCull_ComputePipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "MeshletCull_Comp.slang", FGStageType::eCompute ) ) };
        graph.RegisterPass(
            "MeshletCull_Reset",
            FGPassType::eCompute,
            []( FGNodeBuilder &builder, core::Blackboard &blackboard ) {
                const auto &data{ blackboard.Get<GeometryCullModuleInfo>() };
                builder.UseResource( data.mMeshletDispatchOffsets, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                builder.UseResource( data.mVisibleMeshlets, FGPipelineStage::eComputeShader, FGResourceAccess::eWrite );
            },
            [resetPipeline]( CommandContext &context, core::Blackboard &blackboard ) {
                const auto &data{ blackboard.Get<GeometryCullModuleInfo>() };
                if ( data.mMeshletDispatchCount == 0 ) {
                    return;
                }
                struct Parameters {
                    core::u64 mStream{};
                    core::u64 mOffsets{};
                    core::u32 mCount{};
                } parameters{
                    .mStream = context.GetDeviceBufferAddress( data.mVisibleMeshlets ),
                    .mOffsets = context.GetDeviceBufferAddress( data.mMeshletDispatchOffsets ),
                    .mCount = data.mMeshletDispatchCount,
                };
                context.BindPipeline( resetPipeline );
                context.PushConstants( parameters );
                context.Dispatch( ( data.mMeshletDispatchCount + kMeshletCullGroupSize - 1 ) / kMeshletCullGroupSize, 1, 1 );
            } );
        graph.RegisterPass(
            "MeshletCull_Compute",
            FGPassType::eCompute,
            []( FGNodeBuilder &builder, core::Blackboard &blackboard ) {
                const auto &data{ blackboard.Get<GeometryCullModuleInfo>() };
                for ( auto buffer: { data.mGeometryBuffer, data.mMeshletBuffer, data.mIndirectBuffer, data.mMeshletCullFrame } ) {
                    builder.UseResource( buffer, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                }
                if ( data.mOcclusionFrameBuffer.mHandle ) {
                    builder.UseResource( data.mOcclusionFrameBuffer, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                    for ( core::u32 level{}; level < data.mHiZLevelCount; ++level ) {
                        builder.UseResource( data.mHiZLevels[level], FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                    }
                }
                builder.UseResource( data.mVisibleMeshlets, FGPipelineStage::eComputeShader, FGResourceAccess::eWrite );
            },
            [cullPipeline]( CommandContext &context, core::Blackboard &blackboard ) {
                context.BindPipeline( cullPipeline );
                for ( const auto &batch: blackboard.Get<GeometryCullModuleInfo>().mMeshletCullBatches ) {
                    if ( batch.mParameters.mCullMode != core::as<core::u32>( MeshletCullingMode::eCompute ) ) {
                        continue;
                    }
                    context.PushConstants( batch.mParameters );
                    context.Dispatch( ( batch.mParameters.mJobCount + kMeshletCullGroupSize - 1 ) / kMeshletCullGroupSize, 1, 1 );
                }
            } );
    }

}// namespace mikoto::renderer
