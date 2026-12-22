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
#include <cstring>
#include <limits>

#include <EASTL/algorithm.h>

#include <Assets/AssetRegistryService.hh>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/String.hh>
#include <Core/Types.hh>

#include <Logging/Logger.hh>

#include <Material/SkyboxMaterial.hh>

#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/CloudsModule.hh>
#include <Renderer/ForwardRenderer/Passes/DecalModule.hh>
#include <Renderer/ForwardRenderer/Passes/ReflectionProbeModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/HairModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/PresentationModule.hh>
#include <Renderer/ForwardRenderer/Passes/ShadowMappingModule.hh>
#include <Renderer/ForwardRenderer/Passes/TerrainModule.hh>
#include <Renderer/Rhi/Utility.hh>

#include <Scene/Components/DecalComponent.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;

    static constexpr core::u32 kTerrainNoiseSize{ 1024 };

    // Quadtree LOD; mirrors base/TerrainLod_Helpers.slang.
    static constexpr core::u32 kTerrainPatchQuads{ 16 };
    static constexpr core::u32 kTerrainMaxLevels{ 12 };
    static constexpr core::u32 kTerrainLodGroupSize{ 64 };
    static constexpr core::u32 kTerrainGeometryGroupSize{ 128 };

    // Nodes one walk step may hold, and patches one landscape may draw. Selection drops what
    // does not fit, so the limits only cap the cost of extreme views.
    static constexpr core::u32 kTerrainNodeCapacity{ 16384 };
    static constexpr core::u32 kTerrainMaxPatchesPerTerrain{ 16384 };

    // A patch is split while it covers more than this many pixels across: 16 quads of about
    // 8 pixels each. Keep in sync with base/TerrainLod_Helpers.slang ( geomorphing reads it ).
    static constexpr core::f32 kTerrainTargetPatchPixels{ 128.0f };

    // Matches TerrainLodRecord in base/TerrainLod_Helpers.slang.
    struct TerrainLodRecord {
        core::float4x4 mWorld{ 1.0f };
        core::u32 mFirstVertex{};
        core::u32 mColumns{};
        core::u32 mRows{};
        core::u32 mLevels{};
        core::uint2 mLeaves{};
        core::u32 mPatchOffset{};
        core::u32 mPatchCapacity{};
        eastl::array<core::u32, kTerrainMaxLevels> mBoundsOffsets{};
    };

    // Nodes at a level of a landscape's quadtree, per axis.
    MKT_NODISCARD static auto NodesAt( const core::uint2 leaves, const core::u32 level ) -> core::uint2 {
        return ( leaves + ( 1u << level ) - 1u ) >> level;
    }
    // Matches TerrainBuildDescription in TerrainGeometry_Comp.slang.
    struct TerrainBuildDescription {
        core::float2 mOrigin{};
        core::f32 mVertexSpacing{};
        core::f32 mHeightScale{};
        core::f32 mBaseElevation{};
        core::u32 mColumns{};
        core::u32 mRows{};
        core::u32 mFirstVertex{};
        core::u32 mHeightmapWidth{};
        core::u32 mHeightmapHeight{};
        core::u64 mHeightmapOffset{};

        // 0: flat,
        // 1: RGBA8 pixels,
        // 2: RGBA32F pixels,
        // 3: generated GPU texture.
        core::u32 mHeightmapSource{};

        core::u32 mPadding[3]{};
    };

    struct TerrainNoiseParameters {
        TerrainNoiseSettings mSettings{};
        core::u32 mPadding[2]{};
    };

    struct TerrainElevationColors {
        core::float4 mLow{};
        core::float4 mMiddle{};
        core::float4 mHigh{};
    };

    static auto SameTerrainGeometry( const WorldDescription &a, const WorldDescription &b ) -> bool {
        return a.mOrigin == b.mOrigin && a.mQuadsPerSection == b.mQuadsPerSection &&
               a.mSectionsPerComponent == b.mSectionsPerComponent && a.mComponentsX == b.mComponentsX &&
               a.mComponentsY == b.mComponentsY && a.mVertexSpacing == b.mVertexSpacing &&
               a.mHeightScale == b.mHeightScale && a.mBaseElevation == b.mBaseElevation;
    }

    // Matches TerrainDebugFlag in TerrainRender_Helpers.slang.
    enum class TerrainDebugFlag : core::u32 {
        eNone = 0,
        eGridLines = BIT_SET( 0 ),
        eVertices = BIT_SET( 1 )
    };

    // One float4 per vertex: local XYZ and the normalized height used for debug color.
    // Parameters match TerrainPlane_Vert.slang; matrices follow the existing water path.
    struct TerrainParameters {
        core::float4x4 mWorld{};
        SPointer mVertices{};
        SPointer mPatches{};// This landscape's selected patches.
        SPointer mCamera{};

        core::u32 mFirstVertex{};
        core::u32 mRows{};
        core::u32 mColumns{};
        core::u32 mDebugFlags{};
        SPointer mElevationColors{};
        SPointer mSurface{};
        core::u32 mActor{};
    };

    struct TerrainLayerData {
        core::float4 mTintRoughness{};
        core::float4 mUVNormalSlope{};
        core::float4 mHeightRange{};
        core::uint4 mTextures{ 0xffffffffu };
    };

    struct TerrainSurfaceData {
        eastl::array<TerrainLayerData, kTerrainSurfaceLayerCount> mLayers{};
        core::float4 mOptions{};
        core::uint4 mWeights{};
        core::uint4 mEnvironment{ 0xffffffffu };
        core::float4 mLighting{};
        core::uint4 mControls{};
        core::u64 mWeightBuffer{};
        core::u64 mLightBuffer{};
        core::u64 mShadowBuffer{};
        core::u64 mVirtualTexture{};// TerrainVirtualRecord, or 0.
        material::ColorGradientSettings mElevationGradient{};
        material::MaterialGraphBinding mGraph{};
    };

    static constexpr core::u64 kContentHashBasis{ 0xcbf29ce484222325ull };

    // 64-bit FNV-1a ( http://www.isthe.com/chongo/tech/comp/fnv/ ).
    MKT_NODISCARD static auto HashContent( core::u64 hash, const void *data, core::usize bytes ) -> core::u64 {
        constexpr core::u64 kPrime{ 0x100000001b3ull };
        const auto *byte{ static_cast<const core::u8 *>( data ) };

        for ( core::usize index{}; index < bytes; ++index ) {
            hash = ( hash ^ byte[index] ) * kPrime;
        }

        return hash;
    }

    template<typename T>
        requires std::is_trivially_copyable_v<T>
    MKT_NODISCARD static auto HashContent( core::u64 hash, const T &value ) -> core::u64 {
        return HashContent( hash, MKT_ADDRESSOF( value ), sizeof( T ) );
    }

    TerrainModule::TerrainModule( rhi::RenderResolution resolution )
        : mResolution{ resolution } {
    }

    auto TerrainModule::SetScene( const scene::World *scene ) -> void {
        if ( mScene != scene ) {
            mTerrains.clear();
            mLayerRequests.clear();
            mPaintSources.clear();
            mGeometryDirty = true;
            mColorsDirty = true;
            mBudgetWarning = false;
            // An in-flight copy still owns the scratch readback buffer. Let its
            // callback finish before servicing requests from the new scene.
        }

        mScene = scene;
    }

    auto TerrainModule::GetSurfaceRecordSize() -> core::usize {
        return sizeof( TerrainSurfaceData );
    }

    auto TerrainModule::GetTerrains() const -> const eastl::vector<Terrain> & {
        return mTerrains;
    }

    auto TerrainModule::GetGeometryRevision() const -> core::u64 {
        return mGeometryRevision;
    }

    auto TerrainModule::SetCamera( const scene::Camera *camera ) -> void {
        mCamera = camera;
    }

    auto TerrainModule::RegisterTerrainGeneration( FrameGraph &graph ) -> void {
        mTerrains.clear();
        mPendingNoise.reset();
        mLastGpuNoise.reset();
        mPaintSources.clear();
        mNoiseReadbackComplete = false;

        mColorsDirty = true;
        mGeometryDirty = true;
        mNoiseSubmitted = false;

        auto &info{ graph.GetOrCreate<TerrainModuleInfo>() };
        const auto usage{
            rhi::BufferUsageFlagsBits::Structured |
            rhi::BufferUsageFlagsBits::CopySource |
            rhi::BufferUsageFlagsBits::CopyDest
        };

        info.mVertices = graph.Create( FGBufferDescription{}
            .SetName( "Terrain_Vertices" )
            .SetSizeBytes( sizeof( core::float4 ) )
            .SetUsage( usage )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );

        const auto lodBuffer{ [&graph]( eastl::string_view name, core::usize bytes, rhi::BufferUsageFlags extra = {} ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetSizeBytes( bytes )
                .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest | extra )
                .SetHeapType( rhi::HeapType::eDeviceLocal ) );
        } };

        info.mLodRecords = lodBuffer( "Terrain_LodRecords", sizeof( TerrainLodRecord ) );
        info.mNodeBounds = lodBuffer( "Terrain_NodeBounds", sizeof( core::float2 ) );
        info.mLodNodes[0] = lodBuffer( "Terrain_LodNodesA", kTerrainNodeCapacity * sizeof( core::uint4 ) );
        info.mLodNodes[1] = lodBuffer( "Terrain_LodNodesB", kTerrainNodeCapacity * sizeof( core::uint4 ) );
        info.mLodCounters = lodBuffer( "Terrain_LodCounters", ( kTerrainMaxLevels + 1 ) * sizeof( core::u32 ) );
        info.mPatches = lodBuffer( "Terrain_Patches", sizeof( core::uint2 ) );
        info.mPatchArguments = lodBuffer( "Terrain_PatchArguments", sizeof( DrawIndirectCommand ), rhi::BufferUsageFlagsBits::IndirectDraw );

        info.mNodeBoundsPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Terrain_NodeBounds" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "TerrainNodeBounds_Comp.slang", FGStageType::eCompute ) );

        info.mLodSelectPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Terrain_LodSelect" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "TerrainLodSelect_Comp.slang", FGStageType::eCompute ) );

        info.mLodArgumentsPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Terrain_LodArguments" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "TerrainLodArguments_Comp.slang", FGStageType::eCompute ) );
        info.mBuildParameters = graph.Create( FGBufferDescription{}
            .SetName( "Terrain_BuildParameters" )
            .SetSizeBytes( sizeof( TerrainBuildDescription ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );

        info.mSamplingRecords = graph.Create( FGBufferDescription{}
            .SetName( "Terrain_SamplingRecords" )
            .SetSizeBytes( sizeof( core::uint4 ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );

        for ( auto *handle: { &info.mHeightBounds, &info.mBoundsScratch } ) {
            *handle = graph.Create( FGBufferDescription{}
                .SetName( handle == &info.mHeightBounds ? "Terrain_HeightBounds" : "Terrain_BoundsScratch" )
                .SetSizeBytes( sizeof( core::float4 ) * 2 )
                .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
                .SetHeapType( rhi::HeapType::eDeviceLocal ) );
        }

        info.mHeightmapPixels = graph.Create( FGBufferDescription{}
            .SetName( "Terrain_HeightmapPixels" )
            .SetSizeBytes( 4 )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );

        info.mNoiseParameters = graph.Create( FGBufferDescription{}
            .SetName( "Terrain_NoiseParameters" )
            .SetSizeBytes( sizeof( TerrainNoiseParameters ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );

        info.mElevationColors = graph.Create( FGBufferDescription{}
            .SetName( "Terrain_ElevationColors" )
            .SetSizeBytes( sizeof( TerrainElevationColors ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );

        info.mSurfaces = graph.Create( FGBufferDescription{}
            .SetName( "Terrain_Surfaces" )
            .SetSizeBytes( sizeof( TerrainSurfaceData ) )
            .SetHeapType( rhi::HeapType::eDeviceLocal )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest | rhi::BufferUsageFlagsBits::CopySource ) );
        info.mPaintWeights = graph.Create( FGBufferDescription{}
            .SetName( "Terrain_PaintWeights" )
            .SetSizeBytes( sizeof( core::float4 ) )
            .SetHeapType( rhi::HeapType::eDeviceLocal )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest ) );
        info.mLayerSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Terrain_LayerSampler" )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eRepeat ) );

        info.mGeometryPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Terrain_GeometryCompute" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "TerrainGeometry_Comp.slang", FGStageType::eCompute ) );

        // Preparation and upload write the same inputs: preparation may replace
        // storage, and the upload then fills the new buffers.
        const auto inputTask{ [&graph]( eastl::string_view name ) {
            const auto &info{ graph.GetData<TerrainModuleInfo>() };

            return FGTask::Transfer( name )
                .CopyDestination( info.mSamplingRecords )
                .CopyDestination( info.mHeightBounds )
                .CopyDestination( info.mBoundsScratch )
                .CopyDestination( info.mBuildParameters )
                .CopyDestination( info.mHeightmapPixels )
                .CopyDestination( info.mNoiseParameters )
                .CopyDestination( info.mElevationColors )
                .CopyDestination( info.mVertices )
                .CopyDestination( info.mLodRecords )
                .CopyDestination( info.mNodeBounds )
                .CopyDestination( info.mPatches )
                .CopyDestination( info.mPatchArguments );
        } };

        graph.AddTask( inputTask( "Terrain_FilterTerrains" )
            .Executes( [this]( TransferContext &ctx, core::Blackboard &b ) {
                mUploads.Clear();
                FilterTerrains();
                PrepareGeometryInputs( ctx, b );
            } ) );

        graph.AddTask( inputTask( "Terrain_UploadGeometryInputs" )
            .Executes( [this]( TransferContext &ctx, core::Blackboard & ) {
                mUploads.Submit( ctx );
            } ) );

        RegisterNoiseGeneration( graph );

        {
            const auto &info{ graph.GetData<TerrainModuleInfo>() };

            graph.AddTask( FGTask::Compute( "Terrain_GenGeometry" )
                .Reads( info.mBuildParameters )
                .Reads( info.mHeightmapPixels )
                .Reads( info.mNoiseTarget )
                .Writes( info.mVertices )
                .Executes( [this]( ComputeContext &ctx, core::Blackboard &b ) {
                    GenerateGeometry( ctx, b );
                } ) );
        }

        RegisterNodeBounds( graph );

        mBoundsDirty = true;
        RegisterHeightBounds( graph );
    }
    
    auto TerrainModule::RegisterNoiseGeneration( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<TerrainModuleInfo>() };

        // One scratch target/readback services requests in turn. Each completed
        // request retains its own image; different landscapes never share output.
        info.mNoiseTarget = graph.Create( FGTextureDescription{}
            .SetName( "Terrain_NoiseTexture" )
            .SetWidth( kTerrainNoiseSize )
            .SetHeight( kTerrainNoiseSize )
            .SetDimensions( rhi::TextureDimension::eTexture2D )
            .SetFormat( rhi::Format::eRGBA32_FLOAT )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget |
                           rhi::TextureUsageFlagsBits::CopySource |
                           rhi::TextureUsageFlagsBits::ShaderResource ) );

        info.mNoiseReadback = graph.Create( FGBufferDescription{}
            .SetName( "Terrain_NoiseReadback" )
            .SetSizeBytes( static_cast<core::usize>( kTerrainNoiseSize ) * kTerrainNoiseSize * sizeof( core::float4 ) )
            .SetHeapType( rhi::HeapType::eReadback )
            .SetUsage( rhi::BufferUsageFlagsBits::CopyDest ) );

        info.mNoisePipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Terrain_NoisePipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleStrip )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .AddColorFormat( rhi::Format::eRGBA32_FLOAT )
            .PushShader( "Noise_Vert.slang", FGStageType::eVertex )
            .PushShader( "TerrainNoise_Frag.slang", FGStageType::ePixel ) );

        graph.AddTask( FGTask::Raster( "Terrain_NoiseGenerate" )
            .Reads( graph.GetData<TerrainModuleInfo>().mNoiseParameters )
            .ColorAttachment( graph.GetData<TerrainModuleInfo>().mNoiseTarget )
            .Executes( [this]( RasterContext &ctx, core::Blackboard &b ) {
                if ( mNoiseSubmitted || mPendingNoise.expired() ) {
                    return;
                }

                const auto &data{ b.Get<TerrainModuleInfo>() };
                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ kTerrainNoiseSize, kTerrainNoiseSize } )
                    .AddRenderTarget( data.mNoiseTarget, rhi::kColorBlack, rhi::LoadOp::eClear ) );

                ctx.SetViewport( rhi::ViewportState{}
                        .AddViewportAndScissorRect( rhi::Viewport( kTerrainNoiseSize, kTerrainNoiseSize ) ) );

                ctx.Bind( data.mNoisePipeline );
                ctx.SetParameters( ctx.GetAddress( data.mNoiseParameters ) );

                ctx.Draw( 4 );

                ctx.EndRender();

                mLastGpuNoise = mPendingNoise;
            } ) );

        {
            const auto &data{ graph.GetData<TerrainModuleInfo>() };

            graph.AddTask( FGTask::Transfer( "Terrain_NoiseReadback" )
                .CopySource( data.mNoiseTarget )
                .CopyDestination( data.mNoiseReadback )
                .Executes( [this, &graph]( TransferContext &ctx, core::Blackboard &b ) {
                    const auto request{ mPendingNoise.lock() };

                    if ( mNoiseSubmitted || !request ) {
                        return;
                    }

                    const auto &data{ b.Get<TerrainModuleInfo>() };

                    ctx.CopyTextureToBuffer( data.mNoiseTarget, data.mNoiseReadback );
                    mNoiseReadbackComplete = false;

                    // The renderer destroys the graph before this module. The callback runs
                    // on the render thread and tracks this view's copy of the shared request.
                    graph.RegisterReadback(
                        [request, &completed = mNoiseReadbackComplete,
                            buffer = data.mNoiseReadback]( core::Blackboard &, const FGResourceManager &resources ) {
                            completed = true;

                            try {
                                const void *pixels{ resources.GetBufferMappedAddress( buffer ) };

                                if ( !pixels ) {
                                    request->Fail( "Generated heightmap readback failed." );
                                    return;
                                }

                                auto image{ asset::ImageHandle::New() };
                                image->mWidth = kTerrainNoiseSize;
                                image->mHeight = kTerrainNoiseSize;
                                image->mChannels = 4;
                                image->mFormat = asset::ImageFormat::eRGBA32_FLOAT;
                                image->mBufferSpan = memory::BufferSpanHandle::New( pixels,
                                    static_cast<core::usize>( kTerrainNoiseSize ) * kTerrainNoiseSize * sizeof( core::float4 ) );
                                request->Complete( eastl::move( image ) );
                            } catch ( const std::exception &error ) {
                                request->Fail( error.what() );
                            }
                        } );

                    // Do not reuse the scratch readback buffer until its CPU callback
                    // has copied the pixels. Future edits queue a distinct request.
                    mNoiseSubmitted = true;
                } ) );
        }
    }

    auto TerrainModule::FilterTerrains() -> void {
        const auto pending{ mPendingNoise.lock() };
        const bool readbackComplete{ mNoiseSubmitted && mNoiseReadbackComplete };
        const bool alreadyGenerated{ !mNoiseSubmitted && pending &&
                                     ( pending->GetHeightmap() || !pending->GetError().empty() ) };

        if ( readbackComplete || alreadyGenerated ) {
            mPendingNoise.reset();
            mNoiseSubmitted = false;
        }

        bool overBudget{};
        core::u64 vertexCount{};
        core::u32 nodeCount{};
        core::u32 patchCount{};
        core::u32 lodLevels{};
        eastl::vector<Terrain> terrains{};

        if ( mScene ) {
            for ( const auto [entity, landscape, tag, transform]:
                mScene->GetRegistry().view<scene::LandscapeComponent, scene::TagComponent, scene::TransformComponent>().each() ) {

                const auto noise{ landscape.GetNoiseGeneration() };
                // Generate previews even for temporarily hidden terrain entities.
                if ( !mNoiseSubmitted && mPendingNoise.expired() &&
                     noise && !noise->GetHeightmap() && noise->GetError().empty() ) {
                    mPendingNoise = noise;
                    mGeometryDirty = true;
                }

                if ( !tag.IsActive() ) {
                    continue;
                }

                const auto world{ landscape.GetWorldDescription() };

                if ( !IsTerrainDescriptionValid( world ) ) {
                    continue;
                }

                const core::u64 vertices{ static_cast<core::u64>( world.GetResolutionX() ) * world.GetResolutionY() };
                // Grids stay fully resident; only drawing is level-of-detail.
                if ( vertexCount + vertices > 8388608 ) {
                    overBudget = true;
                    continue;
                }

                const auto index{ terrains.size() };
                const auto heightmap{ landscape.GetHeightmap() };

                if ( index >= mTerrains.size() || mTerrains[index].mEntity != entity ) {
                    mGeometryDirty = mColorsDirty = true;
                }
                else if ( !landscape.IsRevision( mTerrains[index].mRevision ) ) {
                    const auto &previous{ mTerrains[index] };
                    mGeometryDirty |= !SameTerrainGeometry( previous.mWorld, world ) ||
                                      previous.mHeightmap != heightmap || previous.mNoise != noise;
                    mColorsDirty |= previous.mWorld.mLowColor != world.mLowColor ||
                                    previous.mWorld.mMiddleColor != world.mMiddleColor || previous.mWorld.mHighColor != world.mHighColor;
                }

                Terrain terrain{ entity, landscape.GetRevision(), static_cast<core::u32>( vertexCount ), noise, world, heightmap };

                // Leaves cover the quads; levels stop where one node covers the whole grid,
                // or at the deepest level the walk supports (several roots then).
                const core::uint2 quads{ world.GetResolutionX() - 1, world.GetResolutionY() - 1 };
                terrain.mLeaves = ( quads + kTerrainPatchQuads - 1u ) / kTerrainPatchQuads;
                terrain.mLevels = 1;

                while ( terrain.mLevels < kTerrainMaxLevels && glm::any( glm::greaterThan( NodesAt( terrain.mLeaves, terrain.mLevels - 1 ), core::uint2{ 1 } ) ) ) {
                    ++terrain.mLevels;
                }

                for ( core::u32 level{}; level < terrain.mLevels; ++level ) {
                    const auto nodes{ NodesAt( terrain.mLeaves, level ) };
                    terrain.mBoundsOffsets[level] = nodeCount;
                    nodeCount += nodes.x * nodes.y;
                }

                terrain.mPatchOffset = patchCount;
                terrain.mPatchCapacity = glm::min( terrain.mLeaves.x * terrain.mLeaves.y, kTerrainMaxPatchesPerTerrain );
                patchCount += terrain.mPatchCapacity;
                lodLevels = glm::max( lodLevels, terrain.mLevels );

                terrains.push_back( eastl::move( terrain ) );
                vertexCount += vertices;
            }
        }

        if ( overBudget && !mBudgetWarning ) {
            MKT_CORE_LOGGER_WARN( "Terrain preview exceeds its combined 8M vertex budget; excess landscapes are skipped. Reduce component counts or section size." );
        }

        mBudgetWarning = overBudget;
        mGeometryDirty |= terrains.size() != mTerrains.size();
        mColorsDirty |= terrains.size() != mTerrains.size();
        mTerrains = eastl::move( terrains );
        mNodeBoundsDirty |= mGeometryDirty || nodeCount != mNodeBoundsCount;
        mNodeBoundsCount = nodeCount;
        mPatchCount = patchCount;
        mLodLevels = lodLevels;
    }

    auto TerrainModule::RegisterHeightBounds( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Terrain_HeightBoundsPipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "TerrainBounds_Comp.slang", FGStageType::eCompute ) ) };
        for ( core::u32 phase{}; phase < 2; ++phase ) {
            {
                const auto &info{ graph.GetData<TerrainModuleInfo>() };

                auto task{ FGTask::Compute( phase == 0 ? "Pass_TerrainHeightBounds" : "Pass_TerrainHeightBoundsReduce" ) };

                task.Reads( info.mVertices )
                    .Reads( info.mSamplingRecords )
                    .Uses( FGPipelineStage::eComputeShader, info.mBoundsScratch, phase == 0 ? FGResourceAccess::eWrite : FGResourceAccess::eRead );

                if ( phase == 1 ) {
                    task.Writes( info.mHeightBounds );
                }

                graph.AddTask( task.Executes( [this, phase, pipeline]( ComputeContext &ctx, core::Blackboard &b ) {
                    if ( !mBoundsDirty || mTerrains.empty() ) {
                        return;
                    }
                    const auto &info{ b.Get<TerrainModuleInfo>() };
                    struct Parameters {
                        SPointer mVertices{};
                        SPointer mRecords{};
                        SPointer mScratch{};
                        SPointer mBounds{};
                        core::u32 mPhase{};
                    } parameters{
                        .mVertices = ctx.GetAddress( info.mVertices ),
                        .mRecords = ctx.GetAddress( info.mSamplingRecords ),
                        .mScratch = ctx.GetAddress( info.mBoundsScratch ),
                        // Only the reduction writes the terrain-wide bounds.
                        .mBounds = phase == 1 ? ctx.GetAddress( info.mHeightBounds ) : SPointer{},
                        .mPhase = phase,
                    };
                    ctx.Bind( pipeline );
                    ctx.SetParameters( parameters );
                    ctx.Dispatch( phase == 0 ? 256u : static_cast<core::u32>( mTerrains.size() ),
                        phase == 0 ? static_cast<core::u32>( mTerrains.size() ) : 1u, 1 );
                    if ( phase == 1 ) {
                        mBoundsDirty = false;
                    }
                } ) );
            }
        }
    }

    auto TerrainModule::PrepareGeometryInputs( TransferContext &ctx, core::Blackboard &b ) -> void {
        const auto &info{ b.Get<TerrainModuleInfo>() };
        mBoundsDirty |= mGeometryDirty;
        const auto boundsBytes{ glm::max( core::usize{ 1 }, mTerrains.size() ) * sizeof( core::float4 ) * 2 };
        ctx.EnsureBufferCapacity( info.mHeightBounds, boundsBytes );
        ctx.EnsureBufferCapacity( info.mBoundsScratch, boundsBytes * 256 );

        if ( const auto request{ mPendingNoise.lock() }; request && !mNoiseSubmitted ) {
            const TerrainNoiseParameters noise{
                .mSettings = request->GetSettings(),
            };
            mUploads.Upload( info.mNoiseParameters, 0, &noise, sizeof( noise ) );
        }

        if ( mColorsDirty && !mTerrains.empty() ) {
            eastl::vector<TerrainElevationColors> colors{};
            colors.reserve( mTerrains.size() );

            for ( const auto &terrain: mTerrains ) {
                colors.push_back( TerrainElevationColors{ core::float4{ terrain.mWorld.mLowColor, 1.0f },
                    core::float4{ terrain.mWorld.mMiddleColor, 1.0f }, core::float4{ terrain.mWorld.mHighColor, 1.0f } } );
            }

            ctx.EnsureBufferCapacity( info.mElevationColors, colors.size() * sizeof( TerrainElevationColors ) );

            mUploads.Upload( info.mElevationColors, 0, colors.data(), colors.size() * sizeof( TerrainElevationColors ) );
            mColorsDirty = false;
        }

        // Publish the actual generated triangle grids, including live sculpt edits.
        // Consumers do not need a camera depth image or a duplicate CPU heightmap.
        struct SamplingRecord {
            core::float4x4 mWorld{};
            core::float4x4 mWorldToLocal{};
            core::uint4 mGrid{};
        };
        eastl::vector<SamplingRecord> sampling{};

        for ( const auto &terrain: mTerrains ) {
            const auto world{ mScene->GetRegistry().get<scene::TransformComponent>( terrain.mEntity ).GetWorldTransform() };
            sampling.push_back( { world, glm::inverse( world ),
                { terrain.mWorld.GetResolutionX(), terrain.mWorld.GetResolutionY(), terrain.mFirstVertex, 0 } } );
        }

        const core::uint4 count{ static_cast<core::u32>( sampling.size() ), 0, 0, 0 };
        ctx.EnsureBufferCapacity( info.mSamplingRecords, sizeof( count ) + sampling.size() * sizeof( SamplingRecord ) );
        mUploads.Upload( info.mSamplingRecords, 0, &count, sizeof( count ) );

        if ( !sampling.empty() ) {
            mUploads.Upload( info.mSamplingRecords, sizeof( count ), sampling.data(), sampling.size() * sizeof( SamplingRecord ) );
        }

        // Quadtree records follow the transforms every frame; bounds and patches only resize.
        eastl::vector<TerrainLodRecord> records{};

        for ( const auto &terrain: mTerrains ) {
            records.push_back( TerrainLodRecord{
                .mWorld = mScene->GetRegistry().get<scene::TransformComponent>( terrain.mEntity ).GetWorldTransform(),
                .mFirstVertex = terrain.mFirstVertex,
                .mColumns = terrain.mWorld.GetResolutionX(),
                .mRows = terrain.mWorld.GetResolutionY(),
                .mLevels = terrain.mLevels,
                .mLeaves = terrain.mLeaves,
                .mPatchOffset = terrain.mPatchOffset,
                .mPatchCapacity = terrain.mPatchCapacity,
                .mBoundsOffsets = terrain.mBoundsOffsets,
            } );
        }

        ctx.EnsureBufferCapacity( info.mLodRecords, glm::max( core::usize{ 1 }, records.size() ) * sizeof( TerrainLodRecord ) );
        ctx.EnsureBufferCapacity( info.mNodeBounds, glm::max( core::u32{ 1 }, mNodeBoundsCount ) * sizeof( core::float2 ) );
        ctx.EnsureBufferCapacity( info.mPatches, glm::max( core::u32{ 1 }, mPatchCount ) * sizeof( core::uint2 ) );
        ctx.EnsureBufferCapacity( info.mPatchArguments, glm::max( core::usize{ 1 }, mTerrains.size() ) * sizeof( DrawIndirectCommand ) );
        ctx.EnsureBufferCapacity( info.mLodCounters, ( kTerrainMaxLevels + 1 + mTerrains.size() ) * sizeof( core::u32 ) );

        if ( !records.empty() ) {
            mUploads.Upload( info.mLodRecords, 0, records.data(), records.size() * sizeof( TerrainLodRecord ) );
        }

        if ( !mGeometryDirty || !mScene || mTerrains.empty() ) {
            return;
        }

        eastl::vector<TerrainBuildDescription> descriptions{};
        eastl::vector<core::ubyte> pixels{};

        // The next draw may replace the shared scratch texture. Only that request
        // can sample it directly; other maps use their retained image pixels.
        const auto pending{ mPendingNoise.lock() };
        const auto gpuNoise{ pending && !mNoiseSubmitted ? pending : mLastGpuNoise.lock() };

        for ( const auto &terrain: mTerrains ) {
            const auto &landscape{ mScene->GetRegistry().get<scene::LandscapeComponent>( terrain.mEntity ) };
            const auto world{ landscape.GetWorldDescription() };
            TerrainBuildDescription description{
                .mOrigin = world.mOrigin,
                .mVertexSpacing = world.mVertexSpacing,
                .mHeightScale = world.mHeightScale,
                .mBaseElevation = world.mBaseElevation,
                .mColumns = world.GetResolutionX(),
                .mRows = world.GetResolutionY(),
                .mFirstVertex = terrain.mFirstVertex,
            };

            if ( !landscape.GetSculptedHeightmap() && terrain.mNoise && terrain.mNoise == gpuNoise ) {
                // Consume newly rendered noise on the GPU in this same execution;
                // its asynchronous CPU readback is for preview/export and retention.
                description.mHeightmapSource = 3;
                description.mHeightmapWidth = description.mHeightmapHeight = kTerrainNoiseSize;
            }
            else if ( const auto heightmap{ landscape.GetHeightmap() } ) {
                const auto &image{ heightmap->mImage };

                description.mHeightmapSource = image->mFormat == asset::ImageFormat::eRGBA32_FLOAT ? 2u : 1u;
                description.mHeightmapWidth = heightmap->mWidth;
                description.mHeightmapHeight = heightmap->mHeight;
                const auto bytes{ image->mBufferSpan->GetSize() };

                // float4 buffer references require 16-byte-aligned image starts.
                const auto offset{ ( pixels.size() + 15 ) & ~core::usize{ 15 } };

                // Shared buffer references use 32-bit byte offsets on D3D12.
                constexpr core::usize maxBytes{ std::numeric_limits<core::u32>::max() };

                if ( offset > maxBytes || bytes > maxBytes - offset ) {
                    MKT_THROW_RUNTIME_ERROR( "Terrain heightmap pixel batch exceeds the shared 32-bit addressing limit." );
                }

                description.mHeightmapOffset = offset;
                pixels.resize( offset + bytes );
                std::memcpy( pixels.data() + offset, image->mBufferSpan->GetData(), bytes );
            }

            descriptions.push_back( description );
        }

        const auto &last{ descriptions.back() };
        const core::usize vertices{ static_cast<core::usize>( last.mFirstVertex ) + static_cast<core::usize>( last.mColumns ) * last.mRows };
        ctx.EnsureBufferCapacity( info.mVertices, vertices * sizeof( core::float4 ) );
        ctx.EnsureBufferCapacity( info.mBuildParameters, descriptions.size() * sizeof( TerrainBuildDescription ) );
        ctx.EnsureBufferCapacity( info.mHeightmapPixels, pixels.size() );

        mUploads.Upload( info.mBuildParameters, 0, descriptions.data(), descriptions.size() * sizeof( TerrainBuildDescription ) );

        if ( !pixels.empty() ) {
            mUploads.Upload( info.mHeightmapPixels, 0, pixels.data(), pixels.size() );
        }
    }

    auto TerrainModule::GenerateGeometry( ComputeContext &ctx, core::Blackboard &b ) -> void {
        if ( !mGeometryDirty || !mScene || mTerrains.empty() ) {
            return;
        }

        const auto &info{ b.Get<TerrainModuleInfo>() };
        struct Parameters {
            SPointer mVertices{};
            SPointer mDescriptions{};
            SPointer mHeightmapPixels{};
            core::u32 mTerrain{};
            core::u32 mNoiseTexture{};
        } parameters{
            .mVertices = ctx.GetAddress( info.mVertices ),
            .mDescriptions = ctx.GetAddress( info.mBuildParameters ),
            .mHeightmapPixels = ctx.GetAddress( info.mHeightmapPixels ),
            .mNoiseTexture = ctx.GetSRV( info.mNoiseTarget ),
        };
        ctx.Bind( info.mGeometryPipeline );

        for ( core::u32 index{}; index < mTerrains.size(); ++index ) {
            const auto &landscape{ mScene->GetRegistry().get<scene::LandscapeComponent>( mTerrains[index].mEntity ) };
            const auto world{ landscape.GetWorldDescription() };
            const core::u32 count{ world.GetResolutionX() * world.GetResolutionY() };
            parameters.mTerrain = index;
            ctx.SetParameters( parameters );
            ctx.Dispatch( ( count + kTerrainGeometryGroupSize - 1 ) / kTerrainGeometryGroupSize, 1, 1 );
        }

        mGeometryDirty = false;
        ++mGeometryRevision;
    }

    auto TerrainModule::UploadSurfaces( TransferContext &ctx, core::Blackboard &b, bool hdr ) -> void {
        if ( !mScene || mTerrains.empty() ) {
            return;
        }
        const auto &info{ b.Get<TerrainModuleInfo>() };
        // HDR landscape composition uses raster light/shadow/IBL inputs in both
        // render paths. The optional LDR/debug overlay remains unlit.
        const auto *lighting{ hdr ? &b.Get<GeomShadingModuleInfo>() : nullptr };
        const auto *lights{ hdr ? &b.Get<PrepassModuleInfo>() : nullptr };
        const auto *shadows{ hdr ? &b.Get<ShadowMapInfo>() : nullptr };
        const bool atmosphere{ mScene->GetEnvironmentLightingSource() == scene::EnvironmentLightingSource::eAtmosphere };
        const auto environment{ mScene->GetEnvironmentMaterial() };
        const bool ibl{ hdr && ( atmosphere || ( mScene->GetEnvironmentLightingSource() == scene::EnvironmentLightingSource::eEnvironmentMap && environment ) ) };
        mGraphPayload.Begin();
        eastl::vector<TerrainSurfaceData> surfaces{};
        eastl::vector<core::u64> contents{};
        eastl::vector<eastl::shared_ptr<const TerrainPaintMap>> paintSources{};
        eastl::vector<asset::AssetID> usedTextures{};
        core::u32 paintOffset{};

        const auto texture{ [&]( const asset::AssetRef<asset::Texture> &reference, bool *decodeSrgb = nullptr ) -> core::u32 {
            if ( reference.GetPath().IsEmpty() ) {
                return 0xffffffffu;
            }
            usedTextures.push_back( reference.GetID() );
            auto request{ eastl::find_if( mLayerRequests.begin(), mLayerRequests.end(), [&]( const auto &item ) {
                return item.mID == reference.GetID();
            } ) };
            if ( request == mLayerRequests.end() ) {
                mLayerRequests.push_back( { reference.GetID(), asset::AssetRegistryService::Get()->Load<asset::Texture>( reference ) } );
                request = mLayerRequests.end() - 1;
            }
            if ( const auto asset{ request->mHandle.GetIfReady() } ) {
                const auto resource{ asset->GetResource() };
                if ( resource && resource->GetDimension() == rhi::TextureDimension::eTexture2D ) {
                    const auto &format{ rhi::GetFormatInfo( resource->GetFormat() ) };
                    if ( decodeSrgb ) {
                        *decodeSrgb = !format.mIsSRGB && format.mKind != rhi::FormatKind::Float;
                    }
                    return ctx.GetExternalSRV( resource );
                }
            }

            return 0xffffffffu;
        } };

        for ( const auto &terrain: mTerrains ) {
            const auto &landscape{ mScene->GetRegistry().get<scene::LandscapeComponent>( terrain.mEntity ) };
            const auto &settings{ landscape.GetSurfaceSettings() };
            TerrainSurfaceData surface{};
            if ( const auto material{ landscape.GetMaterial() } ) {
                surface.mGraph = mGraphPayload.Append( ctx, material->GetGraph()->GetProgram() );
            }
            surface.mElevationGradient = settings.mElevationGradient;
            for ( core::u32 index{}; index < kTerrainSurfaceLayerCount; ++index ) {
                const auto &source{ settings.mLayers[index] };
                auto &target{ surface.mLayers[index] };
                bool decodeSrgb{};
                target.mTintRoughness = { source.mTint, source.mRoughness };
                target.mUVNormalSlope = { source.mUVScale, source.mNormalStrength, source.mSlopeInfluence };
                target.mHeightRange = { source.mHeightRange, 0, 0 };
                target.mTextures = { texture( source.mAlbedo, &decodeSrgb ), texture( source.mNormal ), texture( source.mHeight ), decodeSrgb ? 1u : 0u };
            }
            surface.mOptions = { settings.mBlendWidth, settings.mHeightBlendWidth, settings.mHeightBlendEnabled ? 1.0f : 0.0f, settings.mShowElevationColors ? 1.0f : 0.0f };
            const auto paint{ landscape.GetPaintMap() };
            paintSources.push_back( paint );
            if ( paint ) {
                surface.mWeights = { paint->mWidth, paint->mHeight, paintOffset, 0 };
                paintOffset += core::as<core::u32>( paint->mWeights.size() );
            }

            surface.mControls.x = ctx.GetSampler( info.mLayerSampler );
            surface.mControls.y = terrain.mWorld.GetResolutionY();
            surface.mControls.z = settings.mDecalLayers & scene::kDecalLayersAll;
            surface.mControls.w = settings.mDecalChannels & scene::kDecalChannelAll;
            if ( ibl ) {
                surface.mEnvironment = { ctx.GetSRV( lighting->mIrradianceCubeRT ),
                    ctx.GetSRV( atmosphere ? lighting->mAtmospherePrefilter : lighting->mPrefilterCubeRT ),
                    ctx.GetSampler( lighting->mSkyboxCubeSampler ), 6 };
            }

            surface.mLighting.w = hdr ? 0.0f : 1.0f;
            if ( hdr ) {
                surface.mLighting = { float( lights->mActiveLightCount ), ( atmosphere || ibl ) ? mScene->GetEnvironmentIntensity() : 0.0f,
                    float( shadows->mRecordCount ), 0 };
                surface.mLightBuffer = ctx.GetAddress( lights->mLightsBuffer );
                surface.mShadowBuffer = ctx.GetAddress( shadows->mRecordsBuffer );
            }

            // What the virtual texture bakes: the layers ( textures by asset, as descriptor indices
            // move between frames ), blending, paint, placement and the generated grid.
            core::u64 content{ kContentHashBasis };
            for ( core::u32 index{}; index < kTerrainSurfaceLayerCount; ++index ) {
                auto layer{ surface.mLayers[index] };
                const auto &source{ settings.mLayers[index] };
                layer.mTextures = glm::uvec4{ glm::notEqual( layer.mTextures, core::uint4{ 0xffffffffu } ) };
                content = HashContent( content, layer );
                content = HashContent( content, source.mAlbedo.GetID() );
                content = HashContent( content, source.mNormal.GetID() );
                content = HashContent( content, source.mHeight.GetID() );
            }

            content = HashContent( content, surface.mOptions );
            content = HashContent( content, surface.mWeights );
            content = HashContent( content, paint.get() );
            content = HashContent( content, mScene->GetRegistry().get<scene::TransformComponent>( terrain.mEntity ).GetWorldTransform() );
            content = HashContent( content, mGeometryRevision );

            contents.push_back( content );
            surfaces.push_back( surface );
        }

        if ( paintSources != mPaintSources ) {
            eastl::vector<core::float4> weights{};
            for ( const auto &source: paintSources ) {
                if ( source ) {
                    weights.insert( weights.end(), source->mWeights.begin(), source->mWeights.end() );
                }
            }
            ctx.EnsureBufferCapacity( info.mPaintWeights, glm::max<core::usize>( sizeof( core::float4 ), weights.size() * sizeof( core::float4 ) ) );
            if ( !weights.empty() ) {
                ctx.Upload( info.mPaintWeights, 0, weights.data(), weights.size() * sizeof( core::float4 ) );
            }
            mPaintSources = eastl::move( paintSources );
        }

        for ( auto &surface: surfaces ) {
            surface.mWeightBuffer = ctx.GetAddress( info.mPaintWeights );
        }

        if ( mVirtualTexture ) {
            if ( hdr ) {
                eastl::vector<TerrainVirtualTexture::Landscape> landscapes{};

                for ( core::usize index{}; index < mTerrains.size(); ++index ) {
                    const auto &terrain{ mTerrains[index] };
                    const auto &landscape{ mScene->GetRegistry().get<scene::LandscapeComponent>( terrain.mEntity ) };
                    const core::uint2 grid{ terrain.mWorld.GetResolutionX(), terrain.mWorld.GetResolutionY() };

                    landscapes.push_back( {
                        .mWorld = mScene->GetRegistry().get<scene::TransformComponent>( terrain.mEntity ).GetWorldTransform(),
                        .mGrid = grid,
                        .mOrigin = terrain.mWorld.mOrigin,
                        .mExtent = core::float2{ grid - 1u } * terrain.mWorld.mVertexSpacing,
                        .mHeights = { terrain.mWorld.mBaseElevation, terrain.mWorld.mBaseElevation + terrain.mWorld.mHeightScale },
                        .mFirstVertex = terrain.mFirstVertex,
                        .mContent = contents[index],
                        .mEnabled = landscape.GetSurfaceSettings().mVirtualTexture,
                    } );
                }

                // Sector levels follow this view: one texel per pixel at the camera's projection.
                TerrainVirtualTexture::View view{};
                if ( mCamera ) {
                    const auto [width, height]{ rhi::InferDimensions( mResolution ) };
                    view = {
                        .mPosition = mCamera->GetPosition(),
                        .mPixelAngle = 2.0f / ( mCamera->GetProjection()[1][1] * core::as<core::f32>( height ) ),
                    };
                }

                mVirtualTexture->SetLandscapes( eastl::move( landscapes ), view );
            }

            for ( core::u32 index{}; index < surfaces.size(); ++index ) {
                surfaces[index].mVirtualTexture = mVirtualTexture->GetRecordAddress( ctx, index );
            }
        }

        const auto surfaceBytes{ surfaces.size() * sizeof( TerrainSurfaceData ) };
        const auto programAddress{ mGraphPayload.Prepare( ctx, info.mSurfaces, surfaceBytes ) };
        for ( auto& surface: surfaces ) {
            if ( surface.mGraph.mProgram != 0 ) {
                surface.mGraph.mProgram += programAddress - 1;
            }
        }
        mGraphPayload.Upload( ctx, info.mSurfaces, surfaceBytes );
        ctx.Upload( info.mSurfaces, 0, surfaces.data(), surfaces.size() * sizeof( TerrainSurfaceData ) );

        eastl::erase_if( mLayerRequests, [&]( const auto &request ) {
            return eastl::find( usedTextures.begin(), usedTextures.end(), request.mID ) == usedTextures.end();
        } );
    }

    auto TerrainModule::RegisterNodeBounds( FrameGraph &graph ) -> void {
        const auto &info{ graph.GetData<TerrainModuleInfo>() };

        // One task per level, bottom-up: each level reads the one below it.
        for ( core::u32 level{}; level < kTerrainMaxLevels; ++level ) {
            graph.AddTask( FGTask::Compute( string::Format( "Terrain_NodeBounds_{}", level ).c_str() )
                .Reads( info.mVertices )
                .Reads( info.mLodRecords )
                .Writes( info.mNodeBounds )
                .Executes( [this, level]( ComputeContext &ctx, core::Blackboard &b ) {
                    if ( !mNodeBoundsDirty || mTerrains.empty() || level >= mLodLevels ) {
                        return;
                    }

                    const auto &info{ b.Get<TerrainModuleInfo>() };

                    struct Parameters {
                        SPointer mRecords{};
                        SPointer mBounds{};
                        SPointer mVertices{};
                        core::u32 mTerrain{};
                        core::u32 mLevel{};
                    } parameters{
                        .mRecords = ctx.GetAddress( info.mLodRecords ),
                        .mBounds = ctx.GetAddress( info.mNodeBounds ),
                        .mVertices = ctx.GetAddress( info.mVertices ),
                        .mLevel = level,
                    };

                    ctx.Bind( info.mNodeBoundsPipeline );

                    for ( core::u32 index{}; index < mTerrains.size(); ++index ) {
                        const auto &terrain{ mTerrains[index] };

                        if ( level >= terrain.mLevels ) {
                            continue;
                        }

                        const auto nodes{ NodesAt( terrain.mLeaves, level ) };
                        parameters.mTerrain = index;
                        ctx.SetParameters( parameters );
                        ctx.Dispatch( ( nodes.x * nodes.y + kTerrainLodGroupSize - 1 ) / kTerrainLodGroupSize, 1, 1 );
                    }

                    if ( level + 1 == mLodLevels ) {
                        mNodeBoundsDirty = false;
                    }
                } ) );
        }
    }

    auto TerrainModule::PrepareLod( TransferContext &ctx, core::Blackboard &b ) -> void {
        const auto &info{ b.Get<TerrainModuleInfo>() };

        // Every landscape starts at the nodes of its top level; counters restart each view.
        eastl::vector<core::uint4> roots{};

        for ( core::u32 index{}; index < mTerrains.size(); ++index ) {
            const auto &terrain{ mTerrains[index] };
            const auto top{ terrain.mLevels - 1 };
            const auto nodes{ NodesAt( terrain.mLeaves, top ) };

            for ( core::u32 z{}; z < nodes.y; ++z ) {
                for ( core::u32 x{}; x < nodes.x && roots.size() < kTerrainNodeCapacity; ++x ) {
                    roots.push_back( core::uint4{ index, top, x, z } );
                }
            }
        }

        eastl::vector<core::u32> counters( kTerrainMaxLevels + 1 + mTerrains.size(), 0u );
        counters[0] = static_cast<core::u32>( roots.size() );

        ctx.Upload( info.mLodCounters, 0, counters.data(), counters.size() * sizeof( core::u32 ) );

        if ( !roots.empty() ) {
            ctx.Upload( info.mLodNodes[0], 0, roots.data(), roots.size() * sizeof( core::uint4 ) );
        }
    }

    auto TerrainModule::RegisterTerrainLod( FrameGraph &graph ) -> void {
        const auto &info{ graph.GetData<TerrainModuleInfo>() };
        const auto camera{ graph.GetData<CameraModuleInfo>().mCameraData };

        // Nodes behind this frame's seed meshes are culled against the geometry module's Hi-Z,
        // when this graph built one before the terrain draws ( raster views with occlusion ).
        const auto *view{ graph.TryGetData<GeometryViewInfo>() };
        const bool occlusion{ view && view->mOcclusion && view->mHiZFrame.mHandle != 0 && view->mHiZLevelCount > 0 };
        const auto hiZFrame{ occlusion ? view->mHiZFrame : FGBufferHandle{} };

        graph.AddTask( FGTask::Transfer( "Terrain_LodPrepare" )
            .CopyDestination( info.mLodCounters )
            .CopyDestination( info.mLodNodes[0] )
            .Executes( [this]( TransferContext &ctx, core::Blackboard &b ) {
                PrepareLod( ctx, b );
            } ) );

        // One task per walk step: each step's appends must be visible to the next one.
        for ( core::u32 step{}; step < kTerrainMaxLevels; ++step ) {
            const auto input{ info.mLodNodes[step % 2] };
            const auto output{ info.mLodNodes[( step + 1 ) % 2] };

            auto task{ FGTask::Compute( string::Format( "Terrain_LodSelect_{}", step ).c_str() ) };
            task.Reads( info.mLodRecords )
                .Reads( info.mNodeBounds )
                .Reads( info.mVertices )
                .Reads( camera )
                .Reads( input )
                .Writes( output )
                .Writes( info.mLodCounters )
                .Writes( info.mPatches );

            if ( occlusion ) {
                task.Reads( hiZFrame );

                for ( core::u32 level{}; level < view->mHiZLevelCount; ++level ) {
                    task.Reads( view->mHiZLevels[level] );
                }
            }

            graph.AddTask( task
                .Executes( [this, step, input, output, camera, hiZFrame]( ComputeContext &ctx, core::Blackboard &b ) {
                    if ( step >= mLodLevels || mTerrains.empty() ) {
                        return;
                    }

                    const auto &info{ b.Get<TerrainModuleInfo>() };

                    struct Parameters {
                        SPointer mRecords{};
                        SPointer mBounds{};
                        SPointer mVertices{};
                        SPointer mInput{};
                        SPointer mOutput{};
                        SPointer mCounters{};
                        SPointer mPatches{};
                        SPointer mCamera{};
                        SPointer mHiZFrame{};
                        core::u32 mStep{};
                        core::u32 mNodeCapacity{};
                        core::f32 mTargetPixels{};
                    } parameters{
                        .mRecords = ctx.GetAddress( info.mLodRecords ),
                        .mBounds = ctx.GetAddress( info.mNodeBounds ),
                        .mVertices = ctx.GetAddress( info.mVertices ),
                        .mInput = ctx.GetAddress( input ),
                        .mOutput = ctx.GetAddress( output ),
                        .mCounters = ctx.GetAddress( info.mLodCounters ),
                        .mPatches = ctx.GetAddress( info.mPatches ),
                        .mCamera = ctx.GetAddress( camera ),
                        .mHiZFrame = hiZFrame.mHandle != 0 ? ctx.GetAddress( hiZFrame ) : SPointer{},
                        .mStep = step,
                        .mNodeCapacity = kTerrainNodeCapacity,
                        .mTargetPixels = kTerrainTargetPatchPixels,
                    };

                    ctx.Bind( info.mLodSelectPipeline );
                    ctx.SetParameters( parameters );
                    ctx.Dispatch( kTerrainNodeCapacity / kTerrainLodGroupSize, 1, 1 );
                } ) );
        }

        graph.AddTask( FGTask::Compute( "Terrain_LodArguments" )
            .Reads( info.mLodRecords )
            .Reads( info.mLodCounters )
            .Writes( info.mPatchArguments )
            .Executes( [this]( ComputeContext &ctx, core::Blackboard &b ) {
                if ( mTerrains.empty() ) {
                    return;
                }

                const auto &info{ b.Get<TerrainModuleInfo>() };

                struct Parameters {
                    SPointer mRecords{};
                    SPointer mCounters{};
                    SPointer mArguments{};
                    core::u32 mTerrainCount{};
                } parameters{
                    .mRecords = ctx.GetAddress( info.mLodRecords ),
                    .mCounters = ctx.GetAddress( info.mLodCounters ),
                    .mArguments = ctx.GetAddress( info.mPatchArguments ),
                    .mTerrainCount = static_cast<core::u32>( mTerrains.size() ),
                };

                ctx.Bind( info.mLodArgumentsPipeline );
                ctx.SetParameters( parameters );
                ctx.Dispatch( ( parameters.mTerrainCount + kTerrainLodGroupSize - 1 ) / kTerrainLodGroupSize, 1, 1 );
            } ) );
    }

    auto TerrainModule::RegisterTerrainRendering( FrameGraph &graph, bool hdr, bool virtualTexture ) -> void {
        auto &info{ graph.GetOrCreate<TerrainModuleInfo>() };
        const auto color{ hdr ? graph.GetData<GeomShadingModuleInfo>().mColorImage : graph.GetData<PresentationPassData>().mColorImage };

        mVirtualTexture.reset();
        if ( virtualTexture && hdr ) {
            mVirtualTexture = eastl::make_unique<TerrainVirtualTexture>();
            mVirtualTexture->RegisterResources( graph );
        }

        {
            const auto &info{ graph.GetData<TerrainModuleInfo>() };

            auto task{ FGTask::Transfer( "Terrain_UploadSurfaces" ) };
            task.CopyDestination( info.mSurfaces )
                .CopyDestination( info.mPaintWeights );

            if ( mVirtualTexture ) {
                mVirtualTexture->DeclareUpload( task );
            }

            graph.AddTask( task.Executes( [this, hdr]( TransferContext &ctx, core::Blackboard &b ) {
                UploadSurfaces( ctx, b, hdr );

                if ( hdr && mVirtualTexture ) {
                    mVirtualTexture->Upload( ctx, b );
                }
            } ) );
        }

        if ( mVirtualTexture ) {
            mVirtualTexture->RegisterBake( graph, info.mSurfaces, info.mVertices, info.mPaintWeights );
        }

        info.mPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Terrain_Plane" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( true )
            .SetDepthFormat( rhi::Format::eD32 )
            .SetBlendEnable( false )
            .AddColorFormat( hdr ? rhi::Format::eRGBA16_FLOAT : rhi::Format::eBGRA8_UNORM )
            .PushShader( "TerrainPlane_Vert.slang", FGStageType::eVertex )
            .PushShader( "TerrainPlane_Frag.slang", FGStageType::ePixel ) );

        RegisterTerrainDrawPass( graph, color, hdr );

        if ( mVirtualTexture ) {
            mVirtualTexture->RegisterFeedback( graph );
        }
    }

    auto TerrainModule::RegisterWaterRefraction( FrameGraph &graph, const WaterRefractionLayer &layer, core::u32 index ) -> void {
        RegisterTerrainDrawPass( graph, layer.mColor, true, layer, index );
    }

    auto TerrainModule::RegisterTerrainDrawPass( FrameGraph &graph, FGTextureHandle color, bool hdr,
        const WaterRefractionLayer &layer, core::u32 index ) -> void {
        const bool refraction{ layer.mFrame.mHandle != 0 };
        {
            const auto &info{ graph.GetData<TerrainModuleInfo>() };

            auto task{ FGTask::Raster( refraction ? string::Format( "WaterRefraction_Terrain_{}", index ).c_str() : "Terrain_RenderGeometry" ) };

            task.Reads( FGPipelineStage::eVertexShader, info.mVertices )
                .Reads( FGPipelineStage::eVertexShader, info.mPatches )
                .IndirectArguments( info.mPatchArguments )
                .Reads( refraction ? layer.mFrame : info.mElevationColors );

            if ( refraction ) {
                task.Reads( FGPipelineStage::eVertexShader, layer.mFrame );
            }

            if ( mVirtualTexture && !refraction ) {
                mVirtualTexture->DeclareSampling( task );
            }

            // Hair's opacity shadow maps darken the sun on the ground ( HairModule ).
            if ( const auto *hair{ graph.TryGetData<HairOpacityInfo>() }; hair && hdr && !refraction ) {
                hair->DeclareReads( task );
            }

            // Decals and reflection probes on the ground, in the main view only.
            if ( hdr && !refraction ) {
                ReadDecals( task, graph );
                ReadReflectionProbes( task, graph );
            }

            task.Reads( FGPipelineStage::eVertexShader, info.mSurfaces )
                .Reads( info.mSurfaces )
                .Reads( info.mPaintWeights )
                .Reads( refraction ? layer.mFrame : graph.GetData<CameraModuleInfo>().mCameraData );

            if ( hdr ) {
                // Register only resources produced by this rendering path.
                const auto &lighting{ graph.GetData<GeomShadingModuleInfo>() };
                for ( const auto texture: { lighting.mIrradianceCubeRT, lighting.mPrefilterCubeRT, lighting.mAtmospherePrefilter } ) {
                    task.Reads( texture );
                }

                task.Reads( graph.GetData<PrepassModuleInfo>().mLightsBuffer );
                const auto &shadows{ graph.GetData<ShadowMapInfo>() };
                task.Reads( shadows.mRecordsBuffer );
                for ( const auto receiver: shadows.mGrassReceiverData ) {
                    if ( receiver.mHandle ) {
                        task.Reads( receiver );
                    }
                }
                for ( const auto map: shadows.mMaps ) {
                    task.Reads( map );
                }
                for ( const auto receiver: shadows.mGrassReceiverData ) {
                    if ( receiver.mHandle ) {
                        task.Reads( receiver );
                    }
                }

                if ( const auto *clouds{ graph.TryGetData<CloudsModuleInfo>() } ) {
                    DeclareCloudShadowReads( task, *clouds );
                }
            }

            task.Reads( FGPipelineStage::eVertexShader, refraction ? layer.mFrame : graph.GetData<CameraModuleInfo>().mCameraData )
                .DepthAttachment( refraction ? layer.mDepth : graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget )
                .ColorAttachment( color );

            graph.AddTask( task.Executes( [this, color, refraction, layer]( RasterContext &ctx, core::Blackboard &b ) {
                if ( !mScene || !mCamera || mTerrains.empty() ) {
                    return;
                }

                const auto &info{ b.Get<TerrainModuleInfo>() };
                const auto dimensions{ rhi::InferDimensions( mResolution ) };
                const auto width{ refraction ? core::as<core::f32>( layer.mWidth ) : dimensions.first };
                const auto height{ refraction ? core::as<core::f32>( layer.mHeight ) : dimensions.second };
                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ static_cast<core::i32>( width ), static_cast<core::i32>( height ) } )
                    .AddRenderTarget( color, rhi::Color{}, rhi::LoadOp::eLoad )
                    .AddDepthTarget( refraction ? layer.mDepth : b.Get<PrepassModuleInfo>().mPrepassDepthTarget, rhi::LoadOp::eLoad ) );

                ctx.SetViewport( rhi::ViewportState{}
                        .AddViewportAndScissorRect( rhi::Viewport( as<float>( width ), as<float>( height ) ) ) );

                ctx.Bind( info.mPipeline );

                TerrainParameters parameters{};
                parameters.mVertices = ctx.GetAddress( info.mVertices );
                parameters.mCamera = refraction ? ctx.GetAddress( layer.mFrame ) + sizeof( core::float4 ) :
                    ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData );

                core::usize paletteIndex{};
                const auto colorAddress{ ctx.GetAddress( refraction ? layer.mFrame : info.mElevationColors ) };

                for ( const auto &terrain: mTerrains ) {
                    const auto &landscape{ mScene->GetRegistry().get<scene::LandscapeComponent>( terrain.mEntity ) };
                    parameters.mWorld = mScene->GetRegistry().get<scene::TransformComponent>( terrain.mEntity ).GetWorldTransform();
                    parameters.mFirstVertex = terrain.mFirstVertex;
                    parameters.mRows = terrain.mWorld.GetResolutionY();
                    parameters.mColumns = terrain.mWorld.GetResolutionX();
                    parameters.mPatches = ctx.GetAddress( info.mPatches ) + terrain.mPatchOffset * sizeof( core::uint2 );
                    const auto lines{ landscape.IsGridVisible() ? TerrainDebugFlag::eGridLines : TerrainDebugFlag::eNone };
                    const auto vertices{ landscape.AreVerticesVisible() ? TerrainDebugFlag::eVertices : TerrainDebugFlag::eNone };
                    // The auxiliary pointer carries the clip plane in this pass, not an
                    // elevation-debug palette. Match kTerrainWaterRefractionPass.
                    constexpr core::u32 kWaterRefractionPass{ 1u << 31 };
                    parameters.mDebugFlags = refraction ? kWaterRefractionPass : core::as<core::u32>( lines ) | core::as<core::u32>( vertices );
                    parameters.mElevationColors = colorAddress + ( refraction ? 0 : paletteIndex * sizeof( TerrainElevationColors ) );
                    parameters.mSurface = ctx.GetAddress( info.mSurfaces ) + paletteIndex++ * sizeof( TerrainSurfaceData );

                    ctx.SetParameters( parameters );
                    ctx.DrawIndirect( DrawIndirectState{}
                        .SetBuffer( info.mPatchArguments )
                        .SetDrawCount( 1 )
                        .SetFirstDraw( static_cast<core::u32>( paletteIndex - 1 ) ) );
                }
                ctx.EndRender();
            } ) );
        }
    }

    auto TerrainModule::RegisterTerrainDepth( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<TerrainModuleInfo>() };
        const auto [viewportWidth, viewportHeight]{ rhi::InferDimensions( mResolution ) };

        // Shadows need paint/placement before lighting exists. The later HDR
        // surface upload supplies lights/IBL without changing this buffer's size.
        {
            const auto &data{ graph.GetData<TerrainModuleInfo>() };

            graph.AddTask( FGTask::Transfer( "Terrain_UploadShadowSurfaces" )
                .CopySource( data.mVertices )
                .CopyDestination( data.mSurfaces )
                .CopyDestination( data.mPaintWeights )
                .Executes( [this]( TransferContext &ctx, core::Blackboard &b ) {
                    UploadSurfaces( ctx, b, false );
                } ) );
        }

        // Opaque terrain depth must exist before both Hi-Z and contact rays.
        // Reuse the terrain draw layout, but fetch positions only in this stage.
        // With the visibility buffer, terrain also marks the IDs it covers as
        // foreign: terrain has no mesh record, and visibility shading must not
        // decode the occluded (or cleared) mesh ID left under it. Without it,
        // terrain writes the prepass colour like ZPass_Frag. Either way its
        // decal layers reach the DBuffer pass.
        const auto &prepassInfo{ graph.GetData<PrepassModuleInfo>() };
        const bool visibilityBuffer{ prepassInfo.mVisibilityBufferEnabled };
        auto terrainDepthPipeline{ FGPipelineDescription{}
            .SetName( "Terrain_Depth" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( true )
            .SetDepthFormat( rhi::Format::eD32 )
            .PushShader( "TerrainDepth_Vert.slang", FGStageType::eVertex )
            .PushShader( visibilityBuffer ? "TerrainDepthVisibility_Frag.slang" : "TerrainDepth_Frag.slang", FGStageType::ePixel ) };

        terrainDepthPipeline.AddColorFormat( visibilityBuffer ? rhi::Format::eRG32_UINT : rhi::Format::eRGBA8_UNORM );

        info.mTerrainDepthPipeline = graph.Create( terrainDepthPipeline );
        {
            const auto &data{ graph.GetData<TerrainModuleInfo>() };

            auto task{ FGTask::Raster( "Terrain_Depth" ) };

            DeclareActorReads( graph, task );
            task.DepthAttachment( prepassInfo.mPrepassDepthTarget )
                .ColorAttachment( visibilityBuffer ? prepassInfo.mVisibilityTarget : prepassInfo.mDepthPrepassColorTarget );

            graph.AddTask( task.Executes( [this, viewportWidth, viewportHeight, visibilityBuffer]( RasterContext &ctx, core::Blackboard &b ) {
                if ( !mScene || mTerrains.empty() ) {
                    return;
                }
                const auto &data{ b.Get<TerrainModuleInfo>() };
                const auto &prepassData{ b.Get<PrepassModuleInfo>() };
                auto render{ RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ core::as<core::i32>( viewportWidth ), core::as<core::i32>( viewportHeight ) } )
                    .AddDepthTarget( prepassData.mPrepassDepthTarget, rhi::LoadOp::eLoad ) };

                render.AddRenderTarget( visibilityBuffer ? prepassData.mVisibilityTarget : prepassData.mDepthPrepassColorTarget,
                    rhi::Color{ 0, 0, 0, 0 }, rhi::LoadOp::eLoad );

                ctx.BeginRender( render );
                ctx.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect(
                    rhi::Viewport( core::as<float>( viewportWidth ), core::as<float>( viewportHeight ) ) ) );
                ctx.Bind( data.mTerrainDepthPipeline );
                DrawPatches( ctx, b, nullptr );
                ctx.EndRender();
            } ) );
        }
    }

    // The selected patches with positions only, as the depth pass and the actor masks draw them.
    auto TerrainModule::DrawPatches( RasterContext &ctx, core::Blackboard &b, const ActorMask *mask ) const -> void {
        const auto &data{ b.Get<TerrainModuleInfo>() };
        const auto &registry{ mScene->GetRegistry() };
        TerrainParameters parameters{
            .mVertices = ctx.GetAddress( data.mVertices ),
            .mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData ),
        };

        for ( core::u32 index{}; index < mTerrains.size(); ++index ) {
            const auto &terrain{ mTerrains[index] };
            parameters.mActor = mask ? mask->mGetValue( terrain.mEntity ) : 0u;

            if ( mask && parameters.mActor == 0 ) {
                continue;
            }

            parameters.mWorld = registry.get<scene::TransformComponent>( terrain.mEntity ).GetWorldTransform();
            parameters.mSurface = ctx.GetAddress( data.mSurfaces ) + index * sizeof( TerrainSurfaceData );
            parameters.mColumns = terrain.mWorld.GetResolutionX();
            parameters.mFirstVertex = terrain.mFirstVertex;
            parameters.mRows = terrain.mWorld.GetResolutionY();
            parameters.mPatches = ctx.GetAddress( data.mPatches ) + terrain.mPatchOffset * sizeof( core::uint2 );
            ctx.SetParameters( parameters );
            ctx.DrawIndirect( DrawIndirectState{}
                .SetBuffer( data.mPatchArguments )
                .SetDrawCount( 1 )
                .SetFirstDraw( index ) );
        }
    }

    auto TerrainModule::CanDrawActors( FrameGraph &graph ) const -> bool {
        const auto *info{ graph.TryGetData<TerrainModuleInfo>() };
        return info && info->mSurfaces.mHandle && info->mPatchArguments.mHandle;
    }

    auto TerrainModule::SetActorShaders( FGPipelineDescription &pipeline ) const -> void {
        pipeline.PushShader( "TerrainDepth_Vert.slang", FGStageType::eVertex )
            .PushShader( "TerrainActor_Frag.slang", FGStageType::ePixel );
    }

    auto TerrainModule::DeclareActorReads( FrameGraph &graph, FGTask &task ) const -> void {
        const auto &data{ graph.GetData<TerrainModuleInfo>() };
        task.Reads( FGPipelineStage::eVertexShader, data.mVertices )
            .Reads( FGPipelineStage::eVertexShader, data.mPatches )
            .IndirectArguments( data.mPatchArguments )
            .Reads( FGPipelineStage::eVertexShader, data.mSurfaces )
            .Reads( data.mSurfaces )
            .Reads( FGPipelineStage::eVertexShader, graph.GetData<CameraModuleInfo>().mCameraData );
    }

    auto TerrainModule::DrawActors( RasterContext &context, core::Blackboard &blackboard, const ActorMask &mask ) const -> void {
        if ( mScene ) {
            DrawPatches( context, blackboard, &mask );
        }
    }
}// namespace mikoto::renderer
