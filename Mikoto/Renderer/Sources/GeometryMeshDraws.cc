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

#include <cstring>

#include <EASTL/algorithm.h>

#include <Core/String.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryCullModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryMeshDraws.hh>

namespace mikoto::renderer {

    static auto DispatchMeshCullGroups( CommandContext &context, core::u32 count ) -> void {
        if ( count != 0 ) {
            context.Dispatch( eastl::min( count, kGeometryMeshDispatchLimit ),
                ( count + kGeometryMeshDispatchLimit - 1 ) / kGeometryMeshDispatchLimit, 1 );
        }
    }

    auto RegisterGeometryMeshDraws( FrameGraph &graph, core::cstr name,
        GeometryCullModule &geometry, GeometryMeshDrawStream &stream, FGBufferHandle commands,
        GeometryMeshStreamGetter getStream, GeometryMeshCommandGetter getCommands, GeometryMeshCullView cullView ) -> void 
    {
        const bool lightView{ cullView == GeometryMeshCullView::eLight || cullView == GeometryMeshCullView::eUnculledLight };
        const auto &data{ graph.GetData<GeometryCullModuleInfo>() };
        stream.mLightView = lightView;
        // Shadow maps need light-local rejection before mesh export. Task parents
        // filter all coverage classes: depth-only cutouts have no blending order.
        stream.mCullingMode = lightView ?
            ( data.mUseShadowTaskShaders && data.mMeshCullingMode != MeshletCullingMode::eDisabled ?
                MeshletCullingMode::eTask : MeshletCullingMode::eDisabled ) : data.mMeshCullingMode;

        stream.mBuffer = graph.Create( FGBufferDescription{}
            .SetName( string::Format( "{}_Records", name ) )
            .SetSizeBytes( sizeof( GeometryMeshDrawRecord ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured |
                rhi::BufferUsageFlagsBits::IndirectDraw | rhi::BufferUsageFlagsBits::CopyDest ) );

        if ( !lightView && stream.mCullingMode != MeshletCullingMode::eDisabled ) {
            stream.mCullFrame = graph.Create( FGBufferDescription{}
                .SetName( string::Format( "{}_CullFrame", name ) )
                .SetSizeBytes( sizeof( GeometryMeshCullFrame ) )
                .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest ) );
        }

        if ( stream.mCullingMode == MeshletCullingMode::eCompute ) {
            stream.mCullGroups = graph.Create( FGBufferDescription{}
                .SetName( string::Format( "{}_CullGroups", name ) )
                .SetSizeBytes( sizeof( GeometryMeshCullGroup ) )
                .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest ) );

            stream.mVisibleJobs = graph.Create( FGBufferDescription{}
                .SetName( string::Format( "{}_VisibleJobs", name ) )
                .SetSizeBytes( sizeof( core::u32 ) )
                .SetUsage( rhi::BufferUsageFlagsBits::Structured ) );
        }

        graph.RegisterPass(
            string::Format( "{}_Prepare", name ),
            FGPassType::eTransfer,
            [getStream, commands, cullView]( FGNodeBuilder &builder, core::Blackboard &blackboard ) {
                const auto &data{ blackboard.Get<GeometryCullModuleInfo>() };
                const auto &output{ getStream( blackboard ) };
                for ( auto buffer: { data.mGeometryBuffer, data.mMeshletBuffer, data.mIndexBuffer, commands } ) {
                    builder.UseResource( buffer, FGPipelineStage::eCopy, FGResourceAccess::eRead );
                }
                
                if ( output.mLightView ) {
                    builder.UseResource( data.mDrawBoundsBuffer, FGPipelineStage::eCopy, FGResourceAccess::eRead );
                }

                builder.UseResource( output.mBuffer, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
                if ( output.mCullFrame.mHandle ) {
                    builder.UseResource( output.mCullFrame, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
                }

                if ( output.mCullGroups.mHandle ) {
                    builder.UseResource( output.mCullGroups, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
                }

                if ( cullView == GeometryMeshCullView::eCameraDepth && data.mOcclusionFrameBuffer.mHandle ) {
                    builder.UseResource( data.mOcclusionFrameBuffer, FGPipelineStage::eCopy, FGResourceAccess::eRead );
                }
            },
            [&geometry, getStream, getCommands, commands, cullView]( CommandContext &context, core::Blackboard &blackboard ) {
                auto &output{ getStream( blackboard ) };
                const auto source{ getCommands() };
                const auto &data{ blackboard.Get<GeometryCullModuleInfo>() };

                const auto commandAddress{ context.GetDeviceBufferAddress( commands ) };
                const auto arena{ context.GetDeviceBufferAddress( data.mMeshletBuffer ) };
                const auto indexAddress{ context.GetDeviceBufferAddress( data.mIndexBuffer ) };
                const auto geometryAddress{ context.GetDeviceBufferAddress( data.mGeometryBuffer ) };
                
                // Filtered light commands have their own ordering. Only the
                // original stream indexes the camera-independent draw bounds.
                core::u64 frameAddress{ cullView == GeometryMeshCullView::eUnculledLight ?
                    context.GetDeviceBufferAddress( data.mDrawBoundsBuffer ) : 0 };

                auto mode{ output.mCullingMode };
                if ( output.mCullFrame.mHandle ) {
                    const auto frame{ geometry.GetMeshletCullFrame( context, data, cullView == GeometryMeshCullView::eCameraDepth ) };
                    
                    context.Copy( output.mCullFrame, 0, &frame, sizeof( frame ) );

                    frameAddress = context.GetDeviceBufferAddress( output.mCullFrame );
                    if ( mode == MeshletCullingMode::eCompute && frame.mFrustumEnabled == 0 && frame.mOcclusionFrame == 0 ) {
                        mode = MeshletCullingMode::eDisabled;
                    }
                }
                const eastl::array<core::u64, 5> addresses{ arena, geometryAddress, indexAddress, commandAddress, frameAddress };
                const auto revision{ geometry.GetMeshDrawRevision() };
                const auto settingsRevision{ geometry.GetRevision() };

                // Light-local CPU lists can change independently of the scene's
                // command revision. Original camera/unculled lists are immutable
                // between membership/order edits; do not walk 300k static draws
                // again just because the camera or GPU visibility changed.
                const bool cacheable{ cullView != GeometryMeshCullView::eLight };
                if ( cacheable && output.mPrepared && output.mPreparedRevision == revision &&
                     output.mPreparedSettingsRevision == settingsRevision && output.mPreparedCommandCount == source.size() &&
                     output.mPreparedAddresses == addresses && output.mPreparedMode == mode ) {
                    return;
                }

                output.mRecords.swap( output.mPreviousRecords );
                output.mRecords.clear();
                output.mCullGroupCount = 0;
                core::usize visibleBytes{};

                // Work scales with draw batches/chunks, not a traversal of every
                // instance. Resolve addresses after arena growth on this frame.
                for ( core::u32 drawIndex{}; drawIndex < source.size(); ++drawIndex ) {
                    const auto &draw{ source[drawIndex] };
                    if ( draw.mInstanceCount == 0 || draw.mIndexCount < 3 ) {
                        continue;
                    }

                    const bool ordered{ geometry.IsMeshDrawBlended( draw.mFirstInstance ) };
                    const auto &allocation{ geometry.GetMeshAllocation( draw.mFirstInstance ) };
                    const auto &meshlets{ ordered ? allocation.mOrderedMeshlets : allocation.mMeshlets };
                    
                    const bool fallback{ meshlets.mCount == 0 };
                    const auto triangles{ draw.mIndexCount / 3 };

                    const auto jobsPerInstance{ fallback ? ( triangles + kGeometryMeshOrderedTriangles - 1 ) / kGeometryMeshOrderedTriangles : meshlets.mCount };
                    
                    core::u32 commandCount{ 1 };

                    const bool instanceCullable{ geometry.IsMeshDrawCullable( draw.mFirstInstance ) };

                    // Coalesce only identical mesh/classification runs. Filtered
                    // light lists retain their view boundaries. Each original
                    // command remains addressable, including Hi-Z zero counts.
                    // Niagara likewise consumes GPU command/job streams rather
                    // than issuing a CPU dispatch for every visible object:
                    // https://github.com/zeux/niagara/blob/master/src/shaders/tasksubmit.comp.glsl
                    // Here bounded chunks reuse Mikoto's compute/task cullers.
                    if ( cacheable && draw.mInstanceCount == 1 ) {
                        while ( drawIndex + commandCount < source.size() ) {
                            const auto &next{ source[drawIndex + commandCount] };
                            if ( next.mInstanceCount != 1 || next.mIndexCount != draw.mIndexCount ||
                                 next.mFirstIndex != draw.mFirstIndex || next.mVertexOffset != draw.mVertexOffset ||
                                 &geometry.GetMeshAllocation( next.mFirstInstance ) != &allocation ||
                                 geometry.IsMeshDrawBlended( next.mFirstInstance ) != ordered ||
                                 geometry.IsMeshDrawCullable( next.mFirstInstance ) != instanceCullable ) {
                                break;
                            }
                            ++commandCount;
                        }
                    }
                    const bool multipleCommands{ commandCount > 1 };
                    const auto meshBase{ arena + allocation.mMeshletOffset };
                    const core::u64 jobs{ core::u64{ jobsPerInstance } * ( multipleCommands ? commandCount : draw.mInstanceCount ) };

                    // Deforming bounds are deliberately conservative. Avoid cull
                    // passes for work which must stay visible, and for a single
                    // meshlet already tested by the existing draw-level culler.
                    const bool cullable{ output.mLightView ||
                        ( !fallback && instanceCullable && ( jobsPerInstance > 1 || draw.mInstanceCount > 1 || multipleCommands ) ) };
                    for ( core::u64 firstJob{}; firstJob < jobs; firstJob += kGeometryMeshDispatchLimit ) {
                        GeometryMeshDrawRecord record{
                            .mDrawIndex = drawIndex,
                            .mFirstJob = firstJob,
                            .mJobsPerInstance = jobsPerInstance,
                            .mJobCapacity = core::as<core::u32>( eastl::min( jobs - firstJob, core::u64{ kGeometryMeshDispatchLimit } ) ),
                            .mTriangleStride = fallback ? 0u : ordered ? core::as<core::u32>( sizeof( core::u32 ) ) : core::as<core::u32>( sizeof( MeshletTriangle ) ),
                            .mCullingMode = core::as<core::u32>( cullable ? mode : MeshletCullingMode::eDisabled ),
                            .mGeometry = geometryAddress,
                            .mIndices = indexAddress,
                            .mMeshlets = meshBase + meshlets.mDescriptions,
                            .mMeshletVertices = meshBase + meshlets.mVertices,
                            .mMeshletTriangles = meshBase + meshlets.mTriangles,
                            .mDrawCommands = commandAddress,
                            .mCullFrame = frameAddress,
                            .mFlags = ( !output.mLightView && ( ordered || fallback ) ? kGeometryMeshOrderedBit : 0u ) |
                                ( ( cullView == GeometryMeshCullView::eLight || cullView == GeometryMeshCullView::eUnculledLight ) &&
                                  data.mMeshCullingMode != MeshletCullingMode::eDisabled ? kGeometryMeshLightCullBit : 0u ) |
                                ( multipleCommands ? kGeometryMeshMultiDrawBit : 0u ),
                        };

                        if ( record.mCullingMode == core::as<core::u32>( MeshletCullingMode::eCompute ) ) {
                            const core::usize bytes{ record.mJobCapacity * sizeof( core::u32 ) };
                            if ( !fallback && bytes <= kGeometryMeshVisibleBudget - visibleBytes ) {
                                record.mVisibleJobs = visibleBytes;
                                visibleBytes += bytes;
                                record.mCullGroupOffset = output.mCullGroupCount;
                                record.mCullGroupCount = ( record.mJobCapacity + kGeometryMeshCullGroupSize - 1 ) / kGeometryMeshCullGroupSize;
                                output.mCullGroupCount += record.mCullGroupCount;
                            }
                            else {
                                // Bound the runtime scratch allocation. Capacity exhaustion
                                // retains direct draws; it must never make geometry disappear.
                                record.mCullingMode = core::as<core::u32>( MeshletCullingMode::eDisabled );
                            }
                        }
                        output.mRecords.push_back( record );
                    }
                    drawIndex += commandCount - 1;
                }
                bool groupsMoved{};
                if ( output.mCullingMode == MeshletCullingMode::eCompute ) {
                    context.EnsureBufferCapacity( output.mVisibleJobs, eastl::max( visibleBytes, sizeof( core::u32 ) ) );
                    groupsMoved = context.EnsureBufferCapacity( output.mCullGroups, eastl::max( core::usize{ output.mCullGroupCount }, core::usize{ 1 } ) * sizeof( GeometryMeshCullGroup ) );
                    const auto visibleAddress{ context.GetDeviceBufferAddress( output.mVisibleJobs ) };
                    for ( auto &record: output.mRecords ) {
                        if ( record.mCullingMode == core::as<core::u32>( MeshletCullingMode::eCompute ) ) {
                            record.mVisibleJobs += visibleAddress;
                        }
                    }
                }
                const bool recordsMoved{ context.EnsureBufferCapacity( output.mBuffer, eastl::max( output.mRecords.size(), core::usize{ 1 } ) * sizeof( GeometryMeshDrawRecord ) ) };
                const bool changed{ output.mRecords.size() != output.mPreviousRecords.size() ||
                    ( !output.mRecords.empty() && std::memcmp( output.mRecords.data(), output.mPreviousRecords.data(), output.mRecords.size() * sizeof( GeometryMeshDrawRecord ) ) != 0 ) };
                
                // GPU counts/masks are refreshed below, but CPU metadata changes only
                // with command membership/order, material classification or arena addresses.
                if ( !output.mRecords.empty() && ( changed || recordsMoved ) ) {
                    context.Copy( output.mBuffer, 0, output.mRecords.data(), output.mRecords.size() * sizeof( GeometryMeshDrawRecord ) );
                }

                if ( changed ) {
                    // Camera motion and GPU visibility do not change this mapping.
                    // Rebuild tile metadata only when the draw/chunk layout changes.
                    output.mGroups.clear();
                    for ( core::u32 index{}; index < output.mRecords.size(); ++index ) {
                        const auto &record{ output.mRecords[index] };
                        for ( core::u32 group{}; group < record.mCullGroupCount; ++group ) {
                            output.mGroups.push_back( GeometryMeshCullGroup{
                                .mRecord = index,
                                .mFirstJob = group * kGeometryMeshCullGroupSize,
                            } );
                        }
                    }
                }

                if ( !output.mGroups.empty() && ( changed || groupsMoved ) ) {
                    context.Copy( output.mCullGroups, 0, output.mGroups.data(), output.mGroups.size() * sizeof( GeometryMeshCullGroup ) );
                }

                output.mPrepared = true;
                output.mPreparedRevision = revision;
                output.mPreparedSettingsRevision = settingsRevision;
                output.mPreparedCommandCount = source.size();
                output.mPreparedMode = mode;
                output.mPreparedAddresses = addresses;
            } );

        const auto argumentsPipeline{ graph.Create( FGPipelineDescription{}
            .SetName( string::Format( "{}_ArgumentsPipeline", name ) )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "GeometryMeshArguments_Comp.slang", FGStageType::eCompute ) ) };

        graph.RegisterPass(
            string::Format( "{}_Arguments", name ),
            FGPassType::eCompute,
            [getStream, commands]( FGNodeBuilder &builder, core::Blackboard &blackboard ) {
                builder.UseResource( commands, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                builder.UseResource( getStream( blackboard ).mBuffer, FGPipelineStage::eComputeShader, FGResourceAccess::eWrite );
            },
            [getStream, argumentsPipeline]( CommandContext &context, core::Blackboard &blackboard ) {
                const auto &data{ getStream( blackboard ) };
                if ( data.mRecords.empty() ) {
                    return;
                }
                
                struct Parameters {
                    core::u64 mRecords{};
                    core::u32 mCount{};
                } parameters{
                    .mRecords = context.GetDeviceBufferAddress( data.mBuffer ),
                    .mCount = core::as<core::u32>( data.mRecords.size() ),
                };

                context.BindPipeline( argumentsPipeline );
                context.PushConstants( parameters );
                context.Dispatch( ( parameters.mCount + kGeometryMeshArgumentGroupSize - 1 ) / kGeometryMeshArgumentGroupSize, 1, 1 );
            } );

        if ( stream.mCullingMode != MeshletCullingMode::eCompute ) {
            return;
        }

        const eastl::array<core::cstr, 3> stages{ "Visibility", "Prefix", "Scatter" };
        const eastl::array<core::cstr, 3> shaders{ "GeometryMeshVisibility_Comp.slang", "GeometryMeshPrefix_Comp.slang", "GeometryMeshScatter_Comp.slang" };

        for ( core::u32 stage{}; stage < stages.size(); ++stage ) {
            const auto pipeline{ graph.Create( FGPipelineDescription{}
                .SetName( string::Format( "{}_{}Pipeline", name, stages[stage] ) )
                .SetPipelineType( rhi::PipelineType::eCompute )
                .PushShader( shaders[stage], FGStageType::eCompute ) ) };

            graph.RegisterPass(
                string::Format( "{}_{}", name, stages[stage] ),
                FGPassType::eCompute,
                [getStream, commands, cullView, stage]( FGNodeBuilder &builder, core::Blackboard &blackboard ) {
                    const auto &data{ blackboard.Get<GeometryCullModuleInfo>() };
                    const auto &output{ getStream( blackboard ) };

                    builder.UseResource( output.mBuffer, FGPipelineStage::eComputeShader, stage == 1 ? FGResourceAccess::eWrite : FGResourceAccess::eRead );
                    builder.UseResource( output.mCullGroups, FGPipelineStage::eComputeShader, stage == 2 ? FGResourceAccess::eRead : FGResourceAccess::eWrite );
                    
                    if ( stage == 0 ) {
                        for ( auto buffer: { data.mGeometryBuffer, data.mMeshletBuffer, commands, output.mCullFrame } ) {
                            builder.UseResource( buffer, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                        }

                        if ( cullView == GeometryMeshCullView::eCameraDepth && data.mOcclusionFrameBuffer.mHandle ) {
                            builder.UseResource( data.mOcclusionFrameBuffer, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                            for ( core::u32 level{}; level < data.mHiZLevelCount; ++level ) {
                                builder.UseResource( data.mHiZLevels[level], FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                            }
                        }
                    }

                    if ( stage == 2 ) {
                        builder.UseResource( output.mVisibleJobs, FGPipelineStage::eComputeShader, FGResourceAccess::eWrite );
                    }
                },
                [getStream, stage, pipeline]( CommandContext &context, core::Blackboard &blackboard ) {
                    const auto &data{ getStream( blackboard ) };
                    if ( data.mCullGroupCount == 0 ) {
                        return;
                    }
                    struct Parameters {
                        core::u64 mRecords{};
                        core::u64 mGroups{};
                        core::u32 mCount{};
                    } parameters{
                        .mRecords = context.GetDeviceBufferAddress( data.mBuffer ),
                        .mGroups = context.GetDeviceBufferAddress( data.mCullGroups ),
                        .mCount = stage == 1 ? core::as<core::u32>( data.mRecords.size() ) : data.mCullGroupCount,
                    };

                    context.BindPipeline( pipeline );
                    context.PushConstants( parameters );
                    DispatchMeshCullGroups( context, parameters.mCount );
                } );
        }
    }

    auto UseGeometryMeshDraws( FGNodeBuilder &builder, const GeometryCullModuleInfo &geometry,
        const GeometryMeshDrawStream &stream, FGBufferHandle commands, bool direct ) -> void {

        std::initializer_list<FGBufferHandle> buffers{ 
            geometry.mGeometryBuffer, 
            geometry.mSkinningBuffer, 
            geometry.mSkinningCacheBuffer,
            geometry.mAttributeBuffer,
            geometry.mMeshletBuffer,
            geometry.mIndexBuffer, commands, stream.mBuffer };

        for ( auto buffer: buffers ) {
            builder.UseResource( buffer, FGPipelineStage::eMeshShader, FGResourceAccess::eRead );
        }

        builder.UseResource( stream.mBuffer, FGPipelineStage::eIndirectArgument, FGResourceAccess::eRead );
        if ( !direct && stream.mVisibleJobs.mHandle ) {
            builder.UseResource( stream.mVisibleJobs, FGPipelineStage::eMeshShader, FGResourceAccess::eRead );
        }

        if ( stream.mLightView ) {
            builder.UseResource( geometry.mDrawBoundsBuffer, FGPipelineStage::eMeshShader, FGResourceAccess::eRead );
        }

        if ( !direct && stream.mCullingMode == MeshletCullingMode::eTask ) {
            if ( stream.mLightView ) {
                builder.UseResource( geometry.mDrawBoundsBuffer, FGPipelineStage::eTaskShader, FGResourceAccess::eRead );
            }
            for ( auto buffer: { geometry.mGeometryBuffer, geometry.mMeshletBuffer, commands, stream.mBuffer } ) {
                builder.UseResource( buffer, FGPipelineStage::eTaskShader, FGResourceAccess::eRead );
            }
            if ( stream.mLightView ) {
                return;
            }

            builder.UseResource( stream.mCullFrame, FGPipelineStage::eTaskShader, FGResourceAccess::eRead );
            // Ordered materials and conservative fallbacks use a mesh-only PSO
            // in task mode; its inline culler reads the same per-view data.
            builder.UseResource( stream.mCullFrame, FGPipelineStage::eMeshShader, FGResourceAccess::eRead );

            // Seed frames carry no Hi-Z pointer; declaring an unwritten pyramid
            // here would create a depth -> culling -> depth cycle.
            if ( &stream != &geometry.mSeedMeshDraws && geometry.mOcclusionFrameBuffer.mHandle ) {
                builder.UseResource( geometry.mOcclusionFrameBuffer, FGPipelineStage::eTaskShader, FGResourceAccess::eRead );
                builder.UseResource( geometry.mOcclusionFrameBuffer, FGPipelineStage::eMeshShader, FGResourceAccess::eRead );

                for ( core::u32 level{}; level < geometry.mHiZLevelCount; ++level ) {
                    builder.UseResource( geometry.mHiZLevels[level], FGPipelineStage::eTaskShader, FGResourceAccess::eRead );
                    builder.UseResource( geometry.mHiZLevels[level], FGPipelineStage::eMeshShader, FGResourceAccess::eRead );
                }
            }
        }
    }

}// namespace mikoto::renderer
