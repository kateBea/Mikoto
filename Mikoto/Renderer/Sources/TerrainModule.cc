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

#include <Renderer/ForwardRenderer/Passes/AirModule.hh>
#include <Renderer/ForwardRenderer/Passes/AmbientLightModule.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/CloudsModule.hh>
#include <Renderer/ForwardRenderer/Passes/DecalModule.hh>
#include <Renderer/ForwardRenderer/Passes/WeatherModule.hh>
#include <Renderer/ForwardRenderer/Passes/ReflectionProbeModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/HairModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/PresentationModule.hh>
#include <Renderer/ForwardRenderer/Passes/ShadowMappingModule.hh>
#include <Renderer/ForwardRenderer/Passes/SurfaceModule.hh>
#include <Renderer/ForwardRenderer/Passes/TerrainModule.hh>
#include <Renderer/Rhi/Utility.hh>
#include <Renderer/Terrain/TerrainGrid.hh>
#include <Renderer/Terrain/TerrainParallel.hh>

#include <Scene/Components/DecalComponent.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;

    static constexpr core::u32 kTerrainNoiseSize{ 1024 };

    // Quadtree LOD; mirrors base/TerrainLod_Helpers.slang.
    static constexpr core::u32 kTerrainPatchQuads{ 16 };
    static constexpr core::u32 kTerrainPatchVertices{ kTerrainPatchQuads * kTerrainPatchQuads * 6 };
    static constexpr core::u32 kTerrainMaxLevels{ 12 };

    // Levels finer than the grid, where the layers' height maps raise the ground, how far they start
    // from the camera in patches, and room for their patches.
    static constexpr core::u32 kTerrainDetailLevels{ 3 };
    static constexpr core::f32 kTerrainDetailPatches{ 2.0f };
    static constexpr core::u32 kTerrainDetailCapacity{ 1024 };
    static constexpr core::u32 kTerrainLodGroupSize{ 64 };

    // Nodes one walk step may hold, and patches one landscape may draw. Selection drops what
    // does not fit, so the limits only cap the cost of extreme views.
    static constexpr core::u32 kTerrainNodeCapacity{ 16384 };
    static constexpr core::u32 kTerrainMaxPatchesPerTerrain{ 16384 };

    // A patch is split while it covers more than this many pixels across: 16 quads of about
    // 8 pixels each. Keep in sync with base/TerrainLod_Helpers.slang ( geomorphing reads it ).
    static constexpr core::f32 kTerrainTargetPatchPixels{ 128.0f };

    // Matches TerrainLodRecord in base/TerrainLod_Helpers.slang.
    struct TerrainLodRecord {
        core::u32 mGrid{};
        core::u32 mLevels{};
        core::uint2 mLeaves{};
        core::u32 mPatchOffset{};
        core::u32 mPatchCapacity{};
        eastl::array<core::u32, kTerrainMaxLevels> mBoundsOffsets{};
        core::f32 mReach{};
        core::f32 mRelief{};
        core::f32 mDetailRange{};
        core::u32 mUnused{};
    };

    // How far the layers' height maps raise the ground, in metres.
    MKT_NODISCARD static auto GetRelief( const TerrainSurfaceSettings &surface ) -> core::f32 {
        core::f32 relief{};

        for ( const auto &layer: surface.mLayers ) {
            relief = glm::max( relief, layer.mHeight.GetPath().IsEmpty() ? 0.0f : layer.mRelief );
        }

        return relief;
    }

    // Where the finer levels start, in metres from the camera; nowhere without relief.
    MKT_NODISCARD static auto GetDetailRange( const TerrainSurfaceSettings &surface, const WorldDescription &world, const core::float4x4 &transform ) -> core::f32 {
        const auto scale{ glm::max( glm::length( core::float3{ transform[0] } ), glm::length( core::float3{ transform[2] } ) ) };
        return GetRelief( surface ) > 0.0f ? kTerrainDetailPatches * core::as<core::f32>( kTerrainPatchQuads ) * world.mVertexSpacing * scale : 0.0f;
    }

    // Nodes at a level of a landscape's quadtree, per axis.
    MKT_NODISCARD static auto NodesAt( const core::uint2 leaves, const core::u32 level ) -> core::uint2 {
        return ( leaves + ( 1u << level ) - 1u ) >> level;
    }
    struct TerrainNoiseParameters {
        TerrainNoiseSettings mSettings{};
        core::u32 mPadding[2]{};
    };

    struct TerrainElevationColors {
        core::float4 mLow{};
        core::float4 mMiddle{};
        core::float4 mHigh{};
    };

    // Bytes of the shared height buffer; grids stay resident, only drawing is level-of-detail.
    static constexpr core::usize kTerrainHeightBudget{ core::usize{ 64 } * 1024 * 1024 };
    static constexpr core::usize kHeightAlignment{ 16 };

    static auto Align( const core::usize offset ) -> core::usize {
        return ( offset + kHeightAlignment - 1 ) & ~( kHeightAlignment - 1 );
    }

    // @p source on the terrain's own grid; flat ground without one.
    static auto FitHeightmap( const WorldDescription &world, const asset::HeightmapHandle &source ) -> asset::HeightmapHandle {
        const core::uint2 size{ world.GetResolutionX(), world.GetResolutionY() };

        if ( source && source->GetWidth() == size.x && source->GetHeight() == size.y ) {
            return source;
        }

        eastl::vector<core::f32> heights( core::usize{ size.x } * size.y, 0.0f );

        if ( source ) {
            ForRows( size.y, [&]( const core::u32 first, const core::u32 end ) {
                for ( core::u32 y{ first }; y < end; ++y ) {
                    for ( core::u32 x{}; x < size.x; ++x ) {
                        heights[core::usize{ y } * size.x + x] = source->Sample( core::float2{ x, y } / core::float2{ size - 1u } );
                    }
                }
            } );
        }

        return eastl::make_shared<asset::Heightmap>( size.x, size.y, heights, world.mPrecision );
    }

    // Matches TerrainDebugFlag in TerrainRender_Helpers.slang.
    enum class TerrainDebugFlag : core::u32 {
        eNone = 0,
        eGridLines = BIT_SET( 0 ),
        eVertices = BIT_SET( 1 )
    };

    // Matches TerrainParameters in base/TerrainRender_Helpers.slang.
    struct TerrainParameters {
        SPointer mGrids{};
        SPointer mPatches{};// This landscape's selected patches.
        SPointer mCamera{};
        core::u32 mTerrain{};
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

    struct TerrainFarGrass {
        core::float4 mRootColor{};
        core::float4 mMidColor{};
        core::float4 mTipColor{};
        core::float4 mDryColor{};
        core::float4 mLimits{};
        core::float4 mRange{};
        core::uint4 mLayer{};
    };

    struct TerrainSurfaceData {
        eastl::array<TerrainLayerData, kTerrainSurfaceLayerCount> mLayers{};
        core::float4 mOptions{};
        core::uint4 mWeights{};
        core::uint4 mEnvironment{ 0xffffffffu };
        core::float4 mLighting{};
        core::uint4 mControls{};
        core::u64 mWeightBuffer{};
        core::u64 mShadowBuffer{};
        core::u64 mVirtualTexture{};// TerrainVirtualRecord, or 0.
        core::u64 mHoles{};
        core::uint2 mHoleSize{};
        core::uint2 mPadding{};
        TerrainFarGrass mGrass{};
        core::float4 mRelief{};
        material::ColorGradientSettings mElevationGradient{};
        material::MaterialGraphBinding mGraph{};
    };

    // Grass seen from beyond its blades ( ApplyFarGrass in base/TerrainMaterial_Helpers.slang ). It
    // comes in while the blades thin out, before the last ones.
    MKT_NODISCARD static auto GetFarGrass( const GrassSettings &grass ) -> TerrainFarGrass {
        constexpr core::f32 kFirstShare{ 0.6f };

        // A field of blades hides 1 - exp( -k n w h ) of the ground: n blades a square metre, each w wide
        // and h tall, seen at a slant.
        constexpr core::f32 kSlant{ 8.0f };

        // Plants with textures have colours only their images know.
        if ( !grass.mEnabled || ( grass.mUseCustomMesh && grass.mMesh.GetID() ) ) {
            return {};
        }

        return {
            .mRootColor = { grass.mRootColor, 1.0f - glm::exp( -kSlant * grass.mDensity * grass.mWidth * grass.mHeight ) },
            .mMidColor = { grass.mMidColor, grass.mDryAmount },
            .mTipColor = { grass.mTipColor, grass.mRoughness },
            .mDryColor = { grass.mDryColor, grass.mColorVariation },
            .mLimits = { grass.mMinElevation, grass.mMaxElevation, glm::cos( glm::radians( grass.mMaxSlope ) ), grass.mClumpSize },
            .mRange = { grass.mViewDistance * kFirstShare, grass.mViewDistance, 0.0f, 0.0f },
            .mLayer = { glm::min( grass.mLayer, kTerrainSurfaceLayerCount - 1 ), 0u, 0u, 0u },
        };
    }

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

        for ( const auto &[handle, name, bytes]: { std::tuple{ &info.mGrids, "Terrain_Grids", kTerrainGridsOffset + sizeof( TerrainGrid ) },
                  std::tuple{ &info.mHeights, "Terrain_Heights", kHeightAlignment }, std::tuple{ &info.mHoles, "Terrain_Holes", kHeightAlignment } } ) {
            *handle = graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetSizeBytes( bytes )
                .SetUsage( usage )
                .SetHeapType( rhi::HeapType::eDeviceLocal ) );
        }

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
        info.mAllPatches = lodBuffer( "Terrain_AllPatches", sizeof( core::uint2 ) );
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
        for ( auto *handle: { &info.mHeightBounds, &info.mBoundsScratch } ) {
            *handle = graph.Create( FGBufferDescription{}
                .SetName( handle == &info.mHeightBounds ? "Terrain_HeightBounds" : "Terrain_BoundsScratch" )
                .SetSizeBytes( sizeof( core::float4 ) * 2 )
                .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
                .SetHeapType( rhi::HeapType::eDeviceLocal ) );
        }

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

        // Preparation and upload write the same inputs: preparation may replace
        // storage, and the upload then fills the new buffers.
        const auto inputTask{ [&graph]( eastl::string_view name ) {
            const auto &info{ graph.GetData<TerrainModuleInfo>() };

            return FGTask::Transfer( name )
                .CopyDestination( info.mGrids )
                .CopyDestination( info.mHeights )
                .CopyDestination( info.mHoles )
                .CopyDestination( info.mHeightBounds )
                .CopyDestination( info.mBoundsScratch )
                .CopyDestination( info.mNoiseParameters )
                .CopyDestination( info.mElevationColors )
                .CopyDestination( info.mLodRecords )
                .CopyDestination( info.mNodeBounds )
                .CopyDestination( info.mPatches )
                .CopyDestination( info.mAllPatches )
                .CopyDestination( info.mPatchArguments );
        } };

        graph.AddTask( inputTask( "Terrain_FilterTerrains" )
            .Executes( [this]( TransferContext &ctx, core::Blackboard &b ) {
                mUploads.Clear();
                FilterTerrains();
                PrepareGrids( ctx, b );
            } ) );

        graph.AddTask( inputTask( "Terrain_UploadGeometryInputs" )
            .Executes( [this]( TransferContext &ctx, core::Blackboard & ) {
                mUploads.Submit( ctx );
            } ) );

        RegisterNoiseGeneration( graph );

        RegisterNodeBounds( graph );

        mBoundsDirty = true;
        RegisterHeightBounds( graph );
    }
    
    // Which landscapes draw, and how many levels they have, is only known once FilterTerrains ran.
    auto TerrainModule::HasTerrain() const -> bool {
        return mScene && mScene->HasAny<scene::LandscapeComponent>();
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
            .RunsWhen( [this] { return HasTerrain(); } )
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
            } ) );

        graph.AddTask( FGTask::Transfer( "Terrain_NoiseReadback" )
            .CopySource( info.mNoiseTarget )
            .CopyDestination( info.mNoiseReadback )
            .RunsWhen( [this] { return HasTerrain(); } )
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
        core::usize heightBytes{};
        core::usize holeBytes{};
        core::u32 nodeCount{};
        core::u32 patchCount{};
        core::u32 lodLevels{};
        eastl::vector<Terrain> terrains{};
        mHeightEdits.clear();

        if ( mScene ) {
            for ( const auto [entity, landscape, tag, transform]:
                mScene->GetRegistry().view<scene::LandscapeComponent, scene::TagComponent, scene::TransformComponent>().each() ) {

                const auto noise{ landscape.GetNoiseGeneration() };
                // Generate previews even for temporarily hidden terrain entities.
                if ( !mNoiseSubmitted && mPendingNoise.expired() &&
                     noise && !noise->GetHeightmap() && noise->GetError().empty() ) {
                    mPendingNoise = noise;
                }

                if ( !tag.IsActive() ) {
                    continue;
                }

                const auto world{ landscape.GetWorldDescription() };

                if ( !IsTerrainDescriptionValid( world ) ) {
                    continue;
                }

                const auto index{ terrains.size() };
                const auto *previous{ index < mTerrains.size() && mTerrains[index].mEntity == entity ? &mTerrains[index] : nullptr };
                Terrain terrain{
                    .mEntity = entity,
                    .mRevision = landscape.GetRevision(),
                    .mWorld = world,
                    .mSource = landscape.GetHeightmap(),
                    .mHoles = landscape.GetHoleMap(),
                    .mHeightOffset = heightBytes,
                    .mHoleOffset = holeBytes,
                };

                const bool sameGrid{ previous && previous->mWorld.GetResolutionX() == world.GetResolutionX() &&
                                     previous->mWorld.GetResolutionY() == world.GetResolutionY() };
                terrain.mHeights = sameGrid && previous->mSource == terrain.mSource ? previous->mHeights : FitHeightmap( world, terrain.mSource );
                const auto bytes{ Align( terrain.mHeights->GetData().size() ) };

                if ( heightBytes + bytes > kTerrainHeightBudget ) {
                    overBudget = true;
                    continue;
                }

                mColorsDirty |= !previous || previous->mWorld.mLowColor != world.mLowColor ||
                                previous->mWorld.mMiddleColor != world.mMiddleColor || previous->mWorld.mHighColor != world.mHighColor;

                if ( !sameGrid || previous->mHeightOffset != heightBytes || previous->mHoleOffset != holeBytes || previous->mHoles != terrain.mHoles ||
                     previous->mHeights->GetPrecision() != terrain.mHeights->GetPrecision() ) {
                    mGeometryDirty = true;
                }
                else if ( previous->mHeights != terrain.mHeights ) {
                    const auto region{ terrain.mHeights->GetRegionSince( previous->mHeights.get() ) };
                    mHeightEdits.push_back( {
                        .mTerrain = static_cast<core::u32>( index ),
                        .mRegion = region ? *region : asset::HeightmapRegion{ .mLast = { world.GetResolutionX() - 1, world.GetResolutionY() - 1 } },
                    } );
                }

                // Bounds are in metres: these numbers move them without a new height.
                mBoundsDirty |= !previous || previous->mWorld.mHeightScale != world.mHeightScale || previous->mWorld.mBaseElevation != world.mBaseElevation ||
                                previous->mWorld.mOrigin != world.mOrigin || previous->mWorld.mVertexSpacing != world.mVertexSpacing;

                heightBytes += bytes;
                holeBytes += terrain.mHoles ? Align( terrain.mHoles->mBits.size() * sizeof( core::u32 ) ) : 0;

                // Patches cover the quads, and the finest level splits each of them further. Levels stop
                // where one node covers the whole grid, or at the last the walk supports ( several roots then ).
                const core::uint2 quads{ world.GetResolutionX() - 1, world.GetResolutionY() - 1 };
                const core::uint2 patches{ ( quads + kTerrainPatchQuads - 1u ) / kTerrainPatchQuads };
                terrain.mLeaves = patches << kTerrainDetailLevels;
                terrain.mLevels = kTerrainDetailLevels + 1;

                while ( terrain.mLevels < kTerrainMaxLevels && glm::any( glm::greaterThan( NodesAt( terrain.mLeaves, terrain.mLevels - 1 ), core::uint2{ 1 } ) ) ) {
                    ++terrain.mLevels;
                }

                // The finer levels share the bounds of the patches they split.
                for ( core::u32 level{ kTerrainDetailLevels }; level < terrain.mLevels; ++level ) {
                    const auto nodes{ NodesAt( terrain.mLeaves, level ) };
                    terrain.mBoundsOffsets[level] = nodeCount;
                    nodeCount += nodes.x * nodes.y;
                }

                terrain.mPatchOffset = patchCount;
                terrain.mPatchCapacity = glm::min( patches.x * patches.y, kTerrainMaxPatchesPerTerrain ) + kTerrainDetailCapacity;
                patchCount += terrain.mPatchCapacity;
                lodLevels = glm::max( lodLevels, terrain.mLevels );

                terrains.push_back( eastl::move( terrain ) );
            }
        }

        if ( overBudget && !mBudgetWarning ) {
            MKT_CORE_LOGGER_WARN( "The scene's terrains need more than 64 MB of heights; the ones past that aren't drawn. Reduce their component counts or section sizes." );
        }

        mBudgetWarning = overBudget;
        mGeometryDirty |= terrains.size() != mTerrains.size();
        mColorsDirty |= terrains.size() != mTerrains.size();
        mTerrains = eastl::move( terrains );
        mBoundsDirty |= mGeometryDirty || !mHeightEdits.empty();
        mNodeBoundsDirty |= mBoundsDirty || nodeCount != mNodeBoundsCount;
        mGeometryRevision += mBoundsDirty ? 1 : 0;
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
            const auto &info{ graph.GetData<TerrainModuleInfo>() };

            auto task{ FGTask::Compute( phase == 0 ? "Pass_TerrainHeightBounds" : "Pass_TerrainHeightBoundsReduce" ) };

            task.Reads( info.mHeights )
                .Reads( info.mGrids )
                .Uses( FGPipelineStage::eComputeShader, info.mBoundsScratch, phase == 0 ? FGResourceAccess::eWrite : FGResourceAccess::eRead );

            if ( phase == 1 ) {
                task.Writes( info.mHeightBounds );
            }

            graph.AddTask( task.RunsWhen( [this] { return HasTerrain(); } )
                .Executes( [this, phase, pipeline]( ComputeContext &ctx, core::Blackboard &b ) {
                if ( !mBoundsDirty || mTerrains.empty() ) {
                    return;
                }
                const auto &info{ b.Get<TerrainModuleInfo>() };
                struct Parameters {
                    SPointer mGrids{};
                    SPointer mScratch{};
                    SPointer mBounds{};
                    core::u32 mPhase{};
                } parameters{
                    .mGrids = ctx.GetAddress( info.mGrids ),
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

    auto TerrainModule::PrepareGrids( TransferContext &ctx, core::Blackboard &b ) -> void {
        const auto &info{ b.Get<TerrainModuleInfo>() };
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

        // Heights and holes: every terrain's part of the two buffers.
        core::usize heightBytes{ kHeightAlignment };
        core::usize holeBytes{ kHeightAlignment };

        for ( const auto &terrain: mTerrains ) {
            heightBytes = terrain.mHeightOffset + Align( terrain.mHeights->GetData().size() );
            holeBytes = glm::max( holeBytes, terrain.mHoleOffset + ( terrain.mHoles ? terrain.mHoles->mBits.size() * sizeof( core::u32 ) : 0 ) );
        }

        ctx.EnsureBufferCapacity( info.mHeights, heightBytes );
        ctx.EnsureBufferCapacity( info.mHoles, holeBytes );
        UploadGround( info );

        // The grids follow the transforms every frame.
        eastl::vector<TerrainGrid> grids{};

        for ( const auto &terrain: mTerrains ) {
            const auto world{ mScene->GetRegistry().get<scene::TransformComponent>( terrain.mEntity ).GetWorldTransform() };
            const auto range{ terrain.mHeights->GetRange() };
            grids.push_back( {
                .mWorld = world,
                .mWorldToLocal = glm::inverse( world ),
                .mOrigin = terrain.mWorld.mOrigin,
                .mSpacing = terrain.mWorld.mVertexSpacing,
                .mBaseElevation = terrain.mWorld.mBaseElevation,
                .mHeightScale = terrain.mWorld.mHeightScale,
                .mRangeMinimum = range.x,
                .mRangeSize = range.y - range.x,
                .mFormat = terrain.mHeights->GetPrecision() == asset::HeightPrecision::e32Bit ? 1u : 0u,
                .mColumns = terrain.mWorld.GetResolutionX(),
                .mRows = terrain.mWorld.GetResolutionY(),
                .mHeights = ctx.GetAddress( info.mHeights ) + terrain.mHeightOffset,
                .mHoles = terrain.mHoles ? ctx.GetAddress( info.mHoles ) + terrain.mHoleOffset : SPointer{},
            } );
        }

        const core::uint4 count{ static_cast<core::u32>( grids.size() ), 0, 0, 0 };
        ctx.EnsureBufferCapacity( info.mGrids, kTerrainGridsOffset + grids.size() * sizeof( TerrainGrid ) );
        mUploads.Upload( info.mGrids, 0, &count, sizeof( count ) );

        if ( !grids.empty() ) {
            mUploads.Upload( info.mGrids, kTerrainGridsOffset, grids.data(), grids.size() * sizeof( TerrainGrid ) );
        }

        // Quadtree records follow the transforms every frame; bounds and patches only resize.
        eastl::vector<TerrainLodRecord> records{};

        for ( const auto &terrain: mTerrains ) {
            const auto &surface{ mScene->GetRegistry().get<scene::LandscapeComponent>( terrain.mEntity ).GetSurfaceSettings() };
            const auto &grass{ surface.mGrass };

            records.push_back( TerrainLodRecord{
                .mGrid = static_cast<core::u32>( records.size() ),
                .mLevels = terrain.mLevels,
                .mLeaves = terrain.mLeaves,
                .mPatchOffset = terrain.mPatchOffset,
                .mPatchCapacity = terrain.mPatchCapacity,
                .mBoundsOffsets = terrain.mBoundsOffsets,
                .mReach = grass.mEnabled ? grass.GetReach() : 0.0f,
                .mRelief = GetRelief( surface ),
                .mDetailRange = GetDetailRange( surface, terrain.mWorld, mScene->GetRegistry().get<scene::TransformComponent>( terrain.mEntity ).GetWorldTransform() ),
            } );
        }

        ctx.EnsureBufferCapacity( info.mLodRecords, glm::max( core::usize{ 1 }, records.size() ) * sizeof( TerrainLodRecord ) );
        ctx.EnsureBufferCapacity( info.mNodeBounds, glm::max( core::u32{ 1 }, mNodeBoundsCount ) * sizeof( core::float2 ) );
        ctx.EnsureBufferCapacity( info.mPatches, glm::max( core::u32{ 1 }, mPatchCount ) * sizeof( core::uint2 ) );
        ctx.EnsureBufferCapacity( info.mPatchArguments, glm::max( core::usize{ 1 }, mTerrains.size() ) * sizeof( DrawIndirectCommand ) );
        ctx.EnsureBufferCapacity( info.mAllPatches, CastsShadows() ? glm::max( core::u32{ 1 }, mPatchCount ) * sizeof( core::uint2 ) : sizeof( core::uint2 ) );
        ctx.EnsureBufferCapacity( info.mLodCounters, ( kTerrainMaxLevels + 1 + mTerrains.size() * 2 ) * sizeof( core::u32 ) );

        if ( !records.empty() ) {
            mUploads.Upload( info.mLodRecords, 0, records.data(), records.size() * sizeof( TerrainLodRecord ) );
        }
    }

    auto TerrainModule::UploadGround( const TerrainModuleInfo &info ) -> void {
        if ( mGeometryDirty ) {
            for ( const auto &terrain: mTerrains ) {
                const auto heights{ terrain.mHeights->GetData() };
                mUploads.Upload( info.mHeights, terrain.mHeightOffset, heights.data(), heights.size() );

                if ( terrain.mHoles ) {
                    mUploads.Upload( info.mHoles, terrain.mHoleOffset, terrain.mHoles->mBits.data(), terrain.mHoles->mBits.size() * sizeof( core::u32 ) );
                }
            }

            mGeometryDirty = false;
            return;
        }

        // Whole rows, at the offsets copies are aligned to.
        for ( const auto &edit: mHeightEdits ) {
            const auto &terrain{ mTerrains[edit.mTerrain] };
            const auto heights{ terrain.mHeights->GetData() };
            const auto stride{ heights.size() / terrain.mHeights->GetHeight() };
            const auto first{ edit.mRegion.mFirst.y * stride & ~( kHeightAlignment - 1 ) };
            const auto end{ glm::min( Align( ( edit.mRegion.mLast.y + 1 ) * stride ), heights.size() ) };
            mUploads.Upload( info.mHeights, terrain.mHeightOffset + first, heights.data() + first, end - first );
        }
    }

    auto TerrainModule::UploadSurfaces( TransferContext &ctx, core::Blackboard &b, bool hdr ) -> void {
        if ( !mScene || mTerrains.empty() ) {
            return;
        }
        const auto &info{ b.Get<TerrainModuleInfo>() };
        // HDR landscape composition uses raster light/shadow/IBL inputs in both
        // render paths. The optional LDR/debug overlay remains unlit.
        const auto *lighting{ hdr ? &b.Get<GeomShadingModuleInfo>() : nullptr };
        const auto *shadows{ hdr ? &b.Get<ShadowMapInfo>() : nullptr };
        const bool atmosphere{ mScene->GetEnvironmentLightingSource() == scene::EnvironmentLightingSource::eAtmosphere };
        const auto environment{ mScene->GetEnvironmentMaterial() };
        const bool ibl{ hdr && ( atmosphere || ( mScene->GetEnvironmentLightingSource() == scene::EnvironmentLightingSource::eEnvironmentMap && environment ) ) };
        mGraphPayload.Begin();
        eastl::vector<TerrainSurfaceData> surfaces{};
        eastl::vector<core::u64> contents{};
        eastl::vector<TerrainPaintMapHandle> paintSources{};
        core::u32 paintOffset{};

        for ( auto &request: mLayerRequests ) {
            request.mIsUsed = false;
        }

        const auto texture{ [&]( const asset::AssetRef<asset::Texture> &reference, const asset::TextureKind kind, bool *decodeSrgb = nullptr ) -> core::u32 {
            if ( reference.GetPath().IsEmpty() ) {
                return 0xffffffffu;
            }
            auto request{ eastl::find_if( mLayerRequests.begin(), mLayerRequests.end(), [&]( const auto &item ) {
                return item.mID == reference.GetID() && item.mKind == kind;
            } ) };
            if ( request == mLayerRequests.end() ) {
                mLayerRequests.push_back( {
                    .mID = reference.GetID(),
                    .mKind = kind,
                    .mHandle = asset::AssetRegistryService::Get()->Load<asset::Texture>( reference, kind ),
                } );
                request = mLayerRequests.end() - 1;
            }

            request->mIsUsed = true;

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
                target.mHeightRange = { source.mHeightRange, source.mIsAutomatic ? 1.0f : 0.0f, source.mRelief };
                target.mTextures.x = texture( source.mAlbedo, asset::TextureKind::eColor, &decodeSrgb );
                target.mTextures.y = texture( source.mNormal, asset::TextureKind::eNormal );
                target.mTextures.z = texture( source.mHeight, asset::TextureKind::eMask );
                target.mTextures.w = decodeSrgb ? 1u : 0u;
            }
            surface.mOptions = { settings.mBlendWidth, settings.mHeightBlendWidth, settings.mHeightBlendEnabled ? 1.0f : 0.0f, settings.mShowElevationColors ? 1.0f : 0.0f };
            const auto paint{ landscape.GetPaintMap() };
            paintSources.push_back( paint );
            if ( paint ) {
                surface.mWeights = { paint->mWidth, paint->mHeight, paintOffset, 0 };
                paintOffset += core::as<core::u32>( paint->mWeights.size() );
            }

            if ( terrain.mHoles ) {
                surface.mHoles = ctx.GetAddress( info.mHoles ) + terrain.mHoleOffset;
                surface.mHoleSize = { terrain.mHoles->mWidth, terrain.mHoles->mHeight };
            }

            surface.mGrass = GetFarGrass( settings.mGrass );
            surface.mRelief = { GetDetailRange( settings, terrain.mWorld, mScene->GetRegistry().get<scene::TransformComponent>( terrain.mEntity ).GetWorldTransform() ),
                terrain.mWorld.mVertexSpacing / core::as<core::f32>( 1u << kTerrainDetailLevels ), 0.0f, 0.0f };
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
                surface.mLighting = { 0.0f, ( atmosphere || ibl ) ? mScene->GetEnvironmentIntensity() : 0.0f,
                    float( shadows->mRecordCount ), 0 };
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
            eastl::vector<TerrainWeights> weights{};
            for ( const auto &source: paintSources ) {
                if ( source ) {
                    weights.insert( weights.end(), source->mWeights.begin(), source->mWeights.end() );
                }
            }
            ctx.EnsureBufferCapacity( info.mPaintWeights, glm::max<core::usize>( kHeightAlignment, weights.size() * sizeof( TerrainWeights ) ) );
            if ( !weights.empty() ) {
                ctx.Upload( info.mPaintWeights, 0, weights.data(), weights.size() * sizeof( TerrainWeights ) );
            }
            mPaintSources = eastl::move( paintSources );
        }

        for ( auto &surface: surfaces ) {
            surface.mWeightBuffer = ctx.GetAddress( info.mPaintWeights );
        }

        if ( mVirtualTexture ) {
            // Once a frame, with the upload in front of the pass that samples it.
            if ( hdr != mIsDeferred ) {
                eastl::vector<TerrainVirtualTexture::Landscape> landscapes{};

                for ( core::usize index{}; index < mTerrains.size(); ++index ) {
                    const auto &terrain{ mTerrains[index] };
                    const auto &landscape{ mScene->GetRegistry().get<scene::LandscapeComponent>( terrain.mEntity ) };
                    const core::uint2 grid{ terrain.mWorld.GetResolutionX(), terrain.mWorld.GetResolutionY() };

                    landscapes.push_back( {
                        .mWorld = mScene->GetRegistry().get<scene::TransformComponent>( terrain.mEntity ).GetWorldTransform(),
                        .mOrigin = terrain.mWorld.mOrigin,
                        .mExtent = core::float2{ grid - 1u } * terrain.mWorld.mVertexSpacing,
                        .mHeights = { terrain.mWorld.mBaseElevation, terrain.mWorld.mBaseElevation + terrain.mWorld.mHeightScale },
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

        eastl::erase_if( mLayerRequests, []( const auto &request ) {
            return !request.mIsUsed;
        } );
    }

    auto TerrainModule::RegisterNodeBounds( FrameGraph &graph ) -> void {
        const auto &info{ graph.GetData<TerrainModuleInfo>() };

        // One task per level, bottom-up: each level reads the one below it.
        for ( core::u32 level{ kTerrainDetailLevels }; level < kTerrainMaxLevels; ++level ) {
            graph.AddTask( FGTask::Compute( string::Format( "Terrain_NodeBounds_{}", level ).c_str() )
                .Reads( info.mHeights )
                .Reads( info.mGrids )
                .Reads( info.mLodRecords )
                .Writes( info.mNodeBounds )
                .RunsWhen( [this] { return HasTerrain(); } )
                .Executes( [this, level]( ComputeContext &ctx, core::Blackboard &b ) {
                    if ( !mNodeBoundsDirty || mTerrains.empty() || level >= mLodLevels ) {
                        return;
                    }

                    const auto &info{ b.Get<TerrainModuleInfo>() };

                    struct Parameters {
                        SPointer mRecords{};
                        SPointer mBounds{};
                        SPointer mGrids{};
                        core::u32 mTerrain{};
                        core::u32 mLevel{};
                    } parameters{
                        .mRecords = ctx.GetAddress( info.mLodRecords ),
                        .mBounds = ctx.GetAddress( info.mNodeBounds ),
                        .mGrids = ctx.GetAddress( info.mGrids ),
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

        eastl::vector<core::u32> counters( kTerrainMaxLevels + 1 + mTerrains.size() * 2, 0u );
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
        const bool occlusion{ view && view->mOcclusion && view->mHiZ.mHandle != 0 };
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
                .Reads( info.mGrids )
                .Reads( camera )
                .Reads( input )
                .Writes( output )
                .Writes( info.mLodCounters )
                .Writes( info.mPatches )
                .Writes( info.mAllPatches );

            if ( occlusion ) {
                task.Reads( hiZFrame )
                    .Reads( view->mHiZ );
            }

            graph.AddTask( task
                .RunsWhen( [this] { return HasTerrain(); } )
                .Executes( [this, step, input, output, camera, hiZFrame]( ComputeContext &ctx, core::Blackboard &b ) {
                    if ( step >= mLodLevels || mTerrains.empty() ) {
                        return;
                    }

                    const auto &info{ b.Get<TerrainModuleInfo>() };

                    struct Parameters {
                        SPointer mRecords{};
                        SPointer mBounds{};
                        SPointer mGrids{};
                        SPointer mInput{};
                        SPointer mOutput{};
                        SPointer mCounters{};
                        SPointer mPatches{};
                        SPointer mCamera{};
                        SPointer mHiZFrame{};
                        SPointer mAllPatches{};
                        core::u32 mStep{};
                        core::u32 mNodeCapacity{};
                        core::f32 mTargetPixels{};
                        core::u32 mTerrainCount{};
                    } parameters{
                        .mRecords = ctx.GetAddress( info.mLodRecords ),
                        .mBounds = ctx.GetAddress( info.mNodeBounds ),
                        .mGrids = ctx.GetAddress( info.mGrids ),
                        .mInput = ctx.GetAddress( input ),
                        .mOutput = ctx.GetAddress( output ),
                        .mCounters = ctx.GetAddress( info.mLodCounters ),
                        .mPatches = ctx.GetAddress( info.mPatches ),
                        .mCamera = ctx.GetAddress( camera ),
                        .mHiZFrame = hiZFrame.mHandle != 0 ? ctx.GetAddress( hiZFrame ) : SPointer{},
                        .mAllPatches = CastsShadows() ? ctx.GetAddress( info.mAllPatches ) : SPointer{},
                        .mStep = step,
                        .mNodeCapacity = kTerrainNodeCapacity,
                        .mTargetPixels = kTerrainTargetPatchPixels,
                        .mTerrainCount = core::as<core::u32>( mTerrains.size() ),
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
            .RunsWhen( [this] { return HasTerrain(); } )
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

    auto TerrainModule::RegisterTerrainRendering( FrameGraph &graph, bool hdr ) -> void {
        auto &info{ graph.GetOrCreate<TerrainModuleInfo>() };
        const auto color{ hdr ? graph.GetData<GeomShadingModuleInfo>().mColorImage : graph.GetData<PresentationPassData>().mColorImage };

        auto task{ FGTask::Transfer( "Terrain_UploadSurfaces" ) };
        task.CopyDestination( info.mSurfaces )
            .CopyDestination( info.mPaintWeights );

        const bool samplesTexture{ mVirtualTexture && !mIsDeferred };

        if ( samplesTexture ) {
            mVirtualTexture->DeclareUpload( task );
        }

        graph.AddTask( task.Executes( [this, hdr, samplesTexture]( TransferContext &ctx, core::Blackboard &b ) {
            UploadSurfaces( ctx, b, hdr );

            if ( samplesTexture ) {
                mVirtualTexture->Upload( ctx, b );
            }
        } ) );

        if ( samplesTexture ) {
            mVirtualTexture->RegisterBake( graph, info.mSurfaces, info.mGrids, info.mHeights, info.mPaintWeights );
        }

        // Water's refraction captures light the ground this way in every path.
        info.mPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Terrain_Plane" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( true )
            .SetDepthFormat( rhi::Format::eD32 )
            .SetBlendEnable( false )
            .AddColorFormat( hdr ? graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat : rhi::Format::eBGRA8_UNORM )
            .PushShader( "TerrainPlane_Vert.slang", FGStageType::eVertex )
            .PushShader( "TerrainPlane_Frag.slang", FGStageType::ePixel ) );

        if ( mIsDeferred ) {
            return;
        }

        RegisterTerrainDrawPass( graph, color, hdr );

        if ( mVirtualTexture ) {
            mVirtualTexture->RegisterFeedback( graph );
        }
    }

    auto TerrainModule::RegisterSurface( FrameGraph &graph ) -> void {
        const auto &info{ graph.GetData<TerrainModuleInfo>() };

        if ( mVirtualTexture ) {
            mVirtualTexture->RegisterBake( graph, info.mSurfaces, info.mGrids, info.mHeights, info.mPaintWeights );
        }

        auto description{ FGPipelineDescription{}
            .SetName( "Terrain_Surface" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( false )
            .SetDepthFormat( rhi::Format::eD32 )
            .SetBlendEnable( false )
            .PushShader( "TerrainPlane_Vert.slang", FGStageType::eVertex )
            .PushShader( "TerrainSurface_Frag.slang", FGStageType::ePixel ) };
        AddSurfaceFormats( description );
        const auto pipeline{ graph.Create( description ) };

        auto task{ FGTask::Raster( "Terrain_Surface" ) };
        DeclareGroundReads( graph, task );
        task.Reads( info.mElevationColors )
            .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .Reads( FGPipelineStage::eVertexShader, graph.GetData<CameraModuleInfo>().mCameraData );

        if ( mVirtualTexture ) {
            mVirtualTexture->DeclareSampling( task );
        }

        ReadDecals( task, graph );
        ReadWeather( task, graph );
        DrawIntoSurface( task, graph );
        task.DepthAttachment( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget, FGResourceAccess::eRead );

        graph.AddTask( task.RunsWhen( [this] { return HasTerrain(); } )
            .Executes( [this, pipeline]( RasterContext &ctx, core::Blackboard &b ) {
            if ( !mScene || !mCamera || mTerrains.empty() ) {
                return;
            }

            const auto [width, height]{ rhi::InferDimensions( mResolution ) };
            auto targets{ RenderBeginDescription{}
                .SetRenderArea( rhi::Rect{ static_cast<core::i32>( width ), static_cast<core::i32>( height ) } )
                .AddDepthTarget( b.Get<PrepassModuleInfo>().mPrepassDepthTarget, rhi::LoadOp::eLoad ) };
            AddSurfaceTargets( targets, b );

            ctx.BeginRender( targets );
            ctx.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport( width, height ) ) );
            ctx.Bind( pipeline );
            DrawGround( ctx, b, {} );
            ctx.EndRender();
        } ) );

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

        const auto &info{ graph.GetData<TerrainModuleInfo>() };

        auto task{ FGTask::Raster( refraction ? string::Format( "WaterRefraction_Terrain_{}", index ).c_str() : "Terrain_RenderGeometry" ) };

        DeclareGroundReads( graph, task );
        task.Reads( refraction ? layer.mFrame : info.mElevationColors );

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
            ReadWeather( task, graph );
            ReadReflectionProbes( task, graph );
            ReadAmbientLight( task, graph );
        }

        task.Reads( refraction ? layer.mFrame : graph.GetData<CameraModuleInfo>().mCameraData );

        if ( hdr ) {
            // Register only resources produced by this rendering path.
            const auto &lighting{ graph.GetData<GeomShadingModuleInfo>() };
            for ( const auto texture: { lighting.mIrradianceCubeRT, lighting.mPrefilterCubeRT, lighting.mAtmospherePrefilter } ) {
                task.Reads( texture );
            }

            ReadLights( task, graph );
            const auto &shadows{ graph.GetData<ShadowMapInfo>() };
            ReadShadowMaps( task, shadows );

            ReadSunLayers( task, shadows );

            ReadAirShadow( task, graph );
        }

        task.Reads( FGPipelineStage::eVertexShader, refraction ? layer.mFrame : graph.GetData<CameraModuleInfo>().mCameraData )
            .DepthAttachment( refraction ? layer.mDepth : graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget )
            .ColorAttachment( color );

        graph.AddTask( task.RunsWhen( [this] { return HasTerrain(); } )
            .Executes( [this, color, refraction, layer]( RasterContext &ctx, core::Blackboard &b ) {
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

            DrawGround( ctx, b, layer );
            ctx.EndRender();
        } ) );
    }

    auto TerrainModule::DeclareGroundReads( FrameGraph &graph, FGTask &task ) const -> void {
        const auto &info{ graph.GetData<TerrainModuleInfo>() };

        task.Reads( FGPipelineStage::eVertexShader, info.mGrids )
            .Reads( FGPipelineStage::eVertexShader, info.mHeights )
            .Reads( info.mGrids )
            .Reads( info.mHoles )
            .Reads( FGPipelineStage::eVertexShader, info.mPatches )
            .IndirectArguments( info.mPatchArguments )
            .Reads( FGPipelineStage::eVertexShader, info.mSurfaces )
            .Reads( FGPipelineStage::eVertexShader, info.mPaintWeights )
            .Reads( info.mSurfaces )
            .Reads( info.mPaintWeights );
    }

    // Every landscape with the bound pipeline, in the main view or a refraction capture's.
    auto TerrainModule::DrawGround( RasterContext &ctx, core::Blackboard &b, const WaterRefractionLayer &layer ) const -> void {
        const auto &info{ b.Get<TerrainModuleInfo>() };
        const bool refraction{ layer.mFrame.mHandle != 0 };

        TerrainParameters parameters{};
        parameters.mGrids = ctx.GetAddress( info.mGrids );
        parameters.mCamera = refraction ? ctx.GetAddress( layer.mFrame ) + sizeof( core::float4 ) :
            ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData );

        core::usize paletteIndex{};
        const auto colorAddress{ ctx.GetAddress( refraction ? layer.mFrame : info.mElevationColors ) };

        for ( const auto &terrain: mTerrains ) {
            const auto &landscape{ mScene->GetRegistry().get<scene::LandscapeComponent>( terrain.mEntity ) };
            parameters.mTerrain = static_cast<core::u32>( paletteIndex );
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
    }

    auto TerrainModule::RegisterTerrainDepth( FrameGraph &graph, const bool virtualTexture, const bool isDeferred ) -> void {
        mIsDeferred = isDeferred;
        mVirtualTexture.reset();

        if ( virtualTexture ) {
            mVirtualTexture = eastl::make_unique<TerrainVirtualTexture>();
            mVirtualTexture->RegisterResources( graph );
        }

        auto &info{ graph.GetOrCreate<TerrainModuleInfo>() };
        const auto [viewportWidth, viewportHeight]{ rhi::InferDimensions( mResolution ) };

        // Shadows need paint/placement before lighting exists. The later HDR
        // surface upload supplies lights/IBL without changing this buffer's size.
        auto upload{ FGTask::Transfer( "Terrain_UploadShadowSurfaces" )
            .CopySource( info.mHeights )
            .CopyDestination( info.mSurfaces )
            .CopyDestination( info.mPaintWeights ) };
        const bool samplesTexture{ mVirtualTexture && mIsDeferred };

        if ( samplesTexture ) {
            mVirtualTexture->DeclareUpload( upload );
        }

        graph.AddTask( upload.Executes( [this, samplesTexture]( TransferContext &ctx, core::Blackboard &b ) {
            UploadSurfaces( ctx, b, false );

            if ( samplesTexture ) {
                mVirtualTexture->Upload( ctx, b );
            }
        } ) );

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

        auto task{ FGTask::Raster( "Terrain_Depth" ) };

        DeclareActorReads( graph, task );
        task.DepthAttachment( prepassInfo.mPrepassDepthTarget )
            .ColorAttachment( visibilityBuffer ? prepassInfo.mVisibilityTarget : prepassInfo.mDepthPrepassColorTarget );

        graph.AddTask( task.RunsWhen( [this] { return HasTerrain(); } )
            .Executes( [this, viewportWidth, viewportHeight, visibilityBuffer]( RasterContext &ctx, core::Blackboard &b ) {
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

    auto TerrainModule::CastsShadows() const -> bool {
        return HasTerrain() && HasShadowLight( mScene, LightType::eDirectional );
    }

    auto TerrainModule::RegisterTerrainShadows( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<TerrainModuleInfo>() };
        const auto &shadows{ graph.GetData<ShadowMapInfo>() };
        const auto camera{ graph.GetData<CameraModuleInfo>().mCameraData };

        const auto createBuffer{ [&]( const char *name, const core::usize bytes, const rhi::BufferUsageFlags usage ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetSizeBytes( bytes )
                .SetUsage( rhi::BufferUsageFlags{ rhi::BufferUsageFlagsBits::Structured } | usage )
                .SetHeapType( rhi::HeapType::eDeviceLocal ) );
        } };
        info.mShadowCascades = createBuffer( "Terrain_ShadowCascades", kMaxShadowSuns * kDirectionalCascades * sizeof( core::uint2 ), rhi::BufferUsageFlagsBits::CopyDest );
        info.mShadowPatches = createBuffer( "Terrain_ShadowPatches", sizeof( core::uint2 ), rhi::BufferUsageFlagsBits::CopyDest );
        info.mShadowArguments = createBuffer( "Terrain_ShadowArguments", sizeof( DrawIndirectCommand ),
            rhi::BufferUsageFlags{ rhi::BufferUsageFlagsBits::CopyDest } | rhi::BufferUsageFlagsBits::IndirectDraw );

        graph.AddTask( FGTask::Transfer( "Terrain_PrepareShadows" )
            // Orders it after the suns are known.
            .CopySource( shadows.mRecordsBuffer )
            .CopyDestination( info.mShadowCascades )
            .CopyDestination( info.mShadowPatches )
            .CopyDestination( info.mShadowArguments )
            .RunsWhen( [this] { return CastsShadows(); } )
            .Executes( [this]( TransferContext &context, core::Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<TerrainModuleInfo>() };
                const auto &shadows{ blackboard.Get<ShadowMapInfo>() };
                mShadowCascades.clear();

                for ( const auto record: shadows.mDirectionalRecords ) {
                    for ( core::u32 face{}; face < shadows.mDirectionalCascadeCount && record < shadows.mRecordCount; ++face ) {
                        mShadowCascades.push_back( { record, face } );
                    }
                }

                if ( mShadowCascades.empty() || mTerrains.empty() ) {
                    return;
                }

                const auto cascades{ mShadowCascades.size() };
                const eastl::vector<DrawIndirectCommand> draws( cascades * mTerrains.size(), DrawIndirectCommand{ .mVertexCount = kTerrainPatchVertices } );
                context.EnsureBufferCapacity( info.mShadowPatches, cascades * glm::max( mPatchCount, 1u ) * sizeof( core::uint2 ) );
                context.EnsureBufferCapacity( info.mShadowArguments, draws.size() * sizeof( DrawIndirectCommand ) );
                context.UploadArray( info.mShadowCascades, 0, mShadowCascades );
                context.UploadArray( info.mShadowArguments, 0, draws );
            } ) );

        const auto selectPipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Terrain_ShadowPatchesPipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "TerrainShadowPatches_Comp.slang", FGStageType::eCompute ) ) };

        graph.AddTask( FGTask::Compute( "Terrain_ShadowPatches" )
            .Reads( info.mLodRecords )
            .Reads( info.mNodeBounds )
            .Reads( info.mGrids )
            .Reads( info.mLodCounters )
            .Reads( info.mAllPatches )
            .Reads( info.mShadowCascades )
            .Reads( shadows.mRecordsBuffer )
            .Writes( info.mShadowPatches )
            .ReadsWrites( info.mShadowArguments )
            .RunsWhen( [this] { return CastsShadows(); } )
            .Executes( [this, selectPipeline]( ComputeContext &context, core::Blackboard &blackboard ) {
                if ( mShadowCascades.empty() || mTerrains.empty() ) {
                    return;
                }

                const auto &info{ blackboard.Get<TerrainModuleInfo>() };

                // Matches Parameters in TerrainShadowPatches_Comp.slang.
                struct Parameters {
                    SPointer mRecords{};
                    SPointer mBounds{};
                    SPointer mGrids{};
                    SPointer mCounters{};
                    SPointer mAllPatches{};
                    SPointer mShadows{};
                    SPointer mCascades{};
                    SPointer mPatches{};
                    SPointer mArguments{};
                    core::u32 mTerrain{};
                    core::u32 mTerrainCount{};
                    core::u32 mCascadeCount{};
                    core::u32 mPatchCount{};
                } parameters{
                    .mRecords = context.GetAddress( info.mLodRecords ),
                    .mBounds = context.GetAddress( info.mNodeBounds ),
                    .mGrids = context.GetAddress( info.mGrids ),
                    .mCounters = context.GetAddress( info.mLodCounters ),
                    .mAllPatches = context.GetAddress( info.mAllPatches ),
                    .mShadows = context.GetAddress( blackboard.Get<ShadowMapInfo>().mRecordsBuffer ),
                    .mCascades = context.GetAddress( info.mShadowCascades ),
                    .mPatches = context.GetAddress( info.mShadowPatches ),
                    .mArguments = context.GetAddress( info.mShadowArguments ),
                    .mTerrainCount = core::as<core::u32>( mTerrains.size() ),
                    .mCascadeCount = core::as<core::u32>( mShadowCascades.size() ),
                    .mPatchCount = mPatchCount,
                };

                context.Bind( selectPipeline );

                for ( const auto &terrain: mTerrains ) {
                    context.SetParameters( parameters );
                    context.Dispatch( ( terrain.mPatchCapacity + kTerrainLodGroupSize - 1 ) / kTerrainLodGroupSize, 1, 1 );
                    ++parameters.mTerrain;
                }
            } ) );

        // A mountain between the sun and a cascade's near plane still shades it.
        const auto drawPipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Terrain_Shadows" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( true )
            .SetDepthClamp( true )
            .SetDepthFormat( rhi::Format::eD32 )
            .PushShader( "TerrainShadow_Vert.slang", FGStageType::eVertex )
            .PushShader( "TerrainShadow_Frag.slang", FGStageType::ePixel ) ) };

        auto task{ FGTask::Raster( "Terrain_Shadows" ) };
        DeclareGroundReads( graph, task );
        task.Reads( FGPipelineStage::eVertexShader, info.mShadowPatches )
            .Reads( FGPipelineStage::eVertexShader, shadows.mRecordsBuffer )
            .Reads( FGPipelineStage::eVertexShader, camera )
            .IndirectArguments( info.mShadowArguments );

        for ( const auto &cascades: shadows.mDirectional ) {
            for ( core::u32 face{}; face < shadows.mDirectionalCascadeCount; ++face ) {
                task.DepthAttachment( cascades[face] );
            }
        }

        graph.AddTask( task.RunsWhen( [this] { return CastsShadows(); } )
            .Executes( [this, camera, drawPipeline]( RasterContext &context, core::Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<TerrainModuleInfo>() };
                const auto &shadows{ blackboard.Get<ShadowMapInfo>() };
                const auto size{ shadows.mDirectionalSize };

                for ( core::u32 cascade{}; cascade < mShadowCascades.size(); ++cascade ) {
                    const auto record{ mShadowCascades[cascade].x };
                    const auto face{ mShadowCascades[cascade].y };
                    const auto sun{ eastl::find( shadows.mDirectionalRecords.begin(), shadows.mDirectionalRecords.end(), record ) - shadows.mDirectionalRecords.begin() };

                    context.BeginRender( RenderBeginDescription{}
                        .SetRenderArea( rhi::Rect{ core::as<core::i32>( size ), core::as<core::i32>( size ) } )
                        .AddDepthTarget( shadows.mDirectional[sun][face], rhi::LoadOp::eLoad ) );
                    context.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect(
                        rhi::Viewport( core::as<core::f32>( size ), core::as<core::f32>( size ) ) ) );
                    context.Bind( drawPipeline );

                    // The auxiliary pointer and the actor's place name the cascade ( TerrainShadow_Vert ).
                    TerrainParameters parameters{
                        .mGrids = context.GetAddress( info.mGrids ),
                        .mCamera = context.GetAddress( camera ),
                        .mElevationColors = context.GetAddress( shadows.mRecordsBuffer ),
                        .mActor = record | ( face << 16 ),
                    };

                    for ( core::u32 index{}; index < mTerrains.size(); ++index ) {
                        parameters.mTerrain = index;
                        parameters.mSurface = context.GetAddress( info.mSurfaces ) + index * sizeof( TerrainSurfaceData );
                        parameters.mPatches = context.GetAddress( info.mShadowPatches ) +
                            ( core::usize{ cascade } * mPatchCount + mTerrains[index].mPatchOffset ) * sizeof( core::uint2 );
                        context.SetParameters( parameters );
                        context.DrawIndirect( DrawIndirectState{}
                            .SetBuffer( info.mShadowArguments )
                            .SetDrawCount( 1 )
                            .SetFirstDraw( cascade * core::as<core::u32>( mTerrains.size() ) + index ) );
                    }

                    context.EndRender();
                }
            } ) );
    }

    // The selected patches with positions only, as the depth pass and the actor masks draw them.
    auto TerrainModule::DrawPatches( RasterContext &ctx, core::Blackboard &b, const ActorMask *mask ) const -> void {
        const auto &data{ b.Get<TerrainModuleInfo>() };
        TerrainParameters parameters{
            .mGrids = ctx.GetAddress( data.mGrids ),
            .mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData ),
        };

        for ( core::u32 index{}; index < mTerrains.size(); ++index ) {
            const auto &terrain{ mTerrains[index] };
            parameters.mActor = mask ? mask->mGetValue( terrain.mEntity ) : 0u;

            if ( mask && parameters.mActor == 0 ) {
                continue;
            }

            parameters.mTerrain = index;
            parameters.mSurface = ctx.GetAddress( data.mSurfaces ) + index * sizeof( TerrainSurfaceData );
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
        task.Reads( FGPipelineStage::eVertexShader, data.mGrids )
            .Reads( FGPipelineStage::eVertexShader, data.mHeights )
            .Reads( data.mGrids )
            .Reads( data.mHoles )
            .Reads( FGPipelineStage::eVertexShader, data.mPatches )
            .IndirectArguments( data.mPatchArguments )
            .Reads( FGPipelineStage::eVertexShader, data.mSurfaces )
            .Reads( FGPipelineStage::eVertexShader, data.mPaintWeights )
            .Reads( data.mSurfaces )
            .Reads( FGPipelineStage::eVertexShader, graph.GetData<CameraModuleInfo>().mCameraData );
    }

    auto TerrainModule::DrawActors( RasterContext &context, core::Blackboard &blackboard, const ActorMask &mask ) const -> void {
        if ( mScene ) {
            DrawPatches( context, blackboard, &mask );
        }
    }
}// namespace mikoto::renderer
