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
#include <limits>

#include <EASTL/algorithm.h>

#include <Core/Profiler.hh>

#include <Material/SkyboxMaterial.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/CloudsModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/HairModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/ShadowMappingModule.hh>
#include <Renderer/Rhi/Utility.hh>

#include <Scene/Component.hh>

namespace mikoto::renderer {
    using namespace core;

    // Every segment is a quad of two triangles.
    static constexpr u32 kVerticesPerSegment{ 6 };

    // Strands thinner than this many pixels are widened to it; their coverage becomes opacity.
    static constexpr f32 kMinimumStrandPixels{ 1.0f };

    // Order-independent targets ( Hair_Frag ): 32-bit floats, since near fragments weigh up to
    // 3000 times their colour and half floats would overflow under bright light.
    static constexpr rhi::Format kAccumulationFormat{ rhi::Format::eRGBA32_FLOAT };
    static constexpr rhi::Format kTransmittanceFormat{ rhi::Format::eR32_FLOAT };

    // A full-screen triangle ( FullQuad_Vert ).
    static constexpr u32 kFullScreenVertices{ 3 };

    // Matches HairRasterParameters in base/HairRaster_Helpers.slang.
    struct HairRasterParameters {
        u64 mPositions{};
        u64 mGrooms{};
        u64 mDensity{};
        u64 mCamera{};
        u64 mLights{};
        u64 mShadows{};
        u32 mGroom{};
        u32 mDrawn{};
        u32 mStride{ 1 };
        f32 mWidthScale{ 1.0f };
        f32 mMinimumPixels{ kMinimumStrandPixels };
        u32 mLightCount{};
        u32 mShadowRecords{};
        f32 mEnvironmentIntensity{};
        uint4 mEnvironment{ ~0u, ~0u, 0u, 0u };// irradiance cube, sampler, enabled
        u32 mTransmittance{};                  // read by the depth pass
    };

    // True when the box lies entirely outside one clip plane.
    static auto IsOutsideView( const float4x4 &viewProjection, const float3 &minimum, const float3 &maximum ) -> bool {
        u32 outside[6]{};

        for ( u32 corner{}; corner < 8; ++corner ) {
            const float3 point{ corner & 1 ? maximum.x : minimum.x, corner & 2 ? maximum.y : minimum.y, corner & 4 ? maximum.z : minimum.z };
            const float4 clip{ viewProjection * float4{ point, 1.0f } };

            outside[0] += clip.x < -clip.w ? 1 : 0;
            outside[1] += clip.x > clip.w ? 1 : 0;
            outside[2] += clip.y < -clip.w ? 1 : 0;
            outside[3] += clip.y > clip.w ? 1 : 0;
            outside[4] += clip.z < 0.0f ? 1 : 0;
            outside[5] += clip.z > clip.w ? 1 : 0;
        }

        return eastl::any_of( eastl::begin( outside ), eastl::end( outside ), []( u32 count ) {
            return count == 8;
        } );
    }

    HairModule::HairModule( rhi::RenderResolution resolution )
        : mResolution{ resolution } {
        // Never read while there is no hair; large enough for any record a pass could touch.
        for ( u32 index{}; index < kHairStorageCount; ++index ) {
            auto storage{ eastl::make_shared<FGSharedBufferStorage>() };
            storage->mDescription = rhi::BufferCreateDescription{}
                .SetName( "Hair_WorldPlaceholder" )
                .SetByteSize( sizeof( HairGroomRecord ) )
                .SetBufferUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
                .SetHeapType( rhi::HeapType::eDeviceLocal );
            mPlaceholders[index] = eastl::move( storage );
        }
    }

    auto HairModule::SetScene( const scene::World *scene ) -> void {
        mScene = scene;
        mWorldState = scene ? scene->GetRenderState().GetPtr() : nullptr;
        mWorld = mWorldState ? mWorldState->FindHair() : nullptr;
    }

    auto HairModule::SetCamera( const scene::Camera *camera ) -> void {
        mCamera = camera;
    }

    auto HairModule::GetWorld() const -> const HairWorld * {
        return mWorld;
    }

    auto HairModule::GetDrawnStrandCount() const -> u32 {
        return mDrawnStrands;
    }

    auto HairModule::PrepareWorldGraph() -> void {
        if ( !mWorldState || ( !mWorld && mScene->GetRegistry().view<scene::GroomComponent>().empty() ) ) {
            return;
        }

        auto *world{ &mWorldState->GetHair() };
        mWorld = world;

        mWorldState->GetRenderGraph().AddWork( "Hair",
            [world]( FrameGraph &graph ) {
                world->RegisterWorldGraph( graph );
            },
            [world]( FGResourcePreparationContext &context, Blackboard &blackboard ) {
                world->Prepare( context, blackboard );
            } );
    }

    auto HairModule::RegisterHairPreparation( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<HairModuleInfo>() };
        info.mModule = this;

        static constexpr cstr kNames[kHairStorageCount]{
            "Hair_Rest", "Hair_Positions", "Hair_Previous", "Hair_Strands", "Hair_Guides", "Hair_Grooms", "Hair_Frames", "Hair_Density"
        };

        for ( u32 index{}; index < kHairStorageCount; ++index ) {
            info.mBuffers[index] = graph.ImportBuffer( kNames[index], [this, index] {
                return mWorld ? mWorld->GetStorage( static_cast<HairStorage>( index ) ) : mPlaceholders[index];
            } );
        }
    }

    auto HairModule::SelectDraws() -> void {
        mDraws.clear();
        mDrawnStrands = 0;

        if ( !mWorld || !mCamera ) {
            return;
        }

        const auto [width, height]{ rhi::InferDimensions( mResolution ) };
        const auto &projection{ mCamera->GetProjection() };
        const auto viewProjection{ mCamera->GetViewProjection() };
        const float3 eye{ mCamera->GetPosition() };

        // Pixels per world unit at unit distance: half the viewport over tan( fov / 2 ).
        const f32 pixelsPerUnit{ 0.5f * as<f32>( height ) * projection[1][1] };
        const f32 nearest{ glm::max( mCamera->GetNearPlane(), std::numeric_limits<f32>::epsilon() ) };

        const auto &grooms{ mWorld->GetGrooms() };

        for ( u32 index{}; index < grooms.size(); ++index ) {
            const auto &groom{ grooms[index] };

            if ( groom.mStrandCount == 0 || groom.mPointsPerStrand < 2 || IsOutsideView( viewProjection, groom.mMinimum, groom.mMaximum ) ) {
                continue;
            }

            const f32 distance{ glm::max( glm::distance( eye, glm::clamp( eye, groom.mMinimum, groom.mMaximum ) ), nearest ) };
            const f32 pixels{ 2.0f * groom.mWorldRootRadius * pixelsPerUnit / distance };

            f32 fraction{ 1.0f };

            if ( groom.mStrandPixels > 0.0f && pixels < groom.mStrandPixels ) {
                fraction = glm::max( pixels / groom.mStrandPixels, groom.mMinimumFraction );
            }

            const u32 drawn{ glm::clamp( as<u32>( std::ceil( fraction * as<f32>( groom.mStrandCount ) ) ), 1u, groom.mStrandCount ) };

            mDraws.push_back( HairDraw{
                .mGroom = index,
                .mDrawn = drawn,
                .mStride = GetHairStrandStride( groom.mStrandCount, drawn ),
                .mWidthScale = as<f32>( groom.mStrandCount ) / as<f32>( drawn ),
                .mVertexCount = drawn * ( groom.mPointsPerStrand - 1 ) * kVerticesPerSegment,
            } );

            mDrawnStrands += drawn;
        }
    }

    // The strands' geometry for one draw: what Hair_Vert reads.
    static auto GetStrandParameters( RasterContext &ctx, const Blackboard &b ) -> HairRasterParameters {
        const auto &hair{ b.Get<HairModuleInfo>() };

        return HairRasterParameters{
            .mPositions = ctx.GetAddress( hair.Get( HairStorage::ePositions ) ),
            .mGrooms = ctx.GetAddress( hair.Get( HairStorage::eGrooms ) ),
            .mDensity = ctx.GetAddress( hair.Get( HairStorage::eDensity ) ),
            .mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData ),
        };
    }

    auto HairModule::DrawStrands( RasterContext &ctx, HairRasterParameters parameters ) const -> void {
        for ( const auto &draw: mDraws ) {
            parameters.mGroom = draw.mGroom;
            parameters.mDrawn = draw.mDrawn;
            parameters.mStride = draw.mStride;
            parameters.mWidthScale = draw.mWidthScale;
            ctx.SetParameters( parameters );
            ctx.Draw( draw.mVertexCount );
        }
    }

    auto HairModule::RegisterHair( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<HairModuleInfo>() };
        const auto [width, height]{ rhi::InferDimensions( mResolution ) };

        info.mAccumulation = graph.Create( FGTextureDescription{}
            .SetName( "Hair_Accumulation" )
            .SetWidth( width )
            .SetHeight( height )
            .SetFormat( kAccumulationFormat )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource ) );
        info.mTransmittance = graph.Create( FGTextureDescription{}
            .SetName( "Hair_Transmittance" )
            .SetWidth( width )
            .SetHeight( height )
            .SetFormat( kTransmittanceFormat )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource ) );

        // Both targets only ever add ( Hair_Frag ). Every stage's entry point is main: SPIR-V
        // builds keep that name whatever the source calls it.
        const rhi::BlendState additive{
            .mEnabled = true,
            .mSrcColorFactor = rhi::BlendFactor::eOne,
            .mDstColorFactor = rhi::BlendFactor::eOne,
            .mColorOperation = rhi::BlendOperation::eAdd,
            .mSrcAlphaFactor = rhi::BlendFactor::eOne,
            .mDstAlphaFactor = rhi::BlendFactor::eOne,
            .mAlphaOperation = rhi::BlendOperation::eAdd,
        };

        const auto strands{ [] {
            return FGPipelineDescription{}
                .SetPipelineType( rhi::PipelineType::eGraphics )
                .SetTopology( rhi::PrimitiveTopology::eTriangleList )
                .SetCullMode( rhi::CullMode::eNone )
                .SetDepthTest( true )
                .SetDepthFormat( rhi::Format::eD32 )
                .PushShader( "Hair_Vert.slang", FGStageType::eVertex );
        } };

        info.mRenderPipeline = graph.Create( strands()
            .SetName( "Hair_Accumulate" )
            .SetDepthWrite( false )
            .SetBlendEnable( true )
            .SetAlphaBlendState( additive )
            .AddColorFormat( kAccumulationFormat )
            .AddColorFormat( kTransmittanceFormat )
            .PushShader( "Hair_Frag.slang", FGStageType::ePixel ) );

        info.mDepthPipeline = graph.Create( strands()
            .SetName( "Hair_Depth" )
            .SetDepthWrite( true )
            .SetBlendEnable( false )
            .PushShader( "HairDepth_Frag.slang", FGStageType::ePixel ) );

        // Default blending: the scene keeps 1 - alpha of its colour.
        info.mCompositePipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Hair_Composite" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( true )
            .AddColorFormat( rhi::Format::eRGBA16_FLOAT )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "HairComposite_Frag.slang", FGStageType::ePixel ) );

        const auto &data{ graph.GetData<HairModuleInfo>() };
        const auto camera{ graph.GetData<CameraModuleInfo>().mCameraData };
        const auto depthTarget{ graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget };
        const auto &lighting{ graph.GetData<GeomShadingModuleInfo>() };

        // 1. Accumulate every strand fragment, tested against the scene's depth.
        {
            auto task{ FGTask::Raster( "Hair_Render" ) };

            for ( const auto buffer: { data.Get( HairStorage::ePositions ), data.Get( HairStorage::eGrooms ), camera } ) {
                task.Reads( FGPipelineStage::eVertexShader, buffer );
            }

            task.Reads( data.Get( HairStorage::eGrooms ) )
                .Reads( data.Get( HairStorage::eDensity ) )
                .Reads( camera )
                .Reads( graph.GetData<PrepassModuleInfo>().mLightsBuffer )
                .Reads( lighting.mIrradianceCubeRT );

            const auto &shadows{ graph.GetData<ShadowMapInfo>() };
            task.Reads( shadows.mRecordsBuffer );

            for ( const auto map: shadows.mMaps ) {
                task.Reads( map );
            }

            if ( const auto *clouds{ graph.TryGetData<CloudsModuleInfo>() } ) {
                task.Reads( clouds->mFrame )
                    .Reads( clouds->mModels );

                for ( const auto &volume: clouds->mVolumes ) {
                    task.Reads( volume.mLighting );
                }
            }

            task.DepthAttachment( depthTarget )
                .ColorAttachment( data.mAccumulation )
                .ColorAttachment( data.mTransmittance );

            graph.AddTask( task.Executes( [this, width, height]( RasterContext &ctx, Blackboard &b ) {
                MKT_BEGIN_PROFILER();

                SelectDraws();

                if ( mDraws.empty() || !mScene ) {
                    return;
                }

                const auto &hair{ b.Get<HairModuleInfo>() };
                const auto &prepass{ b.Get<PrepassModuleInfo>() };
                const auto &shading{ b.Get<GeomShadingModuleInfo>() };
                const auto &shadowMaps{ b.Get<ShadowMapInfo>() };

                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ as<i32>( width ), as<i32>( height ) } )
                    .AddRenderTarget( hair.mAccumulation, rhi::Color{ 0.0f }, rhi::LoadOp::eClear )
                    .AddRenderTarget( hair.mTransmittance, rhi::Color{ 0.0f }, rhi::LoadOp::eClear )
                    .AddDepthTarget( prepass.mPrepassDepthTarget, rhi::LoadOp::eLoad ) );
                ctx.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport( as<f32>( width ), as<f32>( height ) ) ) );
                ctx.Bind( hair.mRenderPipeline );

                // Image-based ambient light, as the terrain decides it.
                const auto source{ mScene->GetEnvironmentLightingSource() };
                const bool atmosphere{ source == scene::EnvironmentLightingSource::eAtmosphere };
                const bool environment{ atmosphere || ( source == scene::EnvironmentLightingSource::eEnvironmentMap && mScene->GetEnvironmentMaterial() ) };

                auto parameters{ GetStrandParameters( ctx, b ) };
                parameters.mLights = ctx.GetAddress( prepass.mLightsBuffer );
                parameters.mShadows = ctx.GetAddress( shadowMaps.mRecordsBuffer );
                parameters.mLightCount = prepass.mActiveLightCount;
                parameters.mShadowRecords = shadowMaps.mRecordCount;
                parameters.mEnvironmentIntensity = environment ? mScene->GetEnvironmentIntensity() : 0.0f;
                parameters.mEnvironment = environment ? uint4{ ctx.GetSRV( shading.mIrradianceCubeRT ), ctx.GetSampler( shading.mSkyboxCubeSampler ), 1u, 0u }
                                                      : uint4{ ~0u, ~0u, 0u, 0u };

                DrawStrands( ctx, parameters );
                ctx.EndRender();
            } ) );
        }

        // 2. Lay the accumulated hair over the scene.
        graph.AddTask( FGTask::Raster( "Hair_Composite" )
            .Reads( data.mAccumulation )
            .Reads( data.mTransmittance )
            .ColorAttachment( lighting.mColorImage )
            .Executes( [this, width, height]( RasterContext &ctx, Blackboard &b ) {
                if ( mDraws.empty() || !mScene ) {
                    return;
                }

                const auto &hair{ b.Get<HairModuleInfo>() };

                // Matches Parameters in HairComposite_Frag.slang.
                struct CompositeParameters {
                    u32 mAccumulation{};
                    u32 mTransmittance{};
                } parameters{
                    .mAccumulation = ctx.GetSRV( hair.mAccumulation ),
                    .mTransmittance = ctx.GetSRV( hair.mTransmittance ),
                };

                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ as<i32>( width ), as<i32>( height ) } )
                    .AddRenderTarget( b.Get<GeomShadingModuleInfo>().mColorImage, rhi::Color{}, rhi::LoadOp::eLoad ) );
                ctx.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport( as<f32>( width ), as<f32>( height ) ) ) );
                ctx.Bind( hair.mCompositePipeline );
                ctx.SetParameters( parameters );
                ctx.Draw( kFullScreenVertices );
                ctx.EndRender();
            } ) );

        // 3. Where the hair is mostly opaque, its nearest fragment writes depth.
        {
            auto task{ FGTask::Raster( "Hair_Depth" ) };

            for ( const auto buffer: { data.Get( HairStorage::ePositions ), data.Get( HairStorage::eGrooms ), camera } ) {
                task.Reads( FGPipelineStage::eVertexShader, buffer );
            }

            task.Reads( data.mTransmittance )
                .DepthAttachment( depthTarget );

            graph.AddTask( task.Executes( [this, width, height]( RasterContext &ctx, Blackboard &b ) {
                if ( mDraws.empty() || !mScene ) {
                    return;
                }

                const auto &hair{ b.Get<HairModuleInfo>() };

                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ as<i32>( width ), as<i32>( height ) } )
                    .AddDepthTarget( b.Get<PrepassModuleInfo>().mPrepassDepthTarget, rhi::LoadOp::eLoad ) );
                ctx.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport( as<f32>( width ), as<f32>( height ) ) ) );
                ctx.Bind( hair.mDepthPipeline );

                auto parameters{ GetStrandParameters( ctx, b ) };
                parameters.mTransmittance = ctx.GetSRV( hair.mTransmittance );
                DrawStrands( ctx, parameters );
                ctx.EndRender();
            } ) );
        }
    }

}// namespace mikoto::renderer
