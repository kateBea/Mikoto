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

#include <Assets/Impostor.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/AirModule.hh>
#include <Renderer/ForwardRenderer/Passes/WeatherModule.hh>
#include <Renderer/ForwardRenderer/Passes/AmbientLightModule.hh>
#include <Renderer/ForwardRenderer/Passes/AtmosphereModule.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/CloudsModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/ForwardRenderer/Passes/ImpostorModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/ShadowMappingModule.hh>
#include <Renderer/ForwardRenderer/Passes/SurfaceModule.hh>

#include <Scene/World.hh>
#include <Scene/WorldPartition.hh>

namespace mikoto::renderer {
    using namespace mikoto::core;


    // Mirrors ImpostorRecord in base/ImpostorCard_Helpers.slang.
    struct ImpostorRecord {
        u32 mColor{};
        u32 mSurface{};
        u32 mGrid{};
        u32 mUpperHalfOnly{};
        u64 mRows{};
        u32 mViewResolution{};
        f32 mRoughness{};
    };

    ImpostorModule::ImpostorModule( rhi::RenderResolution resolution )
        : mResolution{ resolution } {
    }

    auto ImpostorModule::SetScene( const scene::World *scene ) -> void {
        mScene = scene;
    }

    auto ImpostorModule::SetGeometryManager( const GeometryModule &geometry ) -> void {
        mGeometry = MKT_ADDRESSOF( geometry );
    }

    auto ImpostorModule::SetCamera( const scene::Camera *camera ) -> void {
        mFarGroves = nullptr;
        mFarView.mEntries.clear();

        if ( !mScene || !camera || !mScene->GetPartition().IsBuilt() ) {
            return;
        }

        mFarGroves = MKT_ADDRESSOF( mScene->GetRenderState()->GetExtension<FarGroveWorld>() );
        mFarGroves->Update( *mScene );
        mFarGroves->Choose( *mScene, *camera, as<f32>( rhi::InferDimensions( mResolution ).second ), mFarView );
    }

    auto ImpostorModule::HasSceneCards() const -> bool {
        return mScene && mGeometry && !mGeometry->GetImpostors().empty();
    }

    auto ImpostorModule::HasCards() const -> bool {
        return HasSceneCards() || !mFarView.mEntries.empty();
    }

    auto ImpostorModule::RegisterResources( FrameGraph &graph ) -> void {
        mUploadedRows.clear();
        mUploadedFarCards = 0;

        const auto createBuffer{ [&]( const cstr name, const usize bytes, const rhi::BufferUsageFlags usage = {} ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetSizeBytes( bytes )
                .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest | usage )
                .SetHeapType( rhi::HeapType::eDeviceLocal ) );
        } };

        mRecords = createBuffer( "Impostor_Records", sizeof( ImpostorRecord ) );
        mRows = createBuffer( "Impostor_Rows", sizeof( u64 ) );
        mFarCards = createBuffer( "Impostor_FarCards", sizeof( FarCardRecord ) );
        mFarOrigins = createBuffer( "Impostor_FarOrigins", sizeof( float4 ) );
        mFarEntries = createBuffer( "Impostor_FarEntries", kGeometryImpostorHeaderBytes, rhi::BufferUsageFlagsBits::IndirectDraw );

        // The pixel shader names its mip; filtering between two of them needs a sampler that has them.
        static constexpr f32 kMips{ 16.0f };
        mSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Impostor_Sampler" )
            .SetMipLevels( kMips )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eClampToEdge ) );

        graph.AddTask( FGTask::Transfer( "Impostor_Upload" )
            .CopyDestination( mRecords )
            .CopyDestination( mRows )
            .CopyDestination( mFarCards )
            .CopyDestination( mFarOrigins )
            .CopyDestination( mFarEntries )
            .RunsWhen( [this] { return HasCards(); } )
            .Executes( [this]( TransferContext &context ) {
                Upload( context );
                UploadFarCards( context );
            } ) );
    }

    auto ImpostorModule::DeclareCardReads( FrameGraph &graph, FGTask &task ) const -> void {
        const auto &scene{ graph.GetData<GeometrySceneInfo>() };
        const auto camera{ graph.GetData<CameraModuleInfo>().mCameraData };
        const auto cards{ graph.GetData<GeometryViewInfo>().mImpostors };

        UseGeometryScene( task, scene, FGPipelineStage::eVertexShader );
        UseGeometryScene( task, scene, FGPipelineStage::ePixelShader );

        for ( const auto buffer: { mRecords, mRows, camera, cards, mFarCards, mFarOrigins, mFarEntries } ) {
            task.Reads( FGPipelineStage::eVertexShader, buffer );
        }

        task.IndirectArguments( cards )
            .IndirectArguments( mFarEntries )
            .Reads( mRecords )
            .Reads( mFarCards )
            .Reads( mFarOrigins )
            .Reads( camera );
    }

    auto ImpostorModule::DrawCards( RasterContext &context, const Blackboard &blackboard, ImpostorDrawParameters parameters ) const -> void {
        if ( HasSceneCards() ) {
            const auto cards{ blackboard.Get<GeometryViewInfo>().mImpostors };
            parameters.mEntries = context.GetAddress( cards );
            context.SetParameters( parameters );
            context.DrawIndirect( DrawIndirectState{}.SetBuffer( cards ).SetDrawCount( 1 ) );
        }

        if ( !mFarView.mEntries.empty() ) {
            parameters.mEntries = context.GetAddress( mFarEntries );
            parameters.mFarCards = context.GetAddress( mFarCards );
            parameters.mFarOrigins = context.GetAddress( mFarOrigins );
            parameters.mFarFirstPicture = as<u32>( mGeometry->GetImpostors().size() );
            context.SetParameters( parameters );
            context.DrawIndirect( DrawIndirectState{}.SetBuffer( mFarEntries ).SetDrawCount( 1 ) );
        }
    }

    auto ImpostorModule::RegisterSurface( FrameGraph &graph ) -> void {
        RegisterResources( graph );

        auto description{ FGPipelineDescription{}
            .SetName( "Impostor_Surface" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( true )
            .SetDepthFormat( rhi::Format::eD32 )
            .SetBlendEnable( false )
            .PushShader( "ImpostorCard_Vert.slang", FGStageType::eVertex )
            .PushShader( "ImpostorSurface_Frag.slang", FGStageType::ePixel ) };
        AddSurfaceFormats( description );

        // No lines of a toon model behind the card, and no mesh in the visibility buffer.
        description.AddColorFormat( rhi::Format::eRGBA8_UNORM )
            .AddColorFormat( rhi::Format::eRG32_UINT );
        const auto pipeline{ graph.Create( description ) };

        const auto &prepass{ graph.GetData<PrepassModuleInfo>() };
        const auto &surface{ graph.GetData<SurfaceModuleInfo>() };

        auto task{ FGTask::Raster( "Impostor_Surface" ) };
        DeclareCardReads( graph, task );
        ReadWeather( task, graph );
        DrawIntoSurface( task, graph );

        graph.AddTask( task
            .ColorAttachment( prepass.mGBufferContourTarget )
            .ColorAttachment( prepass.mVisibilityTarget )
            .DepthAttachment( prepass.mPrepassDepthTarget )
            .Writes( FGPipelineStage::ePixelShader, surface.mLayers )
            .Writes( FGPipelineStage::ePixelShader, surface.mLayerCount )
            .RunsWhen( [this] { return HasCards(); } )
            .Executes( [this, pipeline]( RasterContext &context, Blackboard &blackboard ) {
                const auto &prepass{ blackboard.Get<PrepassModuleInfo>() };
                const auto &surface{ blackboard.Get<SurfaceModuleInfo>() };
                const auto [width, height]{ rhi::InferDimensions( mResolution ) };

                auto targets{ RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ as<i32>( width ), as<i32>( height ) } )
                    .AddDepthTarget( prepass.mPrepassDepthTarget, rhi::LoadOp::eLoad ) };
                AddSurfaceTargets( targets, blackboard );
                targets.AddRenderTarget( prepass.mGBufferContourTarget, rhi::Color{}, rhi::LoadOp::eLoad )
                    .AddRenderTarget( prepass.mVisibilityTarget, rhi::Color{}, rhi::LoadOp::eLoad );

                context.BeginRender( targets );
                context.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport{ as<f32>( width ), as<f32>( height ) } ) );
                context.Bind( pipeline );
                DrawCards( context, blackboard, ImpostorDrawParameters{
                    .mScene = context.GetAddress( blackboard.Get<GeometrySceneInfo>().mSceneBuffer ),
                    .mRecords = context.GetAddress( mRecords ),
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mSampler = context.GetSampler( mSampler ),
                    .mLayerCapacity = surface.mLayerCapacity,
                    .mLayers = context.GetAddress( surface.mLayers ),
                    .mLayerCount = context.GetAddress( surface.mLayerCount ),
                } );
                context.EndRender();
            } ) );
    }

    auto ImpostorModule::RegisterPasses( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        RegisterResources( graph );

        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Impostor_Cards" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( true )
            .SetDepthFormat( rhi::Format::eD32 )
            .SetBlendEnable( false )
            .AddColorFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .PushShader( "ImpostorCard_Vert.slang", FGStageType::eVertex )
            .PushShader( "ImpostorCard_Frag.slang", FGStageType::ePixel ) ) };

        const auto &shading{ graph.GetData<GeomShadingModuleInfo>() };
        const auto &shadows{ graph.GetData<ShadowMapInfo>() };

        auto task{ FGTask::Raster( "Impostor_Cards" ) };
        DeclareCardReads( graph, task );
        ReadWeather( task, graph );

        task.Reads( shading.mIrradianceCubeRT );
        ReadShadowMaps( task, shadows );
        ReadLights( task, graph );
        ReadAmbientLight( task, graph );


        ReadAirShadow( task, graph );

        if ( const auto *atmosphere{ graph.TryGetData<AtmosphereModuleInfo>() } ) {
            task.Reads( atmosphere->mParameters )
                .Reads( atmosphere->mTransmittance );
        }

        graph.AddTask( task
            .DepthAttachment( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget )
            .ColorAttachment( shading.mColorImage )
            .RunsWhen( [this] { return HasCards(); } )
            .Executes( [this, pipeline]( RasterContext &context, Blackboard &blackboard ) {
                const auto &shading{ blackboard.Get<GeomShadingModuleInfo>() };
                const auto &shadows{ blackboard.Get<ShadowMapInfo>() };
                const auto [width, height]{ rhi::InferDimensions( mResolution ) };

                ImpostorDrawParameters parameters{
                    .mScene = context.GetAddress( blackboard.Get<GeometrySceneInfo>().mSceneBuffer ),
                    .mRecords = context.GetAddress( mRecords ),
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mSampler = context.GetSampler( mSampler ),
                    .mShadowCount = shadows.mRecordCount,
                    .mShadows = context.GetAddress( shadows.mRecordsBuffer ),
                };

                // As the terrain takes it ( TerrainModule::UploadSurfaces ).
                const auto source{ mScene->GetEnvironmentLightingSource() };

                if ( source == scene::EnvironmentLightingSource::eAtmosphere ||
                     ( source == scene::EnvironmentLightingSource::eEnvironmentMap && mScene->GetEnvironmentMaterial() ) ) {
                    parameters.mIrradiance = context.GetSRV( shading.mIrradianceCubeRT );
                    parameters.mIrradianceSampler = context.GetSampler( shading.mSkyboxCubeSampler );
                    parameters.mAmbient = mScene->GetEnvironmentIntensity();
                }

                context.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ as<i32>( width ), as<i32>( height ) } )
                    .AddRenderTarget( shading.mColorImage, rhi::Color{}, rhi::LoadOp::eLoad )
                    .AddDepthTarget( blackboard.Get<PrepassModuleInfo>().mPrepassDepthTarget, rhi::LoadOp::eLoad ) );
                context.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport{ as<f32>( width ), as<f32>( height ) } ) );
                context.Bind( pipeline );
                DrawCards( context, blackboard, parameters );
                context.EndRender();
            } ) );
    }

    // Records every frame, since descriptors may move; rows only when other pictures came.
    auto ImpostorModule::Upload( TransferContext &context ) -> void {
        const auto scene{ mGeometry->GetImpostors() };
        eastl::vector<asset::ImpostorHandle> impostors{ scene.begin(), scene.end() };

        if ( mFarGroves ) {
            const auto &distant{ mFarGroves->GetPictures() };
            impostors.insert( impostors.end(), distant.begin(), distant.end() );
        }

        eastl::vector<const void *> pictures{};
        usize rowBytes{};

        for ( const auto &impostor: impostors ) {
            pictures.push_back( impostor.GetPtr() );
            rowBytes += impostor ? impostor->GetRows().size() * sizeof( u64 ) : 0;
        }

        context.EnsureBufferCapacity( mRecords, impostors.size() * sizeof( ImpostorRecord ) );

        if ( context.EnsureBufferCapacity( mRows, rowBytes ) || pictures != mUploadedRows ) {
            usize offset{};

            for ( const auto &impostor: impostors ) {
                if ( !impostor ) {
                    continue;
                }

                const auto &rows{ impostor->GetRows() };
                context.Upload( mRows, offset, rows.data(), rows.size() * sizeof( u64 ) );
                offset += rows.size() * sizeof( u64 );
            }

            mUploadedRows = eastl::move( pictures );
        }

        eastl::vector<ImpostorRecord> records{};
        u64 rows{ context.GetAddress( mRows ) };

        for ( const auto &impostor: impostors ) {
            // The picture of a grove that has gone; nobody names it.
            if ( !impostor ) {
                records.push_back( {} );
                continue;
            }

            const auto &description{ impostor->GetDescription() };
            records.push_back( ImpostorRecord{
                .mColor = context.GetExternalSRV( impostor->GetColor() ),
                .mSurface = context.GetExternalSRV( impostor->GetSurface() ),
                .mGrid = description.mGrid,
                .mUpperHalfOnly = description.mUpperHalfOnly ? 1u : 0u,
                .mRows = rows,
                .mViewResolution = description.mViewResolution,
                .mRoughness = impostor->GetRoughness(),
            } );
            rows += impostor->GetRows().size() * sizeof( u64 );
        }

        context.Upload( mRecords, 0, records.data(), records.size() * sizeof( ImpostorRecord ) );
    }

    auto ImpostorModule::UploadFarCards( TransferContext &context ) -> void {
        if ( mFarView.mEntries.empty() ) {
            return;
        }

        const auto &cards{ mFarGroves->GetCards() };
        const auto cardBytes{ cards.size() * sizeof( FarCardRecord ) };

        if ( context.EnsureBufferCapacity( mFarCards, cardBytes ) || mUploadedFarCards != mFarGroves->GetRevision() ) {
            context.Upload( mFarCards, 0, cards.data(), cardBytes );
            mUploadedFarCards = mFarGroves->GetRevision();
        }

        const auto &[entries, origins]{ mFarView };
        context.EnsureBufferCapacity( mFarOrigins, origins.size() * sizeof( float4 ) );
        context.Upload( mFarOrigins, 0, origins.data(), origins.size() * sizeof( float4 ) );

        const eastl::array<u32, 4> header{ kImpostorCardVertices, as<u32>( entries.size() ), 0, 0 };
        static_assert( sizeof( header ) == kGeometryImpostorHeaderBytes );
        context.EnsureBufferCapacity( mFarEntries, sizeof( header ) + entries.size() * sizeof( u32 ) );
        context.Upload( mFarEntries, 0, header.data(), sizeof( header ) );
        context.Upload( mFarEntries, sizeof( header ), entries.data(), entries.size() * sizeof( u32 ) );
    }
}
