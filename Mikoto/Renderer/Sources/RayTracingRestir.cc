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
#include <EASTL/string.h>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/ForwardRenderer/Passes/RayTracingModule.hh>

namespace mikoto::renderer {
    using namespace core;
    using namespace rhi;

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
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "SparsePaths_FillPipeline" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "SparsePathsFill_Comp.slang", FGStageType::eCompute ) ) };

        auto task{ FGTask::Compute( "SparsePaths_Fill", kPassGroup ) };
        for ( const auto image: { mSignals.mColor, mSignals.mDiffuse, mSignals.mSpecular, mSignals.mBase, mGuides.mDiffuseAlbedo, mGuides.mSpecularAlbedo, mGuides.mNormalRoughness, mGuides.mDepth } ) {
            if ( image.mHandle ) {
                task.Writes( kStage, image );
            }
        }

        graph.AddTask( task.Executes( [this, pipeline]( ComputeContext &context, Blackboard & ) {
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

            graph.AddTask( task.Executes( [this, pipeline]( ComputeContext &context, Blackboard & ) {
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
}// namespace mikoto::renderer
