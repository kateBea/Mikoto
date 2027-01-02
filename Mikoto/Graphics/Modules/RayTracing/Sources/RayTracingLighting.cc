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

#include <cmath>

#include <EASTL/fixed_vector.h>
#include <EASTL/string.h>

#include <FrameGraph/CommandContext.hh>
#include <FrameGraph/FrameGraph.hh>

#include <Graphics/Core/WorldRenderState.hh>
#include <Graphics/Modules/Geometry/PrepassModule.hh>
#include <Graphics/Modules/Lighting/IndirectLightingModule.hh>
#include <Graphics/Modules/Lighting/ProbeVolumes.hh>
#include <Graphics/Modules/Lighting/ShadowMappingModule.hh>
#include <Graphics/Modules/PostProcessing/CameraModule.hh>
#include <Graphics/Modules/RayTracing/PathTracingModule.hh>
#include <Graphics/Modules/RayTracing/RayTracingModule.hh>

// Rays for the live volume of light around the camera ( AmbientLightModule, AmbientVolume_Comp ).

// Where light changed since the last frame ( DenoiserLightChange_Comp ), so a denoiser forgets its past there
// and nowhere else.

// Bakes probe volumes ( ProbeVolumeWorld ) with the path tracer's rays, over many frames of whichever view
// traces rays.

// Rays to the suns, for what of them every pixel sees ( SunShadowModule, SunShadowRays_Comp ).

namespace mikoto::graphics {

    using namespace core;
    using namespace rhi;

    // =================================================
    // Ambient light
    // =================================================

    static constexpr u32 kAmbientGroupSize{ 4 };

    auto RayTracingModule::SetAmbientVolumeEnabled( const bool enabled ) -> void {
        mTracePassFillsAmbientVolume = enabled;
    }

    auto RayTracingModule::RegisterAmbientVolumePass( FrameGraph &graph, const bool atmosphere ) -> void {
        FGPipelineDescription pipeline{};
        pipeline.SetName( "AmbientVolume_Pipeline" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "AmbientVolume_Comp.slang", FGStageType::eCompute );
        AddFeatureMacro( pipeline );
        mAmbientVolumePipeline = graph.Create( pipeline );

        const auto stage{ FGPipelineStage::eComputeShader };
        const auto &info{ graph.GetData<AmbientLightInfo>() };
        auto task{ FGTask::Compute( "AmbientLight_Trace", AmbientLightModule::kPassGroup ) };
        DeclareSceneReads( task, stage, graph, atmosphere, false );
        DeclareRadianceCacheBuffers( task, stage, false );
        task.Reads( info.mFrame );

        for ( const auto texture: info.mTextures ) {
            task.Writes( texture );
        }

        graph.AddTask( task.Executes( [this]( ComputeContext &context, Blackboard &blackboard ) {
            auto &module{ *blackboard.Get<AmbientLightInfo>().mModule };

            if ( !IsTracing() || !module.HasUpdate() ) {
                return;
            }

            constexpr u32 kGroups{ kAmbientCells / kAmbientGroupSize };
            context.Bind( mAmbientVolumePipeline );
            context.SetParameters( context.GetAddress( mFrameConstantsBuffer ) );
            context.Dispatch( kGroups, kGroups, kGroups );
            module.FinishUpdate();
        } ) );
    }

    // =================================================
    // Light that changes
    // =================================================

    static constexpr u32 kLightProbeGroupSize{ 8 };

    // LightProbe in the shader: a ray, its pixel and frame, and the light it found.
    static constexpr usize kLightProbeBytes{ 48 };

    static auto GetBlockCount( const uint2 dimensions ) -> uint2 {
        return ( dimensions + uint2{ kLightProbeBlock - 1 } ) / kLightProbeBlock;
    }

    auto RayTracingModule::SetLightChangeEnabled( const bool enabled ) -> void {
        mTracePassFindsLightChange = enabled;
    }

    auto RayTracingModule::CreateLightProbes( FrameGraph &graph ) -> void {
        const auto blocks{ GetBlockCount( mDimensions ) };

        mLightProbes = graph.Create( FGBufferDescription{}
            .SetName( "Denoiser_LightProbes" )
            .SetSizeBytes( usize{ blocks.x } * blocks.y * kLightProbeBytes )
            .SetUsage( BufferUsageFlagsBits::Structured ) );

        mHasLightProbes = false;
    }

    auto RayTracingModule::CreateLightChangeImage( FrameGraph &graph ) -> void {
        const auto blocks{ GetBlockCount( GetFrameDimensions() ) };

        mLightChange = graph.Create( FGTextureDescription{}
            .SetName( "Denoiser_LightChange" )
            .SetWidth( blocks.x )
            .SetHeight( blocks.y )
            .SetFormat( Format::eRG16_FLOAT )
            .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess ) );
    }

    auto RayTracingModule::RegisterLightChangePass( FrameGraph &graph, const bool atmosphere ) -> void {
        FGPipelineDescription pipeline{};
        pipeline.SetName( "Denoiser_LightChangePipeline" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "DenoiserLightChange_Comp.slang", FGStageType::eCompute );
        AddFeatureMacro( pipeline );
        mLightChangePipeline = graph.Create( pipeline );

        auto task{ FGTask::Compute( "Denoiser_LightChange", DenoiserModule::kPassGroup ) };
        DeclareSceneReads( task, FGPipelineStage::eComputeShader, graph, atmosphere, mTracePassUsesPathTracing );
        task.Writes( mLightProbes )
            .Writes( mLightChange );

        graph.AddTask( task.Executes( [this]( ComputeContext &context ) {
            if ( !IsTracing() ) {
                return;
            }

            const auto groups{ ( GetBlockCount( GetFrameDimensions() ) + uint2{ kLightProbeGroupSize - 1 } ) / kLightProbeGroupSize };
            context.Bind( mLightChangePipeline );
            context.SetParameters( context.GetAddress( mFrameConstantsBuffer ) );
            context.Dispatch( groups.x, groups.y, 1 );
            mHasLightProbes = true;
        } ) );
    }

    // =================================================
    // Path guiding
    // =================================================

    // Path guiding's resolve ( PathGuiding_Comp.slang ): one thread per slot, in groups of 256.
    static constexpr auto kPathGuidingShader{ "PathGuiding_Comp.slang" };
    static constexpr u32 kPathGuidingGroupSize{ 256 };

    // 2^16 voxels of 8 × 8 directional bins ( base/PathGuiding.slang ): a key, 65 sums and 66 totals
    // ( the bins, their sum, the sample count ) a slot, about 33 MiB in all.
    static constexpr u32 kPathGuidingCapacity{ 1u << 16 };
    static constexpr u32 kPathGuidingBins{ 64 };
    static constexpr usize kPathGuidingKeyBytes{ sizeof( u32 ) };
    static constexpr usize kPathGuidingSumBytes{ ( kPathGuidingBins + 1 ) * sizeof( u32 ) };
    static constexpr usize kPathGuidingTotalBytes{ ( kPathGuidingBins + 2 ) * sizeof( f32 ) };

    auto RayTracingModule::SetPathGuidingEnabled( const bool enabled ) -> void {
        mTracePassUsesPathGuiding = enabled;
    }

    auto RayTracingModule::CreatePathGuidingResources( FrameGraph &graph ) -> void {
        const auto createBuffer{ [&graph]( cstr name, const usize bytes ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetSizeBytes( bytes )
                .SetUsage( BufferUsageFlagsBits::Structured ) );
        } };

        mPathGuidingKeys = createBuffer( "PathGuiding_Keys", usize{ kPathGuidingCapacity } * kPathGuidingKeyBytes );
        mPathGuidingSums = createBuffer( "PathGuiding_Sums", usize{ kPathGuidingCapacity } * kPathGuidingSumBytes );
        mPathGuidingBins = createBuffer( "PathGuiding_Bins", usize{ kPathGuidingCapacity } * kPathGuidingTotalBytes );

        mPathGuidingFrameBuffer = graph.Create( FGBufferDescription{}
            .SetName( "PathGuiding_Frame" )
            .SetSizeBytes( sizeof( PathGuidingFrame ) )
            .SetUsage( BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopyDest ) );

        // New buffers hold whatever memory they were given: the first frame clears them.
        mPathGuidingFrameCount = 0;
    }

    // The guide learns while the reference accumulation runs, and starts over with it: when the
    // view or the scene changes ( RayTracingModule::ResetAccumulation ) the voxels around the camera
    // move and the light may differ. A reset frame neither guides nor trains; its resolve clears.
    auto RayTracingModule::PreparePathGuidingUpload( TransferContext &context ) -> void {
        if ( !mTracePassUsesPathGuiding ) {
            mFrameConstants.mPathGuiding = 0;
            return;
        }

        const bool reset{ mPathGuidingFrameCount == 0 || mAccumulatedRadianceSamples == 0 };

        mPathGuidingFrame = PathGuidingFrame{
            .mCamera = mFrameConstants.mCamera,
            .mKeys = context.GetAddress( mPathGuidingKeys ),
            .mSums = context.GetAddress( mPathGuidingSums ),
            .mBins = context.GetAddress( mPathGuidingBins ),
            .mCapacity = kPathGuidingCapacity,
            .mFrameIndex = mPathGuidingFrameCount,
            .mReset = reset ? 1u : 0u,
        };

        ++mPathGuidingFrameCount;

        mFrameUploads.UploadValue( mPathGuidingFrameBuffer, 0, mPathGuidingFrame );
        mFrameConstants.mPathGuiding = context.GetAddress( mPathGuidingFrameBuffer );
    }

    // The trace claims slots and adds to the sums, and reads the totals.
    auto RayTracingModule::DeclarePathGuidingBuffers( FGTask &task, const FGPipelineStage stage ) -> void {
        task.Reads( stage, mPathGuidingFrameBuffer )
            .Writes( stage, mPathGuidingKeys )
            .Writes( stage, mPathGuidingSums )
            .Reads( stage, mPathGuidingBins );
    }

    auto RayTracingModule::RegisterPathGuidingPass( FrameGraph &graph ) -> void {
        mPathGuidingPipeline = graph.CreateCompute( "PathGuiding_ResolvePipeline", kPathGuidingShader );

        const auto stage{ FGPipelineStage::eComputeShader };
        auto task{ FGTask::Compute( "PathGuiding_Resolve", kPassGroup ) };
        task.Reads( stage, mPathGuidingFrameBuffer )
            .Writes( stage, mPathGuidingKeys )
            .Writes( stage, mPathGuidingSums )
            .Writes( stage, mPathGuidingBins );

        graph.AddTask( task.Executes( [this]( ComputeContext &context ) {
            context.Bind( mPathGuidingPipeline );
            context.SetParameters( context.GetAddress( mPathGuidingFrameBuffer ) );
            context.Dispatch( kPathGuidingCapacity / kPathGuidingGroupSize, 1, 1 );
        } ) );
    }

    // =================================================
    // Probes
    // =================================================

    // Rays a bake sends in one frame: the application stays usable beside it.
    static constexpr u32 kBakeRaysPerFrame{ 131072 };
    static constexpr u32 kProbesPerFrame{ kBakeRaysPerFrame / kProbeRaysPerFrame };
    static constexpr u32 kProbeBakeGroupSize{ 64 };

    static_assert( sizeof( ProbeBakeSum ) == 5 * sizeof( float4 ) );

    auto RayTracingModule::SetProbeBakeEnabled( const bool enabled ) -> void {
        mTracePassBakesProbes = enabled;
    }

    // The bake this view traces: another view may have taken it.
    auto RayTracingModule::FindProbeBake( WorldRenderState *world ) const -> ProbeVolumeBake * {
        auto *probes{ world ? world->FindExtension<ProbeVolumeWorld>() : nullptr };
        auto *bake{ probes ? probes->GetBake() : nullptr };
        return bake && ( !bake->mTracer || bake->mTracer == this ) ? bake : nullptr;
    }

    auto RayTracingModule::ReleaseProbeBake() -> void {
        if ( auto *bake{ FindProbeBake( mWorldState.GetPtr() ) } ) {
            bake->mTracer = nullptr;
        }
    }

    // Before the graph runs: what this frame does for the bake.
    auto RayTracingModule::PrepareProbeBake() -> void {
        auto *bake{ mTracePassBakesProbes ? FindProbeBake( mWorldState.GetPtr() ) : nullptr };
        const auto volume{ bake ? bake->mRequest.mVolume : 0 };

        // Another bake, or one that began in a view that is gone, starts from its first ray.
        if ( mBakedVolume != volume || !bake || bake->mPositions.size() != mBakedProbeCount ) {
            mBakedVolume = volume;
            mBakedProbeCount = bake ? bake->mPositions.size() : 0;
            mBakeStage = bake ? ProbeBakeStage::eUpload : ProbeBakeStage::eIdle;

            if ( bake ) {
                bake->mTracer = this;
                bake->mNextProbe = 0;
                bake->mRays = 0;
            }
        }

        if ( mBakeStage == ProbeBakeStage::eTrace && bake->IsTraced() ) {
            mBakeStage = ProbeBakeStage::eCopy;
            mProbeBakeGraph->RegisterReadback( [this, volume]( Blackboard &, const FGResources &resources ) {
                const auto *sums{ static_cast<const ProbeBakeSum *>( resources.GetBufferMappedAddress( mProbeBakeReadback ) ) };

                if ( const auto *finished{ FindProbeBake( mWorldState.GetPtr() ) }; !sums || !finished || finished->mRequest.mVolume != volume ) {
                    return;
                }

                mWorldState->GetExtension<ProbeVolumeWorld>().FinishBake( { sums, mBakedProbeCount } );
                mBakedVolume = 0;
                mBakedProbeCount = 0;
                mBakeStage = ProbeBakeStage::eIdle;
            } );
        }
    }

    auto RayTracingModule::CreateProbeBakeResources( FrameGraph &graph ) -> void {
        const auto buffer{ [&graph]( cstr name, const usize bytes, const BufferUsageFlags usage, const HeapType heap ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetSizeBytes( bytes )
                .SetUsage( usage )
                .SetHeapType( heap ) );
        } };

        const BufferUsageFlags uploaded{ BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopyDest };
        mProbeBakeFrameBuffer = buffer( "ProbeBake_Frame", sizeof( ProbeBakeFrame ), uploaded, HeapType::eDeviceLocal );
        mProbeBakePositions = buffer( "ProbeBake_Positions", sizeof( float4 ), uploaded, HeapType::eDeviceLocal );
        mProbeBakeSums = buffer( "ProbeBake_Sums", sizeof( ProbeBakeSum ), uploaded | BufferUsageFlagsBits::CopySource, HeapType::eDeviceLocal );
        mProbeBakeReadback = buffer( "ProbeBake_Readback", sizeof( ProbeBakeSum ), BufferUsageFlagsBits::CopyDest, HeapType::eReadback );

        // New buffers: a bake starts over.
        mProbeBakeGraph = &graph;
        mBakedVolume = 0;
        mBakedProbeCount = 0;
        mMostBakedProbes = 1;
        mBakeStage = ProbeBakeStage::eIdle;
    }

    auto RayTracingModule::RegisterProbeBakePasses( FrameGraph &graph, const bool atmosphere ) -> void {
        FGPipelineDescription pipeline{};
        pipeline.SetName( "ProbeBake_Pipeline" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "ProbeBake_Comp.slang", FGStageType::eCompute );
        AddFeatureMacro( pipeline );
        mProbeBakePipeline = graph.Create( pipeline );

        const auto stage{ FGPipelineStage::eComputeShader };
        auto task{ FGTask::Compute( "ProbeBake_Trace", kPassGroup ) };
        DeclareSceneReads( task, stage, graph, atmosphere, false );
        task.Reads( stage, mProbeBakePositions )
            .Reads( stage, mProbeBakeFrameBuffer )
            .Writes( stage, mProbeBakeSums )
            .KeepAlive()
            .RunsWhen( [this] { return mBakeStage == ProbeBakeStage::eTrace; } );

        graph.AddTask( task.Executes( [this]( ComputeContext &context ) {
            auto *bake{ FindProbeBake( mWorldState.GetPtr() ) };

            if ( !IsTracing() || !bake || mProbeBakeFrame.mProbeCount == 0 ) {
                return;
            }

            context.Bind( mProbeBakePipeline );
            context.SetParameters( context.GetAddress( mFrameConstantsBuffer ) );
            context.DispatchThreads( mProbeBakeFrame.mProbeCount, kProbeBakeGroupSize );
            bake->mNextProbe += mProbeBakeFrame.mProbeCount;

            if ( bake->mNextProbe >= bake->mPositions.size() ) {
                bake->mNextProbe = 0;
                bake->mRays += kProbeRaysPerFrame;
            }
        } ) );

        graph.AddTask( FGTask::Transfer( "ProbeBake_Copy", kPassGroup )
            .CopySource( mProbeBakeSums )
            .CopyDestination( mProbeBakeReadback )
            .KeepAlive()
            .RunsWhen( [this] { return mBakeStage == ProbeBakeStage::eCopy; } )
            .Executes( [this]( TransferContext &context ) {
                ( void )context.EnsureBufferCapacity( mProbeBakeReadback, mMostBakedProbes * sizeof( ProbeBakeSum ) );
                context.CopyBuffer( mProbeBakeSums, mProbeBakeReadback );
                mBakeStage = ProbeBakeStage::eWait;
            } ) );
    }

    auto RayTracingModule::PrepareProbeBakeUpload( TransferContext &context ) -> void {
        mProbeBakeFrame = {};
        mFrameConstants.mProbeBake = 0;
        const auto *bake{ FindProbeBake( mWorldState.GetPtr() ) };

        if ( !bake || mBakeStage == ProbeBakeStage::eIdle || mBakeStage == ProbeBakeStage::eCopy || mBakeStage == ProbeBakeStage::eWait ) {
            return;
        }

        if ( mBakeStage == ProbeBakeStage::eUpload ) {
            mMostBakedProbes = eastl::max( mMostBakedProbes, bake->mPositions.size() );
            ( void )context.EnsureBufferCapacity( mProbeBakePositions, mMostBakedProbes * sizeof( float4 ) );
            ( void )context.EnsureBufferCapacity( mProbeBakeSums, mMostBakedProbes * sizeof( ProbeBakeSum ) );
            context.UploadArray( mProbeBakePositions, 0, bake->mPositions );
            mBakeStage = ProbeBakeStage::eTrace;
        }

        mProbeBakeFrame = ProbeBakeFrame{
            .mPositions = context.GetAddress( mProbeBakePositions ),
            .mSums = context.GetAddress( mProbeBakeSums ),
            .mFirstProbe = bake->mNextProbe,
            .mProbeCount = eastl::min( static_cast<u32>( bake->mPositions.size() ) - bake->mNextProbe, kProbesPerFrame ),
            .mRays = kProbeRaysPerFrame,
            .mRaysBefore = bake->mRays,
        };
        context.UploadValue( mProbeBakeFrameBuffer, 0, mProbeBakeFrame );
        mFrameConstants.mProbeBake = context.GetAddress( mProbeBakeFrameBuffer );
    }

    // =================================================
    // The radiance cache
    // =================================================

    // The radiance cache ( RadianceCache_Comp.slang ): one compute shader, two passes chosen by macro.
    static constexpr auto kRadianceCacheShader{ "RadianceCache_Comp.slang" };
    static constexpr auto kRadianceCachePassMacro{ "MKT_RADIANCE_CACHE_PASS" };
    static constexpr auto kRadianceCacheUpdatePass{ "0" };
    static constexpr auto kRadianceCacheResolvePass{ "1" };

    // Paths that refresh the cache each frame, whatever the picture's size.
    static constexpr u32 kRadianceCachePathsPerFrame{ 65536 };

    // The shader's groups: update paths in 8 × 8 groups, the resolve one thread per slot in groups of 256.
    static constexpr u32 kRadianceCacheUpdateGroupSize{ 8 };
    static constexpr u32 kRadianceCacheResolveGroupSize{ 256 };

    // 2^22 slots, SHaRC's baseline for most scenes: 4 + 16 + 16 bytes a slot, 144 MiB in all.
    static constexpr u32 kRadianceCacheCapacity{ 1u << 22 };
    static constexpr usize kRadianceCacheKeyBytes{ sizeof( u32 ) };
    static constexpr usize kRadianceCacheSumBytes{ 4 * sizeof( u32 ) };
    static constexpr usize kRadianceCacheEntryBytes{ 4 * sizeof( f32 ) };

    auto RayTracingModule::SetRadianceCacheEnabled( const bool enabled ) -> void {
        mTracePassUsesRadianceCache = enabled;
    }

    auto RayTracingModule::CreateRadianceCacheResources( FrameGraph &graph ) -> void {
        const auto createBuffer{ [&graph]( cstr name, const usize bytes ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetSizeBytes( bytes )
                .SetUsage( BufferUsageFlagsBits::Structured ) );
        } };

        mRadianceCacheKeys = createBuffer( "RadianceCache_Keys", usize{ kRadianceCacheCapacity } * kRadianceCacheKeyBytes );
        mRadianceCacheSums = createBuffer( "RadianceCache_Sums", usize{ kRadianceCacheCapacity } * kRadianceCacheSumBytes );
        mRadianceCacheEntries = createBuffer( "RadianceCache_Entries", usize{ kRadianceCacheCapacity } * kRadianceCacheEntryBytes );

        mRadianceCacheFrameBuffer = graph.Create( FGBufferDescription{}
            .SetName( "RadianceCache_Frame" )
            .SetSizeBytes( sizeof( RadianceCacheFrame ) )
            .SetUsage( BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopyDest ) );

        // New buffers hold whatever memory they were given: the first frame clears them.
        mRadianceCacheFrameCount = 0;
    }

    // The smallest blocks of pixels, squared, that keep one path each within the frame's paths.
    static auto GetUpdateBlock( const uint2 dimensions ) -> u32 {
        const auto pixels{ as<f32>( dimensions.x ) * as<f32>( dimensions.y ) };
        return eastl::max( as<u32>( std::ceil( std::sqrt( pixels / as<f32>( kRadianceCachePathsPerFrame ) ) ) ), 1u );
    }

    // This frame's record. The first frame after the buffers are made, and the first of another world, resets
    // every slot instead of updating; the trace then has no cache. Things that move or change their light don't:
    // voxels notice and forget by themselves.
    auto RayTracingModule::PrepareRadianceCacheUpload( TransferContext &context ) -> void {
        if ( !mTracePassUsesRadianceCache ) {
            mFrameConstants.mRadianceCache = 0;
            return;
        }

        const bool reset{ mRadianceCacheFrameCount == 0 || mRadianceCacheWorld != mSharedRay };

        mRadianceCacheFrame = RadianceCacheFrame{
            .mCamera = mFrameConstants.mCamera,
            .mKeys = context.GetAddress( mRadianceCacheKeys ),
            .mSums = context.GetAddress( mRadianceCacheSums ),
            .mEntries = context.GetAddress( mRadianceCacheEntries ),
            .mCapacity = kRadianceCacheCapacity,
            .mFrameIndex = mRadianceCacheFrameCount,
            .mReset = reset ? 1u : 0u,
            .mUpdateBlock = GetUpdateBlock( mDimensions ),
        };

        mRadianceCacheWorld = mSharedRay;
        ++mRadianceCacheFrameCount;

        mFrameUploads.UploadValue( mRadianceCacheFrameBuffer, 0, mRadianceCacheFrame );

        // The address reaches the passes either way; the trace only queries a cache that has data.
        mFrameConstants.mRadianceCache = context.GetAddress( mRadianceCacheFrameBuffer );
    }

    auto RayTracingModule::DeclareRadianceCacheBuffers( FGTask &task, const FGPipelineStage stage, const bool writes ) -> void {
        task.Reads( stage, mRadianceCacheFrameBuffer );

        if ( writes ) {
            task.Writes( stage, mRadianceCacheKeys )
                .Writes( stage, mRadianceCacheSums )
                .Writes( stage, mRadianceCacheEntries );
        }
        else {
            // The lookups are shared with the passes that write, and read through writable views.
            task.ReadsStorage( stage, mRadianceCacheKeys ).ReadsStorage( stage, mRadianceCacheEntries );
        }
    }

    auto RayTracingModule::RegisterRadianceCachePasses( FrameGraph &graph, const bool atmosphere ) -> void {
        const auto createPipeline{ [this, &graph]( cstr name, cstr pass ) {
            FGPipelineDescription pipeline{};
            pipeline.SetName( name )
                .SetPipelineType( PipelineType::eCompute )
                .PushShader( kRadianceCacheShader, FGStageType::eCompute )
                .AddMacro( kRadianceCachePassMacro, pass );
            AddFeatureMacro( pipeline );
            return graph.Create( pipeline );
        } };

        mRadianceCacheUpdatePipeline = createPipeline( "RadianceCache_UpdatePipeline", kRadianceCacheUpdatePass );
        mRadianceCacheResolvePipeline = createPipeline( "RadianceCache_ResolvePipeline", kRadianceCacheResolvePass );

        const auto stage{ FGPipelineStage::eComputeShader };

        // Sparse update paths through the path tracer.
        auto update{ FGTask::Compute( "RadianceCache_Update", kPassGroup ) };
        DeclareSceneReads( update, stage, graph, atmosphere, mTracePassUsesPathTracing );
        DeclareRadianceCacheBuffers( update, stage, true );

        graph.AddTask( update.Executes( [this]( ComputeContext &context ) {
            if ( !IsTracing() || mRadianceCacheFrame.mReset != 0 ) {
                return;
            }

            const auto block{ mRadianceCacheFrame.mUpdateBlock };
            const auto blocks{ ( mDimensions + uint2{ block - 1 } ) / block };
            const auto groups{ ( blocks + uint2{ kRadianceCacheUpdateGroupSize - 1 } ) / kRadianceCacheUpdateGroupSize };
            context.Bind( mRadianceCacheUpdatePipeline );
            context.SetParameters( context.GetAddress( mFrameConstantsBuffer ) );
            context.Dispatch( groups.x, groups.y, 1 );
        } ) );

        // Every slot: blend, age and free, or clear on a reset frame.
        auto resolve{ FGTask::Compute( "RadianceCache_Resolve", kPassGroup ) };
        resolve.Reads( stage, mFrameConstantsBuffer );
        DeclareRadianceCacheBuffers( resolve, stage, true );

        graph.AddTask( resolve.Executes( [this]( ComputeContext &context ) {
            context.Bind( mRadianceCacheResolvePipeline );
            context.SetParameters( context.GetAddress( mFrameConstantsBuffer ) );
            context.Dispatch( kRadianceCacheCapacity / kRadianceCacheResolveGroupSize, 1, 1 );
        } ) );
    }

    // =================================================
    // ReSTIR
    // =================================================

    // ReSTIR DI and GI ( Restir_Comp.slang ): one compute shader, two passes chosen by macro, each
    // running the modes RestirFrame::mFlags names. ReSTIR PT ( RestirPT_Comp.slang ) has five:
    // initial paths, temporal reuse, paths moved to partners, spatial reuse, shading.
    static constexpr auto kRestirShader{ "Restir_Comp.slang" };
    static constexpr auto kRestirPassMacro{ "MKT_RESTIR_PASS" };
    static constexpr auto kRestirCandidatesPass{ "0" };
    static constexpr auto kRestirShadingPass{ "1" };
    static constexpr u32 kRestirGroupSize{ 8 };
    static constexpr auto kRestirPtShader{ "RestirPT_Comp.slang" };
    static constexpr auto kRestirPtPassMacro{ "MKT_RESTIR_PT_PASS" };
    static constexpr eastl::array<eastl::pair<cstr, cstr>, 5> kRestirPtPasses{ {
        { "RestirPT_Initial", "0" },
        { "RestirPT_Temporal", "1" },
        { "RestirPT_Shift", "2" },
        { "RestirPT_Spatial", "3" },
        { "RestirPT_Shading", "4" },
    } };

    // RTXDI's reservoir layout ( Rtxdi/Utils/ReservoirAddressing ): 16 × 16 pixel blocks, three arrays
    // ( two final ones alternating by frame, one for the temporal result ). A packed DI reservoir
    // ( RTXDI_PackedDIReservoir ) is 24 bytes, a packed GI reservoir ( RTXDI_PackedGIReservoir ) 32.
    static constexpr u32 kRestirReservoirBlock{ 16 };
    static constexpr u32 kRestirReservoirArrays{ 3 };
    static constexpr usize kRestirReservoirBytes{ 24 };
    static constexpr usize kRestirGiReservoirBytes{ 32 };

    // ReSTIR PT's reservoirs ( RestirPtReservoir, base/Restir_PathTracer.slang ): 64 bytes, a row-major
    // array per pixel for each of the same three roles.
    static constexpr usize kRestirPtReservoirBytes{ 64 };

    // RestirPtShift: a path's light at its partner, and the change of solid angle.
    static constexpr usize kRestirPtShiftBytes{ sizeof( float4 ) };

    // RestirSurface ( base/Restir_Surface.slang ): five float4 and a uint4.
    static constexpr usize kRestirSurfaceBytes{ 6 * sizeof( float4 ) };

    // RestirGiSample: the bounce's point and pdf, its normal and the radiance it returned.
    static constexpr usize kRestirGiSampleBytes{ 3 * sizeof( float4 ) };

    // Light-tree candidates each pixel streams before reuse ( RTXDI's sample uses 8 local lights ).
    static constexpr u32 kRestirLightCandidates{ 8 };

    // Raster's lamps: some candidates go to glowing meshes, whose light comes another way.
    static constexpr u32 kRestirLampCandidates{ 16 };

    auto RayTracingModule::SetRestirEnabled( const bool direct, const bool indirect, const bool paths ) -> void {
        mRestirFlags = ( direct ? kRestirDirect : 0u ) | ( indirect ? kRestirIndirect : 0u ) | ( paths ? kRestirPath : 0u );
        mTracePassUsesRestir = mRestirFlags != 0;
    }

    auto RayTracingModule::CreateRestirResources( FrameGraph &graph ) -> void {
        const auto dimensions{ GetFrameDimensions() };
        const u32 pixels{ dimensions.x * dimensions.y };
        const uint2 blocks{ ( dimensions + uint2{ kRestirReservoirBlock - 1 } ) / kRestirReservoirBlock };
        const usize reservoirs{ eastl::max( usize{ blocks.x } * blocks.y * kRestirReservoirBlock * kRestirReservoirBlock * kRestirReservoirArrays, usize{ 1 } ) };
        const usize records{ eastl::max( usize{ pixels }, usize{ 1 } ) };
        const auto createBuffer{ [&graph]( cstr name, const usize bytes ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetSizeBytes( bytes )
                .SetUsage( BufferUsageFlagsBits::Structured ) );
        } };

        mRestirSurfaces[0] = createBuffer( "Restir_SurfacesA", records * kRestirSurfaceBytes );
        mRestirSurfaces[1] = createBuffer( "Restir_SurfacesB", records * kRestirSurfaceBytes );

        // Each mode's buffers exist only while it runs: at 4K the GI ones alone pass a gigabyte.
        if ( mRestirFlags & kRestirDirect ) {
            mRestirReservoirs = createBuffer( "Restir_Reservoirs", reservoirs * kRestirReservoirBytes );
        }

        if ( mRestirFlags & kRestirIndirect ) {
            mRestirGiSamples = createBuffer( "Restir_GiSamples", records * kRestirGiSampleBytes );
            mRestirGiReservoirs = createBuffer( "Restir_GiReservoirs", reservoirs * kRestirGiReservoirBytes );
        }

        if ( mRestirFlags & kRestirPath ) {
            mRestirPtReservoirs = createBuffer( "Restir_PtReservoirs", records * kRestirReservoirArrays * kRestirPtReservoirBytes );
            mRestirPtShifts = createBuffer( "Restir_PtShifts", records * kRestirPtShiftBytes );
        }

        mRestirFrameBuffer = graph.Create( FGBufferDescription{}
            .SetName( "Restir_Frame" )
            .SetSizeBytes( sizeof( RestirFrame ) )
            .SetUsage( BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopyDest ) );

        mRestirFrameCount = 0;
    }

    // This frame's records: the surface buffer the trace writes alternates with last frame's, and
    // temporal reuse starts over after a camera cut, a resize or a change of the scene's lights.
    auto RayTracingModule::PrepareRestirUpload( TransferContext &context ) -> void {
        if ( !mTracePassUsesRestir ) {
            mFrameConstants.mRestir = 0;
            return;
        }

        // A finished picture gathers no more light: what the last traced frame left stays the last frame's.
        if ( mIsPictureFinished ) {
            return;
        }

        // Things that move keep their history: motion vectors find it. Lights are known by their place in the
        // list, so another number of them starts over.
        const u32 lightCount{ mSharedRay->mPackedScene.mLightCount };
        const bool sameScene{ mRestirTopologyRevision == mTopologyRevision && mRestirLightCount == lightCount };
        const u32 current{ mRestirFrameCount & 1u };

        const bool direct{ ( mRestirFlags & kRestirDirect ) != 0 };
        const bool indirect{ ( mRestirFlags & kRestirIndirect ) != 0 };
        const bool paths{ ( mRestirFlags & kRestirPath ) != 0 };

        mRestirFrame = RestirFrame{
            .mSurfaces = context.GetAddress( mRestirSurfaces[current] ),
            .mPreviousSurfaces = context.GetAddress( mRestirSurfaces[current ^ 1u] ),
            .mReservoirs = direct ? context.GetAddress( mRestirReservoirs ) : 0,
            .mGiSamples = indirect ? context.GetAddress( mRestirGiSamples ) : 0,
            .mGiReservoirs = indirect ? context.GetAddress( mRestirGiReservoirs ) : 0,
            .mDimensions = GetFrameDimensions(),
            .mFrameIndex = mRestirFrameCount,
            .mHistoryValid = mRestirFrameCount > 0 && sameScene && mHasLastFrame ? 1u : 0u,
            .mColorImage = mDenoiserData.mSignalImages.x,
            .mSamples = mTracePassUsesPathTracing ? eastl::max( mActivePathSamples, 1u ) : 1u,
            .mLightCandidates = mTracePassUsesPathTracing ? kRestirLightCandidates : kRestirLampCandidates,
            .mFlags = mRestirFlags | ( mTracePassUsesPathTracing ? 0u : kRestirDiffuse | kRestirLamps ),
            .mPtReservoirs = paths ? context.GetAddress( mRestirPtReservoirs ) : 0,
            .mDiffuseImage = mDenoiserData.mSignalImages.y,
            .mSpecularImage = mDenoiserData.mSignalImages.z,
            .mPtShifts = paths ? context.GetAddress( mRestirPtShifts ) : 0,
        };

        mRestirTopologyRevision = mTopologyRevision;
        mRestirLightCount = lightCount;
        ++mRestirFrameCount;

        mFrameUploads.UploadValue( mRestirFrameBuffer, 0, mRestirFrame );
        mFrameConstants.mRestir = context.GetAddress( mRestirFrameBuffer );
    }

    auto RayTracingModule::GetSparsePattern() const -> u32 {
        const bool isSparse{ mTracePassUsesPathTracing && mTracePassWritesFrame && mDenoiserSettings.HasMemory() && mActivePathSamples == 1 };
        return isSparse ? static_cast<u32>( mConfiguration.mPathDensity ) : 0u;
    }

    auto RayTracingModule::RegisterSparsePathsPass( FrameGraph &graph ) -> void {
        static constexpr auto kStage{ FGPipelineStage::eComputeShader };
        const auto pipeline{ graph.CreateCompute( "SparsePaths_FillPipeline", "SparsePathsFill_Comp.slang" ) };

        auto task{ FGTask::Compute( "SparsePaths_Fill", kPassGroup ) };
        for ( const auto image: { mSignals.mColor, mSignals.mDiffuse, mSignals.mSpecular, mSignals.mBase, mGuides.mDiffuseAlbedo, mGuides.mSpecularAlbedo, mGuides.mNormalRoughness, mGuides.mDepth } ) {
            if ( image.mHandle ) {
                task.Writes( kStage, image );
            }
        }

        graph.AddTask( task.Executes( [this, pipeline]( ComputeContext &context ) {
            const auto pattern{ GetSparsePattern() };

            if ( pattern == 0 || !IsTracing() ) {
                return;
            }

            // Matches Parameters in SparsePathsFill_Comp.slang.
            struct Parameters {
                u32 mColor{};
                u32 mDiffuse{};
                u32 mSpecular{};
                u32 mBase{};
                u32 mDiffuseAlbedo{};
                u32 mSpecularAlbedo{};
                u32 mNormal{};
                u32 mDepth{};
                u32 mPattern{};
                u32 mFrame{};
            };

            const auto getImage{ [&context]( const FGTextureHandle image ) {
                return image.mHandle ? context.GetUAV( image ) : 0u;
            } };
            const auto groups{ ( GetFrameDimensions() + uint2{ kRestirGroupSize - 1 } ) / kRestirGroupSize };

            context.Bind( pipeline );
            context.SetParameters( Parameters{
                .mColor = getImage( mSignals.mColor ),
                .mDiffuse = getImage( mSignals.mDiffuse ),
                .mSpecular = getImage( mSignals.mSpecular ),
                .mBase = getImage( mSignals.mBase ),
                .mDiffuseAlbedo = getImage( mGuides.mDiffuseAlbedo ),
                .mSpecularAlbedo = getImage( mGuides.mSpecularAlbedo ),
                .mNormal = getImage( mGuides.mNormalRoughness ),
                .mDepth = getImage( mGuides.mDepth ),
                .mPattern = pattern,
                .mFrame = mDenoiserData.mFrameIndex,
            } );
            context.Dispatch( groups.x, groups.y, 1 );
        } ) );
    }

    auto RayTracingModule::RegisterRestirPasses( FrameGraph &graph, const bool atmosphere ) -> void {
        const auto createPipeline{ [this, &graph]( const eastl::string_view name, cstr shader, cstr macro, cstr pass ) {
            FGPipelineDescription pipeline{};
            pipeline.SetName( name )
                .SetPipelineType( PipelineType::eCompute )
                .PushShader( shader, FGStageType::eCompute )
                .AddMacro( macro, pass );
            AddFeatureMacro( pipeline );
            return graph.Create( pipeline );
        } };

        // DI and GI: candidates and temporal reuse, then spatial reuse and shading into the noisy
        // picture. PT after them: its five passes, each reading what the one before wrote.
        eastl::fixed_vector<eastl::pair<cstr, FGPipelineHandle>, 7> passes{};

        if ( mRestirFlags & ( kRestirDirect | kRestirIndirect ) ) {
            mRestirCandidatesPipeline = createPipeline( "Restir_CandidatesPipeline", kRestirShader, kRestirPassMacro, kRestirCandidatesPass );
            mRestirShadingPipeline = createPipeline( "Restir_ShadingPipeline", kRestirShader, kRestirPassMacro, kRestirShadingPass );
            passes.push_back( { "Restir_Candidates", mRestirCandidatesPipeline } );
            passes.push_back( { "Restir_Shading", mRestirShadingPipeline } );
        }

        if ( mRestirFlags & kRestirPath ) {
            for ( usize index{}; index < kRestirPtPasses.size(); ++index ) {
                const auto &[name, pass]{ kRestirPtPasses[index] };
                mRestirPtPipelines[index] = createPipeline( eastl::string{ name } + "Pipeline", kRestirPtShader, kRestirPtPassMacro, pass );
                passes.push_back( { name, mRestirPtPipelines[index] } );
            }
        }

        for ( const auto &[name, pipeline]: passes ) {
            const auto stage{ FGPipelineStage::eComputeShader };
            auto task{ FGTask::Compute( name, kPassGroup ) };

            DeclareSceneReads( task, stage, graph, atmosphere, mTracePassUsesPathTracing );
            DeclareRestirBuffers( task, stage, false );

            if ( mLightChange.mHandle ) {
                task.ReadsStorage( stage, mLightChange );
            }

            for ( const auto signal: { mSignals.mColor, mSignals.mDiffuse, mSignals.mSpecular } ) {
                if ( signal.mHandle ) {
                    task.Writes( stage, signal );
                }
            }

            graph.AddTask( task.Executes( [this, pipeline]( ComputeContext &context ) {
                if ( !IsTracing() ) {
                    return;
                }

                const auto groups{ ( GetFrameDimensions() + uint2{ kRestirGroupSize - 1 } ) / kRestirGroupSize };
                context.Bind( pipeline );
                context.SetParameters( context.GetAddress( mFrameConstantsBuffer ) );
                context.Dispatch( groups.x, groups.y, 1 );
            } ) );
        }
    }

    // The trace writes this frame's records ( either surface buffer, by frame ) and GI's first-bounce
    // samples; the ReSTIR passes read those and rewrite their reservoirs.
    auto RayTracingModule::DeclareRestirBuffers( FGTask &task, const FGPipelineStage stage, const bool tracePass ) -> void {
        task.Reads( stage, mRestirFrameBuffer );

        if ( tracePass ) {
            task.Writes( stage, mRestirSurfaces[0] ).Writes( stage, mRestirSurfaces[1] );
        }
        else {
            task.Reads( stage, mRestirSurfaces[0] ).Reads( stage, mRestirSurfaces[1] );
        }

        if ( ( mRestirFlags & kRestirDirect ) != 0 && !tracePass ) {
            task.Writes( stage, mRestirReservoirs );
        }

        if ( mRestirFlags & kRestirIndirect ) {
            if ( tracePass ) {
                task.Writes( stage, mRestirGiSamples );
            }
            else {
                task.Reads( stage, mRestirGiSamples ).Writes( stage, mRestirGiReservoirs );
            }
        }

        if ( ( mRestirFlags & kRestirPath ) != 0 && !tracePass ) {
            task.Writes( stage, mRestirPtReservoirs )
                .Writes( stage, mRestirPtShifts );
        }
    }

    // =================================================
    // Shadows of the sun
    // =================================================

    static constexpr u32 kSunShadowGroupSize{ 8 };

    // Raster views always have the tables of the air.
    static constexpr bool kHasAtmosphere{ true };

    auto RayTracingModule::GetShadowSamples() const -> u32 {
        return glm::max( mConfiguration.mShadowSamplesPerFrame, 1u );
    }

    auto RayTracingModule::RegisterSunShadowPass( FrameGraph &graph, const SunShadowInfo &info, const uint2 size, eastl::function<bool()> condition ) -> void {
        mSunShadowFrame = info.mRayFrame;
        FGPipelineDescription pipeline{};
        pipeline.SetName( "SunShadow_RaysPipeline" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "SunShadowRays_Comp.slang", FGStageType::eCompute );
        AddFeatureMacro( pipeline );
        mSunShadowPipeline = graph.Create( pipeline );

        auto task{ FGTask::Compute( "SunShadow_Rays", SunShadowModule::kPassGroup ) };
        DeclareSceneReads( task, FGPipelineStage::eComputeShader, graph, kHasAtmosphere, false );
        task.Reads( info.mRayFrame )
            .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .Reads( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget )
            .Reads( graph.GetData<PrepassModuleInfo>().mGBufferDistanceTarget );

        for ( const auto &sun: info.mSuns ) {
            task.Writes( sun.mVisibility );
        }

        graph.AddTask( task.RunsWhen( eastl::move( condition ) )
            .Executes( [this, size]( ComputeContext &context ) {
                if ( !IsTracing() ) {
                    return;
                }

                context.Bind( mSunShadowPipeline );
                context.SetParameters( context.GetAddress( mFrameConstantsBuffer ) );
                context.DispatchThreads( size, kSunShadowGroupSize );
            } ) );
    }

}// namespace mikoto::graphics
