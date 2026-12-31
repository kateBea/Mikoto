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

#include <Core/Profiler.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/DecalModule.hh>
#include <Renderer/ForwardRenderer/Passes/WeatherModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/ForwardRenderer/Passes/OpenPbrTablesModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/SurfaceModule.hh>
#include <Renderer/Rhi/Utility.hh>

namespace mikoto::renderer {
    using namespace mikoto::core;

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

        graph.RegisterReadback( [this]( Blackboard &blackboard, const FGResourceManager &manager ) {
            if ( const auto *count{ static_cast<const u32 *>( manager.GetBufferMappedAddress( mLayerCountReadback ) ) } ) {
                mStatistics = { .mLayeredPixels = *count, .mLayerCapacity = blackboard.Get<SurfaceModuleInfo>().mLayerCapacity };
            }
        }, true );
    }

    auto SurfaceModule::RegisterStage( FrameGraph &graph, const cstr name, const cstr shader, const u32 list ) -> void {
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( name )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( shader, FGStageType::eCompute ) ) };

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
}
