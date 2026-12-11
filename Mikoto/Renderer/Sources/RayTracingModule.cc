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

// Ray tracing passes: geometry upload, acceleration-structure build, frame
// constants, the trace dispatch and history. Scene packing lives in
// RayTracingScene.cc and per-frame view/upload preparation in RayTracingFrame.cc.

#include <cmath>
#include <cstring>
#include <exception>
#include <limits>

#include <ankerl/unordered_dense.h>

#include <EASTL/array.h>

#include <glm/gtc/matrix_inverse.hpp>

#include <Animation/AnimationWorld.hh>
#include <Animation/SkinningPalette.hh>
#include <Animation/Utility.hh>

#include <Core/Exception.hh>

#include <Logging/Logger.hh>

#include <Material/Bssrdf.hh>
#include <Material/SurfaceMaterial.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/RayTracingModule.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/ForwardRenderer/Passes/SheenModule.hh>
#include <Renderer/ForwardRenderer/Passes/VolumeModule.hh>
#include <Renderer/RayTracing/RayTracing.hh>
#include <Renderer/Video/Video.hh>

#include <Scene/Camera.hh>
#include <Scene/World.hh>
#include <Scene/Wind.hh>

namespace mikoto::renderer {
    using namespace core;
    using namespace rhi;
    using namespace scene;

    static auto CreateUploadBuffer( FrameGraph &graph, cstr name, usize size, BufferUsageFlags extraUsage = {} ) -> FGBufferHandle {
        return graph.Create( FGBufferDescription{}
            .SetName( name )
            .SetSizeBytes( size )
            .SetUsage( BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopyDest | extraUsage ) );
    }

    auto RayTracingModule::HashBytes( core::u64 &hash, const void *data, core::usize bytes ) -> void {
        const auto *values{ static_cast<const core::ubyte *>( data ) };

        for ( core::usize i{}; i < bytes; ++i ) {
            hash = ( hash ^ values[i] ) * kRevisionHashPrime;
        }
    }

    RayTracingModule::RayTracingModule( rhi::RenderResolution resolution )
        : RayTracingModule{ rhi::GetRenderDimensions( resolution ) } {
    }

    RayTracingModule::RayTracingModule( core::uint2 dimensions )
        : mDimensions{ dimensions } {
    }

    RayTracingModule::~RayTracingModule() = default;

    auto RayTracingModule::RegisterUploadPass( FrameGraph &graph ) -> void {
        RegisterGeometryPreparePass( graph );
        RegisterGeometryTransferPass( graph );
        RegisterDeformPass( graph );
    }

    auto RayTracingModule::RegisterGeometryPreparePass( FrameGraph &graph ) -> void {
        mAttributeBuffer = graph.ImportBuffer(
            "RayTracing_Attributes",
            [this] {
                return mSharedRay ? mSharedRay->mAttributes : eastl::shared_ptr<FGSharedBufferStorage>{};
            } );
        mIndexBuffer = graph.ImportBuffer(
            "RayTracing_Indices",
            [this] {
                return mSharedRay ? mSharedRay->mIndices : eastl::shared_ptr<FGSharedBufferStorage>{};
            } );

        mDeformedBuffer = graph.ImportBuffer(
            "RayTracing_Deformed",
            [this] {
                return mSharedRay ? mSharedRay->mDeformed : eastl::shared_ptr<FGSharedBufferStorage>{};
            } );

        // Static meshes are traced in place from the raster arenas.
        const auto &geometry{ graph.GetData<GeometrySceneInfo>() };
        mArenaAttributeBuffer = geometry.mAttributeBuffer;
        mArenaIndexBuffer = geometry.mIndexBuffer;

        {
            auto task{ FGTask::Transfer( "RayTracing_PrepareGeometry" ) };

            for ( const auto handle: { mAttributeBuffer, mIndexBuffer } ) {
                task.CopyDestination( handle );
            }

            graph.AddTask( task.Executes( [this]( TransferContext &context, core::Blackboard & ) {
                mGeometryUploads.Clear();
                mPreparedGeometryRevision = 0;

                if ( !mCanTraceFrame || !mGeometryUploadPending ) {
                    return;
                }

                try {
                    PrepareGeometryUpload( context );
                    mPreparedGeometryRevision = mSharedRay->mGeometryRevision;
                } catch ( const std::exception &error ) {
                    RecordTraceError( error.what() );
                }
            } ) );
        }
        graph.SetFrameResourceSetup( "RayTracing_PrepareGeometry",
            [this]( FGNodeBuilder &builder, core::Blackboard & ) {
                for ( const auto handle: { mAttributeBuffer, mIndexBuffer } ) {
                    builder.UseResource( handle, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                }
            } );
    }

    auto RayTracingModule::RegisterGeometryTransferPass( FrameGraph &graph ) -> void {
        {
            auto task{ FGTask::Transfer( "RayTracing_UploadGeometry" ) };

            for ( const auto handle: { mAttributeBuffer, mIndexBuffer } ) {
                task.CopyDestination( handle );
            }

            graph.AddTask( task.Executes( [this]( TransferContext &context, core::Blackboard & ) {
                if ( !mCanTraceFrame || !mGeometryUploadPending || mPreparedGeometryRevision != mSharedRay->mGeometryRevision ) {
                    return;
                }

                mGeometryUploads.Submit( context );
                mSharedRay->mUploadedRevision = mSharedRay->mGeometryRevision;
                mAccelerationBuildPending = true;
            } ) );
        }
        graph.SetFrameResourceSetup( "RayTracing_UploadGeometry",
            [this]( FGNodeBuilder &builder, core::Blackboard & ) {
                for ( const auto handle: { mAttributeBuffer, mIndexBuffer } ) {
                    const bool upload{ mCanTraceFrame && mGeometryUploadPending };
                    builder.UseResource( handle, upload ? FGPipelineStage::eCopy : FGPipelineStage::eComputeShader,
                        upload ? FGResourceAccess::eWrite : FGResourceAccess::eRead );
                }
            } );
    }

    auto RayTracingModule::RegisterDeformPass( FrameGraph &graph ) -> void {
        mDeformPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "RayTracing_DeformPipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "RayTracingDeform_Comp.slang", FGStageType::eCompute ) );

        // After the raster scene's own deformation and wind passes, whose results it reads, and
        // after this frame's geometry upload ( the index read orders it ), which fixes the regions.
        const auto &scene{ graph.GetData<GeometrySceneInfo>() };
        auto task{ FGTask::Compute( "RayTracing_Deform" ) };
        UseGeometryScene( task, scene, FGPipelineStage::eComputeShader );
        task.Reads( mIndexBuffer )
            .ReadsWrites( mDeformedBuffer );

        graph.AddTask( task.Executes( [this]( ComputeContext &context, core::Blackboard &blackboard ) {
            if ( !mCanTraceFrame ) {
                return;
            }

            try {
                if ( DeformShapes( context, blackboard.Get<GeometrySceneInfo>() ) ) {
                    mAccelerationBuildPending = true;
                }
            } catch ( const std::exception &error ) {
                RecordTraceError( error.what() );
            }

            // Another view of this world may have rewritten the shapes: accumulation follows them.
            if ( mSeenDeformedRevision != mSharedRay->mDeformedRevisions ) {
                mSeenDeformedRevision = mSharedRay->mDeformedRevisions;
                ResetAccumulation();
            }
        } ) );
    }

    auto RayTracingModule::DeformShapes( ComputeContext &context, const GeometrySceneInfo &scene ) -> bool {
        auto &packed{ mSharedRay->mPackedScene };
        auto &shapes{ packed.mDeformedShapes };

        // Regions belong to the uploaded layout; a pending repack writes them next frame.
        if ( shapes.empty() || !mGeometry || mSharedRay->mUploadedRevision != mSharedRay->mGeometryRevision ) {
            return false;
        }

        // Matches RayTracingDeform_Comp.slang.
        struct Parameters {
            u64 mScene{};
            u64 mDeformed{};
            u32 mSlot{};
            u32 mRegion{};
            u32 mVertexCount{};
            u32 mFlags{};
        };

        constexpr u32 kResetHistoryBit{ 1u << 0 };
        constexpr u32 kGroupSize{ 64 };

        const bool reset{ !mSharedRay->mDeformedValid };
        bool moved{};
        bool bound{};

        for ( auto &shape: shapes ) {
            // The raster scene's deformation revision covers pose and displacement; the transform
            // covers placement, which deformation is evaluated in. Wind moves every frame.
            u64 inputs{ kRevisionHashSeed };
            Hash( inputs, mGeometry->GetDeformationRevision( shape.mSlot ) );
            Hash( inputs, mGeometry->GetInstanceTransform( shape.mSlot ) );

            const bool changed{ reset || shape.mFoliage || inputs != shape.mInputs };

            // A shape rewritten last frame still holds the pose before it in its previous rows;
            // one more pass with the same pose levels them, so its motion reads zero again.
            if ( !changed && !shape.mSettle ) {
                continue;
            }

            if ( !bound ) {
                context.Bind( mDeformPipeline );
                bound = true;
            }

            context.SetParameters( Parameters{
                .mScene = context.GetAddress( scene.mSceneBuffer ),
                .mDeformed = context.GetAddress( mDeformedBuffer ),
                .mSlot = shape.mSlot,
                .mRegion = shape.mRegion,
                .mVertexCount = shape.mVertexCount,
                .mFlags = reset ? kResetHistoryBit : 0u,
            } );
            context.Dispatch( ( shape.mVertexCount + kGroupSize - 1 ) / kGroupSize, 1, 1 );

            shape.mSettle = changed;

            if ( !changed ) {
                continue;
            }

            // New contents need a new BLAS identity: unchanged shapes keep theirs.
            shape.mInputs = inputs;
            shape.mRevision = kRevisionHashSeed;
            Hash( shape.mRevision, shape.mSlot );
            Hash( shape.mRevision, ++mSharedRay->mDeformedRevisions );
            packed.mMeshes[shape.mMesh].mRevision = shape.mRevision;
            moved = true;
        }

        mSharedRay->mDeformedValid = true;
        return moved;
    }

    auto RayTracingModule::RegisterBuildPass( FrameGraph &graph ) -> void {
        mSceneAccelerationStructure = graph.ImportAccelerationStructure(
            "RayTracing_AccelerationStructure",
            [this] {
                return mSharedRay ? mSharedRay->mAcceleration : eastl::shared_ptr<FGSharedAccelerationStorage>{};
            } );

        // Bottom levels read packed shapes and the raster arenas, after both are uploaded.
        graph.AddTask( FGTask::Compute( "RayTracing_BuildAccelerationStructures" )
            .Reads( FGPipelineStage::eAccelStructBuildInput, mAttributeBuffer )
            .Reads( FGPipelineStage::eAccelStructBuildInput, mIndexBuffer )
            .Reads( FGPipelineStage::eAccelStructBuildInput, mArenaAttributeBuffer )
            .Reads( FGPipelineStage::eAccelStructBuildInput, mArenaIndexBuffer )
            .Reads( FGPipelineStage::eAccelStructBuildInput, mDeformedBuffer )
            .Builds( mSceneAccelerationStructure )
            .Executes( [this]( ComputeContext &context, core::Blackboard & ) {
                if ( !mCanTraceFrame || !mAccelerationBuildPending || mSharedRay->mUploadedRevision != mSharedRay->mGeometryRevision ) {
                    return;
                }

                // The command context reuses unchanged mesh BLAS entries and builds the TLAS.
                // https://docs.vulkan.org/guide/latest/extensions/ray_tracing.html#_vk_khr_acceleration_structure
                try {
                    // Indexed by kRayPackedSource, kRayArenaSource and kRayDeformedSource.
                    const eastl::array<FGAccelerationSource, 3> sources{
                        FGAccelerationSource{ .mVertices = mAttributeBuffer, .mIndices = mIndexBuffer },
                        FGAccelerationSource{ .mVertices = mArenaAttributeBuffer, .mIndices = mArenaIndexBuffer },
                        FGAccelerationSource{ .mVertices = mDeformedBuffer, .mIndices = mArenaIndexBuffer },
                    };

                    context.BuildAccelerationStructures( mSceneAccelerationStructure, sources, mSharedRay->mPackedScene.mMeshes );
                    mSharedRay->mBuiltRevision = mSharedRay->mGeometryRevision;
                    mAccelerationBuildPending = false;
                    mGeometryUploadPending = false;
                } catch ( const std::exception &error ) {
                    RecordTraceError( error.what() );
                }
            } ) );
    }

    auto RayTracingModule::RegisterFramePass( FrameGraph &graph ) -> void {
        mSheenModule.RegisterPasses( graph );
        mSheenAlbedo = graph.GetData<SheenModuleInfo>().mAlbedo;
        RegisterFramePreparePass( graph );
        RegisterFrameTransferPass( graph );
    }

    auto RayTracingModule::RegisterFramePreparePass( FrameGraph &graph ) -> void {
        mSceneDataBuffer = CreateUploadBuffer( graph, "RayTracing_MaterialsAndLights", sizeof( SceneHeader ) );
        mViewEffectsBuffer = CreateUploadBuffer( graph, "RayTracing_ViewEffects", sizeof( ViewEffects ) );
        mFrameConstantsBuffer = CreateUploadBuffer( graph, "RayTracing_Frame", sizeof( FrameConstants ) );

#if MIKOTO_ENABLE_NRD
        if ( mDenoiserSettings.mEnabled ) {
            mDenoiserDataBuffer = CreateUploadBuffer( graph, "Denoiser_RayData", sizeof( DenoiserRayData ) );
            mPreviousPositionsBuffer = CreateUploadBuffer( graph, "Denoiser_PreviousPositions", sizeof( core::float4 ) );
        }
#endif
        if ( mDenoiserSettings.mReconstructionGuides ) {
            mReconstructionDataBuffer = CreateUploadBuffer( graph, "DLSS_RayData", sizeof( DlssRayData ) );
            mReconstructionPositionsBuffer = CreateUploadBuffer( graph, "DLSS_PreviousPositions", sizeof( core::float4 ) );
        }
        {
            auto task{ FGTask::Transfer( "RayTracing_PrepareFrame" ) };

            if ( const auto *volumes{ graph.TryGetData<VolumeModuleInfo>() } ) {
                task.Reads( FGPipelineStage::eRayTracingShader, volumes->mData );
            }

            // Frame preparation requests the TLAS descriptor after the build pass runs.
            task.Reads( FGPipelineStage::eAccelStructRead, mSceneAccelerationStructure );

            if ( mDenoiserDataBuffer.mHandle ) {
                task.CopyDestination( mDenoiserDataBuffer )
                    .CopyDestination( mPreviousPositionsBuffer );
            }

            if ( mReconstructionDataBuffer.mHandle ) {
                task.CopyDestination( mReconstructionDataBuffer )
                    .CopyDestination( mReconstructionPositionsBuffer );
            }

            for ( const auto handle: { mFrameConstantsBuffer, mViewEffectsBuffer, mSceneDataBuffer } ) {
                task.CopyDestination( handle );
            }

            graph.AddTask( task.Executes( [this]( TransferContext &context, core::Blackboard &b ) {
                // Zero tells the shader that this graph has no volume buffer.
                mFrameConstants.mVolumes = b.Contains<VolumeModuleInfo>()
                                               ? context.GetAddress( b.Get<VolumeModuleInfo>().mData )
                                               : 0;
                mFrameUploads.Clear();

                if ( !mCanTraceFrame ) {
                    return;
                }

                try {
                    PrepareFrameUpload( context );
                } catch ( const std::exception &error ) {
                    RecordTraceError( error.what() );
                }
            } ) );
        }
    }

    auto RayTracingModule::RegisterFrameTransferPass( FrameGraph &graph ) -> void {
        {
            auto task{ FGTask::Transfer( "RayTracing_UploadFrame" ) };

            task.Reads( FGPipelineStage::eAccelStructRead, mSceneAccelerationStructure );

            if ( mDenoiserDataBuffer.mHandle ) {
                task.CopyDestination( mDenoiserDataBuffer )
                    .CopyDestination( mPreviousPositionsBuffer );
            }

            if ( mReconstructionDataBuffer.mHandle ) {
                task.CopyDestination( mReconstructionDataBuffer )
                    .CopyDestination( mReconstructionPositionsBuffer );
            }

            for ( const auto handle: { mFrameConstantsBuffer, mViewEffectsBuffer, mSceneDataBuffer } ) {
                task.CopyDestination( handle );
            }

            graph.AddTask( task.Executes( [this]( TransferContext &context, core::Blackboard & ) {
                if ( !mCanTraceFrame ) {
                    return;
                }

                mFrameUploads.Submit( context );
                mGraphPayload.Upload( context, mSceneDataBuffer, mGraphParameterBytes );
                // Preparation only stages bytes. Keep them dirty if preparation or
                // transfer fails, and acknowledge residency after recording the copies.
                mPreviousPositions.mUploadPending = false;
                mReconstructionPositions.mUploadPending = false;
            } ) );
        }
    }

    auto RayTracingModule::RegisterTracePass( FrameGraph &graph, bool pathTracing, bool atmosphere ) -> void {
        MKT_BEGIN_PROFILER();

        mTracePassUsesPathTracing = pathTracing;

        CreateTraceResources( graph );
        CreateTracePipeline( graph );

        {
            auto task{ FGTask::Compute( "RayTracing_Lighting" ) };

            if ( const auto *volumes{ graph.TryGetData<VolumeModuleInfo>() } ) {
                task.Reads( FGPipelineStage::eRayTracingShader, volumes->mData );
            }

            for ( const auto handle: { mAttributeBuffer, mIndexBuffer, mArenaAttributeBuffer, mArenaIndexBuffer, mDeformedBuffer,
                      mSceneDataBuffer, mViewEffectsBuffer, mFrameConstantsBuffer } ) {
                task.Reads( FGPipelineStage::eRayTracingShader, handle );
            }

            if ( mDenoiserDataBuffer.mHandle ) {
                task.Reads( FGPipelineStage::eRayTracingShader, mDenoiserDataBuffer )
                    .Reads( FGPipelineStage::eRayTracingShader, mPreviousPositionsBuffer );
                for ( auto texture: mDenoiserInputs.Textures() ) {
                    task.Writes( FGPipelineStage::eRayTracingShader, texture );
                }
            }

            if ( mReconstructionPipeline.mHandle ) {
                task.Reads( FGPipelineStage::eRayTracingShader, mReconstructionDataBuffer )
                    .Reads( FGPipelineStage::eRayTracingShader, mReconstructionPositionsBuffer );
                for ( auto texture: mReconstructionInputs.GetTextures() ) {
                    task.Writes( FGPipelineStage::eRayTracingShader, texture );
                }
            }

            task.Reads( FGPipelineStage::eRayTracingShader, mLightingHistory );
            // eWrite includes shader-storage read/modify/write access.
            // Hybrid shadow history is updated in place, so the graph must
            // order the previous trace and raster consumers before this use.
            task.Writes( FGPipelineStage::eRayTracingShader, mRadianceOutput )
                .Writes( FGPipelineStage::eRayTracingShader, mAccumulatedLightingOutput )
                .Writes( FGPipelineStage::eRayTracingShader, mOcclusionOutput )
                .Reads( FGPipelineStage::eRayTracingShader, mOcclusionHistory )
                .Reads( FGPipelineStage::eRayTracingShader, mSheenAlbedo )
                .Reads( FGPipelineStage::eRayTracingShader, mSceneAccelerationStructure );

            if ( atmosphere ) {
                const auto &sky{ graph.GetData<AtmosphereModuleInfo>() };

                for ( const auto handle: { sky.mTransmittance, sky.mMultipleScattering, sky.mSkyView } ) {
                    task.Reads( FGPipelineStage::eRayTracingShader, handle );
                }
            }

            graph.AddTask( task.Executes( [this]( ComputeContext &context, core::Blackboard &b ) {
                auto &info{ b.Get<RayTracingInfo>() };
                info.mShadowsEnabled = mConfiguration.mShadowsEnabled;
                info.mReflectionsEnabled = mConfiguration.mReflectionsEnabled;
                info.mGlobalIlluminationEnabled = mConfiguration.mGlobalIlluminationEnabled;
                info.mAmbientOcclusionEnabled = !mTracePassUsesPathTracing && mConfiguration.mAmbientOcclusionEnabled;

                if ( mCanTraceFrame ) {
                    try {
                        Trace( context );
                    } catch ( const std::exception &error ) {
                        RecordTraceError( error.what() );
                    }
                }

                info.mTraceOutputsReady = mCanTraceFrame;
                info.mReconstructionReady = mCanTraceFrame && mReconstructionPipeline.mHandle;
            } ) );
        }
    }

    auto RayTracingModule::CreateTraceResources( FrameGraph &graph ) -> void {
        const auto width{ mDimensions.x };
        const auto height{ mDimensions.y };

        const auto texture{ [&]( cstr name ) {
            return graph.Create( FGTextureDescription{}
                .SetName( name )
                .SetWidth( width )
                .SetHeight( height )
                .SetFormat( Format::eRGBA32_FLOAT )
                .SetUsage( TextureUsageFlagsBits::ShaderResource |
                               TextureUsageFlagsBits::UnorderedAccess |
                               TextureUsageFlagsBits::CopySource |
                               TextureUsageFlagsBits::CopyDest ) );
        } };

        mRadianceOutput = texture( "RayTracing_Output" );
        if ( mTracePassUsesPathTracing && mReconstructionDataBuffer.mHandle ) {
            auto fields{ mReconstructionInputs.GetTextures() };
            constexpr const char *names[]{ "NoisyHDR", "DiffuseAlbedo", "SpecularAlbedo", "NormalRoughness", "Depth", "Motion" };
            constexpr Format formats[]{ Format::eRGBA32_FLOAT, Format::eRGBA16_FLOAT, Format::eRGBA16_FLOAT,
                Format::eRGBA16_FLOAT, Format::eR32_FLOAT, Format::eRG16_FLOAT };
            for ( core::u32 index{}; index < fields.size(); ++index ) {
                fields[index] = graph.Create( FGTextureDescription{}
                    .SetName( string::Format( "DLSS_Input_{}", names[index] ) )
                    .SetWidth( width )
                    .SetHeight( height )
                    .SetFormat( formats[index] )
                    .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess ) );
            }
            mReconstructionInputs = { fields[0], fields[1], fields[2], fields[3], fields[4], fields[5] };
        }
#if MIKOTO_ENABLE_NRD
        if ( mDenoiserSettings.mEnabled ) {
            auto fields{ mDenoiserInputs.Textures() };
            const char *names[]{ "Diffuse", "Specular", "NormalRoughness", "ViewZ", "Motion", "DiffuseFactor", "SpecularFactor", "Base" };
            for ( core::u32 i{}; i < fields.size(); ++i ) {
                fields[i] = graph.Create( FGTextureDescription{}
                    .SetName( string::Format( "Denoiser_Input_{}", names[i] ) )
                    .SetWidth( width )
                    .SetHeight( height )
                    .SetFormat( i == 3 ? Format::eR32_FLOAT : i == 7 ? Format::eRGBA32_FLOAT
                                                                         : Format::eRGBA16_FLOAT )
                        .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess ) );
            }
            mDenoiserInputs = { fields[0], fields[1], fields[2], fields[3], fields[4], fields[5], fields[6], fields[7] };
        }
#endif
        mAccumulatedLightingOutput = texture( "RayTracing_Accumulation" );
        mLightingHistory = texture( "RayTracing_History" );
        mOcclusionOutput = texture( "RayTracing_AmbientOcclusion" );
        mOcclusionHistory = texture( "RayTracing_AmbientOcclusionHistory" );

        mMaterialSampler = graph.Create( FGSamplerDescription{}
            .SetName( "RayTracing_MaterialSampler" )
            .SetMipLevels( 32.0f )
            .SetMaxAnisotropy( 8.0f )
            .SetFilter( SamplerFilter::eLinear )
            .SetWrap( SamplerWrapMode::eRepeat ) );

        mAtmosphereSampler = graph.Create( FGSamplerDescription{}
            .SetName( "RayTracing_EnvironmentSampler" )
            .SetFilter( SamplerFilter::eLinear )
            .SetWrap( SamplerWrapMode::eClampToEdge ) );

        auto &info{ graph.GetOrCreate<RayTracingInfo>() };
        info.mDenoiser = mDenoiserInputs;
        info.mReconstruction = mReconstructionInputs;
        info.mDirect = mRadianceOutput;
        info.mIndirect = mAccumulatedLightingOutput;
        info.mAmbientOcclusion = mOcclusionOutput;
    }

    auto RayTracingModule::CreateTracePipeline( FrameGraph &graph ) -> void {
        // Compilation creates the pipeline first, then its dependent shader table.
        FGPipelineDescription pipeline{};
        pipeline.SetName( "RayTracing_Pipeline" )
            .SetPipelineType( PipelineType::eRayTracing )
            .PushShader( mDenoiserDataBuffer.mHandle ? "PathTracing_NRD_RayGen.slang" : "PathTracing_RayGen.slang", FGStageType::eRayGen )
            .PushShader( "PathTracing_Miss.slang", FGStageType::eMiss )
            .PushShader( "PathTracing_ClosestHit.slang", FGStageType::eClosestHit );

        // The hit payload includes position uncertainty for robust secondary rays.
        pipeline.mRayPayloadBytes = kRayHitPayloadBytes;
        mTracePipeline = graph.Create( pipeline );
        mTraceShaderTable = graph.CreateShaderTable( mTracePipeline );
        if ( mReconstructionInputs.mNoisyColor.mHandle ) {
            FGPipelineDescription reconstruction{};
            reconstruction.SetName( "DLSS_InputPipeline" )
                .SetPipelineType( PipelineType::eRayTracing )
                .PushShader( "PathTracing_DLSS_RayGen.slang", FGStageType::eRayGen )
                .PushShader( "PathTracing_Miss.slang", FGStageType::eMiss )
                .PushShader( "PathTracing_ClosestHit.slang", FGStageType::eClosestHit );
            reconstruction.mRayPayloadBytes = kRayHitPayloadBytes;
            mReconstructionPipeline = graph.Create( reconstruction );
            mReconstructionShaderTable = graph.CreateShaderTable( mReconstructionPipeline );
        }
    }

    auto RayTracingModule::RegisterHistoryPass( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        graph.AddTask( FGTask::Transfer( "RayTracing_UpdateHistory" )
            .CopySource( mAccumulatedLightingOutput )
            .CopyDestination( mLightingHistory )
            .CopySource( mOcclusionOutput )
            .CopyDestination( mOcclusionHistory )
            .Executes( [this]( TransferContext &context, core::Blackboard & ) {
                UpdateHistory( context );
            } ) );
    }

    auto RayTracingModule::UpdateHistory( TransferContext &context ) -> void {
        if ( !mCanTraceFrame ) {
            return;
        }

        // Raygen reads last frame's history while writing this frame's accumulation.
        const auto width{ mDimensions.x };
        const auto height{ mDimensions.y };
        const TextureSlice slice{
            .mWidth = as<u32>( width ),
            .mHeight = as<u32>( height ),
            .mDepth = 1
        };
        if ( !mTracePassUsesPathTracing || !mReconstructionDenoising ) {
            // RR owns radiance history; AO debug keeps its separate history below.
            context.CopyTexture( mAccumulatedLightingOutput, slice, mLightingHistory, slice );
        }

        if ( IsOcclusionActive() ) {
            context.CopyTexture( mOcclusionOutput, slice, mOcclusionHistory, slice );
            mAccumulatedOcclusionSamples = eastl::min( kOcclusionHistoryLimit, mAccumulatedOcclusionSamples + mConfiguration.mAoSamplesPerFrame );
        }

        if ( mTracePassUsesPathTracing ) {
            if ( !mReconstructionDenoising ) {
                mAccumulatedRadianceSamples = eastl::min( mConfiguration.mPathMaxSamples, mAccumulatedRadianceSamples + mActivePathSamples );
            }
        }
        else if ( mConfiguration.mGlobalIlluminationEnabled || mConfiguration.mReflectionsEnabled ) {
            const auto samples{ mConfiguration.mRayGiSamplesPerFrame };
            mAccumulatedRadianceSamples = eastl::min( kHybridHistoryLimit, mAccumulatedRadianceSamples + samples );
        }

        // Mark history valid only after a successful trace was recorded. Its
        // per-pixel counts live in the direct output, independently of NRD's
        // diffuse/specular history and the indirect SPP budget.
        mHybridShadowHistoryValid = !mTracePassUsesPathTracing && mConfiguration.mShadowsEnabled;
        ++mTraceFrameIndex;
    }

    auto RayTracingModule::Trace( ComputeContext &context ) -> void {
        // Frame preparation has already resolved the TLAS index written to the shader constants.
        ( void )context.GetSRV( mSceneAccelerationStructure );

        const auto frameAddress{ context.GetAddress( mFrameConstantsBuffer ) };
        const auto width{ mDimensions.x };
        const auto height{ mDimensions.y };

        // RR's ray generator produces the fresh color and guides in one dispatch.
        // Diagnostic previews alongside NRD/OIDN still keep the ordinary beauty path.
        if ( !mTracePassUsesPathTracing || !mReconstructionDenoising || IsOcclusionActive() ) {
            context.Bind( mTracePipeline );
            context.BindShaderTable( mTraceShaderTable );
            context.SetParameters( frameAddress );
            context.DispatchRays( width, height );
            if ( mDenoiserDataBuffer.mHandle ) {
                CapturePositionHistory( mPreviousPositions );
            }
        }
        if ( mReconstructionPipeline.mHandle ) {
            // This diagnostic dispatch has its own current-frame color contract.
            // It never reads/writes the progressive or NRD/OIDN beauty histories.
            context.Bind( mReconstructionPipeline );
            context.BindShaderTable( mReconstructionShaderTable );
            context.SetParameters( frameAddress );
            context.DispatchRays( width, height );
            // Advance only after tracing this pose, never on a skipped frame.
            // A final upload on the next frame removes motion when an object stops;
            // later stationary frames reuse both the CPU snapshot and GPU buffer.
            CapturePositionHistory( mReconstructionPositions );
            mPreviousReconstructionViewProjection = mReconstructionData.mViewProjection;
            mReconstructionHistoryValid = true;
        }
    }

    auto RayTracingConfiguration::Sanitize() -> void {
        mShadowSamplesPerFrame = glm::clamp( mShadowSamplesPerFrame, 1u, kMaxShadowSamplesPerFrame );
        mReflectionMaxBounces = glm::clamp( mReflectionMaxBounces, 1u, 8u );
        mRayGiSamplesPerFrame = glm::clamp( mRayGiSamplesPerFrame, 1u, 8u );
        mRayGiMaxBounces = glm::clamp( mRayGiMaxBounces, 1u, 8u );
        mAoSamplesPerFrame = glm::clamp( mAoSamplesPerFrame, 1u, 64u );
        mAoMaxDistance = glm::max( mAoMaxDistance, 0.0f );
        mPathSamplesPerFrame = glm::clamp( mPathSamplesPerFrame, 1u, kMaxPathSamplesPerFrame );
        mPathMaxBounces = glm::clamp( mPathMaxBounces, 1u, 32u );
        mPathMaxSamples = glm::clamp( mPathMaxSamples, 1u, 1048576u );
    }

    auto RayTracingModule::Prepare( const scene::World *scene, const scene::Camera *camera, const RayTracingConfiguration &settings,
        rhi::TextureHandle environment, float environmentScale, float exposure, float gamma ) -> void {
        mCanTraceFrame = false;
        // Ordinary camera motion keeps the previous rendered view. A different
        // camera or projection type has no compatible reprojection history.
        const bool orthographic{ camera && camera->IsOrthographic() };
        if ( mReconstructionCamera != camera || mReconstructionOrthographic != orthographic ) {
            mReconstructionHistoryValid = false;
            mReconstructionCamera = camera;
            mReconstructionOrthographic = orthographic;
        }
        if ( camera ) {
            mDenoiserData.mWorldToView = camera->GetViewMatrix();
        }

        // AO has its own history and can change independently of radiance.
        if ( mConfiguration.mAmbientOcclusionEnabled != settings.mAmbientOcclusionEnabled ||
             mConfiguration.mUseCosineWeightedAoSampling != settings.mUseCosineWeightedAoSampling ||
             mConfiguration.mAoMaxDistance != settings.mAoMaxDistance ) {
            mAccumulatedOcclusionSamples = 0;
        }

        mConfiguration = settings;

        const bool hasRayWork{ mTracePassUsesPathTracing || settings.mShadowsEnabled || settings.mReflectionsEnabled ||
                               settings.mGlobalIlluminationEnabled || settings.mAmbientOcclusionEnabled || mAmbientOcclusionDebugEnabled };

        if ( !camera || !hasRayWork ) {
            ResetAccumulation();
            return;
        }

        try {
            PrepareView( *camera, environmentScale, exposure, gamma );
            auto state{ scene ? scene->GetRenderState() :
                                mWorldState && !mWorldState->GetGeometry().mSharedCache ? mWorldState : core::Ref<WorldRenderState>::New() };
            if ( mWorldState != state ) {
                mWorldState = eastl::move( state );
                mSharedRay = &mWorldState->GetRayTracing();
                mPreviousPositions = {};
                mReconstructionPositions = {};
                mReconstructionHistoryValid = false;
                mGeometryRevision = 0;
                ++mTopologyRevision;
            }
            // ForwardRenderer records this view immediately after preparation.
            // Current geometry is shared; previous rendered positions stay per view.
            PrepareScene( scene, environment );
            mGeometryUploadPending = mSharedRay->mUploadedRevision != mSharedRay->mGeometryRevision;
            mAccelerationBuildPending = mSharedRay->mBuiltRevision != mSharedRay->mGeometryRevision;
            mCanTraceFrame = true;
            mLastTraceError.clear();
        } catch ( const std::exception &error ) {
            RecordTraceError( error.what() );
        }
    }

    auto RayTracingModule::RecordTraceError( const char *message ) -> void {
        if ( mLastTraceError != message ) {
            MKT_CORE_LOGGER_ERROR( "Ray tracing: {}", message );
        }

        mLastTraceError = message;
        mCanTraceFrame = false;
        mHybridShadowHistoryValid = false;
    }

    auto RayTracingModule::IsReady() const -> bool {
        return mCanTraceFrame;
    }

    auto RayTracingModule::SetDenoiserSettings( const DenoiserSettings &settings ) -> void {
        auto transportSettings{ settings };
        mReconstructionDenoising = settings.mEnabled && settings.mBackend == DenoiserBackend::eDlss;
        transportSettings.mReconstructionGuides |= mReconstructionDenoising;
        transportSettings.mEnabled &= settings.mBackend == DenoiserBackend::eNrd;
        if ( mDenoiserSettings.mEnabled != transportSettings.mEnabled || mDenoiserSettings.mBackend != settings.mBackend ) {
            ResetAccumulation();
        }
        mDenoiserSettings = transportSettings;
    }

    auto RayTracingModule::ResetReconstructionHistory() -> void {
        mReconstructionHistoryValid = false;
    }

    auto RayTracingModule::GetReconstructionData() const -> const DlssRayData & {
        return mReconstructionData;
    }

    auto RayTracingModule::ResetAccumulation() -> void {
        mAccumulatedRadianceSamples = 0;
        mAccumulatedOcclusionSamples = 0;
        // Without motion reprojection, stationary shadow averages are compatible
        // only with the same camera, receiver geometry, materials and lights.
        // The existing view/scene hashes reset them on any of those changes,
        // including a light-size edit, without mixing in indirect history.
        mHybridShadowHistoryValid = false;
    }

    auto RayTracingModule::SetAmbientOcclusionDebug( bool enabled ) -> void {
        if ( enabled != mAmbientOcclusionDebugEnabled ) {
            mAccumulatedOcclusionSamples = 0;
            mAmbientOcclusionDebugEnabled = enabled;
        }
    }

    auto RayTracingModule::GetSampleCount() const -> core::u32 {
        return mAccumulatedRadianceSamples;
    }

    auto RayTracingModule::GetError() const -> const eastl::string & {
        return mLastTraceError;
    }

    auto RayTracingModule::SetBackground( SceneBackgroundType type, core::f32 blur ) -> void {
        mViewEffects.mBackground = core::float4{
            glm::clamp( blur, 0.0f, 16.0f ),
            type == SceneBackgroundType::ePrefilterMap ? 1.0f : 0.0f,
            type == SceneBackgroundType::eClearColor ? 1.0f : 0.0f, 0.0f
        };
    }

    auto RayTracingModule::SetAtmosphere( const AtmosphereData *data, const eastl::array<renderer::rhi::TextureHandle, 3> &textures ) -> void {
        const bool enabled{ data != nullptr };

        if ( enabled != ( mViewEffects.mControl.x != 0.0f ) ||
             ( enabled && std::memcmp( &mViewEffects.mAtmosphere, data, sizeof( AtmosphereData ) ) != 0 ) ) {
            ResetAccumulation();
        }

        mViewEffects.mControl.x = enabled ? 1.0f : 0.0f;
        mViewEffects.mAtmosphere = enabled ? *data : AtmosphereData{};
        mAtmosphereTextures = textures;
    }

    auto RayTracingModule::SetGeometryManager( GeometryModule &geometry ) -> void {
        mGeometry = &geometry;
    }

    auto RayTracingModule::SetMeshesVisible( bool visible ) -> void {
        mMeshesVisible = visible;
    }

    auto RayTracingModule::SetEnvironmentFaces( const eastl::array<rhi::TextureHandle, 6> &textures ) -> void {
        mEnvironmentFaces = textures;
    }

}// namespace mikoto::renderer
