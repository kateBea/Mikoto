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
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/TransparencyModule.hh>
#include <Renderer/Rhi/Utility.hh>

namespace mikoto::renderer {
    using namespace core;

    // Matches base/Transparency_Helpers.slang.
    static constexpr u32 kVirtualSlices{ 4096 };
    static constexpr u32 kOccupancyWords{ kVirtualSlices / 32 };

    // Matches TransparencyGrid_Comp.slang.
    static constexpr u32 kGridGroupSize{ 64 };
    static constexpr u32 kModeClear{ 0 };
    static constexpr u32 kModeWarp{ 1 };
    static constexpr u32 kModeIntegrate{ 2 };
    static constexpr u32 kMaximumGroupsPerAxis{ 65535 };

    // Matches TransparencyResolve_Frag.slang.
    static constexpr u32 kResolveFilter{ 0 };
    static constexpr u32 kResolveAdd{ 1 };

    // A full-screen triangle ( FullQuad_Vert ).
    static constexpr u32 kFullScreenVertices{ 3 };

    // The slices start this close to the camera at the nearest, and span at least this ratio.
    static constexpr f32 kMinimumNear{ 0.01f };
    static constexpr f32 kMinimumDepthRatio{ 1.01f };

    // Matches GridParameters in TransparencyGrid_Comp.slang.
    struct GridParameters {
        u64 mFrame{};
        u32 mMode{};
        u32 mCount{};
        u32 mDispatchWidth{};
    };

    // Matches ZPass_Vert's DrawParams plus the stage ( TransparencySplat_Frag ).
    struct MeshParameters {
        u64 mScene{};
        u64 mInstances{};
        u64 mCamera{};
        u64 mMaterials{};
        u32 mSampler{};
        u32 mStage{};
    };

    // Matches Parameters in TransparencyResolve_Frag.slang.
    struct ResolveParameters {
        u32 mAccumulation{};
        u32 mExtinction{};
        u32 mStage{};
        u32 mColored{};
    };

    // Matches Parameters in TransparencyDebug_Frag.slang.
    struct DebugParameters {
        u64 mCamera{};
        u32 mDepth{};
        u32 mMode{};
    };

    // One thread per element over a dispatch folded into two dimensions.
    static auto DispatchGrid( ComputeContext &context, GridParameters parameters, u32 count ) -> void {
        const u32 groups{ ( count + kGridGroupSize - 1 ) / kGridGroupSize };
        const u32 groupsX{ eastl::clamp( groups, 1u, kMaximumGroupsPerAxis ) };
        parameters.mCount = count;
        parameters.mDispatchWidth = groupsX * kGridGroupSize;
        context.SetParameters( parameters );
        context.Dispatch( groupsX, ( groups + groupsX - 1 ) / groupsX, 1 );
    }

    TransparencyModule::TransparencyModule( rhi::RenderResolution resolution )
        : mResolution{ resolution } {
    }

    auto TransparencyModule::SetLayout( const TransparencyLayout &layout ) -> void {
        mLayout = layout;
        mLayout.mCellSize = eastl::clamp( mLayout.mCellSize, kTransparencyMinimumCellSize, kTransparencyMaximumCellSize );
        mLayout.mSlices = eastl::clamp( mLayout.mSlices, kTransparencyMinimumSlices, kTransparencyMaximumSlices );
    }

    auto TransparencyModule::SetSettings( const TransparencySettings &settings ) -> void {
        mSettings = settings;
    }

    auto TransparencyModule::SetCamera( const scene::Camera *camera ) -> void {
        mCamera = camera;
    }

    auto TransparencyModule::GetCellCount() const -> uint2 {
        const auto [width, height]{ rhi::InferDimensions( mResolution ) };
        const u32 size{ mLayout.mCellSize };
        return uint2{ ( as<u32>( width ) + size - 1 ) / size, ( as<u32>( height ) + size - 1 ) / size };
    }

    auto TransparencyModule::GetVoxelCount() const -> u64 {
        const auto cells{ GetCellCount() };
        return u64{ cells.x } * cells.y * mLayout.mSlices;
    }

    auto TransparencyModule::GetChannelCount() const -> u32 {
        return mLayout.mColored ? 3u : 1u;
    }

    auto GetTransparencyGridBytes( rhi::RenderResolution resolution, const TransparencyLayout &layout ) -> u64 {
        if ( !layout.mOrderIndependent ) {
            return 0;
        }

        // Extinction per channel and transmittance per voxel, the opaque slice per cell, the
        // warp table and the occupancy bits: one 32-bit word each.
        const auto [width, height]{ rhi::InferDimensions( resolution ) };
        const u64 size{ eastl::clamp( layout.mCellSize, kTransparencyMinimumCellSize, kTransparencyMaximumCellSize ) };
        const u64 cells{ ( ( as<u64>( width ) + size - 1 ) / size ) * ( ( as<u64>( height ) + size - 1 ) / size ) };
        const u64 slices{ eastl::clamp( layout.mSlices, kTransparencyMinimumSlices, kTransparencyMaximumSlices ) };
        const u64 channels{ layout.mColored ? 3u : 1u };
        const u64 words{ cells * slices * ( channels + 1 ) + cells + kVirtualSlices + kOccupancyWords };
        return words * sizeof( u32 );
    }

    auto TransparencyModule::GetGridBytes() const -> u64 {
        return GetTransparencyGridBytes( mResolution, mLayout );
    }

    auto TransparencyModule::RegisterResources( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<TransparencyModuleInfo>() };
        const auto [width, height]{ rhi::InferDimensions( mResolution ) };
        const auto cells{ GetCellCount() };

        info.mOrderIndependent = mLayout.mOrderIndependent;
        info.mExtinctionFormat = mLayout.mColored ? rhi::Format::eRGBA32_FLOAT : rhi::Format::eR32_FLOAT;

        const auto target{ [&]( cstr name, rhi::Format format ) {
            return graph.Create( FGTextureDescription{}
                .SetName( name )
                .SetWidth( as<u32>( width ) )
                .SetHeight( as<u32>( height ) )
                .SetFormat( format )
                .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource ) );
        } };

        info.mAccumulation = target( "Transparency_Accumulation", kTransparencyAccumulationFormat );
        info.mExtinctionTarget = target( "Transparency_Extinction", info.mExtinctionFormat );

        info.mFrame = graph.Create( FGBufferDescription{}
            .SetName( "Transparency_Frame" )
            .SetSizeBytes( sizeof( TransparencyFrame ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest ) );

        // Order-independent pipelines resolve per channel: the filter draw multiplies the scene
        // by the transmittance, the add draw adds the transparent colour.
        const auto fullScreen{ [&graph]( cstr name, cstr shader ) {
            return FGPipelineDescription{}
                .SetName( name )
                .SetPipelineType( rhi::PipelineType::eGraphics )
                .SetTopology( rhi::PrimitiveTopology::eTriangleList )
                .SetCullMode( rhi::CullMode::eNone )
                .SetDepthTest( false )
                .SetDepthWrite( false )
                .SetBlendEnable( true )
                .AddColorFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
                .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
                .PushShader( shader, FGStageType::ePixel );
        } };

        const rhi::BlendState filter{
            .mSrcColorFactor = rhi::BlendFactor::eZero,
            .mDstColorFactor = rhi::BlendFactor::eSrcColor,
            .mSrcAlphaFactor = rhi::BlendFactor::eZero,
            .mDstAlphaFactor = rhi::BlendFactor::eOne,
        };
        const rhi::BlendState add{
            .mSrcColorFactor = rhi::BlendFactor::eOne,
            .mDstColorFactor = rhi::BlendFactor::eOne,
            .mSrcAlphaFactor = rhi::BlendFactor::eZero,
            .mDstAlphaFactor = rhi::BlendFactor::eOne,
        };

        info.mResolveFilterPipeline = graph.Create( fullScreen( "Transparency_ResolveFilter", "TransparencyResolve_Frag.slang" ).SetAlphaBlendState( filter ) );
        info.mResolveAddPipeline = graph.Create( fullScreen( "Transparency_ResolveAdd", "TransparencyResolve_Frag.slang" ).SetAlphaBlendState( add ) );

        if ( mLayout.mOrderIndependent ) {
            const auto buffer{ [&]( cstr name, u64 count ) {
                return graph.Create( FGBufferDescription{}
                    .SetName( name )
                    .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
                    .SetElementsSize( as<u32>( count ), sizeof( u32 ) )
                    .SetHeapType( rhi::HeapType::eDeviceLocal ) );
            } };

            info.mOccupancy = buffer( "Transparency_Occupancy", kOccupancyWords );
            info.mWarp = buffer( "Transparency_Warp", kVirtualSlices );
            info.mExtinction = buffer( "Transparency_ExtinctionGrid", GetVoxelCount() * GetChannelCount() );
            info.mTransmittance = buffer( "Transparency_TransmittanceGrid", GetVoxelCount() );
            info.mOpaque = buffer( "Transparency_Opaque", u64{ cells.x } * cells.y );

            info.mGridPipeline = graph.Create( FGPipelineDescription{}
                .SetName( "Transparency_Grid" )
                .SetPipelineType( rhi::PipelineType::eCompute )
                .PushShader( "TransparencyGrid_Comp.slang", FGStageType::eCompute ) );

            info.mMeshPipeline = graph.Create( FGPipelineDescription{}
                .SetName( "Transparency_Meshes" )
                .SetPipelineType( rhi::PipelineType::eGraphics )
                .SetTopology( rhi::PrimitiveTopology::eTriangleList )
                .SetCullMode( rhi::CullMode::eNone )
                .SetDepthTest( true )
                .SetDepthWrite( false )
                .SetDepthFormat( rhi::Format::eD32 )
                .SetBlendEnable( false )
                .PushShader( "ZPass_Vert.slang", FGStageType::eVertex )
                .PushShader( "TransparencySplat_Frag.slang", FGStageType::ePixel ) );

            info.mDebugPipeline = graph.Create( fullScreen( "Transparency_Debug", "TransparencyDebug_Frag.slang" ) );
        }

        // The frame record: grid addresses, layout and depth range.
        auto task{ FGTask::Transfer( "Transparency_FrameUpload", kPassGroup ) };
        task.CopyDestination( info.mFrame );

        if ( mLayout.mOrderIndependent ) {
            for ( const auto source: { info.mOccupancy, info.mWarp, info.mExtinction, info.mTransmittance, info.mOpaque } ) {
                task.CopySource( source );
            }
        }

        graph.AddTask( task.Executes( [this, cells]( TransferContext &ctx, Blackboard &b ) {
            const auto &data{ b.Get<TransparencyModuleInfo>() };
            // Not "near"/"far": the Windows headers define both as empty macros.
            const f32 nearPlane{ mCamera ? glm::max( mCamera->GetNearPlane(), kMinimumNear ) : kMinimumNear };
            const f32 cameraFar{ mCamera ? mCamera->GetFarPlane() : mSettings.mMaxDistance };

            TransparencyFrame frame{
                .mCells = cells,
                .mCellSize = mLayout.mCellSize,
                .mSlices = mLayout.mSlices,
                .mChannels = GetChannelCount(),
                .mNear = nearPlane,
                .mFar = glm::max( glm::min( mSettings.mMaxDistance, cameraFar ), nearPlane * kMinimumDepthRatio ),
                .mEnabled = mLayout.mOrderIndependent ? 1u : 0u,
            };

            if ( mLayout.mOrderIndependent ) {
                frame.mOccupancy = ctx.GetAddress( data.mOccupancy );
                frame.mWarp = ctx.GetAddress( data.mWarp );
                frame.mExtinction = ctx.GetAddress( data.mExtinction );
                frame.mTransmittance = ctx.GetAddress( data.mTransmittance );
                frame.mOpaque = ctx.GetAddress( data.mOpaque );
            }

            ctx.UploadValue( data.mFrame, 0, frame );
        } ) );
    }

    auto TransparencyModule::RegisterClear( FrameGraph &graph ) -> void {
        const auto &info{ graph.GetData<TransparencyModuleInfo>() };
        const auto [width, height]{ rhi::InferDimensions( mResolution ) };

        graph.AddTask( FGTask::Raster( "Transparency_ClearTargets", kPassGroup )
            .ColorAttachment( info.mAccumulation )
            .ColorAttachment( info.mExtinctionTarget )
            .Executes( [width, height]( RasterContext &ctx, Blackboard &b ) {
                const auto &data{ b.Get<TransparencyModuleInfo>() };
                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ as<i32>( width ), as<i32>( height ) } )
                    .AddRenderTarget( data.mAccumulation, rhi::Color{ 0.0f }, rhi::LoadOp::eClear )
                    .AddRenderTarget( data.mExtinctionTarget, rhi::Color{ 0.0f }, rhi::LoadOp::eClear ) );
                ctx.EndRender();
            } ) );

        if ( !mLayout.mOrderIndependent ) {
            return;
        }

        const auto cells{ GetCellCount() };
        const u32 count{ as<u32>( eastl::max( { u64{ kOccupancyWords }, GetVoxelCount() * GetChannelCount(), u64{ cells.x } * cells.y } ) ) };

        graph.AddTask( FGTask::Compute( "Transparency_ClearGrid", kPassGroup )
            .Reads( info.mFrame )
            .Writes( info.mOccupancy )
            .Writes( info.mExtinction )
            .Writes( info.mOpaque )
            .Executes( [count]( ComputeContext &ctx, Blackboard &b ) {
                const auto &data{ b.Get<TransparencyModuleInfo>() };
                ctx.Bind( data.mGridPipeline );
                DispatchGrid( ctx, GridParameters{ .mFrame = ctx.GetAddress( data.mFrame ), .mMode = kModeClear }, count );
            } ) );
    }

    auto TransparencyModule::RegisterMeshes( FrameGraph &graph, u32 stage ) -> void {
        const auto &info{ graph.GetData<TransparencyModuleInfo>() };
        const auto &scene{ graph.GetData<GeometrySceneInfo>() };
        const bool occupancy{ stage == kTransparencyStageOccupancy };

        auto task{ FGTask::Raster( occupancy ? "Transparency_MeshOccupancy" : "Transparency_MeshSplat", kPassGroup ) };
        UseGeometryDraws( task, scene, graph.GetData<GeometryViewInfo>(), GeometryStream::eFinal );

        task.Reads( FGPipelineStage::eVertexShader, graph.GetData<CameraModuleInfo>().mCameraData )
            .Reads( scene.mMaterialBuffer )
            .Reads( info.mFrame )
            .DepthAttachment( graph.GetData<GeomShadingModuleInfo>().mRasterDepthImage, FGResourceAccess::eRead );

        if ( occupancy ) {
            // Atomic ors and adds: the clients' passes overlap without barriers between them.
            task.WritesConcurrent( FGPipelineStage::ePixelShader, info.mOccupancy );
        }
        else {
            task.Reads( info.mWarp )
                .WritesConcurrent( FGPipelineStage::ePixelShader, info.mExtinction );
        }

        const auto [width, height]{ rhi::InferDimensions( mResolution ) };

        graph.AddTask( task.RunsWhen( [&graph] { return HasGeometryClass( graph.GetData<GeometrySceneInfo>(), GeometryClass::eBlend ); } )
            .Executes( [stage, width, height]( RasterContext &ctx, Blackboard &b ) {
            const auto &scene{ b.Get<GeometrySceneInfo>() };

            const auto &data{ b.Get<TransparencyModuleInfo>() };
            const auto &view{ b.Get<GeometryViewInfo>() };

            ctx.BeginRender( RenderBeginDescription{}
                .SetRenderArea( rhi::Rect{ as<i32>( width ), as<i32>( height ) } )
                .AddDepthTarget( b.Get<GeomShadingModuleInfo>().mRasterDepthImage, rhi::LoadOp::eLoad ) );
            ctx.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport( as<f32>( width ), as<f32>( height ) ) ) );

            MeshParameters parameters{
                .mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData ),
                .mMaterials = ctx.GetAddress( scene.mMaterialBuffer ),
                .mSampler = ctx.GetSampler( scene.mMaterialSampler ),
                .mStage = stage,
            };

            const auto addresses{ GetGeometryAddresses( ctx, scene, view, GeometryStream::eFinal ) };
            RecordGeometryClass( ctx, scene, view, addresses, GeometryStream::eFinal, GeometryClass::eBlend,
                GeometryPipelines{ .mVertex = data.mMeshPipeline }, parameters );
            ctx.EndRender();
        } ) );
    }

    auto TransparencyModule::RegisterWarp( FrameGraph &graph ) -> void {
        const auto &info{ graph.GetData<TransparencyModuleInfo>() };

        graph.AddTask( FGTask::Compute( "Transparency_Warp", kPassGroup )
            .Reads( info.mFrame )
            .Reads( info.mOccupancy )
            .Writes( info.mWarp )
            .Executes( []( ComputeContext &ctx, Blackboard &b ) {
                const auto &data{ b.Get<TransparencyModuleInfo>() };
                ctx.Bind( data.mGridPipeline );
                DispatchGrid( ctx, GridParameters{ .mFrame = ctx.GetAddress( data.mFrame ), .mMode = kModeWarp }, 1 );
            } ) );
    }

    auto TransparencyModule::RegisterIntegrate( FrameGraph &graph ) -> void {
        const auto &info{ graph.GetData<TransparencyModuleInfo>() };
        const auto cells{ GetCellCount() };

        graph.AddTask( FGTask::Compute( "Transparency_Integrate", kPassGroup )
            .Reads( info.mFrame )
            .Reads( info.mExtinction )
            .Writes( info.mTransmittance )
            .Writes( info.mOpaque )
            .Executes( [cells]( ComputeContext &ctx, Blackboard &b ) {
                const auto &data{ b.Get<TransparencyModuleInfo>() };

                ctx.Bind( data.mGridPipeline );
                
                DispatchGrid( ctx, GridParameters{ 
                    .mFrame = ctx.GetAddress( data.mFrame ), 
                    .mMode = kModeIntegrate }, cells.x * cells.y );
            } ) );
    }

    auto TransparencyModule::RegisterResolve( FrameGraph &graph ) -> void {
        const auto &info{ graph.GetData<TransparencyModuleInfo>() };
        const auto color{ graph.GetData<GeomShadingModuleInfo>().mColorImage };
        const auto [width, height]{ rhi::InferDimensions( mResolution ) };

        graph.AddTask( FGTask::Raster( "Transparency_Resolve", kPassGroup )
            .Reads( info.mAccumulation )
            .Reads( info.mExtinctionTarget )
            .ColorAttachment( color )
            .Executes( [this, width, height]( RasterContext &ctx, Blackboard &b ) {
                const auto &data{ b.Get<TransparencyModuleInfo>() };

                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ as<i32>( width ), as<i32>( height ) } )
                    .AddRenderTarget( b.Get<GeomShadingModuleInfo>().mColorImage, rhi::Color{}, rhi::LoadOp::eLoad ) );
                ctx.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport( as<f32>( width ), as<f32>( height ) ) ) );

                ResolveParameters parameters{
                    .mAccumulation = ctx.GetSRV( data.mAccumulation ),
                    .mExtinction = ctx.GetSRV( data.mExtinctionTarget ),
                    .mColored = mLayout.mColored ? 1u : 0u,
                };

                for ( const auto &[pipeline, stage]: { eastl::pair{ data.mResolveFilterPipeline, kResolveFilter }, eastl::pair{ data.mResolveAddPipeline, kResolveAdd } } ) {
                    parameters.mStage = stage;
                    ctx.Bind( pipeline );
                    ctx.SetParameters( parameters );
                    ctx.Draw( kFullScreenVertices );
                }

                ctx.EndRender();
            } ) );

        if ( !mLayout.mOrderIndependent ) {
            return;
        }

        const auto camera{ graph.GetData<CameraModuleInfo>().mCameraData };
        const auto depth{ graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget };

        graph.AddTask( FGTask::Raster( "Transparency_Debug", kPassGroup )
            .Reads( camera )
            .Reads( info.mFrame )
            .Reads( info.mWarp )
            .Reads( info.mTransmittance )
            .Reads( depth )
            .ColorAttachment( color )
            .RunsWhen( [this] { return mSettings.mDebugView != TransparencyDebugView::eNone; } )
            .Executes( [this, width, height]( RasterContext &ctx, Blackboard &b ) {
                const auto &data{ b.Get<TransparencyModuleInfo>() };

                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ as<i32>( width ), as<i32>( height ) } )
                    .AddRenderTarget( b.Get<GeomShadingModuleInfo>().mColorImage, rhi::Color{}, rhi::LoadOp::eLoad ) );
                ctx.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport( as<f32>( width ), as<f32>( height ) ) ) );
                ctx.Bind( data.mDebugPipeline );
                ctx.SetParameters( DebugParameters{
                    .mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData ),
                    .mDepth = ctx.GetSRV( b.Get<PrepassModuleInfo>().mPrepassDepthTarget ),
                    .mMode = static_cast<u32>( mSettings.mDebugView ),
                } );
                ctx.Draw( kFullScreenVertices );
                ctx.EndRender();
            } ) );
    }

}// namespace mikoto::renderer
