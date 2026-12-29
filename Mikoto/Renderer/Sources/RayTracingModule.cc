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
#include <string_view>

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
#include <Renderer/ForwardRenderer/Passes/AmbientLightModule.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/DecalModule.hh>
#include <Renderer/ForwardRenderer/Passes/WeatherModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/RayTracingModule.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/ForwardRenderer/Passes/CloudsModule.hh>
#include <Renderer/ForwardRenderer/Passes/TerrainModule.hh>
#include <Renderer/ForwardRenderer/Passes/WaterSimulationModule.hh>
#include <Renderer/ForwardRenderer/Passes/GrassModule.hh>
#include <Renderer/ForwardRenderer/Passes/HairModule.hh>
#include <Renderer/Grass/Grass.hh>
#include <Renderer/ForwardRenderer/Passes/VolumeModule.hh>
#include <Renderer/RayTracing/RayTracing.hh>


#include <Scene/Camera.hh>
#include <Scene/World.hh>
#include <Scene/Wind.hh>

namespace mikoto::renderer {
    using namespace core;
    using namespace rhi;
    using namespace scene;

    // The path tracer's one ray generation and the output module it is built with ( MKT_PATH_OUTPUT
    // in PathTracing_RayGen.slang ): the running picture, or the denoisers' frame of a path-traced view or of
    // indirect light over raster shading.
    static constexpr eastl::string_view kPathRayGenShader{ "PathTracing_RayGen.slang" };
    static constexpr eastl::string_view kPathOutputMacro{ "MKT_PATH_OUTPUT" };
    static constexpr eastl::string_view kPathCameraMacro{ "MKT_PATH_CAMERA" };
    static constexpr eastl::string_view kPathOcclusionMacro{ "MKT_PATH_OCCLUSION" };
    static constexpr eastl::string_view kPathAovsMacro{ "MKT_PATH_AOVS" };
    static constexpr eastl::string_view kPathFeaturesMacro{ "MKT_PATH_FEATURES" };
    static constexpr eastl::string_view kPathOutputBeauty{ "0" };
    static constexpr eastl::string_view kPathOutputFrame{ "1" };
    static constexpr eastl::string_view kPathOutputHybrid{ "2" };
    static constexpr eastl::string_view kSplitSignalsMacro{ "MKT_SPLIT_SIGNALS" };

    // The compute variant of the same entry ( inline ray queries ) and its square group size, which
    // must match kPathGroupSize in PathTracing_RayGen.slang.
    static constexpr eastl::string_view kPathComputeMacro{ "MKT_PATH_COMPUTE" };
    static constexpr u32 kPathComputeGroupSize{ 8 };

    // Adobe's openpbr-bsdf shading in place of Mikoto's BSDF ( pbrt/OpenPbrOracle.slang ).
    static constexpr eastl::string_view kOpenPbrOracleMacro{ "MKT_OPENPBR_ORACLE" };
    static constexpr eastl::string_view kPathGuidingMacro{ "MKT_PATH_GUIDING" };

    static auto CreateUploadBuffer( FrameGraph &graph, cstr name, usize size, BufferUsageFlags extraUsage = {} ) -> FGBufferHandle {
        return graph.Create( FGBufferDescription{}
            .SetName( name )
            .SetSizeBytes( size )
            .SetUsage( BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopyDest | extraUsage ) );
    }

    auto RayTracingModule::HashBytes( core::u64 &hash, const void *data, core::usize bytes ) -> void {
        // FNV-1a's step, over one fast hash of all bytes instead of over each of them.
        const auto value{ ankerl::unordered_dense::hash<std::string_view>{}( std::string_view{ static_cast<const char *>( data ), bytes } ) };
        hash = ( hash ^ value ) * kRevisionHashPrime;
    }

    static constexpr u32 kUpscaleGroupSize{ 8 }; // RayTracingUpscale_Comp.slang

    auto GetIndirectDimensions( const core::uint2 dimensions, const bool halfResolution ) -> core::uint2 {
        return halfResolution ? ( dimensions + core::uint2{ kIndirectScale - 1 } ) / kIndirectScale : dimensions;
    }

    RayTracingModule::RayTracingModule( rhi::RenderResolution resolution )
        : RayTracingModule{ rhi::GetRenderDimensions( resolution ) } {
    }

    RayTracingModule::RayTracingModule( core::uint2 dimensions )
        : mDimensions{ dimensions } {
    }

    RayTracingModule::~RayTracingModule() {
        ReleaseProbeBake();
    }

    auto RayTracingModule::RegisterUploadPass( FrameGraph &graph ) -> void {
        RegisterGeometryPreparePass( graph );
        RegisterGeometryTransferPass( graph );
        RegisterDeformPass( graph );
        RegisterSurfacePass( graph );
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
        mGeometrySceneBuffer = geometry.mSceneBuffer;

        auto task{ FGTask::Transfer( "RayTracing_PrepareGeometry", kPassGroup ) };

        for ( const auto handle: { mAttributeBuffer, mIndexBuffer } ) {
            task.CopyDestination( handle );
        }

        graph.AddTask( task.RunsWhen( [this] { return mCanTraceFrame && mGeometryUploadPending; } )
            .Executes( [this]( TransferContext &context, core::Blackboard & ) {
            mGeometryUploads.Clear();
            mPreparedGeometryRevision = 0;

            try {
                PrepareGeometryUpload( context );
                mPreparedGeometryRevision = mSharedRay->mGeometryRevision;
            } catch ( const std::exception &error ) {
                RecordTraceError( error.what() );
            }
        } ) );

        // A copy read only orders preparation after the previous uses; it reads nothing on the GPU.
        graph.SetFrameResourceSetup( "RayTracing_PrepareGeometry",
            [this]( FGNodeBuilder &builder, core::Blackboard & ) {
                for ( const auto handle: { mAttributeBuffer, mIndexBuffer } ) {
                    builder.UseResource( handle, FGPipelineStage::eCopy, FGResourceAccess::eRead );
                }
            } );
    }

    auto RayTracingModule::RegisterGeometryTransferPass( FrameGraph &graph ) -> void {
        auto task{ FGTask::Transfer( "RayTracing_UploadGeometry", kPassGroup ) };

        for ( const auto handle: { mAttributeBuffer, mIndexBuffer } ) {
            task.CopyDestination( handle );
        }

        graph.AddTask( task.RunsWhen( [this] { return mCanTraceFrame && mGeometryUploadPending; } )
            .Executes( [this]( TransferContext &context, core::Blackboard & ) {
            if ( !mCanTraceFrame || !mGeometryUploadPending || mPreparedGeometryRevision != mSharedRay->mGeometryRevision ) {
                return;
            }

            mGeometryUploads.Submit( context );
            mSharedRay->mUploadedRevision = mSharedRay->mGeometryRevision;
            mAccelerationBuildPending = true;
        } ) );

        graph.SetFrameResourceSetup( "RayTracing_UploadGeometry",
            [this]( FGNodeBuilder &builder, core::Blackboard & ) {
                for ( const auto handle: { mAttributeBuffer, mIndexBuffer } ) {
                    const bool upload{ mCanTraceFrame && mGeometryUploadPending };
                    builder.UseResource( handle, FGPipelineStage::eCopy, upload ? FGResourceAccess::eWrite : FGResourceAccess::eRead );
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
        auto task{ FGTask::Compute( "RayTracing_Deform", kPassGroup ) };
        UseGeometryScene( task, scene, FGPipelineStage::eComputeShader );
        task.Reads( mIndexBuffer )
            .ReadsWrites( mDeformedBuffer );

        graph.AddTask( task.RunsWhen( [this] { return mCanTraceFrame && !mSharedRay->mPackedScene.mDeformedShapes.empty(); } )
            .Executes( [this]( ComputeContext &context, core::Blackboard &blackboard ) {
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

    auto RayTracingModule::RegisterSurfacePass( FrameGraph &graph ) -> void {
        mSurfacePipeline = graph.Create( FGPipelineDescription{}
            .SetName( "RayTracing_SurfacePipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "RayTracingSurface_Comp.slang", FGStageType::eCompute ) );

        mWaterSurfacePipeline = graph.Create( FGPipelineDescription{}
            .SetName( "RayTracing_WaterSurfacePipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "RayTracingWaterSurface_Comp.slang", FGStageType::eCompute ) );

        // Terrains are copied from the grid TerrainModule writes earlier in this graph;
        // water is displaced from the simulation WaterSimulationModule::RegisterSimulation registered.
        const auto *terrain{ graph.TryGetData<TerrainModuleInfo>() };
        mHasTerrain = terrain != nullptr;
        mTerrainGrids = terrain ? terrain->mGrids : FGBufferHandle{};
        mTerrainHeights = terrain ? terrain->mHeights : FGBufferHandle{};

        mGrassSurfacePipeline = graph.Create( FGPipelineDescription{}
            .SetName( "RayTracing_GrassSurfacePipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "RayTracingGrassSurface_Comp.slang", FGStageType::eCompute ) );

        // Grass blades come from GrassModule::RegisterGrassPreparation, earlier in this graph.
        const auto *grass{ graph.TryGetData<GrassModuleInfo>() };
        mHasGrass = grass != nullptr;
        mGrassDescriptions = grass ? grass->mGrassDescriptions : FGBufferHandle{};
        mGrassBlades = grass ? grass->mGrassBlades : FGBufferHandle{};
        mGrassArguments = grass ? grass->mGrassArguments : FGBufferHandle{};

        mHairSurfacePipeline = graph.Create( FGPipelineDescription{}
            .SetName( "RayTracing_HairSurfacePipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "RayTracingHairSurface_Comp.slang", FGStageType::eCompute ) );

        // Strands come from the world's hair, imported by HairModule::RegisterHairPreparation.
        const auto *hair{ graph.TryGetData<HairModuleInfo>() };
        mHasHair = hair != nullptr;
        mHairPositions = hair ? hair->Get( HairStorage::ePositions ) : FGBufferHandle{};
        mHairPrevious = hair ? hair->Get( HairStorage::ePreviousFrame ) : FGBufferHandle{};
        mHairLooks = hair ? hair->Get( HairStorage::eLooks ) : FGBufferHandle{};

        const auto *water{ graph.TryGetData<WaterSimulationModuleInfo>() };
        mHasWater = water != nullptr;
        mWaterSurfaces = water ? water->mSurfaces : FGBufferHandle{};
        mWaterWaves = water ? water->mWaves : FGBufferHandle{};
        mWaterDisplacement = water ? water->mFftDisplacement : FGBufferHandle{};

        // After this frame's geometry upload ( the index read orders it ), which fixes the regions.
        auto task{ FGTask::Compute( "RayTracing_Surfaces", kPassGroup ) };
        task.Reads( mIndexBuffer )
            .ReadsWrites( mDeformedBuffer );

        if ( mHasTerrain ) {
            task.Reads( FGPipelineStage::eComputeShader, mTerrainGrids )
                .Reads( FGPipelineStage::eComputeShader, mTerrainHeights );
        }

        if ( grass ) {
            for ( const auto handle: { grass->mGrassDescriptions, grass->mGrassBlades, grass->mGrassArguments } ) {
                task.Reads( FGPipelineStage::eComputeShader, handle );
            }
        }

        if ( hair ) {
            for ( const auto buffer: { mHairPositions, mHairPrevious, mHairLooks } ) {
                task.Reads( FGPipelineStage::eComputeShader, buffer );
            }
        }

        // The surface records point at the coast field and interactors too ( Water_Helpers ).
        if ( water ) {
            for ( const auto handle: { water->mSurfaces, water->mWaves, water->mFftDisplacement, water->mCoast, water->mWake, water->mInteractors, water->mRivers } ) {
                task.Reads( FGPipelineStage::eComputeShader, handle );
            }
        }

        graph.AddTask( task.Executes( [this]( ComputeContext &context, core::Blackboard & ) {
            if ( !mCanTraceFrame ) {
                return;
            }

            try {
                const SurfaceSources sources{
                    .mTerrainGrids = mHasTerrain ? context.GetAddress( mTerrainGrids ) : u64{},
                    .mWaterSurfaces = mHasWater ? context.GetAddress( mWaterSurfaces ) : u64{},
                    .mWaterWaves = mHasWater ? context.GetAddress( mWaterWaves ) : u64{},
                    .mWaterDisplacement = mHasWater ? context.GetAddress( mWaterDisplacement ) : u64{},
                    .mGrassDescriptions = mHasGrass ? context.GetAddress( mGrassDescriptions ) : u64{},
                    .mGrassBlades = mHasGrass ? context.GetAddress( mGrassBlades ) : u64{},
                    .mGrassArguments = mHasGrass ? context.GetAddress( mGrassArguments ) : u64{},
                    .mHairPositions = mHasHair ? context.GetAddress( mHairPositions ) : u64{},
                    .mHairPrevious = mHasHair ? context.GetAddress( mHairPrevious ) : u64{},
                    .mHairLooks = mHasHair ? context.GetAddress( mHairLooks ) : u64{},
                };

                if ( WriteSurfaces( context, sources ) ) {
                    mAccelerationBuildPending = true;
                }
            } catch ( const std::exception &error ) {
                RecordTraceError( error.what() );
            }

            if ( mSeenDeformedRevision != mSharedRay->mDeformedRevisions ) {
                mSeenDeformedRevision = mSharedRay->mDeformedRevisions;
                ResetAccumulation();
            }
        } ) );
    }

    static constexpr u32 kNoSurfaceRecord{ ~0u };

    // This view's number of the terrain an entity has, if its grid still has the packed size.
    static auto FindTerrainRecord( const TerrainModule &module, const WorldRayTracingData::SurfaceShape &shape ) -> u32 {
        const auto &terrains{ module.GetTerrains() };

        for ( u32 record{}; record < terrains.size(); ++record ) {
            const auto &terrain{ terrains[record] };

            if ( entt::to_integral( terrain.mEntity ) == shape.mEntity ) {
                const bool sameGrid{ terrain.mWorld.GetResolutionX() == shape.mColumns && terrain.mWorld.GetResolutionY() == shape.mRows };
                return sameGrid ? record : kNoSurfaceRecord;
            }
        }

        return kNoSurfaceRecord;
    }

    // This view's record ( WaterSimulationModuleInfo::mSurfaces ) of the water an entity owns, if
    // its grid still has the packed size. Views keep their own lists; the packed scene is shared.
    static auto FindWaterRecord( const WaterSimulationModule &module, const WorldRayTracingData::SurfaceShape &shape ) -> u32 {
        const auto &planes{ module.GetPlanes() };

        for ( u32 record{}; record < planes.size(); ++record ) {
            if ( entt::to_integral( planes[record].mEntity ) == shape.mEntity ) {
                const auto grid{ module.GetTracedGrid( planes[record].mEntity ) };
                return grid == uint2{ shape.mColumns, shape.mRows } ? record : kNoSurfaceRecord;
            }
        }

        return kNoSurfaceRecord;
    }

    // This view's grass description of a terrain, if it generated strip blades for it this frame.
    static auto FindGrassRecord( const GrassModule &module, const WorldRayTracingData::SurfaceShape &shape ) -> u32 {
        const auto &draws{ module.GetDraws() };

        for ( u32 record{}; record < draws.size(); ++record ) {
            if ( entt::to_integral( draws[record].mTerrain ) == shape.mEntity ) {
                return draws[record].mCustomMesh ? kNoSurfaceRecord : record;
            }
        }

        return kNoSurfaceRecord;
    }

    // The world's record of the groom an entity owns, if its strands still have the packed shape:
    // 2 ( P - 1 ) + 1 strip vertices and two strips per traced strand, or its P points and one row as tubes.
    static auto FindHairRecord( const HairModule &module, const WorldRayTracingData::SurfaceShape &shape ) -> u32 {
        const auto *world{ module.GetWorld() };

        if ( !world ) {
            return kNoSurfaceRecord;
        }

        const auto &grooms{ world->GetGrooms() };

        for ( u32 record{}; record < grooms.size(); ++record ) {
            const auto &groom{ grooms[record] };

            if ( entt::to_integral( groom.mEntity ) != shape.mEntity ) {
                continue;
            }

            const bool sameTubes{ groom.mPointsPerStrand == shape.mColumns && shape.mRows <= groom.mStrandCount };
            const bool sameStrips{ 2 * ( groom.mPointsPerStrand - 1 ) + 1 == shape.mColumns && shape.mRows % 2 == 0 && shape.mRows / 2 <= groom.mStrandCount };
            return groom.mPointsPerStrand >= 2 && ( shape.mIsTubes ? sameTubes : sameStrips ) ? record : kNoSurfaceRecord;
        }

        return kNoSurfaceRecord;
    }

    auto RayTracingModule::WriteSurfaces( ComputeContext &context, const SurfaceSources &sources ) -> bool {
        auto &packed{ mSharedRay->mPackedScene };
        auto &shapes{ packed.mSurfaceShapes };

        // Regions belong to the uploaded layout; a pending repack writes them next frame.
        if ( shapes.empty() || mSharedRay->mUploadedRevision != mSharedRay->mGeometryRevision ) {
            return false;
        }

        // Matches RayTracingSurface_Comp.slang.
        struct Parameters {
            u64 mGrids{};
            u64 mDeformed{};
            u32 mRegion{};
            u32 mTerrain{};
            u32 mColumns{};
            u32 mRows{};
            u32 mFlags{};
            u32 mPadding{};
        };

        // Matches RayTracingGrassSurface_Comp.slang.
        struct GrassParameters {
            u64 mDescriptions{};
            u64 mBlades{};
            u64 mArguments{};
            u64 mDeformed{};
            u32 mRegion{};
            u32 mRecord{};
            u32 mBladeVertices{};
            u32 mBladeBudget{};
        };

        // Matches RayTracingHairSurface_Comp.slang.
        struct HairParameters {
            u64 mPositions{};
            u64 mDeformed{};
            u32 mRegion{};
            u32 mFirstPoint{};
            u32 mStrandCount{};
            u32 mPointsPerStrand{};
            u32 mColumns{};
            u32 mRows{};
            u32 mStride{};
            f32 mWidthScale{};
            u64 mPrevious{};
            u64 mLooks{};
            u32 mIsReset{};
            u32 mIsTubes{};
        };

        // Matches RayTracingWaterSurface_Comp.slang.
        struct WaterParameters {
            u64 mSurfaces{};
            u64 mWaves{};
            u64 mDisplacement{};
            u64 mDeformed{};
            u32 mRegion{};
            u32 mRecord{};
            u32 mColumns{};
            u32 mRows{};
            u32 mFlags{};
            eastl::array<u32, 3> mPadding{};
        };

        constexpr u32 kResetHistoryBit{ 1u << 0 };
        constexpr u32 kGroupSize{ 256 };

        const bool reset{ !mSharedRay->mSurfacesValid };
        const u64 deformed{ context.GetAddress( mDeformedBuffer ) };
        const u32 flags{ reset ? kResetHistoryBit : 0u };
        const FGPipelineHandle *bound{};
        bool moved{};

        const auto bind{ [&]( const FGPipelineHandle &pipeline ) {
            if ( bound != &pipeline ) {
                context.Bind( pipeline );
                bound = &pipeline;
            }
        } };

        for ( auto &shape: shapes ) {
            // Each kind checks its source still holds this shape, and names the revision its
            // contents follow. Water moves every frame.
            u64 inputs{ kRevisionHashSeed };
            u32 record{ kNoSurfaceRecord };
            bool animated{};

            switch ( shape.mKind ) {
                case RaySurfaceKind::eTerrain: {
                    record = mTerrain && sources.mTerrainGrids ? FindTerrainRecord( *mTerrain, shape ) : kNoSurfaceRecord;

                    if ( record == kNoSurfaceRecord ) {
                        continue;
                    }

                    Hash( inputs, mTerrain->GetGeometryRevision() );
                    break;
                }
                case RaySurfaceKind::eWater: {
                    record = mWater && sources.mWaterSurfaces ? FindWaterRecord( *mWater, shape ) : kNoSurfaceRecord;

                    if ( record == kNoSurfaceRecord ) {
                        continue;
                    }

                    animated = true;
                    break;
                }
                case RaySurfaceKind::eGrass: {
                    record = mGrass && sources.mGrassBlades ? FindGrassRecord( *mGrass, shape ) : kNoSurfaceRecord;

                    if ( record == kNoSurfaceRecord ) {
                        continue;
                    }

                    // Blades are regenerated around the camera every frame.
                    animated = true;
                    break;
                }
                case RaySurfaceKind::eHair: {
                    record = mHair && sources.mHairPositions ? FindHairRecord( *mHair, shape ) : kNoSurfaceRecord;

                    if ( record == kNoSurfaceRecord ) {
                        continue;
                    }

                    // Moving strands are rewritten every frame; settled ones when their layout changes.
                    const auto &groom{ mHair->GetWorld()->GetGrooms()[record] };
                    Hash( inputs, groom.mFirstPoint );
                    Hash( inputs, groom.mStrandCount );
                    Hash( inputs, groom.mLookRevision );
                    animated = groom.mMoving;
                    break;
                }
            }

            const bool changed{ reset || animated || inputs != shape.mInputs };

            // As in DeformShapes: one more pass after a change levels the previous rows.
            if ( !changed && !shape.mSettle ) {
                continue;
            }

            if ( shape.mKind == RaySurfaceKind::eTerrain ) {
                bind( mSurfacePipeline );
                context.SetParameters( Parameters{
                    .mGrids = sources.mTerrainGrids,
                    .mDeformed = deformed,
                    .mRegion = shape.mRegion,
                    .mTerrain = record,
                    .mColumns = shape.mColumns,
                    .mRows = shape.mRows,
                    .mFlags = flags,
                } );
            }
            else if ( shape.mKind == RaySurfaceKind::eHair ) {
                const auto &groom{ mHair->GetWorld()->GetGrooms()[record] };
                const u32 traced{ shape.mIsTubes ? shape.mRows : shape.mRows / 2 };
                bind( mHairSurfacePipeline );
                context.SetParameters( HairParameters{
                    .mPositions = sources.mHairPositions,
                    .mDeformed = deformed,
                    .mRegion = shape.mRegion,
                    .mFirstPoint = groom.mFirstPoint,
                    .mStrandCount = groom.mStrandCount,
                    .mPointsPerStrand = groom.mPointsPerStrand,
                    .mColumns = shape.mColumns,
                    .mRows = shape.mRows,
                    .mStride = GetHairStrandStride( groom.mStrandCount, traced ),
                    .mWidthScale = as<f32>( groom.mStrandCount ) / as<f32>( traced ),
                    .mPrevious = sources.mHairPrevious,
                    .mLooks = groom.mHasMaterial ? sources.mHairLooks : 0,
                    .mIsReset = groom.mIsReset ? 1u : 0u,
                    .mIsTubes = shape.mIsTubes ? 1u : 0u,
                } );
            }
            else if ( shape.mKind == RaySurfaceKind::eGrass ) {
                bind( mGrassSurfacePipeline );
                context.SetParameters( GrassParameters{
                    .mDescriptions = sources.mGrassDescriptions,
                    .mBlades = sources.mGrassBlades,
                    .mArguments = sources.mGrassArguments,
                    .mDeformed = deformed,
                    .mRegion = shape.mRegion,
                    .mRecord = record,
                    .mBladeVertices = shape.mColumns,
                    .mBladeBudget = shape.mRows,
                } );
            }
            else {
                bind( mWaterSurfacePipeline );
                context.SetParameters( WaterParameters{
                    .mSurfaces = sources.mWaterSurfaces,
                    .mWaves = sources.mWaterWaves,
                    .mDisplacement = sources.mWaterDisplacement,
                    .mDeformed = deformed,
                    .mRegion = shape.mRegion,
                    .mRecord = record,
                    .mColumns = shape.mColumns,
                    .mRows = shape.mRows,
                    .mFlags = flags,
                } );
            }

            context.Dispatch( ( shape.GetVertexCount() + kGroupSize - 1 ) / kGroupSize, 1, 1 );

            shape.mSettle = changed;

            if ( !changed ) {
                continue;
            }

            // New contents need a new BLAS identity.
            shape.mInputs = inputs;
            shape.mRevision = kRevisionHashSeed;
            Hash( shape.mRevision, shape.mEntity );
            Hash( shape.mRevision, ++mSharedRay->mDeformedRevisions );
            packed.mMeshes[shape.mMesh].mRevision = shape.mRevision;
            moved = true;
        }

        mSharedRay->mSurfacesValid = true;
        return moved;
    }

    auto RayTracingModule::RegisterBuildPass( FrameGraph &graph ) -> void {
        mSceneAccelerationStructure = graph.ImportAccelerationStructure(
            "RayTracing_AccelerationStructure",
            [this] {
                return mSharedRay ? mSharedRay->mAcceleration : eastl::shared_ptr<FGSharedAccelerationStorage>{};
            } );

        // Bottom levels read packed shapes and the raster arenas, after both are uploaded.
        graph.AddTask( FGTask::RayTracing( "RayTracing_BuildAccelerationStructures", kPassGroup )
            .Reads( FGPipelineStage::eAccelStructBuildInput, mAttributeBuffer )
            .Reads( FGPipelineStage::eAccelStructBuildInput, mIndexBuffer )
            .Reads( FGPipelineStage::eAccelStructBuildInput, mArenaAttributeBuffer )
            .Reads( FGPipelineStage::eAccelStructBuildInput, mArenaIndexBuffer )
            .Reads( FGPipelineStage::eAccelStructBuildInput, mDeformedBuffer )
            .Builds( mSceneAccelerationStructure )
            .Executes( [this]( RayTracingContext &context, core::Blackboard & ) {
                // Without ray tracing there is no world to build for.
                if ( !mCanTraceFrame ) {
                    return;
                }

                const bool hasPartitions{ mConfiguration.mPartitionsEnabled && RayScenePartitions::IsSupported( *RenderSystem::Get()->GetGpuDevice() ) };
                const bool isBuildDue{ UpdateClusterInstances() || mAccelerationBuildPending || hasPartitions != mSharedRay->mHasPartitions ||
                                       mSharedRay->mAcceleration->HasCompactedSizes() };

                // Another view of this world may have put them in: accumulation follows them. Where that means to start over,
                // it happens only now and then while finer ones keep arriving, or there would never be more than a few samples.
                constexpr u32 kSamplesPerRefinement{ 64 };
                const auto *clusters{ mGeometry ? mGeometry->GetRayClusters() : nullptr };
                const bool isSettled{ !clusters || !clusters->IsRefining() || mAccumulatedRadianceSamples >= kSamplesPerRefinement };

                const bool fades{ mTracePassUsesPathTracing && !mConfiguration.mStartsOver };

                if ( mSeenClusterChanges != mSharedRay->mClusterChanges && ( fades || isSettled ) ) {
                    mSeenClusterChanges = mSharedRay->mClusterChanges;
                    RefineAccumulation();
                }

                if ( !isBuildDue || mSharedRay->mUploadedRevision != mSharedRay->mGeometryRevision ) {
                    return;
                }

                // The command context reuses unchanged mesh BLAS entries and builds the TLAS.
                // https://docs.vulkan.org/guide/latest/extensions/ray_tracing.html#_vk_khr_acceleration_structure
                try {
                    // Indexed by kRayPackedSource, kRayArenaSource, kRayDeformedSource and kRaySurfaceSource.
                    const eastl::array<FGAccelerationSource, kRaySourceCount> sources{
                        FGAccelerationSource{ .mVertices = mAttributeBuffer, .mIndices = mIndexBuffer },
                        FGAccelerationSource{ .mVertices = mArenaAttributeBuffer, .mIndices = mArenaIndexBuffer },
                        FGAccelerationSource{ .mVertices = mDeformedBuffer, .mIndices = mArenaIndexBuffer },
                        FGAccelerationSource{ .mVertices = mDeformedBuffer, .mIndices = mIndexBuffer },
                    };

                    context.BuildAccelerationStructures( mSceneAccelerationStructure, sources, mSharedRay->mPackedScene.mMeshes, hasPartitions );
                    mSharedRay->mHasPartitions = hasPartitions;
                    mSharedRay->mBuiltRevision = mSharedRay->mGeometryRevision;
                    mAccelerationBuildPending = false;
                    mGeometryUploadPending = false;
                } catch ( const std::exception &error ) {
                    mSharedRay->mBuiltRevision = 0;
                    RecordTraceError( error.what() );
                }
            } ) );
    }

    auto RayTracingModule::UsesClusters() const -> bool {
        return mGeometry && mGeometry->GetRayClusters() && mConfiguration.mClustersEnabled && VirtualRayGeometry::IsSupported();
    }

    auto RayTracingModule::UpdateClusterInstances() -> bool {
        const auto *clusters{ mGeometry ? mGeometry->GetRayClusters() : nullptr };
        auto &packed{ mSharedRay->mPackedScene };
        bool isChanged{};

        for ( const auto &instance: packed.mClusterInstances ) {
            auto structure{ clusters ? clusters->GetStructure( instance.mVirtualMesh, instance.mSerial ) : rhi::AccelStructureHandle{} };
            auto &current{ packed.mMeshes[instance.mMesh].mBottomLevel };

            if ( structure != current ) {
                current = eastl::move( structure );
                isChanged = true;
            }
        }

        mSharedRay->mClusterChanges += isChanged ? 1 : 0;
        return isChanged;
    }

    auto RayTracingModule::RequestClusters() -> void {
        if ( !UsesClusters() ) {
            return;
        }

        // Rays that hit something ask for what they need of it themselves. This much is there in any case, for what only
        // casts shadows, or is seen for the first time.
        constexpr f32 kUnseenShare{ 4.0f };
        constexpr u32 kFramesPerLook{ 16 };

        mGeometry->UseRayClusters();
        mGeometry->RequestClusters( mTextureRequests.GetClusterGroups() );

        const float3 eye{ mFrameConstants.mCamera };
        const auto allowed{ mGeometry->GetAllowedError() * kUnseenShare };
        eastl::hash_map<u32, f32> errors{};

        for ( const auto &instance: mSharedRay->mPackedScene.mClusterInstances ) {
            if ( instance.mVirtualMesh % kFramesPerLook != mTraceFrameIndex % kFramesPerLook ) {
                continue;
            }

            const auto distance{ glm::max( glm::length( instance.mCenter - eye ) - instance.mRadius, 0.0f ) };
            const auto error{ ( allowed.x * distance + allowed.y ) / instance.mScale };
            const auto found{ errors.emplace( instance.mVirtualMesh, error ).first };
            found->second = glm::min( found->second, error );
        }

        for ( const auto &[mesh, error]: errors ) {
            // From within its bounds the whole mesh would be wanted, however large.
            mGeometry->RequestClusterDetail( mesh, glm::max( error, allowed.x + allowed.y ) );
        }
    }

    auto RayTracingModule::DeclareRasterSceneReads( FGTask &task, const FGPipelineStage stage, FrameGraph &graph ) const -> void {
        const auto &scene{ graph.GetData<GeometrySceneInfo>() };

        // Where a drawn character's head is ( LoadAnimeHead ).
        for ( const auto handle: { scene.mSceneBuffer, scene.mInstanceBuffer, scene.mMeshBuffer, scene.mTransformBuffer, scene.mPaletteBuffer } ) {
            task.Reads( stage, handle );
        }

        if ( !VirtualRayGeometry::IsSupported() ) {
            return;
        }

        for ( const auto handle: { scene.mVirtualMeshBuffer, scene.mVirtualGroupBuffer, scene.mVirtualPageBuffer, scene.mVirtualPartBuffer } ) {
            task.Reads( stage, handle );
        }
    }

    auto RayTracingModule::RegisterFramePass( FrameGraph &graph ) -> void {
        mOpenPbrTablesModule.RegisterPasses( graph );
        mOpenPbrTables = graph.GetData<OpenPbrTablesInfo>();
        mSpectrumModule.RegisterPasses( graph );
        mRgbToSpectrumTable = graph.GetData<SpectrumModuleInfo>().mTable;
        RegisterFramePreparePass( graph );
        RegisterFrameTransferPass( graph );
    }

    auto RayTracingModule::RegisterFramePreparePass( FrameGraph &graph ) -> void {
        mSceneDataBuffer = CreateUploadBuffer( graph, "RayTracing_MaterialsAndLights", sizeof( SceneHeader ) );
        mViewEffectsBuffer = CreateUploadBuffer( graph, "RayTracing_ViewEffects", sizeof( ViewEffects ) );
        mFrameConstantsBuffer = CreateUploadBuffer( graph, "RayTracing_Frame", sizeof( FrameConstants ) );
        mTextureRequests.CreateResources( graph, "RayTracing", kPassGroup, VirtualRayGeometry::IsSupported() );

        if ( mTracePassUsesRestir ) {
            CreateRestirResources( graph );
        }

        if ( mTracePassUsesRadianceCache ) {
            CreateRadianceCacheResources( graph );
        }

        if ( mTracePassUsesPathGuiding ) {
            CreatePathGuidingResources( graph );
        }

        if ( mTracePassFindsLightChange ) {
            CreateLightProbes( graph );
        }

        if ( mTracePassBakesProbes ) {
            CreateProbeBakeResources( graph );
        }

        mEnvironmentDistributionBuffer = graph.Create( FGBufferDescription{}
            .SetName( "RayTracing_EnvironmentDistribution" )
            .SetSizeBytes( ( kEnvironmentDistributionFloats + kCameraMediaWords ) * sizeof( core::f32 ) )
            .SetUsage( BufferUsageFlagsBits::Structured ) );

        if ( mDenoiserSettings.mEnabled || mDenoiserSettings.mShowsGuides ) {
            mDenoiserDataBuffer = CreateUploadBuffer( graph, "Denoiser_RayData", sizeof( DenoiserRayData ) );
            mPreviousPositionsBuffer = CreateUploadBuffer( graph, "Denoiser_PreviousPositions", sizeof( core::float4 ) );
        }

        auto task{ FGTask::Transfer( "RayTracing_PrepareFrame", kPassGroup ) };

        // Only their addresses go into the frame constants here: copy reads keep them
        // allocated and ordered, and the tracing passes declare the shader reads.
        if ( const auto *volumes{ graph.TryGetData<VolumeModuleInfo>() } ) {
            task.CopySource( volumes->mData ).CopySource( volumes->mSmoke );
        }

        if ( const auto *clouds{ graph.TryGetData<CloudsModuleInfo>() } ) {
            task.CopySource( clouds->mFrame );
        }

        // ReSTIR's records: its frame record is uploaded here, its buffers' addresses go into it.
        if ( mTracePassUsesRestir ) {
            task.CopyDestination( mRestirFrameBuffer )
                .CopySource( mRestirSurfaces[0] )
                .CopySource( mRestirSurfaces[1] );

            if ( mRestirFlags & kRestirDirect ) {
                task.CopySource( mRestirReservoirs );
            }

            if ( mRestirFlags & kRestirIndirect ) {
                task.CopySource( mRestirGiSamples ).CopySource( mRestirGiReservoirs );
            }

            if ( mRestirFlags & kRestirPath ) {
                task.CopySource( mRestirPtReservoirs ).CopySource( mRestirPtShifts );
            }
        }

        // The radiance cache's frame record, which names its buffers.
        if ( mTracePassUsesRadianceCache ) {
            task.CopyDestination( mRadianceCacheFrameBuffer )
                .CopySource( mRadianceCacheKeys )
                .CopySource( mRadianceCacheSums )
                .CopySource( mRadianceCacheEntries );
        }

        // Path guiding's frame record, which names its buffers.
        if ( mTracePassUsesPathGuiding ) {
            task.CopyDestination( mPathGuidingFrameBuffer )
                .CopySource( mPathGuidingKeys )
                .CopySource( mPathGuidingSums )
                .CopySource( mPathGuidingBins );
        }

        if ( mTracePassFindsLightChange ) {
            task.CopySource( mLightProbes );
        }

        if ( mTracePassFillsAmbientVolume ) {
            task.CopySource( graph.GetData<AmbientLightInfo>().mFrame );
        }

        if ( mTracePassBakesProbes ) {
            task.CopyDestination( mProbeBakeFrameBuffer )
                .CopyDestination( mProbeBakePositions )
                .CopyDestination( mProbeBakeSums );
        }

        if ( const auto *water{ graph.TryGetData<WaterSimulationModuleInfo>() } ) {
            task.CopySource( water->mSurfaces );
        }

        // Terrain hits evaluate the layers from these records and paint weights.
        if ( const auto *terrain{ graph.TryGetData<TerrainModuleInfo>() } ) {
            task.CopySource( terrain->mSurfaces )
                .CopySource( terrain->mPaintWeights );
        }

        // Frame preparation requests the TLAS descriptor after the build pass runs.
        task.Reads( FGPipelineStage::eAccelStructRead, mSceneAccelerationStructure );

        task.CopySource( mEnvironmentDistributionBuffer )
            .CopySource( mRgbToSpectrumTable )
            .CopySource( mTextureRequests.GetBuffer() )
            .CopySource( mGeometrySceneBuffer );

        // Decals on traced hits ( base/Decal_Helpers' BVH walk ).
        if ( const auto *decals{ graph.TryGetData<DecalModuleInfo>() } ) {
            task.CopySource( decals->mFrame );
        }

        if ( const auto *weather{ graph.TryGetData<WeatherInfo>() } ) {
            task.CopySource( weather->mFrame );
        }

        if ( mDenoiserDataBuffer.mHandle ) {
            task.CopyDestination( mDenoiserDataBuffer )
                .CopyDestination( mPreviousPositionsBuffer );
        }

        for ( const auto handle: { mFrameConstantsBuffer, mViewEffectsBuffer, mSceneDataBuffer } ) {
            task.CopyDestination( handle );
        }

        graph.AddTask( task.Executes( [this]( TransferContext &context, core::Blackboard &b ) {
            // Zero tells the shader that this graph has no volume buffer.
            mFrameConstants.mVolumes = b.Contains<VolumeModuleInfo>()
                                           ? context.GetAddress( b.Get<VolumeModuleInfo>().mData )
                                           : 0;
            // Only the path tracer traces clouds; hybrid ray tracing leaves them to the raster march.
            mFrameConstants.mClouds = mTracePassUsesPathTracing && b.Contains<CloudsModuleInfo>()
                                          ? context.GetAddress( b.Get<CloudsModuleInfo>().mFrame )
                                          : 0;
            // Traced terrain reads the raster terrain's surface records ( TerrainSurface_Helpers ).
            mFrameConstants.mTerrainSurfaces = b.Contains<TerrainModuleInfo>()
                                                   ? context.GetAddress( b.Get<TerrainModuleInfo>().mSurfaces )
                                                   : 0;
            // Traced water takes its waves and foam from the simulation ( PathTracing_Water ).
            mFrameConstants.mWaterSurfaces = b.Contains<WaterSimulationModuleInfo>()
                                                 ? context.GetAddress( b.Get<WaterSimulationModuleInfo>().mSurfaces )
                                                 : 0;
            mFrameConstants.mEnvironmentDistribution = context.GetAddress( mEnvironmentDistributionBuffer );
            mFrameConstants.mRgbToSpectrumTable = context.GetAddress( mRgbToSpectrumTable );
            mFrameConstants.mTextureRequests = context.GetAddress( mTextureRequests.GetBuffer() );
            mFrameConstants.mGeometry = context.GetAddress( mGeometrySceneBuffer );
            mFrameConstants.mAmbientLight = mTracePassFillsAmbientVolume ? context.GetAddress( b.Get<AmbientLightInfo>().mFrame ) : 0;
            mFrameConstants.mSunShadow = mSunShadowFrame.mHandle != 0 ? context.GetAddress( mSunShadowFrame ) : 0;
            mFrameConstants.mDecals = b.Contains<DecalModuleInfo>() ? context.GetAddress( b.Get<DecalModuleInfo>().mFrame ) : 0;

            const auto *weather{ b.TryGet<WeatherInfo>() };
            mFrameConstants.mWeather = weather && weather->mModule->IsVisible() ? context.GetAddress( weather->mFrame ) : 0;
            mFrameUploads.Clear();

            if ( !mCanTraceFrame ) {
                return;
            }

            try {
                PrepareProbeBakeUpload( context );
                PrepareFrameUpload( context );
            } catch ( const std::exception &error ) {
                RecordTraceError( error.what() );
            }
        } ) );
    }

    auto RayTracingModule::RegisterFrameTransferPass( FrameGraph &graph ) -> void {
        auto task{ FGTask::Transfer( "RayTracing_UploadFrame", kPassGroup ) };

        task.Reads( FGPipelineStage::eAccelStructRead, mSceneAccelerationStructure );

        if ( mDenoiserDataBuffer.mHandle ) {
            task.CopyDestination( mDenoiserDataBuffer )
                .CopyDestination( mPreviousPositionsBuffer );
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
            mSceneUpload.mIsPending = false;
            // Preparation only stages bytes. Keep them dirty if preparation or
            // transfer fails, and acknowledge residency after recording the copies.
            mPreviousPositions.mUploadPending = false;
        } ) );
    }

    template<typename TraceFunction>
    auto RayTracingModule::RecordTrace( core::Blackboard &blackboard, TraceFunction &&trace ) -> void {
        auto &info{ blackboard.Get<RayTracingInfo>() };
        info.mShadowsEnabled = TracesDirectLight( mConfiguration );
        info.mIsDirectWithoutSuns = mSunShadowPipeline.mHandle != 0;
        info.mAreLampsSampled = SamplesLamps();
        info.mReflectionsEnabled = mConfiguration.mReflectionsEnabled;
        info.mGlobalIlluminationEnabled = mConfiguration.TracesIndirectLight();
        info.mAmbientOcclusionEnabled = !mTracePassUsesPathTracing && mConfiguration.mAmbientOcclusionEnabled;

        if ( IsTracing() && TracesPixels( mConfiguration ) ) {
            try {
                trace();
            } catch ( const std::exception &error ) {
                RecordTraceError( error.what() );
            }
        }

        info.mTraceOutputsReady = mCanTraceFrame;
        info.mClusters = UsesClusters() ? mGeometry->GetRayClusters()->GetStatistics() : VirtualRayStatistics{};
        info.mPartitions = mSharedRay ? mSharedRay->mAcceleration->mPartitions.GetStatistics() : RayScenePartitionStatistics{};
    }

    // What a water hit reads: its record, and what the record points at.
    static auto DeclareWaterReads( FGTask &task, const FGPipelineStage stage, FrameGraph &graph ) -> void {
        const auto *water{ graph.TryGetData<WaterSimulationModuleInfo>() };

        if ( !water ) {
            return;
        }

        for ( const auto handle: { water->mSurfaces, water->mWaves, water->mFftDisplacement, water->mFftGradients, water->mCoast, water->mWake,
                  water->mInteractors, water->mRivers, water->mDryAreas } ) {
            task.Reads( stage, handle );
        }

        // The bed under the waves.
        if ( const auto *terrain{ graph.TryGetData<TerrainModuleInfo>() } ) {
            task.Reads( stage, terrain->mGrids )
                .Reads( stage, terrain->mHeights );
        }
    }

    // What every pass that runs the path tracer's code reads: the scene and its geometry, media and
    // clouds, terrain and decals, the sky, the material tables and the frame's records.
    auto RayTracingModule::DeclareSceneReads( FGTask &task, const FGPipelineStage stage, FrameGraph &graph, const bool atmosphere,
        const bool pathTracing ) -> void {
        DeclareWaterReads( task, stage, graph );

        ReadVolumes( task, graph, stage );
        ReadWeather( task, graph, stage );

        // The path tracer evaluates cloud density as raster does ( PathTracing_Clouds.slang ).
        if ( const auto *clouds{ graph.TryGetData<CloudsModuleInfo>() }; clouds && pathTracing ) {
            ForEachCloudDensityResource( *clouds, [&task, stage]( const auto handle ) { task.Reads( stage, handle ); } );
        }

        // Terrain hits evaluate the layers from these records and paint weights.
        if ( const auto *terrain{ graph.TryGetData<TerrainModuleInfo>() } ) {
            task.Reads( stage, terrain->mSurfaces )
                .Reads( stage, terrain->mHoles )
                .Reads( stage, terrain->mPaintWeights );
        }

        for ( const auto handle: { mAttributeBuffer, mIndexBuffer, mArenaAttributeBuffer, mArenaIndexBuffer, mDeformedBuffer,
                  mSceneDataBuffer, mViewEffectsBuffer, mFrameConstantsBuffer } ) {
            task.Reads( stage, handle );
        }

        DeclareRasterSceneReads( task, stage, graph );

        // Hits ask for their textures.
        task.Writes( stage, mTextureRequests.GetBuffer() );

        if ( mDenoiserDataBuffer.mHandle ) {
            task.Reads( stage, mDenoiserDataBuffer )
                .Reads( stage, mPreviousPositionsBuffer );
        }

        task.Reads( stage, mEnvironmentDistributionBuffer )
            .Reads( stage, mRgbToSpectrumTable )
            .Reads( stage, mSceneAccelerationStructure );

        if ( const auto *decals{ graph.TryGetData<DecalModuleInfo>() } ) {
            for ( const auto buffer: { decals->mFrame, decals->mRecords, decals->mBvh } ) {
                task.Reads( stage, buffer );
            }
        }

        for ( const auto table: mOpenPbrTables.mTables ) {
            task.Reads( stage, table );
        }

        if ( atmosphere ) {
            const auto &sky{ graph.GetData<AtmosphereModuleInfo>() };

            for ( const auto handle: { sky.mTransmittance, sky.mMultipleScattering, sky.mSkyView } ) {
                task.Reads( stage, handle );
            }
        }
    }

    auto RayTracingModule::RegisterTracePass( FrameGraph &graph, const TracePassOptions &options ) -> void {
        MKT_BEGIN_PROFILER();

        const bool atmosphere{ options.mAtmosphere };
        const bool rayQueryCompute{ options.mRayQueryCompute };
        mTracePassUsesPathTracing = options.mPathTracing;
        mTracePassUsesCompute = rayQueryCompute;
        mTracePassUsesOracle = options.mOpenPbrOracle;
        mTracePassUsesAovs = options.mAovs;
        mTracePassTracesOcclusion = options.mOcclusion;
        mTracePassFeatures = options.mFeatures;
        mRasterDistances = options.mPathTracing ? FGTextureHandle{} : graph.GetData<PrepassModuleInfo>().mGBufferDistanceTarget;
        mTracePassUsesAdaptiveSampling = options.mPathTracing && options.mAdaptiveSampling;
        mTracePassWritesFrame = mDenoiserDataBuffer.mHandle != FGResourceManager::kInvalidResourceHandle;

        CreateTraceResources( graph );
        CreateTracePipeline( graph );
        RegisterEnvironmentPass( graph, atmosphere );

        // The compute variant reads and writes the same resources, from the compute stage.
        const auto stage{ rayQueryCompute ? FGPipelineStage::eComputeShader : FGPipelineStage::eRayTracingShader };
        auto task{ rayQueryCompute ? FGTask::Compute( "RayTracing_Lighting", kPassGroup ) : FGTask::RayTracing( "RayTracing_Lighting", kPassGroup ) };

        DeclareSceneReads( task, stage, graph, atmosphere, options.mPathTracing );

        if ( mTracePassWritesFrame ) {
            for ( const auto texture: mGuides.GetTextures() ) {
                task.Writes( stage, texture );
            }

            for ( const auto texture: mSignals.GetTextures() ) {
                if ( texture.mHandle ) {
                    task.Writes( stage, texture );
                }
            }
        }

        // eWrite includes shader-storage read/modify/write access.
        // Hybrid shadow history is updated in place, so the graph must
        // order the previous trace and raster consumers before this use.
        if ( mTracePassUsesAovs ) {
            for ( const auto aov: { mAovs.mAlbedoDepth, mAovs.mNormal, mAovs.mSpecular } ) {
                task.Writes( stage, aov );
            }
        }

        if ( mRasterDistances.mHandle ) {
            task.Reads( stage, mRasterDistances );
        }

        if ( mTracePassUsesHalfResolution ) {
            task.Writes( stage, mUpscaleAlbedos )
                .Writes( stage, mUpscaleNormals );
        }

        if ( mTracePassUsesAdaptiveSampling ) {
            task.Writes( stage, mSampleStatistics );
        }

        // The denoisers' frame records each pixel's first surface and first bounce for ReSTIR.
        if ( mTracePassUsesRestir ) {
            DeclareRestirBuffers( task, stage, true );
        }

        // Its paths end in the radiance cache.
        if ( mTracePassUsesRadianceCache ) {
            DeclareRadianceCacheBuffers( task, stage, false );
        }

        // Reference paths train the guide and draw from it.
        if ( mTracePassUsesPathGuiding ) {
            DeclarePathGuidingBuffers( task, stage );
        }

        // The running picture's images; a path-traced denoisers' frame has none.
        if ( mLightingHistory.mHandle ) {
            task.Reads( stage, mLightingHistory )
                .Writes( stage, mAccumulatedLightingOutput );
        }

        if ( mRadianceOutput.mHandle != mSignals.mColor.mHandle ) {
            task.Writes( stage, mRadianceOutput );
        }

        task.Writes( stage, mOcclusionOutput )
            .Reads( stage, mOcclusionHistory );

        if ( rayQueryCompute ) {
            task.Executes( [this]( ComputeContext &context, core::Blackboard &b ) {
                RecordTrace( b, [this, &context] { Trace( context ); } );
            } );
        }
        else {
            task.Executes( [this]( RayTracingContext &context, core::Blackboard &b ) {
                RecordTrace( b, [this, &context] { Trace( context ); } );
            } );
        }

        graph.AddTask( task );

        // Where light changed, ReSTIR and the denoisers forget what they gathered.
        if ( mTracePassFindsLightChange ) {
            RegisterLightChangePass( graph, atmosphere );
        }

        if ( mTracePassUsesPathTracing && mTracePassWritesFrame ) {
            RegisterSparsePathsPass( graph );
        }

        // ReSTIR resamples the frame's light before a denoiser sees it.
        if ( mTracePassUsesRestir ) {
            RegisterRestirPasses( graph, atmosphere );
        }

        // The radiance cache fills and resolves after the trace, for the next frame's queries.
        if ( mTracePassUsesRadianceCache ) {
            RegisterRadianceCachePasses( graph, atmosphere );
        }

        if ( mTracePassFillsAmbientVolume ) {
            RegisterAmbientVolumePass( graph, atmosphere );
        }

        if ( mTracePassBakesProbes ) {
            RegisterProbeBakePasses( graph, atmosphere );
        }

        // Path guiding adds the frame's training to its histograms after the trace.
        if ( mTracePassUsesPathGuiding ) {
            RegisterPathGuidingPass( graph );
        }
    }

    auto RayTracingModule::RegisterEnvironmentPass( FrameGraph &graph, bool atmosphere ) -> void {
        FGPipelineDescription pipeline{};
        pipeline.SetName( "RayTracing_EnvironmentPipeline" )
            .SetPipelineType( PipelineType::eRayTracing )
            .PushShader( "PathTracing_Environment_RayGen.slang", FGStageType::eRayGen )
            .PushShader( "PathTracing_Miss.slang", FGStageType::eMiss )
            .PushShader( "PathTracing_ClosestHit.slang", FGStageType::eClosestHit );
        AddFeatureMacro( pipeline );
        pipeline.mRayPayloadBytes = kRayHitPayloadBytes;
        mEnvironmentPipeline = graph.Create( pipeline );
        mEnvironmentShaderTable = graph.CreateShaderTable( mEnvironmentPipeline );

        // Cells, then row CDFs, then the marginal: the dispatch size tells the shader which.
        struct Stage {
            core::cstr mName;
            core::u32 mWidth;
            core::u32 mHeight;
        };

        constexpr Stage kStages[]{
            { "RayTracing_EnvironmentCells", kEnvironmentDistributionSize, kEnvironmentDistributionSize },
            { "RayTracing_EnvironmentRows", kEnvironmentDistributionSize, 1 },
            { "RayTracing_EnvironmentMarginal", 1, 1 },
        };

        for ( const auto &stage: kStages ) {
            auto task{ FGTask::RayTracing( stage.mName, kPassGroup ) };

            // The camera-media probe traces the scene like the lighting pass.
            for ( const auto handle: { mAttributeBuffer, mIndexBuffer, mArenaAttributeBuffer, mArenaIndexBuffer, mDeformedBuffer,
                      mSceneDataBuffer, mViewEffectsBuffer, mFrameConstantsBuffer } ) {
                task.Reads( FGPipelineStage::eRayTracingShader, handle );
            }

            task.Reads( FGPipelineStage::eRayTracingShader, mSceneAccelerationStructure );

            ReadVolumes( task, graph, FGPipelineStage::eRayTracingShader );

            DeclareWaterReads( task, FGPipelineStage::eRayTracingShader, graph );
            DeclareRasterSceneReads( task, FGPipelineStage::eRayTracingShader, graph );

            if ( const auto *terrain{ graph.TryGetData<TerrainModuleInfo>() } ) {
                task.Reads( FGPipelineStage::eRayTracingShader, terrain->mSurfaces )
                    .Reads( FGPipelineStage::eRayTracingShader, terrain->mHoles )
                    .Reads( FGPipelineStage::eRayTracingShader, terrain->mPaintWeights );
            }

            if ( atmosphere ) {
                const auto &sky{ graph.GetData<AtmosphereModuleInfo>() };

                for ( const auto handle: { sky.mTransmittance, sky.mMultipleScattering, sky.mSkyView } ) {
                    task.Reads( FGPipelineStage::eRayTracingShader, handle );
                }
            }

            task.Writes( FGPipelineStage::eRayTracingShader, mEnvironmentDistributionBuffer )
                .Writes( FGPipelineStage::eRayTracingShader, mTextureRequests.GetBuffer() );

            graph.AddTask( task.Executes( [this, stage]( RayTracingContext &context, core::Blackboard & ) {
                if ( !mCanTraceFrame ) {
                    return;
                }

                context.Bind( mEnvironmentPipeline );
                context.BindShaderTable( mEnvironmentShaderTable );
                context.SetParameters( context.GetAddress( mFrameConstantsBuffer ) );
                context.DispatchRays( stage.mWidth, stage.mHeight );
            } ) );
        }
    }

    auto RayTracingModule::SetHalfResolutionIndirect( const bool enabled ) -> void {
        mTracePassUsesHalfResolution = enabled;
    }

    // Suns may have a pass of their own, so that only lamps are left. Before the first scene, there may be some.
    auto RayTracingModule::TracesDirectLight( const RayTracingConfiguration &settings ) const -> bool {
        const bool hasLamps{ !mSharedRay || mSharedRay->mPackedScene.mHasLamps };
        return settings.mShadowsEnabled && ( mSunShadowPipeline.mHandle == 0 || hasLamps );
    }

    auto RayTracingModule::SamplesLamps() const -> bool {
        return !mTracePassUsesPathTracing && ( mRestirFlags & kRestirDirect ) != 0 && TracesDirectLight( mConfiguration );
    }

    auto RayTracingModule::TracesPixels( const RayTracingConfiguration &settings ) const -> bool {
        return mTracePassUsesPathTracing || TracesDirectLight( settings ) || settings.mReflectionsEnabled || settings.TracesIndirectLight() ||
               settings.mAmbientOcclusionEnabled || mAmbientOcclusionDebugEnabled;
    }

    auto RayTracingModule::SamplesEmitters( const RayTracingConfiguration &settings ) const -> bool {
        return mTracePassUsesPathTracing || settings.mReflectionsEnabled || settings.TracesIndirectLight() || mTracePassFillsAmbientVolume || mTracePassBakesProbes;
    }

    auto RayTracingModule::GetFrameDimensions() const -> core::uint2 {
        return GetIndirectDimensions( mDimensions, mTracePassUsesHalfResolution );
    }

    auto RayTracingModule::CreateTraceResources( FrameGraph &graph ) -> void {
        const auto indirect{ GetFrameDimensions() };

        const auto texture{ [&graph]( cstr name, const core::uint2 size, const Format format ) {
            return graph.Create( FGTextureDescription{}
                .SetName( name )
                .SetWidth( size.x )
                .SetHeight( size.y )
                .SetFormat( format )
                .SetUsage( TextureUsageFlagsBits::ShaderResource |
                               TextureUsageFlagsBits::UnorderedAccess |
                               TextureUsageFlagsBits::CopySource |
                               TextureUsageFlagsBits::CopyDest ) );
        } };

        mSignals = {};
        mGuides = {};
        mLightChange = {};

        if ( mTracePassWritesFrame ) {
            mSignals.mColor = texture( "Denoiser_NoisyColor", indirect, graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat );
            mGuides = DenoiserGuides{
                .mDiffuseAlbedo = texture( "Denoiser_DiffuseAlbedo", indirect, Format::eRGBA16_FLOAT ),
                .mSpecularAlbedo = texture( "Denoiser_SpecularAlbedo", indirect, Format::eRGBA16_FLOAT ),
                .mNormalRoughness = texture( "Denoiser_NormalRoughness", indirect, Format::eRGBA16_FLOAT ),
                .mDepth = texture( "Denoiser_Depth", indirect, Format::eR32_FLOAT ),
                .mMotion = texture( "Denoiser_Motion", indirect, Format::eRGBA16_FLOAT ),
                .mSpecularHitDistance = texture( "Denoiser_SpecularHitDistance", indirect, Format::eR16_FLOAT ),
            };

            // NRD alone filters the light in parts.
            if ( mDenoiserSettings.Uses( DenoiserBackend::eNrd ) ) {
                mSignals.mDiffuse = texture( "Denoiser_NoisyDiffuse", indirect, graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat );
                mSignals.mSpecular = texture( "Denoiser_NoisySpecular", indirect, graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat );
                mSignals.mBase = texture( "Denoiser_Base", indirect, graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat );
            }
        }

        if ( mTracePassFindsLightChange ) {
            CreateLightChangeImage( graph );
        }

        // Only a running sum of many frames needs full floats.
        if ( mTracePassWritesFrame && mTracePassUsesPathTracing ) {
            mRadianceOutput = mSignals.mColor;
            mAccumulatedLightingOutput = mSignals.mColor;
            mLightingHistory = {};
        }
        else {
            const auto format{ mTracePassUsesPathTracing ? Format::eRGBA32_FLOAT : graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat };
            mRadianceOutput = texture( "RayTracing_Output", mDimensions, format );
            mAccumulatedLightingOutput = texture( "RayTracing_Accumulation", indirect, format );
            mLightingHistory = mTracePassWritesFrame ? FGTextureHandle{} : texture( "RayTracing_History", indirect, format );
        }

        mAovs = mTracePassUsesAovs ? PathAovs{
            .mAlbedoDepth = texture( "RayTracing_AovAlbedoDepth", mDimensions, Format::eRGBA32_FLOAT ),
            .mNormal = texture( "RayTracing_AovNormal", mDimensions, Format::eRGBA32_FLOAT ),
            .mSpecular = texture( "RayTracing_AovSpecular", mDimensions, Format::eRGBA32_FLOAT ),
        } : PathAovs{};
        mSampleStatistics = mTracePassUsesAdaptiveSampling ? texture( "RayTracing_SampleStatistics", mDimensions, Format::eRGBA32_FLOAT ) : FGTextureHandle{};

        if ( mTracePassUsesHalfResolution ) {
            mUpscaleAlbedos = texture( "RayTracing_UpscaleAlbedos", mDimensions, Format::eR11G11B10_FLOAT );
            mUpscaleNormals = texture( "RayTracing_UpscaleNormals", mDimensions, Format::eRGBA16_SNORM );
            mUpscaledIndirect = texture( "RayTracing_Indirect", mDimensions, graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat );
        }

        mOcclusionOutput = texture( "RayTracing_AmbientOcclusion", mDimensions, Format::eRGBA16_FLOAT );
        mOcclusionHistory = texture( "RayTracing_AmbientOcclusionHistory", mDimensions, Format::eRGBA16_FLOAT );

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
        info.mSignals = mSignals;
        info.mGuides = mGuides;
        info.mLightChange = mLightChange;
        info.mAovs = mAovs;
        info.mDirect = mRadianceOutput;
        info.mTracedIndirect = mAccumulatedLightingOutput;
        info.mIndirect = mTracePassUsesHalfResolution ? mUpscaledIndirect : mAccumulatedLightingOutput;
        info.mAmbientOcclusion = mOcclusionOutput;
        info.mRadianceCache = mTracePassUsesRadianceCache
            ? RadianceCacheBuffers{
                .mFrame = mRadianceCacheFrameBuffer,
                .mKeys = mRadianceCacheKeys,
                .mEntries = mRadianceCacheEntries,
            }
            : RadianceCacheBuffers{};
    }

    auto RayTracingModule::CreateTracePipeline( FrameGraph &graph ) -> void {
        if ( mTracePassUsesCompute ) {
            CreateComputeTracePipeline( graph );
            return;
        }

        // Compilation creates the pipeline first, then its dependent shader table.
        FGPipelineDescription pipeline{};
        pipeline.SetName( "RayTracing_Pipeline" )
            .SetPipelineType( PipelineType::eRayTracing )
            .PushShader( kPathRayGenShader, FGStageType::eRayGen )
            .PushShader( "PathTracing_Miss.slang", FGStageType::eMiss )
            .PushShader( "PathTracing_ClosestHit.slang", FGStageType::eClosestHit );
        AddTraceMacros( pipeline );

        // The hit payload includes position uncertainty for robust secondary rays.
        pipeline.mRayPayloadBytes = kRayHitPayloadBytes;
        mTracePipeline = graph.Create( pipeline );
        mTraceShaderTable = graph.CreateShaderTable( mTracePipeline );
    }

    auto RayTracingModule::AddTraceMacros( FGPipelineDescription &pipeline ) const -> void {
        const auto output{ !mTracePassWritesFrame ? kPathOutputBeauty : mTracePassUsesPathTracing ? kPathOutputFrame : kPathOutputHybrid };
        pipeline.AddMacro( kPathOutputMacro, output );
        pipeline.AddMacro( kPathCameraMacro, mTracePassUsesPathTracing ? "1" : "0" );
        AddFeatureMacro( pipeline );

        if ( mTracePassTracesOcclusion ) {
            pipeline.AddMacro( kPathOcclusionMacro );
        }

        if ( mTracePassUsesAovs ) {
            pipeline.AddMacro( kPathAovsMacro );
        }

        if ( mTracePassUsesOracle ) {
            pipeline.AddMacro( kOpenPbrOracleMacro );
        }

        // Only reference paths are guided ( PathTracing_Pixel ).
        if ( mTracePassUsesPathGuiding && !mTracePassWritesFrame ) {
            pipeline.AddMacro( kPathGuidingMacro );
        }

        // Hybrid lighting samples the parts one by one; a full path is split where it is traced.
        if ( mTracePassUsesPathTracing && mSignals.mDiffuse.mHandle ) {
            pipeline.AddMacro( kSplitSignalsMacro );
        }
    }

    auto RayTracingModule::CreateComputeTracePipeline( FrameGraph &graph ) -> void {
        // The same outputs as the ray-tracing pipeline, from one compute shader without a shader table.
        FGPipelineDescription pipeline{};
        pipeline.SetName( "RayTracing_ComputePipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( kPathRayGenShader, FGStageType::eCompute )
            .AddMacro( kPathComputeMacro );
        AddTraceMacros( pipeline );

        mTracePipeline = graph.Create( pipeline );
        mTraceShaderTable = {};
    }

    auto RayTracingModule::AddFeatureMacro( FGPipelineDescription &pipeline ) const -> void {
        pipeline.AddMacro( kPathFeaturesMacro, eastl::string{ string::Format( "{}u", mTracePassFeatures ).c_str() } );
    }

    auto RayTracingModule::GetPathFeatures() const -> u32 {
        return mSharedRay->mPackedScene.mPathFeatures | ( mViewEffects.mControl.x != 0.0f ? kPathFeatureAtmosphere : 0u ) |
               ( mVolumeCount != 0 ? kPathFeatureVolumes : 0u );
    }

    auto RayTracingModule::SetMeasuredFrameTime( const f64 milliseconds, const u64 submission ) -> void {
        mMeasuredFrameMilliseconds = milliseconds;
        mMeasuredSubmission = submission;
    }

    auto RayTracingModule::SetVolumeCount( u32 count ) -> void {
        mVolumeCount = count;
    }

    auto RayTracingModule::RegisterHistoryPass( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();
        mTextureRequests.RegisterReadback( graph );

        auto task{ FGTask::Transfer( "RayTracing_UpdateHistory", kPassGroup ) };
        task.CopySource( mOcclusionOutput )
            .CopyDestination( mOcclusionHistory );

        if ( mLightingHistory.mHandle ) {
            task.CopySource( mAccumulatedLightingOutput )
                .CopyDestination( mLightingHistory );
        }

        graph.AddTask( task.Executes( [this]( TransferContext &context, core::Blackboard & ) {
            UpdateHistory( context );
        } ) );
    }

    auto RayTracingModule::RegisterUpscalePass( FrameGraph &graph ) -> void {
        if ( !mTracePassUsesHalfResolution ) {
            return;
        }

        const auto camera{ graph.GetData<CameraModuleInfo>().mCameraData };
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "RayTracing_UpscalePipeline" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "RayTracingUpscale_Comp.slang", FGStageType::eCompute ) ) };

        graph.AddTask( FGTask::Compute( "RayTracing_Upscale", kPassGroup )
            .Reads( camera )
            .Reads( mAccumulatedLightingOutput )
            .Reads( mUpscaleAlbedos )
            .Reads( mUpscaleNormals )
            .Reads( mRasterDistances )
            .Writes( mUpscaledIndirect )
            .Executes( [this, camera, pipeline]( ComputeContext &context, core::Blackboard & ) {
                if ( !mCanTraceFrame || !( mConfiguration.mReflectionsEnabled || mConfiguration.TracesIndirectLight() || SamplesLamps() ) ) {
                    return;
                }

                // Matches Parameters in RayTracingUpscale_Comp.slang.
                struct Parameters {
                    u64 mCamera{};
                    u32 mLight{};
                    u32 mAlbedos{};
                    u32 mNormals{};
                    u32 mDistances{};
                    u32 mOutput{};
                    u32 mScale{};
                    core::uint2 mSize{};
                };

                context.Bind( pipeline );
                context.SetParameters( Parameters{
                    .mCamera = context.GetAddress( camera ),
                    .mLight = context.GetSRV( mAccumulatedLightingOutput ),
                    .mAlbedos = context.GetSRV( mUpscaleAlbedos ),
                    .mNormals = context.GetSRV( mUpscaleNormals ),
                    .mDistances = context.GetSRV( mRasterDistances ),
                    .mOutput = context.GetUAV( mUpscaledIndirect ),
                    .mScale = kIndirectScale,
                    .mSize = mDimensions,
                } );

                const auto groups{ ( mDimensions + core::uint2{ kUpscaleGroupSize - 1 } ) / kUpscaleGroupSize };
                context.Dispatch( groups.x, groups.y, 1 );
            } ) );
    }

    auto RayTracingModule::UpdateHistory( TransferContext &context ) -> void {
        if ( !IsTracing() ) {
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
        if ( mLightingHistory.mHandle ) {
            const auto indirect{ GetFrameDimensions() };
            const TextureSlice indirectSlice{
                .mWidth = indirect.x,
                .mHeight = indirect.y,
                .mDepth = 1,
            };
            context.CopyTexture( mAccumulatedLightingOutput, indirectSlice, mLightingHistory, indirectSlice );
        }

        if ( IsOcclusionActive() ) {
            context.CopyTexture( mOcclusionOutput, slice, mOcclusionHistory, slice );
            mAccumulatedOcclusionSamples = eastl::min( kOcclusionHistoryLimit, mAccumulatedOcclusionSamples + mConfiguration.mAoSamplesPerFrame );
        }

        if ( mTracePassUsesPathTracing ) {
            if ( mTracePassWritesFrame ) {
                mStillPathSamples = eastl::min( GetSampleProgress().mLimit, mStillPathSamples + mActivePathSamples );
            }
            else {
                mAccumulatedRadianceSamples = eastl::min( mConfiguration.mPathMaxSamples, mAccumulatedRadianceSamples + mActivePathSamples );
            }
        }
        else if ( mConfiguration.TracesIndirectLight() || mConfiguration.mReflectionsEnabled || SamplesLamps() ) {
            const auto samples{ mConfiguration.mRayGiSamplesPerFrame };
            mAccumulatedRadianceSamples = eastl::min( kHybridHistoryLimit, mAccumulatedRadianceSamples + samples );
        }

        // Mark history valid only after a successful trace was recorded. Its
        // per-pixel counts live in the direct output, independently of NRD's
        // diffuse/specular history and the indirect SPP budget.
        mHybridShadowHistoryValid = !mTracePassUsesPathTracing && mConfiguration.mShadowsEnabled;
        ++mTraceFrameIndex;
    }

    template<typename Dispatch>
    auto RayTracingModule::TraceView( ShaderContext &context, Dispatch &&dispatch ) -> void {
        // Frame preparation has already resolved the TLAS index written to the shader constants.
        ( void )context.GetSRV( mSceneAccelerationStructure );

        // Labelled with the size it traces and the samples it takes per pixel, so a GPU capture or trace
        // shows them without the call's arguments.
        context.BeginDebugLabel( mTracePassUsesPathTracing
            ? string::Format( "Trace {}x{} {} spp", mDimensions.x, mDimensions.y, mActivePathSamples )
            : string::Format( "Trace {}x{}", mDimensions.x, mDimensions.y ) );
        dispatch( context.GetAddress( mFrameConstantsBuffer ) );
        context.EndDebugLabel();

        if ( mTracePassWritesFrame ) {
            // Only a traced pose becomes the last one. The next upload ends its motion when an object stops.
            CapturePositionHistory( mPreviousPositions );
            mLastViewProjection = mDenoiserData.mViewProjection;
            mLastViewDepth = mDenoiserData.mViewDepth;
            mHasLastFrame = true;
        }
    }

    auto RayTracingModule::Trace( RayTracingContext &context ) -> void {
        TraceView( context, [this, &context]( const u64 frame ) {
            context.Bind( mTracePipeline );
            context.BindShaderTable( mTraceShaderTable );
            context.SetParameters( frame );
            context.DispatchRays( mDimensions.x, mDimensions.y );
        } );
    }

    auto RayTracingModule::Trace( ComputeContext &context ) -> void {
        // Whole groups of kPathComputeGroupSize² threads; the shader skips threads past the image.
        const auto groups{ ( mDimensions + core::uint2{ kPathComputeGroupSize - 1 } ) / kPathComputeGroupSize };

        TraceView( context, [this, &context, groups]( const u64 frame ) {
            context.Bind( mTracePipeline );
            context.SetParameters( frame );
            context.Dispatch( groups.x, groups.y, 1 );
        } );
    }

    auto RayTracingConfiguration::TracesIndirectLight() const -> bool {
        return mIndirectLighting == IndirectLighting::eRayTraced && mIndirectQuality != IndirectLightingQuality::eFast;
    }

    auto RayTracingConfiguration::SamplesLamps() const -> bool {
        return mShadowsEnabled && mSampledLampsEnabled;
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
        mFireflyClampNits = glm::max( mFireflyClampNits, kMinFireflyClampNits );
        mAdaptiveSamplingThreshold = glm::clamp( mAdaptiveSamplingThreshold, kMinAdaptiveSamplingThreshold, kMaxAdaptiveSamplingThreshold );
    }

    auto RayTracingModule::Prepare( const scene::World *scene, const scene::Camera *camera, const RayTracingConfiguration &settings,
        rhi::TextureHandle environment, float environmentScale ) -> void {
        mCanTraceFrame = false;
        // Ordinary camera motion keeps the previous rendered view. A different
        // camera or projection type has no compatible reprojection history.
        const bool orthographic{ camera && camera->IsOrthographic() };
        if ( mLastCamera != camera || mWasOrthographic != orthographic ) {
            mHasLastFrame = false;
            mLastCamera = camera;
            mWasOrthographic = orthographic;
        }

        // AO has its own history and can change independently of radiance.
        if ( mConfiguration.mAmbientOcclusionEnabled != settings.mAmbientOcclusionEnabled ||
             mConfiguration.mUseCosineWeightedAoSampling != settings.mUseCosineWeightedAoSampling ||
             mConfiguration.mAoMaxDistance != settings.mAoMaxDistance ) {
            mAccumulatedOcclusionSamples = 0;
        }

        // Another estimator: the samples gathered so far no longer average with its samples.
        if ( mConfiguration.mFireflyClamp != settings.mFireflyClamp || mConfiguration.mFireflyClampNits != settings.mFireflyClampNits ||
             mConfiguration.mCausticsEnabled != settings.mCausticsEnabled || mConfiguration.mAdaptiveSamplingEnabled != settings.mAdaptiveSamplingEnabled ||
             mConfiguration.mAdaptiveSamplingThreshold != settings.mAdaptiveSamplingThreshold ||
             mConfiguration.mShadowCatcherEnabled != settings.mShadowCatcherEnabled || mConfiguration.mShadowCatcherHeight != settings.mShadowCatcherHeight ) {
            ResetAccumulation();
        }

        mConfiguration = settings;

        // The suns' own pass needs the scene as well.
        const bool hasRayWork{ mIsSceneRequired || settings.mShadowsEnabled || TracesPixels( settings ) || mTracePassFillsAmbientVolume || mTracePassBakesProbes };

        if ( !camera || !hasRayWork ) {
            ResetAccumulation();
            mTracedMeshes = {};
            return;
        }

        try {
            PrepareView( *camera, environmentScale );
            auto state{ scene ? scene->GetRenderState() :
                                mWorldState && !mWorldState->GetGeometry().mSharedCache ? mWorldState : core::Ref<WorldRenderState>::New() };
            if ( mWorldState != state ) {
                mWorldState = eastl::move( state );
                mSharedRay = &mWorldState->GetRayTracing();
                mPreviousPositions = {};
                mTracedMeshes = {};
                mSceneUpload = {};
                mHasLastFrame = false;
                mGeometryRevision = 0;
                ++mTopologyRevision;
            }
            PrepareProbeBake();

            // ForwardRenderer records this view immediately after preparation.
            // Current geometry is shared; previous rendered positions stay per view.
            PrepareScene( scene, environment );
            RequestClusters();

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
        if ( mDenoiserSettings.mEnabled != settings.mEnabled || mDenoiserSettings.mBackend != settings.mBackend ) {
            ResetAccumulation();
        }

        mDenoiserSettings = settings;
    }

    auto RayTracingModule::SetShutterOpen( const scene::Camera *camera ) -> void {
        mHasShutter = camera != nullptr;

        if ( camera ) {
            mShutterViewProjection = camera->GetViewProjection();
            mShutterPosition = camera->GetPosition();
        }
    }

    auto RayTracingModule::SetFilmShift( const float4x4 &shift ) -> void {
        mFilmShift = shift;
    }

    auto RayTracingModule::SetFocusDistance( const f32 meters ) -> void {
        mFocusDistance = meters;
    }

    auto RayTracingModule::SetExposure( const f32 exposure ) -> void {
        mExposure = exposure;
    }

    auto RayTracingModule::ForgetLastFrame() -> void {
        mHasLastFrame = false;
    }

    auto RayTracingModule::GetDenoiserRayData() const -> const DenoiserRayData & {
        return mDenoiserData;
    }

    auto RayTracingModule::IsTracing() const -> bool {
        return mCanTraceFrame && ( !mIsPictureFinished || IsOcclusionActive() );
    }

    auto RayTracingModule::GetAccumulationWeight() const -> f32 {
        if ( mIsPictureFinished ) {
            return 0.0f;
        }

        const u32 previous{ mTracePassUsesPathTracing ? mStillPathSamples : mAccumulatedRadianceSamples };
        const u32 active{ mTracePassUsesPathTracing ? mActivePathSamples : mConfiguration.mRayGiSamplesPerFrame };
        return as<f32>( active ) / as<f32>( previous + active );
    }

    auto RayTracingModule::ResetAccumulation() -> void {
        ++mAccumulationRevision;
        mAccumulatedRadianceSamples = 0;
        mFadedSamples = 0;
        mStillPathSamples = 0;
        mAccumulatedOcclusionSamples = 0;
        // Without motion reprojection, stationary shadow averages are compatible
        // only with the same camera, receiver geometry, materials and lights.
        // The existing view/scene hashes reset them on any of those changes,
        // including a light-size edit, without mixing in indirect history.
        mHybridShadowHistoryValid = false;
    }

    auto RayTracingModule::RefineAccumulation() -> void {
        if ( !mTracePassUsesPathTracing || mConfiguration.mStartsOver ) {
            ResetAccumulation();
            return;
        }

        // The average so far counts as this many samples from here on: enough to hide the noise of the first new ones, and
        // too little to be seen for long.
        constexpr u32 kKeptSamples{ 16 };

        ++mAccumulationRevision;
        const auto kept{ eastl::min( mAccumulatedRadianceSamples, kKeptSamples ) };
        mFadedSamples += mAccumulatedRadianceSamples - kept;
        mAccumulatedRadianceSamples = kept;
        mStillPathSamples = eastl::min( mStillPathSamples, kKeptSamples );
        mAccumulatedOcclusionSamples = eastl::min( mAccumulatedOcclusionSamples, kKeptSamples );
    }

    auto RayTracingModule::SetAmbientOcclusionDebug( bool enabled ) -> void {
        if ( enabled != mAmbientOcclusionDebugEnabled ) {
            mAccumulatedOcclusionSamples = 0;
            mAmbientOcclusionDebugEnabled = enabled;
        }
    }

    auto RayTracingModule::GetSampleProgress() const -> SampleProgress {
        // Hybrid lighting keeps averaging over a sliding history, so it never settles.
        if ( !mTracePassUsesPathTracing ) {
            return SampleProgress{ .mRevision = mAccumulationRevision };
        }

        // A denoiser with a memory goes on forever; without one the picture is finished at some point.
        const u32 previous{ mTracePassWritesFrame ? mStillPathSamples : mAccumulatedRadianceSamples };
        const u32 limit{ mTracePassWritesFrame && mDenoiserSettings.HasMemory() ? DenoiserSettings::kMaxHandOffSamples : mConfiguration.mPathMaxSamples };

        return SampleProgress{
            .mSamples = eastl::min( limit, previous + mActivePathSamples ),
            .mLimit = limit,
            .mRevision = mAccumulationRevision,
        };
    }

    auto RayTracingModule::GetFilmJitter() const -> float2 {
        // Halton ( 2, 3 ) over the pixel, centered: vk_gltf_renderer's.
        constexpr u32 kPeriod{ 1024 };
        const auto halton{ []( u32 index, u32 base ) {
            f32 value{};
            f32 weight{ 1.0f };

            while ( index != 0 ) {
                weight /= as<f32>( base );
                value += weight * as<f32>( index % base );
                index /= base;
            }

            return value;
        } };

        const u32 index{ mTraceFrameIndex % kPeriod + 1u };
        return float2{ halton( index, 2u ), halton( index, 3u ) } - 0.5f;
    }

    auto RayTracingModule::GetSampleCount() const -> core::u32 {
        return mTracePassUsesPathTracing && mTracePassWritesFrame ? mStillPathSamples : mAccumulatedRadianceSamples;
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

    auto RayTracingModule::SetGrass( const GrassModule *grass ) -> void {
        mGrass = grass;
    }

    auto RayTracingModule::CanTraceTubes() -> bool {
        const auto *device{ RenderSystem::Get()->GetGpuDevice() };
        return device->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::RayTracingTubes ) && device->IsFeatureRequested( rhi::GpuFeatureSupportFlagsBits::RayTracingTubes );
    }

    auto RayTracingModule::SetHair( const HairModule *hair ) -> void {
        mHair = hair;
    }

    auto RayTracingModule::SetWater( const WaterSimulationModule *water ) -> void {
        mWater = water;
    }

    auto RayTracingModule::SetTerrain( const TerrainModule *terrain ) -> void {
        mTerrain = terrain;

        // Terrain hits shade from the terrain's own layers ( TerrainMaterial_Helpers ); this
        // material only carries the opaque standard lobe they fill in.
        if ( mTerrain && !mTerrainMaterial ) {
            mTerrainMaterial = material::SurfaceMaterialHandle::New( "RayTracedTerrain" );
        }
    }

    auto RayTracingModule::SetMeshesVisible( bool visible ) -> void {
        mMeshesVisible = visible;
    }

    auto RayTracingModule::SetEnvironmentFaces( const eastl::array<rhi::TextureHandle, 6> &textures ) -> void {
        mEnvironmentFaces = textures;
    }

}// namespace mikoto::renderer
