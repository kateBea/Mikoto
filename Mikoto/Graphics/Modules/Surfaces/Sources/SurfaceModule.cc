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
#include <EASTL/array.h>
#include <EASTL/fixed_vector.h>

#include <Core/Blackboard.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <FrameGraph/CommandContext.hh>

#include <Graphics/Core/RenderSystem.hh>
#include <Graphics/Forward/ViewFrame.hh>
#include <Graphics/Modules/Atmosphere/WeatherModule.hh>
#include <Graphics/Modules/Geometry/GeometryModule.hh>
#include <Graphics/Modules/Geometry/PrepassModule.hh>
#include <Graphics/Modules/PostProcessing/CameraModule.hh>
#include <Graphics/Modules/Surfaces/DecalModule.hh>
#include <Graphics/Modules/Surfaces/GeometryShadingModule.hh>
#include <Graphics/Modules/Surfaces/SurfaceModule.hh>

#include <Logging/Logger.hh>

#include <Memory/BufferSpan.hh>

#include <Rhi/Utility.hh>

namespace mikoto::graphics {

    using namespace mikoto::core;
    using namespace core;
    using namespace rhi;

    // =================================================
    // Tables of OpenPBR
    // =================================================

    // OpenPbrTables_Comp.slang's group: 4 x 4 x 4 covers a 32-entry table in whole groups.
    static constexpr u32 kGroupSize{ 4 };

    // Names in material::OpenPbrTable order.
    static constexpr cstr kTableNames[material::kOpenPbrTableCount]{
        "OpenPbr_IdealDielectricEnergyComplement",
        "OpenPbr_IdealDielectricAverageEnergyComplement",
        "OpenPbr_IdealDielectricReflectionRatio",
        "OpenPbr_OpaqueDielectricEnergyComplement",
        "OpenPbr_OpaqueDielectricAverageEnergyComplement",
        "OpenPbr_IdealMetalEnergyComplement",
        "OpenPbr_IdealMetalAverageEnergyComplement",
        "OpenPbr_FuzzLtc",
    };

    auto OpenPbrTablesModule::RegisterPasses( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        if ( graph.Exists<OpenPbrTablesInfo>() ) {
            return;
        }

        material::OpenPbrTables tables{};

        try {
            tables = material::LoadOpenPbrTables();
        } catch ( const std::exception &error ) {
            MKT_CORE_LOGGER_ERROR( "OpenPBR tables: {}", error.what() );
            return;
        }

        auto &info{ graph.GetOrCreate<OpenPbrTablesInfo>() };

        info.mSource = graph.Create( FGBufferDescription{}
            .SetName( "OpenPbr_TableSource" )
            .SetSizeBytes( tables.mValues.size() * sizeof( f32 ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured )
            .SetInitialData( memory::BufferSpanHandle::New( tables.mValues.data(), tables.mValues.size() * sizeof( f32 ) ) ) );

        for ( u32 table{}; table < material::kOpenPbrTableCount; ++table ) {
            const auto &shape{ tables.mShapes[table] };
            const bool volume{ shape.mDepth > 1 };

            info.mTables[table] = graph.Create( FGTextureDescription{}
                .SetName( kTableNames[table] )
                .SetWidth( shape.mWidth )
                .SetHeight( shape.mHeight )
                .SetDepth( shape.mDepth )
                .SetDimensions( volume ? rhi::TextureDimension::eTexture3D : rhi::TextureDimension::eTexture2D )
                .SetFormat( shape.mChannels > 1 ? rhi::Format::eRGBA32_FLOAT : rhi::Format::eR32_FLOAT )
                .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess ) );
        }

        info.mSampler = graph.Create( FGSamplerDescription{}
            .SetName( "OpenPbr_TableSampler" )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eClampToEdge ) );

        info.mPipeline = graph.CreateCompute( "OpenPbr_TablesPipeline", "OpenPbrTables_Comp.slang" );

        auto task{ FGTask::Compute( "OpenPbr_UnpackTables", kPassGroup ) };
        task.Reads( info.mSource );

        for ( const auto table: info.mTables ) {
            task.Writes( table );
        }

        // Nothing reads the tables until the OpenPBR shading paths arrive: keep the pass alive so
        // they are on the GPU, and checked, from the start.
        task.KeepAlive().RunsOnce().Executes( [shapes = tables.mShapes]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &data{ blackboard.Get<OpenPbrTablesInfo>() };

                // Mirrors OpenPbrTables_Comp.slang's Parameters.
                struct Parameters {
                    u32 mSource{};
                    u32 mOffset{};
                    u32 mChannels{};
                    u32 mOutput{};
                    uint3 mSize{};
                    u32 mVolume{};
                };

                context.Bind( data.mPipeline );

                for ( u32 table{}; table < material::kOpenPbrTableCount; ++table ) {
                    const auto &shape{ shapes[table] };
                    const uint3 size{ shape.mWidth, shape.mHeight, shape.mDepth };

                    context.SetParameters( Parameters{
                        .mSource = context.GetSRV( data.mSource ),
                        .mOffset = static_cast<u32>( shape.mOffset ),
                        .mChannels = shape.mChannels,
                        .mOutput = context.GetUAV( data.mTables[table] ),
                        .mSize = size,
                        .mVolume = shape.mDepth > 1 ? 1u : 0u,
                    } );

                    const auto groups{ ( size + uint3{ kGroupSize - 1 } ) / uint3{ kGroupSize } };
                    context.Dispatch( groups.x, groups.y, groups.z );
                }
            } );

        graph.AddTask( eastl::move( task ) );
    }

    // =================================================
    // Colors as wavelengths
    // =================================================

    static constexpr core::cstr kSpectrumTablePass{ "Spectrum_BuildRgbToSpectrumTable" };

    // RgbToSpectrumTable_Comp's group size: one thread per table column ( x, y ), one group layer per table.
    static constexpr core::u32 kSpectrumTableGroupSize{ 8 };

    auto SpectrumModule::RegisterPasses( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        if ( graph.Exists<SpectrumModuleInfo>() ) {
            return;
        }

        auto &info{ graph.GetOrCreate<SpectrumModuleInfo>() };
        info.mTable = graph.Create( FGBufferDescription{}
            .SetName( "Spectrum_RgbToSpectrumTable" )
            .SetSizeBytes( kRgbToSpectrumTableBytes )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured ) );
        info.mPipeline = graph.CreateCompute( "Spectrum_RgbToSpectrumPipeline", "RgbToSpectrumTable_Comp.slang" );

        graph.AddTask( FGTask::Compute( kSpectrumTablePass, kPassGroup )
            .Writes( info.mTable )
            .RunsOnce()
            .Executes( []( ComputeContext &context, core::Blackboard &blackboard ) {
                const auto &data{ blackboard.Get<SpectrumModuleInfo>() };
                struct Parameters {
                    core::u64 mTable{};
                } parameters{
                    .mTable = context.GetAddress( data.mTable ),
                };
                context.Bind( data.mPipeline );
                context.SetParameters( parameters );
                context.Dispatch( kRgbToSpectrumResolution / kSpectrumTableGroupSize,
                    kRgbToSpectrumResolution / kSpectrumTableGroupSize, kRgbToSpectrumTables );
            } ) );

        // The table is constant: every consumer declares a read of the one result.
    }

    // =================================================
    // Tiles by kind of surface
    // =================================================

    static constexpr usize kUsualListCount{ 4 };

    // The arguments of one list's indirect dispatch: groups along each axis.
    static constexpr usize kArgumentBytes{ 3 * sizeof( u32 ) };

    auto SurfaceTiles::CreateResources( FrameGraph &graph, const eastl::string_view name, const u32 listCount, const uint2 viewSize ) -> void {
        mListCount = listCount;
        mTileCount = ( viewSize + kTileSize - 1u ) / kTileSize;

        // How many tiles each list holds, then the lists, each with room for the whole view.
        const usize words{ usize{ listCount } * ( 1 + usize{ mTileCount.x } * mTileCount.y ) };
        mTiles = graph.Create( FGBufferDescription{}
            .SetName( string::Format( "{}_Tiles", name ) )
            .SetSizeBytes( words * sizeof( u32 ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );
        mArguments = graph.Create( FGBufferDescription{}
            .SetName( string::Format( "{}_TileArguments", name ) )
            .SetSizeBytes( listCount * kArgumentBytes )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::IndirectDraw | rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );
    }

    auto SurfaceTiles::DeclareReset( FGTask &task ) const -> void {
        task.CopyDestination( mTiles )
            .CopyDestination( mArguments );
    }

    auto SurfaceTiles::Reset( TransferContext &context ) const -> void {
        const eastl::fixed_vector<u32, kUsualListCount> counts( mListCount, 0u );
        const eastl::fixed_vector<uint3, kUsualListCount> arguments( mListCount, uint3{ 0, 1, 1 } );

        context.Upload( mTiles, 0, counts.data(), counts.size() * sizeof( u32 ) );
        context.Upload( mArguments, 0, arguments.data(), arguments.size() * kArgumentBytes );
    }

    auto SurfaceTiles::DeclareSort( FGTask &task ) const -> void {
        task.Writes( mTiles )
            .Writes( mArguments );
    }

    auto SurfaceTiles::GetSortLists( ComputeContext &context ) const -> Lists {
        Lists lists{ GetLists( context ) };
        lists.mArguments = context.GetAddress( mArguments );

        return lists;
    }

    auto SurfaceTiles::DispatchSort( ComputeContext &context ) const -> void {
        context.Dispatch( mTileCount.x, mTileCount.y, 1 );
    }

    auto SurfaceTiles::DeclareDispatch( FGTask &task ) const -> void {
        task.Reads( mTiles )
            .IndirectArguments( mArguments );
    }

    auto SurfaceTiles::GetLists( ComputeContext &context ) const -> Lists {
        return Lists{
            .mTiles = context.GetAddress( mTiles ),
            .mListCount = mListCount,
            .mCapacity = mTileCount.x * mTileCount.y,
        };
    }

    auto SurfaceTiles::Dispatch( ComputeContext &context, const u32 list ) const -> void {
        context.DispatchIndirect( mArguments, list * kArgumentBytes );
    }

    // =================================================
    // What surfaces store
    // =================================================

    // The lists of tiles, as in base/SurfaceMaterials.slang.
    static constexpr u32 kPlainMaterials{ 0 };
    static constexpr u32 kGraphMaterials{ 1 };
    static constexpr u32 kMaterialKindCount{ 2 };

    // The pass that sorts belongs to no list.
    static constexpr u32 kEveryTile{ ~0u };

    static constexpr u32 kNoTexture{ ~0u };

    // PackedSurfaceLayers in base/DeferredSurface.slang.
    static constexpr usize kLayerBytes{ 64 };
    static constexpr u32 kInitialLayerCapacity{ 65536 };

    auto IsDeferred( const FrameGraph &graph ) -> bool {
        const auto *surface{ graph.TryGetData<SurfaceModuleInfo>() };

        return surface && surface->mSurface.mHandle != 0;
    }

    auto DrawIntoSurface( FGTask &task, const FrameGraph &graph ) -> void {
        const auto &prepass{ graph.GetData<PrepassModuleInfo>() };

        task.ColorAttachment( graph.GetData<SurfaceModuleInfo>().mSurface )
            .ColorAttachment( prepass.mGBufferDistanceTarget )
            .ColorAttachment( prepass.mGBufferNormalTarget )
            .ColorAttachment( prepass.mGBufferColorTarget )
            .ColorAttachment( prepass.mGBufferEmissiveTarget );
    }

    auto AddSurfaceTargets( RenderBeginDescription &description, const Blackboard &blackboard ) -> void {
        const auto &prepass{ blackboard.Get<PrepassModuleInfo>() };

        for ( const auto target: { blackboard.Get<SurfaceModuleInfo>().mSurface, prepass.mGBufferDistanceTarget, prepass.mGBufferNormalTarget,
                  prepass.mGBufferColorTarget, prepass.mGBufferEmissiveTarget } ) {
            description.AddRenderTarget( target, rhi::Color{}, rhi::LoadOp::eLoad );
        }
    }

    auto AddSurfaceFormats( FGPipelineDescription &pipeline ) -> void {
        pipeline.AddColorFormat( rhi::Format::eRGBA32_UINT )
            .AddColorFormat( rhi::Format::eR32_FLOAT )
            .AddColorFormat( rhi::Format::eRGBA8_UNORM )
            .AddColorFormat( rhi::Format::eRGBA8_UNORM )
            .AddColorFormat( rhi::Format::eRGBA16_FLOAT );
    }

    SurfaceModule::SurfaceModule( const rhi::RenderResolution resolution )
        : mResolution{ resolution } {
    }

    auto SurfaceModule::RegisterPasses( FrameGraph &graph, const bool isDeferred ) -> void {
        MKT_BEGIN_PROFILER();
        const auto size{ rhi::GetRenderDimensions( mResolution ) };
        auto &info{ graph.GetOrCreate<SurfaceModuleInfo>() };

        mTiles.CreateResources( graph, "Surface", kMaterialKindCount, size );
        mStatistics = {};
        info = {};

        if ( isDeferred ) {
            info.mLayerCapacity = kInitialLayerCapacity;
            info.mSurface = graph.Create( FGTextureDescription{}
                .SetName( "Surface" )
                .SetWidth( as<i32>( size.x ) )
                .SetHeight( as<i32>( size.y ) )
                .SetDimensions( rhi::TextureDimension::eTexture2D )
                .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess )
                .SetFormat( rhi::Format::eRGBA32_UINT ) );
            info.mLayers = graph.Create( FGBufferDescription{}
                .SetName( "Surface_Layers" )
                .SetSizeBytes( info.mLayerCapacity * kLayerBytes )
                .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
                .SetHeapType( rhi::HeapType::eDeviceLocal ) );
            info.mLayerCount = graph.Create( FGBufferDescription{}
                .SetName( "Surface_LayerCount" )
                .SetSizeBytes( sizeof( u32 ) )
                .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest | rhi::BufferUsageFlagsBits::CopySource )
                .SetHeapType( rhi::HeapType::eDeviceLocal ) );
        }

        RegisterReset( graph );
        RegisterStage( graph, "Surface_Sort", "SurfaceSort_Comp.slang", kEveryTile );
        RegisterStage( graph, "Surface_Plain", "SurfacePlain_Comp.slang", kPlainMaterials );
        RegisterStage( graph, "Surface_Graph", "SurfaceGraph_Comp.slang", kGraphMaterials );

    }

    auto SurfaceModule::GetStatistics() const -> const SurfaceStatistics & {
        return mStatistics;
    }

    auto SurfaceModule::RegisterReset( FrameGraph &graph ) -> void {
        auto task{ FGTask::Transfer( "Surface_Reset", kPassGroup ) };
        mTiles.DeclareReset( task );

        if ( IsDeferred( graph ) ) {
            const auto &info{ graph.GetData<SurfaceModuleInfo>() };
            task.CopyDestination( info.mLayerCount )
                .CopyDestination( info.mLayers );
        }

        graph.AddTask( task.Executes( [this]( TransferContext &context, Blackboard &blackboard ) {
            auto &info{ blackboard.Get<SurfaceModuleInfo>() };
            mTiles.Reset( context );

            if ( info.mSurface.mHandle == 0 ) {
                return;
            }

            // Room for half more than the last frames asked for, and never more than the view has pixels.
            const auto size{ rhi::GetRenderDimensions( mResolution ) };
            const auto wanted{ mStatistics.mLayeredPixels + mStatistics.mLayeredPixels / 2 };

            if ( mStatistics.mLayeredPixels > info.mLayerCapacity ) {
                info.mLayerCapacity = eastl::max( eastl::min( wanted, size.x * size.y ), info.mLayerCapacity );
            }

            ( void )context.EnsureBufferCapacity( info.mLayers, info.mLayerCapacity * kLayerBytes );
            context.UploadValue( info.mLayerCount, 0, 0u );
        } ) );
    }

    auto SurfaceModule::RegisterStatistics( FrameGraph &graph ) -> void {
        mLayerCountReadback = graph.Create( FGBufferDescription{}
            .SetName( "Surface_LayerCountReadback" )
            .SetSizeBytes( sizeof( u32 ) )
            .SetUsage( rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eReadback ) );

        graph.AddTask( FGTask::Transfer( "Surface_Statistics", kPassGroup )
            .CopySource( graph.GetData<SurfaceModuleInfo>().mLayerCount )
            .CopyDestination( mLayerCountReadback )
            .KeepAlive()
            .Executes( [this]( TransferContext &context, Blackboard &blackboard ) {
                context.CopyBuffer( blackboard.Get<SurfaceModuleInfo>().mLayerCount, mLayerCountReadback );
            } ) );

        graph.RegisterReadback( [this]( Blackboard &blackboard, const FGResources &manager ) {
            if ( const auto *count{ static_cast<const u32 *>( manager.GetBufferMappedAddress( mLayerCountReadback ) ) } ) {
                mStatistics = { .mLayeredPixels = *count, .mLayerCapacity = blackboard.Get<SurfaceModuleInfo>().mLayerCapacity };
            }
        }, true );
    }

    auto SurfaceModule::RegisterStage( FrameGraph &graph, const cstr name, const cstr shader, const u32 list ) -> void {
        const auto pipeline{ graph.CreateCompute( name, shader ) };

        const auto &prepass{ graph.GetData<PrepassModuleInfo>() };
        const auto &scene{ graph.GetData<GeometrySceneInfo>() };
        const bool isSorting{ list == kEveryTile };
        const bool isDeferred{ IsDeferred( graph ) };

        auto task{ FGTask::Compute( name, kPassGroup ) };
        task.Reads( prepass.mVisibilityTarget )
            .Reads( prepass.mPrepassDepthTarget )
            .Reads( graph.GetData<CameraModuleInfo>().mCameraData );
        UseGeometryScene( task, scene, FGPipelineStage::eComputeShader );

        for ( const auto target: { prepass.mGBufferDistanceTarget, prepass.mGBufferNormalTarget, prepass.mGBufferColorTarget,
                  prepass.mGBufferEmissiveTarget, prepass.mGBufferContourTarget } ) {
            task.Writes( target );
        }

        if ( isDeferred ) {
            task.Writes( graph.GetData<SurfaceModuleInfo>().mSurface );
        }

        if ( isSorting ) {
            mTiles.DeclareSort( task );

            if ( prepass.mDepthPrepassColorTarget.mHandle != 0 ) {
                task.Writes( prepass.mDepthPrepassColorTarget );
            }
        }
        else {
            // Each pixel's triangle is fetched again: the scene's tables, and its indices.
            mTiles.DeclareDispatch( task );
            task.Reads( scene.mIndexBuffer );
            ReadDecals( task, graph );
            ReadWeather( task, graph );

            for ( const auto table: graph.GetData<OpenPbrTablesInfo>().mTables ) {
                task.Reads( table );
            }

            if ( isDeferred ) {
                task.Writes( graph.GetData<SurfaceModuleInfo>().mLayers )
                    .Writes( graph.GetData<SurfaceModuleInfo>().mLayerCount );
            }
        }

        graph.AddTask( task.Executes( [this, pipeline, list, isSorting]( ComputeContext &context, Blackboard &blackboard ) {
            const auto &prepass{ blackboard.Get<PrepassModuleInfo>() };
            const auto &scene{ blackboard.Get<GeometrySceneInfo>() };
            const auto &surface{ blackboard.Get<SurfaceModuleInfo>() };
            const bool isDeferred{ surface.mSurface.mHandle != 0 };

            // Matches SurfaceParameters in base/SurfaceMaterials.slang.
            struct Parameters {
                u64 mScene{};
                u64 mCamera{};
                u64 mMaterials{};
                u64 mLayers{};
                u64 mLayerCount{};
                SurfaceTiles::Lists mLists{};
                u32 mLayerCapacity{};
                u32 mVisibility{};
                u32 mDepth{};
                u32 mSurface{ kNoTexture };
                u32 mDistance{};
                u32 mNormal{};
                u32 mColor{};
                u32 mEmissive{};
                u32 mContour{};
                u32 mDepthColor{ kNoTexture };
                u32 mSampler{};
                u32 mPadding{};
            } parameters{
                .mScene = context.GetAddress( scene.mSceneBuffer ),
                .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                .mMaterials = context.GetAddress( scene.mMaterialBuffer ),
                .mLists = isSorting ? mTiles.GetSortLists( context ) : mTiles.GetLists( context ),
                .mLayerCapacity = surface.mLayerCapacity,
                .mVisibility = context.GetSRV( prepass.mVisibilityTarget ),
                .mDepth = context.GetSRV( prepass.mPrepassDepthTarget ),
                .mSurface = isDeferred ? context.GetUAV( surface.mSurface ) : kNoTexture,
                .mDistance = context.GetUAV( prepass.mGBufferDistanceTarget ),
                .mNormal = context.GetUAV( prepass.mGBufferNormalTarget ),
                .mColor = context.GetUAV( prepass.mGBufferColorTarget ),
                .mEmissive = context.GetUAV( prepass.mGBufferEmissiveTarget ),
                .mContour = context.GetUAV( prepass.mGBufferContourTarget ),
                .mSampler = context.GetSampler( scene.mMaterialSampler ),
            };

            if ( isSorting && prepass.mDepthPrepassColorTarget.mHandle != 0 ) {
                parameters.mDepthColor = context.GetUAV( prepass.mDepthPrepassColorTarget );
            }
            else if ( !isSorting && isDeferred ) {
                parameters.mLayers = context.GetAddress( surface.mLayers );
                parameters.mLayerCount = context.GetAddress( surface.mLayerCount );
            }

            context.SetParameters( parameters );
            context.Bind( pipeline );

            if ( isSorting ) {
                mTiles.DispatchSort( context );
            }
            else {
                mTiles.Dispatch( context, list );
            }
        } ) );
    }

    // =================================================
    // Light under the skin
    // =================================================

    // Samples of the disc around each pixel.
    static constexpr u32 kTemporalScatterSamples{ 24 };
    static constexpr u32 kScatterSamples{ 48 };

    // Every subsurface image lives for one frame: lighting fills it, scattering
    // and the composite consume it. All of them alias other per-frame memory.
    static auto CreateSubsurfaceTarget( FrameGraph& graph, cstr name, u32 width, u32 height ) -> FGTextureHandle {
        return graph.CreateTransient( FGTextureDescription{}
            .SetName( name )
            .SetWidth( width )
            .SetHeight( height )
            .SetFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .SetUsage( TextureUsageFlagsBits::RenderTarget | TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::CopySource ) );
    }

    // Fullscreen triangle into one target, shared by scattering and the composite.
    static auto CreateFullscreenPipeline( FrameGraph& graph, cstr name, cstr shader ) -> FGPipelineHandle {
        return graph.Create( FGPipelineDescription{}
            .SetName( name )
            .SetPipelineType( PipelineType::eGraphics )
            .SetTopology( PrimitiveTopology::eTriangleList )
            .SetCullMode( CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .AddColorFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .PushShader( "ThumbnailFullscreen_Vert.slang", FGStageType::eVertex )
            .PushShader( shader, FGStageType::ePixel ) );
    }

    static auto DrawFullscreen( RasterContext& ctx, FGTextureHandle output, FGPipelineHandle pipeline, u32 width, u32 height ) -> void {
        ctx.BeginRender( RenderBeginDescription{}
            .SetRenderArea( Rect{ as<i32>( width ), as<i32>( height ) } )
            .AddRenderTarget( output, Color{ 0, 0, 0, 0 }, LoadOp::eClear ) );
        ctx.SetViewport( ViewportState{}
            .AddViewportAndScissorRect( Viewport{ as<f32>( width ), as<f32>( height ) } ) );

        ctx.Bind( pipeline );
        ctx.Draw( 3 );
        ctx.EndRender();
    }

    auto SubsurfaceScatteringModule::Prepare( const ViewFrame &frame ) -> void {
        mFrameIndex = frame.mIndex;
    }

    auto SubsurfaceScatteringModule::RegisterScatterPass( FrameGraph& graph, RenderResolution resolution, const bool isTemporal ) -> void {
        const auto [renderWidth, renderHeight]{ InferDimensions( resolution ) };
        const u32 width{ as<u32>( renderWidth ) };
        const u32 height{ as<u32>( renderHeight ) };

        auto& info{ graph.GetOrCreate<SubsurfaceScatteringInfo>() };
        const auto output{ CreateSubsurfaceTarget( graph, "Subsurface_Scattered", width, height ) };
        info.mScattered = output;

        const auto pipeline{ CreateFullscreenPipeline( graph, "Subsurface_Scatter", "SubsurfaceScatter_Frag.slang" ) };
        const auto original{ info.mDiffuse };
        const auto metadata{ info.mIdentityDepth };
        const auto materials{ graph.GetData<GeometrySceneInfo>().mMaterialBuffer };
        const auto camera{ graph.GetData<CameraModuleInfo>().mCameraData };

        graph.AddTask( FGTask::Raster( "Subsurface_Scatter", kPassGroup )
            .Reads( original )
            .Reads( metadata )
            .Reads( materials )
            .Reads( camera )
            .ColorAttachment( output )
            .Executes( [=, this]( RasterContext& ctx, Blackboard& ) {
                struct Parameters {
                    SPointer mMaterials;
                    SPointer mCamera;
                    u32 mOriginal;
                    u32 mMetadata;
                    u32 mWidth;
                    u32 mHeight;
                    u32 mSamples;
                    u32 mFrame;
                };

                ctx.SetParameters( Parameters{
                    .mMaterials = ctx.GetAddress( materials ),
                    .mCamera = ctx.GetAddress( camera ),
                    .mOriginal = ctx.GetSRV( original ),
                    .mMetadata = ctx.GetSRV( metadata ),
                    .mWidth = width,
                    .mHeight = height,
                    .mSamples = isTemporal ? kTemporalScatterSamples : kScatterSamples,
                    .mFrame = isTemporal ? as<u32>( mFrameIndex ) : 0u,
                } );
                DrawFullscreen( ctx, output, pipeline, width, height );
            } ) );
    }

    auto SubsurfaceScatteringModule::RegisterCompositePass( FrameGraph& graph, RenderResolution resolution, Multisampling multisampling ) -> void {
        const auto [renderWidth, renderHeight]{ InferDimensions( resolution ) };
        const u32 width{ as<u32>( renderWidth ) };
        const u32 height{ as<u32>( renderHeight ) };

        const auto& info{ graph.GetData<SubsurfaceScatteringInfo>() };
        const auto& shading{ graph.GetData<GeomShadingModuleInfo>() };
        const auto& geometry{ graph.GetData<GeometrySceneInfo>() };

        if ( multisampling != Multisampling::eMsaaX1 ) {
            RegisterMultisampleComposite( graph, width, height, multisampling );
            return;
        }

        const auto original{ info.mDiffuse };
        const auto specular{ info.mSpecular };
        const auto ambient{ info.mAmbient };
        const auto metadata{ info.mIdentityDepth };
        const auto scattered{ info.mScattered };
        const auto materials{ geometry.mMaterialBuffer };
        const auto scene{ shading.mColorImage };
        const auto composite{ CreateSubsurfaceTarget( graph, "Subsurface_Composite", width, height ) };
        graph.GetOrCreate<SubsurfaceScatteringInfo>().mComposite = composite;

        const auto pipeline{ CreateFullscreenPipeline( graph, "Subsurface_Composite", "SubsurfaceComposite_Frag.slang" ) };

        auto task{ FGTask::Raster( "Subsurface_Composite", kPassGroup ) };

        for ( const auto handle: { original, scattered, specular, ambient, metadata, scene } ) {
            task.Reads( handle );
        }

        task.Reads( materials )
            .ColorAttachment( composite );

        graph.AddTask( task.Executes( [=]( RasterContext& ctx, Blackboard& ) {
            struct Parameters {
                SPointer mMaterials;
                u32 mOriginal;
                u32 mFiltered;
                u32 mSpecular;
                u32 mAmbient;
                u32 mScene;
                u32 mMetadata;
            } parameters{
                .mMaterials = ctx.GetAddress( materials ),
                .mOriginal = ctx.GetSRV( original ),
                .mFiltered = ctx.GetSRV( scattered ),
                .mSpecular = ctx.GetSRV( specular ),
                .mAmbient = ctx.GetSRV( ambient ),
                .mScene = ctx.GetSRV( scene ),
                .mMetadata = ctx.GetSRV( metadata ),
            };

            ctx.SetParameters( parameters );
            DrawFullscreen( ctx, composite, pipeline, width, height );
        } ) );
    }

    auto SubsurfaceScatteringModule::RegisterMultisampleComposite( FrameGraph& graph, u32 width, u32 height, Multisampling multisampling ) -> void {
        // Re-rasterize geometry to retain sample coverage and per-sample
        // occlusion. A fullscreen replacement would overwrite background
        // samples along silhouettes. No MSAA texture is sampled as Texture2D.
        const auto& info{ graph.GetData<SubsurfaceScatteringInfo>() };
        const auto& shading{ graph.GetData<GeomShadingModuleInfo>() };
        const auto& geometry{ graph.GetData<GeometrySceneInfo>() };

        const auto original{ info.mDiffuse };
        const auto metadata{ info.mIdentityDepth };
        const auto specular{ info.mSpecular };
        const auto ambient{ info.mAmbient };
        const auto scattered{ info.mScattered };
        const auto raster{ shading.mRasterColorImage };
        const auto depth{ shading.mRasterDepthImage };
        const auto camera{ graph.GetData<CameraModuleInfo>().mCameraData };

        const GeometryPipelines pipelines{ .mVertex = graph.Create( FGPipelineDescription{}
            .SetName( "Subsurface_Composite_MSAA" )
            .SetPipelineType( PipelineType::eGraphics )
            .SetTopology( PrimitiveTopology::eTriangleList )
            .SetCullMode( CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .SetMultisampling( multisampling )
            .SetDepthFormat( Format::eD32 )
            .AddColorFormat( shading.mLightFormat )
            .PushShader( "SubsurfaceCompositeMSAA_Vert.slang", FGStageType::eVertex )
            .PushShader( "SubsurfaceCompositeMSAA_Frag.slang", FGStageType::ePixel ) ) };

        auto task{ FGTask::Raster( "Subsurface_Composite_MSAA", kPassGroup ) };

        for ( const auto handle: { original, scattered, specular, ambient, metadata } ) {
            task.Reads( handle );
        }

        task.Reads( FGPipelineStage::eVertexShader, camera )
            .Reads( geometry.mMaterialBuffer );

        // Vertex path only: the final stream keeps vertex lists for every class.
        UseGeometryDraws( task, geometry, graph.GetData<GeometryViewInfo>(), GeometryStream::eFinal );

        task.DepthAttachment( depth, FGResourceAccess::eRead )
            .ColorAttachment( raster );

        graph.AddTask( task.Executes( [=]( RasterContext& ctx, Blackboard& blackboard ) {
            const auto& data{ blackboard.Get<GeometrySceneInfo>() };
            const auto& view{ blackboard.Get<GeometryViewInfo>() };

            // Matches base/SubsurfaceCompositeMSAA.slang.
            struct Parameters {
                SPointer mScene;
                SPointer mInstances;
                SPointer mCamera;
                SPointer mMaterials;
                u32 mOriginal;
                u32 mFiltered;
                u32 mSpecular;
                u32 mAmbient;
                u32 mMetadata;
                u32 mSampler;
            } parameters{
                .mCamera = ctx.GetAddress( camera ),
                .mMaterials = ctx.GetAddress( data.mMaterialBuffer ),
                .mOriginal = ctx.GetSRV( original ),
                .mFiltered = ctx.GetSRV( scattered ),
                .mSpecular = ctx.GetSRV( specular ),
                .mAmbient = ctx.GetSRV( ambient ),
                .mMetadata = ctx.GetSRV( metadata ),
                .mSampler = ctx.GetSampler( data.mMaterialSampler ),
            };

            ctx.BeginRender( RenderBeginDescription{}
                .SetRenderArea( Rect{ as<i32>( width ), as<i32>( height ) } )
                .AddRenderTarget( raster, Color{ 0, 0, 0, 0 }, LoadOp::eLoad )
                .AddDepthTarget( depth, LoadOp::eLoad ) );
            ctx.SetViewport( ViewportState{}
                .AddViewportAndScissorRect( Viewport{ as<f32>( width ), as<f32>( height ) } ) );

            // Opaque and mask instances; blended surfaces are not diffused.
            const auto addresses{ GetGeometryAddresses( ctx, data, view, GeometryStream::eFinal ) };

            for ( const auto geometryClass: { GeometryClass::eOpaque, GeometryClass::eMask } ) {
                RecordGeometryClass( ctx, data, view, addresses, GeometryStream::eFinal, geometryClass, pipelines, parameters );
            }
            ctx.EndRender();
        } ) );
    }

    auto SubsurfaceScatteringModule::RegisterStorePass( FrameGraph& graph, RenderResolution resolution, Multisampling multisampling ) -> void {
        if ( multisampling != Multisampling::eMsaaX1 ) {
            return;
        }

        const auto [renderWidth, renderHeight]{ InferDimensions( resolution ) };
        const TextureSlice slice{ .mWidth = as<u32>( renderWidth ), .mHeight = as<u32>( renderHeight ) };
        const auto composite{ graph.GetData<SubsurfaceScatteringInfo>().mComposite };
        const auto scene{ graph.GetData<GeomShadingModuleInfo>().mColorImage };

        // Read and write different images during composition; store only afterwards.
        graph.AddTask( FGTask::Transfer( "Subsurface_Store", kPassGroup )
            .CopySource( composite )
            .CopyDestination( scene )
            .Executes( [=]( TransferContext& ctx, Blackboard& ) {
                ctx.CopyTexture( composite, slice, scene, slice );
            } ) );
    }

}// namespace mikoto::graphics
