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
#include <Core/String.hh>

#include <Material/SkyboxMaterial.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/ForwardRenderer/Passes/TemporalModule.hh>
#include <Renderer/ForwardRenderer/Passes/AirModule.hh>
#include <Renderer/ForwardRenderer/Passes/AmbientLightModule.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/CloudsModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/HairModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/ShadowMappingModule.hh>
#include <Renderer/ForwardRenderer/Passes/TransparencyModule.hh>
#include <Renderer/Rhi/Utility.hh>

#include <Scene/Component.hh>

namespace mikoto::renderer {
    using namespace core;

    // Every segment is a quad of two triangles.
    static constexpr u32 kVerticesPerSegment{ 6 };

    // Strands thinner than this many pixels are widened to it; their coverage becomes opacity.
    static constexpr f32 kMinimumStrandPixels{ 1.0f };
    // Cards: below this share of their screen size they are alone, and below this many pixels some are left out.
    static constexpr f32 kCardsAlone{ 0.8f };
    static constexpr f32 kFullCardsPixels{ 96.0f };
    static constexpr f32 kFewestCards{ 0.1f };

    static constexpr usize kInitialLightBytes{ 1'024 };
    static constexpr u32 kMaximumGroupsPerAxis{ 65'535 };

    // Matches HairRasterParameters in base/HairRaster_Helpers.slang.
    struct HairRasterParameters {
        u64 mPositions{};
        u64 mGrooms{};
        u64 mCamera{};
        u64 mLight{};
        u64 mPrevious{};
        u64 mTemporal{};
        u64 mCards{};
        u64 mSides{};
        u32 mGroom{};
        u32 mCount{};
        u32 mPoints{};
        u32 mStride{ 1 };
        f32 mWidthScale{ 1.0f };
        f32 mMinimumPixels{ kMinimumStrandPixels };
        u32 mFirstLight{};
        u32 mTransmittance{};// read by the depth pass
        u32 mStage{};        // kTransparencyStage*
        u32 mActor{};        // the groom's number in an actor mask
        u32 mPicture{};
        u32 mSampler{};
        f32 mFade{ 1.0f };
        u32 mPadding{};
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

        for ( u32 index{}; index < kHairStorageCount; ++index ) {
            info.mBuffers[index] = graph.ImportBuffer( kHairStorageNames[index], [this, index] {
                return mWorld ? mWorld->GetStorage( static_cast<HairStorage>( index ) ) : mPlaceholders[index];
            } );
        }

        info.mSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Hair_CardSampler" )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eClampToEdge ) );
        info.mLight = graph.Create( FGBufferDescription{}
            .SetName( "Hair_Light" )
            .SetSizeBytes( kInitialLightBytes )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );

        // Which strands this frame draws, for every pass, and room for their light.
        graph.AddTask( FGTask::Transfer( "Hair_Select" )
            .CopyDestination( info.mLight )
            .RunsWhen( [this] { return HasHair(); } )
            .Executes( [this]( TransferContext &context, Blackboard &blackboard ) {
                SelectDraws();
                const auto points{ mDraws.empty() ? 0u : mDraws.back().mFirstLight + mDraws.back().mPoints };

                if ( points != 0 ) {
                    (void)context.EnsureBufferCapacity( blackboard.Get<HairModuleInfo>().mLight, usize{ points } * sizeof( u32 ) );
                }
            } ) );
    }

    auto HairModule::HasHair() const -> bool {
        return !mDraws.empty() || ( mWorld && !mWorld->GetGrooms().empty() );
    }

    auto HairModule::SelectDraws() -> void {
        mDrawnStrands = SelectDraws( mDraws, false );
    }

    auto HairModule::SelectDraws( eastl::vector<HairDraw> &draws, bool shadows ) const -> u32 {
        draws.clear();
        u32 strands{};
        u32 points{};

        if ( !mWorld || !mCamera ) {
            return strands;
        }

        const auto [viewWidth, viewHeight]{ rhi::InferDimensions( mResolution ) };
        const auto &projection{ mCamera->GetProjection() };
        const auto viewProjection{ mCamera->GetViewProjection() };
        const float3 eye{ mCamera->GetPosition() };

        // Pixels per world unit at unit distance: half the viewport over tan( fov / 2 ).
        const f32 pixelsPerUnit{ 0.5f * as<f32>( viewHeight ) * projection[1][1] };
        const f32 nearest{ glm::max( mCamera->GetNearPlane(), std::numeric_limits<f32>::epsilon() ) };

        const auto &grooms{ mWorld->GetGrooms() };

        for ( u32 index{}; index < grooms.size(); ++index ) {
            const auto &groom{ grooms[index] };

            // Grooms behind the camera still cast shadows into view.
            if ( groom.mStrandCount == 0 || groom.mPointsPerStrand < 2 ||
                 ( !shadows && IsOutsideView( viewProjection, groom.mMinimum, groom.mMaximum ) ) ) {
                continue;
            }

            const f32 distance{ glm::max( glm::distance( eye, glm::clamp( eye, groom.mMinimum, groom.mMaximum ) ), nearest ) };
            const f32 pixels{ 2.0f * groom.mWorldRootRadius * pixelsPerUnit / distance };

            // Small on screen, cards take over; in between both are there, each with its share.
            const auto height{ groom.mHeight * 0.5f * projection[1][1] / distance };
            const auto cards{ !shadows && groom.mCards && groom.mCardScreenSize > 0.0f
                ? 1.0f - glm::smoothstep( kCardsAlone, 1.0f, height / groom.mCardScreenSize ) : 0.0f };

            if ( cards > 0.0f ) {
                const auto count{ as<u32>( groom.mCards->mCards.size() ) };
                const auto wanted{ glm::clamp( height * as<f32>( viewHeight ) / kFullCardsPixels, kFewestCards, 1.0f ) };
                const u32 drawn{ glm::clamp( as<u32>( std::ceil( wanted * as<f32>( count ) ) ), 1u, count ) };
                draws.push_back( HairDraw{
                    .mGroom = index,
                    .mDrawn = drawn,
                    .mStride = GetHairStrandStride( count, drawn ),
                    .mWidthScale = as<f32>( count ) / as<f32>( drawn ),
                    .mVertexCount = drawn * ( groom.mCards->mPointsPerCard - 1 ) * kVerticesPerSegment,
                    .mPoints = drawn * groom.mCards->mPointsPerCard,
                    .mFirstLight = points,
                    .mIsCards = true,
                    .mFade = cards,
                } );
                points += draws.back().mPoints;
            }

            if ( cards >= 1.0f ) {
                continue;
            }

            f32 fraction{ 1.0f };

            if ( groom.mStrandPixels > 0.0f && pixels < groom.mStrandPixels ) {
                fraction = glm::max( pixels / groom.mStrandPixels, groom.mMinimumFraction );
            }

            const u32 drawn{ glm::clamp( as<u32>( std::ceil( fraction * as<f32>( groom.mStrandCount ) ) ), 1u, groom.mStrandCount ) };

            draws.push_back( HairDraw{
                .mGroom = index,
                .mDrawn = drawn,
                .mStride = GetHairStrandStride( groom.mStrandCount, drawn ),
                .mWidthScale = as<f32>( groom.mStrandCount ) / as<f32>( drawn ),
                .mVertexCount = drawn * ( groom.mPointsPerStrand - 1 ) * kVerticesPerSegment,
                .mPoints = drawn * groom.mPointsPerStrand,
                .mFirstLight = points,
                .mFade = 1.0f - cards,
            } );
            points += draws.back().mPoints;

            strands += drawn;
        }

        return strands;
    }

    // The strands' geometry for one draw: what Hair_Vert reads.
    static auto GetStrandParameters( RasterContext &ctx, const Blackboard &b ) -> HairRasterParameters {
        const auto &hair{ b.Get<HairModuleInfo>() };

        return HairRasterParameters{
            .mPositions = ctx.GetAddress( hair.Get( HairStorage::ePositions ) ),
            .mGrooms = ctx.GetAddress( hair.Get( HairStorage::eGrooms ) ),
            .mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData ),
        };
    }

    auto HairModule::DrawStrands( RasterContext &ctx, const Blackboard &blackboard, HairRasterParameters parameters ) const -> void {
        for ( const auto &draw: mDraws ) {
            DrawStrands( ctx, blackboard, parameters, draw );
        }
    }

    auto HairModule::DrawStrands( RasterContext &ctx, const Blackboard &blackboard, HairRasterParameters parameters, const HairDraw &draw ) const -> void {
        const auto &hair{ blackboard.Get<HairModuleInfo>() };
        const auto &groom{ mWorld->GetGrooms()[draw.mGroom] };
        parameters.mGroom = draw.mGroom;
        parameters.mStride = draw.mStride;
        parameters.mWidthScale = draw.mWidthScale;
        parameters.mFirstLight = draw.mFirstLight;
        parameters.mFade = draw.mFade;

        if ( draw.mIsCards ) {
            const u64 first{ u64{ groom.mFirstCardPoint } * sizeof( float4 ) };
            parameters.mPositions = ctx.GetAddress( hair.Get( HairStorage::eCardPositions ) ) + first;
            parameters.mSides = ctx.GetAddress( hair.Get( HairStorage::eCardSides ) ) + first;
            parameters.mCards = ctx.GetAddress( hair.Get( HairStorage::eCards ) ) + u64{ groom.mFirstCard } * sizeof( HairCardRecord );
            parameters.mPrevious = 0;
            parameters.mCount = as<u32>( groom.mCards->mCards.size() );
            parameters.mPoints = groom.mCards->mPointsPerCard;
            parameters.mPicture = ctx.GetExternalSRV( groom.mCards->GetTexture( *RenderSystem::Get()->GetGpuDevice() ) );
            parameters.mSampler = ctx.GetSampler( hair.mSampler );
        }
        else {
            const u64 first{ u64{ groom.mFirstPoint } * sizeof( float4 ) };
            parameters.mPositions += first;
            parameters.mPrevious += parameters.mPrevious != 0 ? first : 0;
            parameters.mCount = groom.mStrandCount;
            parameters.mPoints = groom.mPointsPerStrand;
        }

        ctx.SetParameters( parameters );
        ctx.Draw( draw.mVertexCount );
    }

    // The strands' pipelines: what every pass shares.
    static auto GetStrandPipeline( cstr name ) -> FGPipelineDescription {
        return FGPipelineDescription{}
            .SetName( name )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthFormat( rhi::Format::eD32 )
            .PushShader( "Hair_Vert.slang", FGStageType::eVertex );
    }

    // Declares what Hair_Vert reads.
    static auto UseStrands( FGTask &task, const HairModuleInfo &data, FGBufferHandle camera ) -> void {
        for ( const auto buffer: { data.Get( HairStorage::ePositions ), data.Get( HairStorage::eGrooms ), data.Get( HairStorage::eCards ),
                  data.Get( HairStorage::eCardPositions ), data.Get( HairStorage::eCardSides ), camera } ) {
            task.Reads( FGPipelineStage::eVertexShader, buffer );
        }
    }

    auto HairModule::RegisterTransparency( FrameGraph &graph, u32 stage ) -> void {
        auto &info{ graph.GetOrCreate<HairModuleInfo>() };
        const auto &transparency{ graph.GetData<TransparencyModuleInfo>() };
        const bool occupancy{ stage == kTransparencyStageOccupancy };

        if ( !info.mGridPipeline.mHandle ) {
            info.mGridPipeline = graph.Create( GetStrandPipeline( "Hair_Grid" )
                .SetDepthWrite( false )
                .SetBlendEnable( false )
                .PushShader( "Hair_Frag.slang", FGStageType::ePixel ) );
        }

        const auto &data{ graph.GetData<HairModuleInfo>() };
        const auto camera{ graph.GetData<CameraModuleInfo>().mCameraData };

        auto task{ FGTask::Raster( occupancy ? "Hair_Occupancy" : "Hair_Splat" ) };
        UseStrands( task, data, camera );
        task.Reads( camera )
            .Reads( transparency.mFrame )
            .DepthAttachment( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget, FGResourceAccess::eRead );

        if ( occupancy ) {
            // Atomic ors and adds: the clients' passes overlap without barriers between them.
            task.WritesConcurrent( FGPipelineStage::ePixelShader, transparency.mOccupancy );
        }
        else {
            task.Reads( transparency.mWarp )
                .WritesConcurrent( FGPipelineStage::ePixelShader, transparency.mExtinction );
        }

        const auto [width, height]{ rhi::InferDimensions( mResolution ) };

        graph.AddTask( task.RunsWhen( [this] { return HasHair(); } )
            .Executes( [this, stage, width, height]( RasterContext &ctx, Blackboard &b ) {
            if ( mDraws.empty() || !mScene ) {
                return;
            }

            ctx.BeginRender( RenderBeginDescription{}
                .SetRenderArea( rhi::Rect{ as<i32>( width ), as<i32>( height ) } )
                .AddDepthTarget( b.Get<PrepassModuleInfo>().mPrepassDepthTarget, rhi::LoadOp::eLoad ) );
            ctx.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport( as<f32>( width ), as<f32>( height ) ) ) );
            ctx.Bind( b.Get<HairModuleInfo>().mGridPipeline );

            auto parameters{ GetStrandParameters( ctx, b ) };
            parameters.mStage = stage;
            DrawStrands( ctx, b, parameters );
            ctx.EndRender();
        } ) );
    }

    auto HairModule::RegisterHair( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<HairModuleInfo>() };
        const auto &transparency{ graph.GetData<TransparencyModuleInfo>() };

        // Both targets only ever add ( Hair_Frag ).
        const rhi::BlendState additive{
            .mEnabled = true,
            .mSrcColorFactor = rhi::BlendFactor::eOne,
            .mDstColorFactor = rhi::BlendFactor::eOne,
            .mColorOperation = rhi::BlendOperation::eAdd,
            .mSrcAlphaFactor = rhi::BlendFactor::eOne,
            .mDstAlphaFactor = rhi::BlendFactor::eOne,
            .mAlphaOperation = rhi::BlendOperation::eAdd,
        };

        info.mRenderPipeline = graph.Create( GetStrandPipeline( "Hair_Accumulate" )
            .SetDepthWrite( false )
            .SetBlendEnable( true )
            .SetAlphaBlendState( additive )
            .AddColorFormat( kTransparencyAccumulationFormat )
            .AddColorFormat( transparency.mExtinctionFormat )
            .PushShader( "Hair_Frag.slang", FGStageType::ePixel ) );

        const auto &data{ graph.GetData<HairModuleInfo>() };
        const auto camera{ graph.GetData<CameraModuleInfo>().mCameraData };

        auto task{ FGTask::Raster( "Hair_Render" ) };
        UseStrands( task, data, camera );
        task.Reads( FGPipelineStage::eVertexShader, data.mLight )
            .Reads( camera )
            .Reads( transparency.mFrame );

        if ( transparency.mOrderIndependent ) {
            task.Reads( transparency.mWarp )
                .Reads( transparency.mTransmittance )
                .Reads( transparency.mOpaque );
            ReadAirLight( task, graph );
        }

        task.DepthAttachment( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget, FGResourceAccess::eRead )
            .ColorAttachment( transparency.mAccumulation )
            .ColorAttachment( transparency.mExtinctionTarget );

        const auto [width, height]{ rhi::InferDimensions( mResolution ) };

        graph.AddTask( task.RunsWhen( [this] { return HasHair(); } )
            .Executes( [this, width, height]( RasterContext &ctx, Blackboard &b ) {
            MKT_BEGIN_PROFILER();

            if ( mDraws.empty() || !mScene ) {
                return;
            }

            const auto &hair{ b.Get<HairModuleInfo>() };
            const auto &targets{ b.Get<TransparencyModuleInfo>() };

            // The targets were cleared by TransparencyModule::RegisterClear; other clients add to them.
            ctx.BeginRender( RenderBeginDescription{}
                .SetRenderArea( rhi::Rect{ as<i32>( width ), as<i32>( height ) } )
                .AddRenderTarget( targets.mAccumulation, rhi::Color{ 0.0f }, rhi::LoadOp::eLoad )
                .AddRenderTarget( targets.mExtinctionTarget, rhi::Color{ 0.0f }, rhi::LoadOp::eLoad )
                .AddDepthTarget( b.Get<PrepassModuleInfo>().mPrepassDepthTarget, rhi::LoadOp::eLoad ) );
            ctx.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport( as<f32>( width ), as<f32>( height ) ) ) );
            ctx.Bind( hair.mRenderPipeline );

            auto parameters{ GetStrandParameters( ctx, b ) };
            parameters.mLight = ctx.GetAddress( hair.mLight );
            parameters.mStage = kTransparencyStageShade;
            DrawStrands( ctx, b, parameters );
            ctx.EndRender();
        } ) );
    }

    auto HairModule::RegisterHairShading( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<HairModuleInfo>() };
        info.mShadePipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Hair_Shade" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "HairShade_Comp.slang", FGStageType::eCompute ) );

        const auto &shadows{ graph.GetData<ShadowMapInfo>() };

        auto task{ FGTask::Compute( "Hair_Shade" ) };
        task.Reads( info.Get( HairStorage::ePositions ) )
            .Reads( info.Get( HairStorage::eGrooms ) )
            .Reads( info.Get( HairStorage::eDensity ) )
            .Reads( info.Get( HairStorage::eLooks ) )
            .Reads( info.Get( HairStorage::eCardPositions ) )
            .Reads( info.Get( HairStorage::eCardLooks ) )
            .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .Reads( graph.GetData<GeomShadingModuleInfo>().mIrradianceCubeRT )
            .Writes( info.mLight );

        ReadLights( task, graph );
        ReadAmbientLight( task, graph );
        ReadAirShadow( task, graph );

        ReadShadowMaps( task, shadows );

        if ( const auto *atmosphere{ graph.TryGetData<AtmosphereModuleInfo>() } ) {
            task.Reads( atmosphere->mParameters )
                .Reads( atmosphere->mTransmittance );
        }

        graph.AddTask( task.RunsWhen( [this] { return HasHair(); } )
            .Executes( [this]( ComputeContext &context, Blackboard &blackboard ) {
            if ( mDraws.empty() || !mScene ) {
                return;
            }

            // Matches HairShadeParameters in HairShade_Comp.slang.
            struct Parameters {
                u64 mPositions{};
                u64 mGrooms{};
                u64 mDensity{};
                u64 mCamera{};
                u64 mShadows{};
                u64 mLooks{};
                u64 mLight{};
                u32 mGroom{};
                u32 mStrands{};
                u32 mPoints{};
                u32 mCount{};
                u32 mStride{};
                u32 mFirstLight{};
                u32 mShadowRecords{};
                u32 mDispatchWidth{};
                u32 mIrradiance{ ~0u };
                u32 mSampler{};
                f32 mEnvironmentIntensity{};
            };

            // Image-based ambient light, as the terrain decides it.
            const auto source{ mScene->GetEnvironmentLightingSource() };
            const bool hasEnvironment{ source == scene::EnvironmentLightingSource::eAtmosphere ||
                                       ( source == scene::EnvironmentLightingSource::eEnvironmentMap && mScene->GetEnvironmentMaterial() ) };

            const auto &hair{ blackboard.Get<HairModuleInfo>() };
            const auto &shading{ blackboard.Get<GeomShadingModuleInfo>() };
            const auto &shadows{ blackboard.Get<ShadowMapInfo>() };
            Parameters parameters{
                .mGrooms = context.GetAddress( hair.Get( HairStorage::eGrooms ) ),
                .mDensity = context.GetAddress( hair.Get( HairStorage::eDensity ) ),
                .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                .mShadows = context.GetAddress( shadows.mRecordsBuffer ),
                .mLight = context.GetAddress( hair.mLight ),
                .mShadowRecords = shadows.mRecordCount,
            };

            if ( hasEnvironment ) {
                parameters.mIrradiance = context.GetSRV( shading.mIrradianceCubeRT );
                parameters.mSampler = context.GetSampler( shading.mSkyboxCubeSampler );
                parameters.mEnvironmentIntensity = mScene->GetEnvironmentIntensity();
            }

            context.Bind( hair.mShadePipeline );

            for ( const auto &draw: mDraws ) {
                const u32 groups{ ( draw.mPoints + kHairGroupSize - 1 ) / kHairGroupSize };
                const u32 across{ eastl::min( groups, kMaximumGroupsPerAxis ) };
                const auto &groom{ mWorld->GetGrooms()[draw.mGroom] };
                const u64 first{ draw.mIsCards ? groom.mFirstCardPoint : groom.mFirstPoint };
                parameters.mPositions = context.GetAddress( hair.Get( draw.mIsCards ? HairStorage::eCardPositions : HairStorage::ePositions ) ) + first * sizeof( float4 );
                parameters.mLooks = context.GetAddress( hair.Get( draw.mIsCards ? HairStorage::eCardLooks : HairStorage::eLooks ) ) + first * sizeof( uint2 );
                parameters.mStrands = draw.mIsCards ? as<u32>( groom.mCards->mCards.size() ) : groom.mStrandCount;
                parameters.mPoints = draw.mIsCards ? groom.mCards->mPointsPerCard : groom.mPointsPerStrand;
                parameters.mGroom = draw.mGroom;
                parameters.mCount = draw.mPoints;
                parameters.mStride = draw.mStride;
                parameters.mFirstLight = draw.mFirstLight;
                parameters.mDispatchWidth = across * kHairGroupSize;
                context.SetParameters( parameters );
                context.Dispatch( across, ( groups + across - 1 ) / across, 1 );
            }
        } ) );
    }

    auto HairModule::RegisterHairMotion( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<HairModuleInfo>() };
        info.mMotionPipeline = graph.Create( GetStrandPipeline( "Hair_Motion" )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .AddColorFormat( rhi::Format::eRGBA16_FLOAT )
            .PushShader( "HairMotion_Frag.slang", FGStageType::ePixel ) );

        const auto camera{ graph.GetData<CameraModuleInfo>().mCameraData };
        const auto &temporal{ graph.GetData<TemporalModuleInfo>() };

        auto task{ FGTask::Raster( "Hair_Motion" ) };
        UseStrands( task, info, camera );
        task.Reads( FGPipelineStage::eVertexShader, info.Get( HairStorage::ePreviousFrame ) )
            .Reads( camera )
            .Reads( temporal.mFrame )
            .DepthAttachment( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget, FGResourceAccess::eRead )
            .ColorAttachment( temporal.mMotion );

        const auto [width, height]{ rhi::InferDimensions( mResolution ) };

        graph.AddTask( task.RunsWhen( [this] { return HasHair(); } )
            .Executes( [this, width, height]( RasterContext &ctx, Blackboard &b ) {
            if ( mDraws.empty() || !mScene ) {
                return;
            }

            const auto &hair{ b.Get<HairModuleInfo>() };
            const auto &temporal{ b.Get<TemporalModuleInfo>() };
            ctx.BeginRender( RenderBeginDescription{}
                .SetRenderArea( rhi::Rect{ as<i32>( width ), as<i32>( height ) } )
                .AddRenderTarget( temporal.mMotion, rhi::Color{ 0.0f }, rhi::LoadOp::eLoad )
                .AddDepthTarget( b.Get<PrepassModuleInfo>().mPrepassDepthTarget, rhi::LoadOp::eLoad ) );
            ctx.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport( as<f32>( width ), as<f32>( height ) ) ) );
            ctx.Bind( hair.mMotionPipeline );

            auto parameters{ GetStrandParameters( ctx, b ) };
            parameters.mPrevious = ctx.GetAddress( hair.Get( HairStorage::ePreviousFrame ) );
            parameters.mTemporal = ctx.GetAddress( temporal.mFrame );
            DrawStrands( ctx, b, parameters );
            ctx.EndRender();
        } ) );
    }

    auto HairModule::RegisterHairDepth( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<HairModuleInfo>() };
        const auto &transparency{ graph.GetData<TransparencyModuleInfo>() };

        info.mDepthPipeline = graph.Create( GetStrandPipeline( "Hair_Depth" )
            .SetDepthWrite( true )
            .SetBlendEnable( false )
            .PushShader( "HairDepth_Frag.slang", FGStageType::ePixel ) );

        const auto &data{ graph.GetData<HairModuleInfo>() };
        auto task{ FGTask::Raster( "Hair_Depth" ) };
        UseStrands( task, data, graph.GetData<CameraModuleInfo>().mCameraData );

        // Where the hair ends up mostly opaque, its nearest fragment writes depth.
        task.Reads( transparency.mExtinctionTarget )
            .DepthAttachment( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget );

        const auto [width, height]{ rhi::InferDimensions( mResolution ) };

        graph.AddTask( task.RunsWhen( [this] { return HasHair(); } )
            .Executes( [this, width, height]( RasterContext &ctx, Blackboard &b ) {
            if ( mDraws.empty() || !mScene ) {
                return;
            }

            ctx.BeginRender( RenderBeginDescription{}
                .SetRenderArea( rhi::Rect{ as<i32>( width ), as<i32>( height ) } )
                .AddDepthTarget( b.Get<PrepassModuleInfo>().mPrepassDepthTarget, rhi::LoadOp::eLoad ) );
            ctx.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport( as<f32>( width ), as<f32>( height ) ) ) );
            ctx.Bind( b.Get<HairModuleInfo>().mDepthPipeline );

            auto parameters{ GetStrandParameters( ctx, b ) };
            parameters.mTransmittance = ctx.GetSRV( b.Get<TransparencyModuleInfo>().mExtinctionTarget );
            DrawStrands( ctx, b, parameters );
            ctx.EndRender();
        } ) );
    }

    auto HairModule::CanDrawActors( FrameGraph &graph ) const -> bool {
        return graph.TryGetData<HairModuleInfo>() != nullptr;
    }

    auto HairModule::SetActorShaders( FGPipelineDescription &pipeline ) const -> void {
        pipeline.PushShader( "Hair_Vert.slang", FGStageType::eVertex )
            .PushShader( "HairActor_Frag.slang", FGStageType::ePixel );
    }

    auto HairModule::DeclareActorReads( FrameGraph &graph, FGTask &task ) const -> void {
        UseStrands( task, graph.GetData<HairModuleInfo>(), graph.GetData<CameraModuleInfo>().mCameraData );
    }

    auto HairModule::DrawActors( RasterContext &context, Blackboard &blackboard, const ActorMask &mask ) const -> void {
        // Selected here: the path tracer has no raster strands to share the draws with.
        eastl::vector<HairDraw> draws{};
        ( void )SelectDraws( draws, false );

        auto parameters{ GetStrandParameters( context, blackboard ) };

        for ( const auto &draw: draws ) {
            parameters.mActor = mask.mGetValue( mWorld->GetGrooms()[draw.mGroom].mEntity );

            if ( parameters.mActor != 0 ) {
                DrawStrands( context, blackboard, parameters, draw );
            }
        }
    }

    // Keep in sync with base/HairShadow_Helpers.slang.
    struct HairShadowParameters {
        float4 mLight{}; /**< toward the sun, w 0; or a light's position and range */
        u64 mPositions{};
        u64 mGrooms{};
        u64 mRecords{};
        u32 mGroom{};
        u32 mStride{ 1 };
        f32 mWidthScale{ 1.0f };
        u32 mRecord{};
        u32 mFace{};
        f32 mMapSize{};
    };

    // Mirrors HairOpacityRecord in base/HairOpacityShadow_Helpers.slang.
    struct HairOpacityRecord {
        u64 mShadowRecords{};
        u32 mRecord{};
        u32 mCascadeCount{};
        uint4 mOpticalDepth{};
        uint4 mDepth{};
    };

    // The first directional light with a shadow record, or kMaxShadowLightsPerType.
    MKT_NODISCARD static auto GetHairShadowLight( const ShadowMapInfo &shadows ) -> u32 {
        for ( u32 light{}; light < kMaxShadowLightsPerType; ++light ) {
            if ( shadows.mDirectionalRecords[light] < shadows.mRecordCount ) {
                return light;
            }
        }

        return kMaxShadowLightsPerType;
    }

    // Opacity shadow maps ( base/HairOpacityShadow_Helpers ) for the first shadowed sun: per cascade,
    // a depth pass keeps the strand nearest the light and an additive pass sums the strands' optical
    // depth. Every groom near or out of view is drawn, at the camera's level of detail, every frame
    // ( strands move even when the cascade's casters are cached ).
    auto HairModule::RegisterHairShadows( FrameGraph &graph ) -> void {
        auto &opacity{ graph.GetOrCreate<HairOpacityInfo>() };

        for ( u32 cascade{}; cascade < HairOpacityInfo::kMaxCascades; ++cascade ) {
            opacity.mOpticalDepth[cascade] = graph.Create( FGTextureDescription{}
                .SetName( string::Format( "Hair_OpacityShadow_{}", cascade ).c_str() )
                .SetWidth( HairOpacityInfo::kResolution )
                .SetHeight( HairOpacityInfo::kResolution )
                .SetDimensions( rhi::TextureDimension::eTexture2D )
                .SetFormat( rhi::Format::eR16_FLOAT )
                .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource ) );

            opacity.mDepth[cascade] = graph.Create( FGTextureDescription{}
                .SetName( string::Format( "Hair_OpacityDepth_{}", cascade ).c_str() )
                .SetWidth( HairOpacityInfo::kResolution )
                .SetHeight( HairOpacityInfo::kResolution )
                .SetDimensions( rhi::TextureDimension::eTexture2D )
                .SetFormat( rhi::Format::eD32 )
                .SetUsage( rhi::TextureUsageFlagsBits::DepthTarget | rhi::TextureUsageFlagsBits::ShaderResource ) );
        }

        opacity.mRecord = graph.Create( FGBufferDescription{}
            .SetName( "Hair_OpacityRecord" )
            .SetSizeBytes( sizeof( HairOpacityRecord ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );

        const auto strandPipeline{ [&graph]( cstr name, cstr fragment, bool depth ) {
            auto description{ FGPipelineDescription{}
                .SetName( name )
                .SetPipelineType( rhi::PipelineType::eGraphics )
                .SetTopology( rhi::PrimitiveTopology::eTriangleList )
                .SetCullMode( rhi::CullMode::eNone )
                .SetDepthTest( depth )
                .SetDepthWrite( depth )
                .PushShader( "HairShadow_Vert.slang", FGStageType::eVertex )
                .PushShader( fragment, FGStageType::ePixel ) };

            if ( depth ) {
                description.SetDepthFormat( rhi::Format::eD32 );
            }
            else {
                // Optical depth adds up over every strand along the light ray.
                description.SetAlphaBlendState( rhi::BlendState{
                        .mSrcColorFactor = rhi::BlendFactor::eOne,
                        .mDstColorFactor = rhi::BlendFactor::eOne,
                        .mSrcAlphaFactor = rhi::BlendFactor::eOne,
                        .mDstAlphaFactor = rhi::BlendFactor::eOne,
                    } )
                    .AddColorFormat( rhi::Format::eR16_FLOAT );
            }

            return graph.Create( description );
        } };

        const auto depthPipeline{ strandPipeline( "Hair_OpacityDepthPipeline", "HairOpacityDepth_Frag.slang", true ) };
        const auto opacityPipeline{ strandPipeline( "Hair_OpacityPipeline", "HairOpacity_Frag.slang", false ) };

        graph.AddTask( FGTask::Transfer( "Hair_OpacityRecord" )
            .CopyDestination( opacity.mRecord )
            .Executes( [this]( TransferContext &ctx, Blackboard &b ) {
                const auto &shadows{ b.Get<ShadowMapInfo>() };
                const auto &info{ b.Get<HairOpacityInfo>() };
                const auto light{ GetHairShadowLight( shadows ) };

                eastl::vector<HairDraw> draws{};
                if ( mScene && light < kMaxShadowLightsPerType ) {
                    [[maybe_unused]] const auto selected{ SelectDraws( draws, true ) };
                }

                const bool casting{ !draws.empty() };

                HairOpacityRecord record{};

                if ( casting ) {
                    record = {
                        .mShadowRecords = ctx.GetAddress( shadows.mRecordsBuffer ),
                        .mRecord = shadows.mDirectionalRecords[light],
                        .mCascadeCount = glm::min( shadows.mDirectionalCascadeCount, HairOpacityInfo::kMaxCascades ),
                        .mOpticalDepth = { ctx.GetSRV( info.mOpticalDepth[0] ), ctx.GetSRV( info.mOpticalDepth[1] ),
                            ctx.GetSRV( info.mOpticalDepth[2] ), ctx.GetSRV( info.mOpticalDepth[3] ) },
                        .mDepth = { ctx.GetSRV( info.mDepth[0] ), ctx.GetSRV( info.mDepth[1] ),
                            ctx.GetSRV( info.mDepth[2] ), ctx.GetSRV( info.mDepth[3] ) },
                    };
                }

                ctx.UploadValue( info.mRecord, 0, record );
            } ) );

        const auto &data{ graph.GetData<HairModuleInfo>() };
        const auto &shadow{ graph.GetData<ShadowMapInfo>() };

        auto task{ FGTask::Raster( "Hair_OpacityShadows" ) };

        for ( const auto buffer: { data.Get( HairStorage::ePositions ), data.Get( HairStorage::eGrooms ), shadow.mRecordsBuffer } ) {
            task.Reads( FGPipelineStage::eVertexShader, buffer );
        }

        for ( u32 cascade{}; cascade < HairOpacityInfo::kMaxCascades; ++cascade ) {
            task.DepthAttachment( opacity.mDepth[cascade] )
                .ColorAttachment( opacity.mOpticalDepth[cascade] );
        }

        graph.AddTask( task.RunsWhen( [this] { return HasHair() && HasShadowLight( mScene, LightType::eDirectional ); } )
            .Executes( [this, depthPipeline, opacityPipeline]( RasterContext &ctx, Blackboard &b ) {
            SelectDraws( mShadowDraws, true );

            const auto &hair{ b.Get<HairModuleInfo>() };
            const auto &shadows{ b.Get<ShadowMapInfo>() };
            const auto &info{ b.Get<HairOpacityInfo>() };
            const auto light{ GetHairShadowLight( shadows ) };

            if ( mShadowDraws.empty() || !mScene || light >= kMaxShadowLightsPerType ) {
                return;
            }

            constexpr u32 size{ HairOpacityInfo::kResolution };

            HairShadowParameters parameters{
                .mLight = float4{ glm::normalize( shadows.mDirectionalToLight[light] ), 0.0f },
                .mPositions = ctx.GetAddress( hair.Get( HairStorage::ePositions ) ),
                .mGrooms = ctx.GetAddress( hair.Get( HairStorage::eGrooms ) ),
                .mRecords = ctx.GetAddress( shadows.mRecordsBuffer ),
                .mRecord = shadows.mDirectionalRecords[light],
                .mMapSize = as<f32>( size ),
            };

            const auto cascades{ glm::min( shadows.mDirectionalCascadeCount, HairOpacityInfo::kMaxCascades ) };

            for ( u32 cascade{}; cascade < cascades; ++cascade ) {
                parameters.mFace = cascade;

                const auto drawStrands{ [&]( FGPipelineHandle pipeline ) {
                    ctx.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport( as<f32>( size ), as<f32>( size ) ) ) );
                    ctx.Bind( pipeline );

                    for ( const auto &draw: mShadowDraws ) {
                        parameters.mGroom = draw.mGroom;
                        parameters.mStride = draw.mStride;
                        parameters.mWidthScale = draw.mWidthScale;
                        ctx.SetParameters( parameters );
                        ctx.Draw( draw.mVertexCount );
                    }
                } };

                // The nearest strand, then the optical depth of them all.
                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ as<i32>( size ), as<i32>( size ) } )
                    .AddDepthTarget( info.mDepth[cascade], rhi::LoadOp::eClear ) );
                drawStrands( depthPipeline );
                ctx.EndRender();

                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ as<i32>( size ), as<i32>( size ) } )
                    .AddRenderTarget( info.mOpticalDepth[cascade], rhi::Color{}, rhi::LoadOp::eClear ) );
                drawStrands( opacityPipeline );
                ctx.EndRender();
            }
        } ) );
    }

    // Point and spot lights hold hair as they hold meshes: the nearest thing per texel. A strand
    // thinner than a texel covers its share of them ( HairLocalShadow_Frag ).
    auto HairModule::RegisterHairLocalShadows( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Hair_LocalShadowPipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( true )
            .SetDepthFormat( rhi::Format::eD32 )
            .PushShader( "HairShadow_Vert.slang", FGStageType::eVertex )
            .PushShader( "HairLocalShadow_Frag.slang", FGStageType::ePixel ) ) };

        const auto &data{ graph.GetData<HairModuleInfo>() };
        const auto &shadow{ graph.GetData<ShadowMapInfo>() };

        auto task{ FGTask::Raster( "Hair_LocalShadows" ) };

        for ( const auto buffer: { data.Get( HairStorage::ePositions ), data.Get( HairStorage::eGrooms ), shadow.mRecordsBuffer } ) {
            task.Reads( FGPipelineStage::eVertexShader, buffer );
        }

        for ( u32 light{}; light < kMaxShadowLightsPerType; ++light ) {
            task.DepthAttachment( shadow.mSpot[light] );

            for ( const auto face: shadow.mPoint[light] ) {
                task.DepthAttachment( face );
            }
        }

        const auto hasLocalShadows{ [this] {
            return HasHair() && ( HasShadowLight( mScene, LightType::ePoint ) || HasShadowLight( mScene, LightType::eSpot ) );
        } };

        graph.AddTask( task.RunsWhen( hasLocalShadows ).Executes( [this, pipeline]( RasterContext &ctx, Blackboard &b ) {
            const auto &hair{ b.Get<HairModuleInfo>() };
            const auto &shadows{ b.Get<ShadowMapInfo>() };

            eastl::vector<HairDraw> draws{};
            ( void )SelectDraws( draws, true );

            HairShadowParameters parameters{
                .mPositions = ctx.GetAddress( hair.Get( HairStorage::ePositions ) ),
                .mGrooms = ctx.GetAddress( hair.Get( HairStorage::eGrooms ) ),
                .mRecords = ctx.GetAddress( shadows.mRecordsBuffer ),
            };

            for ( const auto &view: shadows.mLocalViews ) {
                const auto isReached{ [&]( const HairDraw &draw ) {
                    const auto &groom{ mWorld->GetGrooms()[draw.mGroom] };
                    const float3 light{ view.mPositionRange };
                    const auto nearest{ glm::clamp( light, groom.mMinimum, groom.mMaximum ) };
                    return glm::distance( light, nearest ) < view.mPositionRange.w && !IsOutsideView( view.mViewProjection, groom.mMinimum, groom.mMaximum );
                } };

                if ( eastl::none_of( draws.begin(), draws.end(), isReached ) ) {
                    continue;
                }

                const auto size{ as<i32>( view.mSize ) };
                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ size, size } )
                    .AddDepthTarget( view.mTarget, rhi::LoadOp::eLoad ) );
                ctx.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport( as<f32>( size ), as<f32>( size ) ) ) );
                ctx.Bind( pipeline );

                parameters.mLight = view.mPositionRange;
                parameters.mRecord = view.mRecord;
                parameters.mFace = view.mFace;
                parameters.mMapSize = as<f32>( view.mSize );

                for ( const auto &draw: draws ) {
                    if ( !isReached( draw ) ) {
                        continue;
                    }

                    parameters.mGroom = draw.mGroom;
                    parameters.mStride = draw.mStride;
                    parameters.mWidthScale = draw.mWidthScale;
                    ctx.SetParameters( parameters );
                    ctx.Draw( draw.mVertexCount );
                }

                ctx.EndRender();
            }
        } ) );
    }
}// namespace mikoto::renderer
