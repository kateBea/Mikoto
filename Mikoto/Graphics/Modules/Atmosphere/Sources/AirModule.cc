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

#include <glm/glm.hpp>
#include <glm/gtx/compatibility.hpp>

#include <EASTL/sort.h>

#include <Core/Profiler.hh>

#include <FrameGraph/CommandContext.hh>

#include <Graphics/Core/WorldRenderState.hh>
#include <Graphics/Forward/ViewFrame.hh>
#include <Graphics/Modules/Atmosphere/AirModule.hh>
#include <Graphics/Modules/Atmosphere/AtmosphereParameters.hh>
#include <Graphics/Modules/Atmosphere/CloudsModule.hh>
#include <Graphics/Modules/Atmosphere/Smoke.hh>
#include <Graphics/Modules/Atmosphere/Volumes.hh>
#include <Graphics/Modules/Geometry/PrepassModule.hh>
#include <Graphics/Modules/Lighting/IndirectLightingModule.hh>
#include <Graphics/Modules/Lighting/ShadowMappingModule.hh>
#include <Graphics/Modules/PostProcessing/CameraModule.hh>
#include <Graphics/Modules/Surfaces/GeometryShadingModule.hh>

#include <Material/VolumeMaterial.hh>

#include <Scene/Camera.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

// Original implementation from https://github.com/SausageTaste/mirinae
// based on Epic Games paper https://sebh.github.io/publications/egsr2020.pdf

namespace mikoto::graphics {

    using namespace core;
    using namespace rhi;
    using namespace mikoto::core;
    using namespace mikoto::scene;
    using namespace mikoto::material;
    using namespace mikoto::rhi;

    // =================================================
    // The atmosphere
    // =================================================

    // Matches AtmosphereDrawParams in Atmosphere_Common.slang.
    struct AtmosphereParameters {
        SPointer mAtmosphere{};
        SPointer mCamera{};
        core::u32 mTransmittance{};
        core::u32 mMultipleScattering{};
        core::u32 mSkyView{};
        core::u32 mSource{};
        core::u32 mDepth{};
        core::u32 mSampler{};
        core::u32 mStage{};
        core::u32 mFace{};
        core::u32 mHazeRadiance{};
        core::u32 mHazeTransmittance{};
    };

    static auto CreateAtmosphereTexture( FrameGraph& graph, core::cstr name, core::u32 width, core::u32 height,
        rhi::TextureDimension dimension = rhi::TextureDimension::eTexture2D ) -> FGTextureHandle {
        return graph.Create( FGTextureDescription{}
            .SetName( name )
            .SetWidth( width )
            .SetHeight( height )
            .SetDimensions( dimension )
            .SetFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource ) );
    }

    AtmosphereModule::AtmosphereModule( rhi::RenderResolution resolution )
        : mResolution{ resolution } {
    }

    auto AtmosphereModule::IsEnabled() const -> bool {
        return mEnabled;
    }

    auto AtmosphereModule::Prepare( const ViewFrame &frame, FrameGraph &graph ) -> bool {
        MKT_BEGIN_PROFILER();

        const auto *scene{ frame.mWorld };
        mCamera = frame.mCamera;
        mSkyVisible = frame.mBackground != SceneBackgroundType::eClearColor;

        auto& sunLight{ graph.GetOrCreate<AtmosphereModuleInfo>().mSunLight };
        sunLight.reset();

        const bool wasEnabled{ mEnabled };
        mEnabled = scene && mCamera && scene->GetSkySource() == scene::SkyLightSource::eAtmosphere;

        if ( !mEnabled ) {
            if ( mConfigured && !wasEnabled ) {
                return false;
            }

            std::initializer_list<cstr> names{ 
                "Atmosphere_Upload", 
                "Atmosphere_Transmittance", 
                "Atmosphere_MultipleScattering",
                "Atmosphere_SkyView", 
                "Atmosphere_Environment", 
                "Atmosphere_AerialPerspective",
                "Atmosphere_SceneCopy",
                "Atmosphere_Composite", 
                "Atmosphere_Sun",
            };

            for ( cstr name : names ) {
                if ( graph.IsPassPresent( name ) ) {
                    graph.DisablePass( name );
                }
            }

            mInitialized = false;
            mConfigured = true;

            return wasEnabled;
        }

        auto settings{ scene->GetAtmosphereSettings() };
        settings.Sanitize();

        const auto sun{ FindAtmosphereSun( *scene, settings ) };
        sunLight = sun.mLight;

        // Only the medium affects these two tables. Changing camera scale,
        // haze range or a sun angle must not rebuild angle-independent LUTs.
        const bool mediumChanged{ !mInitialized || !IsSameAtmosphereMedium( settings, mSettings ) };
        const bool environmentChanged{ mediumChanged || core::float3{ mData.mSunDirection } != sun.mDirection ||
                                       core::float3{ mData.mSunIlluminance } != sun.mIlluminance };
        const bool aerialChanged{ !mInitialized || mSettings.mAerialPerspective != settings.mAerialPerspective };

        // The sky LUT depends on the observer's radius and the sun angle
        // relative to the observer's radial up.
        const core::float3 observer{ core::float3{ 0.0f, settings.mPlanetRadius, 0.0f } +
            ( mCamera->GetPosition() - core::float3{ 0.0f, settings.mGroundHeight, 0.0f } ) / settings.mWorldUnitsPerKilometer };
        const core::f32 radius{ glm::length( observer ) };
        const core::f32 altitude{ glm::max( radius - settings.mPlanetRadius, 0.01f ) };
        const core::f32 sunZenith{ radius > 1e-4f ? glm::dot( observer / radius, sun.mDirection ) : sun.mDirection.y };
        const bool skyChanged{ environmentChanged || mData.mView.x != altitude || mData.mView.w != sunZenith };

        mSettings = settings;
        mData = MakeAtmosphereData( settings, sun );
        mData.mSunIlluminance.w = mSkyVisible ? 1.0f : 0.0f;
        mData.mView = core::float4{ altitude, settings.mAerialPerspective ? 1.0f : 0.0f, mCamera->IsOrthographic() ? 1.0f : 0.0f, sunZenith };

        if ( !mInitialized ) {
            graph.EnablePass( "Atmosphere_Upload" );

            if ( graph.IsPassPresent( "Atmosphere_Composite" ) ) {
                graph.EnablePass( "Atmosphere_SceneCopy" );
                graph.EnablePass( "Atmosphere_Composite" );
                graph.EnablePass( "Atmosphere_Sun" );
            }
        }

        if ( mediumChanged ) {
            graph.EnablePass( "Atmosphere_Transmittance" );
            graph.EnablePass( "Atmosphere_MultipleScattering" );
        }

        if ( skyChanged ) {
            graph.EnablePass( "Atmosphere_SkyView" );
        }

        if ( environmentChanged && graph.IsPassPresent( "Atmosphere_Environment" ) ) {
            graph.EnablePass( "Atmosphere_Environment" );
        }

        if ( aerialChanged && graph.IsPassPresent( "Atmosphere_AerialPerspective" ) ) {
            if ( settings.mAerialPerspective ) {
                graph.EnablePass( "Atmosphere_AerialPerspective" );
            }
            else {
                graph.DisablePass( "Atmosphere_AerialPerspective" );
            }
        }

        mInitialized = true;
        mConfigured = true;

        return environmentChanged;
    }

    auto AtmosphereModule::RegisterParameterUpload( FrameGraph& graph ) -> void {
        mInitialized = false;
        mConfigured = false;
        mEnabled = false;

        auto& info{ graph.GetOrCreate<AtmosphereModuleInfo>() };
        info.mParameters = graph.Create( FGBufferDescription{}
            .SetName( "Atmosphere_Parameters" )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( sizeof( AtmosphereData ) )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );

        graph.AddTask( FGTask::Transfer( "Atmosphere_Upload", kPassGroup )
            .CopyDestination( graph.GetData<AtmosphereModuleInfo>().mParameters )
            .Executes( [this]( TransferContext& ctx, core::Blackboard& b ) {
                ctx.Upload( b.Get<AtmosphereModuleInfo>().mParameters, 0, &mData, sizeof( mData ) );
            } ) );
    }

    auto AtmosphereModule::RegisterTransmittance( FrameGraph& graph ) -> void {
        auto& info{ graph.GetOrCreate<AtmosphereModuleInfo>() };

        info.mSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Atmosphere_ClampLinear" )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eClampToEdge ) );

        info.mTransmittance = CreateAtmosphereTexture( graph, "Atmosphere_TransmittanceLUT", 256, 64 );

        auto pipeline{ FGPipelineDescription{}
            .SetName( "Atmosphere_LUT" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .AddColorFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "Atmosphere_Lut_Frag.slang", FGStageType::ePixel ) };
        info.mLutPipeline = graph.Create( pipeline );

        RegisterLookupTablePass( graph, "Atmosphere_Transmittance", info.mTransmittance, 0 );
    }

    auto AtmosphereModule::RegisterMultipleScattering( FrameGraph& graph ) -> void {
        auto& info{ graph.GetOrCreate<AtmosphereModuleInfo>() };

        constexpr core::u32 resolution{ 32 };
        info.mMultipleScattering = graph.Create( FGTextureDescription{}
            .SetName( "Atmosphere_MultipleScatteringLUT" )
            .SetWidth( resolution )
            .SetHeight( resolution )
            .SetFormat( rhi::Format::eRGBA16_FLOAT )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess ) );

        const auto pipeline{ graph.CreateCompute( "Atmosphere_MultipleScattering_Pipeline", "Atmosphere_MultipleScattering_Comp.slang" ) };

        const auto& data{ graph.GetData<AtmosphereModuleInfo>() };

        graph.AddTask( FGTask::Compute( "Atmosphere_MultipleScattering", kPassGroup )
            .Reads( data.mParameters )
            .Reads( data.mTransmittance )
            .Writes( data.mMultipleScattering )
            .RunsWhenWoken()
            .Executes( [pipeline]( ComputeContext& ctx, core::Blackboard& blackboard ) {
                const auto& data{ blackboard.Get<AtmosphereModuleInfo>() };

                struct Parameters {
                    SPointer mAtmosphere{};
                    core::u32 mTransmittance{};
                    core::u32 mSampler{};
                    core::u32 mOutput{};
                } params{
                    .mAtmosphere = ctx.GetAddress( data.mParameters ),
                    .mTransmittance = ctx.GetSRV( data.mTransmittance ),
                    .mSampler = ctx.GetSampler( data.mSampler ),
                    .mOutput = ctx.GetUAV( data.mMultipleScattering )
                };

                ctx.SetParameters( params );
                ctx.Bind( pipeline );
                ctx.Dispatch( resolution, resolution, 1 );
            } ) );
    }

    auto AtmosphereModule::RegisterSkyView( FrameGraph& graph ) -> void {
        auto& info{ graph.GetOrCreate<AtmosphereModuleInfo>() };
        info.mSkyView = CreateAtmosphereTexture( graph, "Atmosphere_SkyViewLUT", 192, 108 );
        RegisterLookupTablePass( graph, "Atmosphere_SkyView", info.mSkyView, 2 );
    }

    auto AtmosphereModule::RegisterEnvironment( FrameGraph& graph ) -> void {
        auto& info{ graph.GetOrCreate<AtmosphereModuleInfo>() };
        info.mEnvironmentCube = CreateAtmosphereTexture( graph, "Atmosphere_EnvironmentCube", 128, 128, rhi::TextureDimension::eTextureCube );
        RegisterLookupTablePass( graph, "Atmosphere_Environment", info.mEnvironmentCube, 3 );
    }

    // Light and transmittance apart, both in color: one gray alpha would lose the red of distant hills at dusk.
    auto AtmosphereModule::RegisterAerialPerspective( FrameGraph& graph ) -> void {
        constexpr core::u32 kHazeSize{ 32 };
        constexpr core::u32 kHazeGroup{ 4 };
        auto haze{ FGTextureDescription{}
            .SetWidth( kHazeSize )
            .SetHeight( kHazeSize )
            .SetDepth( kHazeSize )
            .SetDimensions( rhi::TextureDimension::eTexture3D )
            .SetFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess ) };

        auto& info{ graph.GetOrCreate<AtmosphereModuleInfo>() };
        info.mHazeRadiance = graph.Create( haze.SetName( "Atmosphere_HazeRadiance" ) );
        info.mHazeTransmittance = graph.Create( haze.SetName( "Atmosphere_HazeTransmittance" ) );

        const auto pipeline{ graph.CreateCompute( "Atmosphere_Haze", "Atmosphere_Haze_Comp.slang" ) };

        graph.AddTask( FGTask::Compute( "Atmosphere_AerialPerspective", kPassGroup )
            .Reads( info.mParameters )
            .Reads( info.mTransmittance )
            .Reads( info.mMultipleScattering )
            .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .Writes( info.mHazeRadiance )
            .Writes( info.mHazeTransmittance )
            .Executes( [pipeline]( ComputeContext& ctx, core::Blackboard& blackboard ) {
                const auto& info{ blackboard.Get<AtmosphereModuleInfo>() };
                ctx.SetParameters( AtmosphereParameters{
                    .mAtmosphere = ctx.GetAddress( info.mParameters ),
                    .mCamera = ctx.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mTransmittance = ctx.GetSRV( info.mTransmittance ),
                    .mMultipleScattering = ctx.GetSRV( info.mMultipleScattering ),
                    .mSampler = ctx.GetSampler( info.mSampler ),
                    .mHazeRadiance = ctx.GetUAV( info.mHazeRadiance ),
                    .mHazeTransmittance = ctx.GetUAV( info.mHazeTransmittance ),
                } );
                ctx.Bind( pipeline );
                ctx.Dispatch( kHazeSize / kHazeGroup, kHazeSize / kHazeGroup, kHazeSize / kHazeGroup );
            } ) );
    }

    auto AtmosphereModule::RegisterLookupTablePass( FrameGraph& graph, core::cstr name, FGTextureHandle output, core::u32 stage ) -> void {
        const auto& data{ graph.GetData<AtmosphereModuleInfo>() };

        auto task{ FGTask::Raster( name, kPassGroup ) };

        task.ColorAttachment( output )
            .Reads( data.mParameters );

        if ( stage > 0 ) {
            task.Reads( data.mTransmittance );
        }

        if ( stage > 1 ) {
            task.Reads( data.mMultipleScattering );
        }

        if ( stage == 2 ) {
            task.Reads( graph.GetData<CameraModuleInfo>().mCameraData );
        }

        graph.AddTask( task.RunsWhenWoken().Executes( [this, stage]( RasterContext& ctx, core::Blackboard& b ) {
            const core::u32 faces{ stage == 3 ? 6u : 1u };

            for ( core::u32 face{}; face < faces; ++face ) {
                Draw( ctx, b, stage, face );
            }
        } ) );
    }

    auto AtmosphereModule::RegisterSceneCopy( FrameGraph& graph ) -> void {
        auto& info{ graph.GetOrCreate<AtmosphereModuleInfo>() };
        
        const auto [width, height]{ InferDimensions( mResolution ) };
        
        // Cleared and filled by Atmosphere_SceneCopy, read by the composite and sun in
        // the same frame: it aliases other per-frame memory.
        info.mSceneCopy = graph.CreateTransient( FGTextureDescription{}
            .SetName( "Atmosphere_SceneCopyHDR" )
            .SetWidth( width )
            .SetHeight( height )
            .SetFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource ) );

        info.mCompositePipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Atmosphere_Composite" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .AddColorFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "Atmosphere_Composite_Frag.slang", FGStageType::ePixel ) );

        RegisterCompositePass( graph, 5 );
    }

    auto AtmosphereModule::RegisterComposite( FrameGraph& graph ) -> void {
        RegisterCompositePass( graph, 6 );
    }

    auto AtmosphereModule::RegisterSun( FrameGraph& graph ) -> void {
        auto& info{ graph.GetOrCreate<AtmosphereModuleInfo>() };
        info.mSunPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Atmosphere_Sun" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( false )
            .SetDepthFormat( rhi::Format::eD32 )
            .SetBlendEnable( false )
            .AddColorFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .PushShader( "Atmosphere_Sun_Vert.slang", FGStageType::eVertex )
            .PushShader( "Atmosphere_Composite_Frag.slang", FGStageType::ePixel ) );
        RegisterCompositePass( graph, 7 );
    }

    auto AtmosphereModule::RegisterCompositePass( FrameGraph& graph, core::u32 stage ) -> void {

        const auto& info{ graph.GetData<AtmosphereModuleInfo>() };
        const auto color{ graph.GetData<GeomShadingModuleInfo>().mColorImage };

        auto task{ FGTask::Raster( stage == 5 ? "Atmosphere_SceneCopy" : stage == 6 ? "Atmosphere_Composite" : "Atmosphere_Sun", kPassGroup ) };

        task.Reads( stage == 5 ? color : info.mSceneCopy )
            .ColorAttachment( stage == 5 ? info.mSceneCopy : color );

        if ( stage >= 6 ) {
            task.Reads( info.mParameters )
                .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
                .Uses( stage == 7 ? FGPipelineStage::eDepthTarget : FGPipelineStage::ePixelShader, graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget, FGResourceAccess::eRead );

            task.Reads( info.mSkyView ).Reads( info.mTransmittance );
            ReadLightShafts( task, graph );
        }

        graph.AddTask( task.Executes( [this, stage]( RasterContext& ctx, core::Blackboard& b ) {
            Draw( ctx, b, stage );
        } ) );
    }

    auto AtmosphereModule::Draw( RasterContext& ctx, core::Blackboard& b, core::u32 stage, core::u32 face ) -> void {
        const auto& info{ b.Get<AtmosphereModuleInfo>() };

        const AtmosphereParameters params{
            // The scene copy ( stage 5 ) only samples the source and returns.
            .mAtmosphere = stage == 5 ? SPointer{} : ctx.GetAddress( info.mParameters ),
            .mCamera = stage == 2 || stage >= 6 ? ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData ) : SPointer{},
            .mTransmittance = stage == 0 || stage == 5 ? 0 : ctx.GetSRV( info.mTransmittance ),
            .mMultipleScattering = stage == 2 || stage == 3 ? ctx.GetSRV( info.mMultipleScattering ) : 0,
            .mSkyView = stage >= 6 ? ctx.GetSRV( info.mSkyView ) : 0,
            .mSource = stage >= 5 ? ctx.GetSRV( stage == 5 ? b.Get<GeomShadingModuleInfo>().mColorImage : info.mSceneCopy ) : 0,
            .mDepth = stage == 6 ? ctx.GetSRV( b.Get<PrepassModuleInfo>().mPrepassDepthTarget ) : 0,
            .mSampler = ctx.GetSampler( info.mSampler ),
            .mStage = stage,
            .mFace = face,
        };

        ctx.SetParameters( params );

        auto [width, height]{ InferDimensions( mResolution ) };

        FGTextureHandle target{};
        FGPipelineHandle pipeline{ info.mLutPipeline };

        switch ( stage ) {
            case 0: {
                width = 256;
                height = 64;
                target = info.mTransmittance;
                break;
            }

            case 2: {
                width = 192;
                height = 108;
                target = info.mSkyView;
                break;
            }

            case 3: {
                width = 128;
                height = 128;
                target = info.mEnvironmentCube;
                break;
            }

            case 5: {
                target = info.mSceneCopy;
                pipeline = info.mCompositePipeline;
                break;
            }

            default: {
                target = b.Get<GeomShadingModuleInfo>().mColorImage;
                pipeline = stage == 7 ? info.mSunPipeline : info.mCompositePipeline;
                break;
            }
        }

        auto render{ RenderBeginDescription{}
            .SetRenderArea( rhi::Rect{ static_cast<core::i32>( width ), static_cast<core::i32>( height ) } )
            .AddRenderTarget( target, rhi::Color{}, stage == 7 ? rhi::LoadOp::eLoad : rhi::LoadOp::eClear, face ) };

        if ( stage == 7 ) {
            render.AddDepthTarget( b.Get<PrepassModuleInfo>().mPrepassDepthTarget, rhi::LoadOp::eLoad );
        }

        ctx.BeginRender( render );
        ctx.SetViewport( rhi::ViewportState{}
            .AddViewportAndScissorRect( rhi::Viewport( width, height ) ) );
        ctx.Bind( pipeline );
        ctx.Draw( 3 );
        ctx.EndRender();
    }

    auto AtmosphereModule::GetData() const -> const AtmosphereData& {
        return mData;
    }

    auto AtmosphereSettings::Sanitize() -> void {
        const auto clamp{ []( core::f32 &value, core::f32 minimum, core::f32 maximum ) {
            value = glm::clamp( value, minimum, maximum );
        } };

        clamp( mPlanetRadius, 100.0f, 10000.0f );
        clamp( mAtmosphereHeight, 10.0f, 200.0f );
        clamp( mWorldUnitsPerKilometer, 1.0f, 1000000.0f );
        clamp( mGroundHeight, -1000000.0f, 1000000.0f );
        clamp( mRayleighScale, 0.0f, 10.0f );
        clamp( mMieScale, 0.0f, 10.0f );
        clamp( mOzoneScale, 0.0f, 10.0f );
        clamp( mMieAnisotropy, -0.95f, 0.95f );
        clamp( mGroundAlbedo, 0.0f, 0.95f );
        clamp( mSunElevation, -90.0f, 90.0f );
        clamp( mSunAzimuth, -360.0f, 360.0f );
        clamp( mSunIlluminance, 0.0f, kMaxSunIlluminance );
        clamp( mSunAngularRadius, 0.01f, 2.0f );
        clamp( mAerialDistance, 1.0f, 256.0f );
    }

    // =================================================
    // Volumes
    // =================================================

    // https://alextardif.com/ParticipatingMedia.html

    struct VolumeEntry {
        u64 mID{};
        VolumeRecord mRecord{};
        VolumeMaterialHandle mMaterial{};
    };

    static auto VolumeHash( const void *data, usize bytes ) -> u64 {
        u64 hash{ 1469598103934665603ull };
        const auto *values{ static_cast<const ubyte *>( data ) };
        for ( usize i{}; i < bytes; ++i ) {
            hash = ( hash ^ values[i] ) * 1099511628211ull;
        }

        return hash;
    }

    struct VolumeMajorantGrid {
        uint3 mDimensions{};
        eastl::vector<f32> mValues{};
    };

    // Include every texel whose trilinear filter can touch a coarse cell.
    // These are upper bounds, not averages: underestimates bias null tracking.
    static auto BuildVolumeMajorants( uint3 size, const eastl::vector<f32> &density ) -> VolumeMajorantGrid {
        VolumeMajorantGrid result{};
        result.mDimensions = glm::max( ( size - 1u + 7u ) / 8u, uint3{ 1 } );
        const auto cells{ result.mDimensions };
        result.mValues.resize( usize( cells.x ) * cells.y * cells.z );
        for ( u32 z{}; z < cells.z; ++z ) {
            for ( u32 y{}; y < cells.y; ++y ) {
                for ( u32 x{}; x < cells.x; ++x ) {
                    const uint3 cell{ x, y, z };
                    const uint3 lo{ cell * ( size - 1u ) / cells };
                    const uint3 hi{ ( ( cell + 1u ) * ( size - 1u ) + cells - 1u ) / cells };
                    f32 maximum{};
                    for ( u32 iz{ lo.z }; iz <= hi.z; ++iz ) {
                        for ( u32 iy{ lo.y }; iy <= hi.y; ++iy ) {
                            for ( u32 ix{ lo.x }; ix <= hi.x; ++ix ) {
                                maximum = glm::max( maximum, density[ix + usize( size.x ) * ( iy + usize( size.y ) * iz )] );
                            }
                        }
                    }
                    result.mValues[x + usize( cells.x ) * ( y + usize( cells.y ) * z )] = maximum;
                }
            }
        }
        return result;
    }

    static auto MakeVolumeRecord( const VolumeMaterial &material, float4x4 world, float3 dimensions,
        f32 referenceHeight, f32 multiplier, bool sphere, bool casts, bool receives, float3 wind ) -> VolumeRecord {
        const auto &s{ material.GetSettings() };
        const MediumProperties properties{
            .mAbsorption = s.mAbsorption,
            .mScattering = s.mScattering
        };

        VolumeRecord result{};
        result.mColorGradient = material.GetColorGradient();
        result.mGraph = material.GetGraph()->GetProgram().GetBinding();
        result.mWorldToLocal = glm::inverse( world * glm::scale( float4x4{ 1 }, dimensions ) );
        result.mAbsorptionDensity = float4{ s.mAbsorption, s.mDensity * multiplier };
        result.mScatteringPhase = float4{ s.mScattering, s.mAnisotropy };
        result.mDimensionsHeight = float4{ dimensions, referenceHeight };
        result.mNoise = float4{ s.mNoiseScale, s.mErosionScale, s.mErosion, s.mCoverage };
        // Cloudscapes are evaluated by the raster cloud march only. Generic volume consumers ( the
        // path tracer, fog ) approximate them with seeded procedural formations.
        const auto model{ s.mDensityModel == VolumeDensityModel::eCloudscape ? VolumeDensityModel::eProceduralCloud : s.mDensityModel };
        result.mFlags = uint4{ sphere, as<u32>( model ), casts, receives };
        result.mWindOctaves = float4{ wind, as<f32>( s.mOctaves ) };
        result.mCloudPattern = uint4{ s.mCloudFormationCount, s.mCloudSeed, 0, 0 };
        result.mCloudProfile = float4{ as<f32>( s.mCloudForm ), s.mCloudProfileDepth,
            s.mCloudFormationScale, s.mCloudFormationVariation };
        result.mCloudWeather = float4{ s.mWeatherScale, s.mCoverageVariation,
            s.mCloudTypeVariation, s.mCloudHeightVariation };

        // Height falloff is otherwise unused for the procedural/grid density models.
        if ( s.mDensityModel == VolumeDensityModel::eExponentialHeight ) {
            result.mNoise.x = s.mHeightFalloff;
        }

        result.mGrid = uint4{ material.GetGridDimensions(), 0 };
        const f32 bound{ s.mDensityModel == VolumeDensityModel::eDensityGrid && material.GetDensityGrid().empty() ? 0.0f : s.mDensity * multiplier };
        result.mExtinctionMajorant = float4{ properties.GetExtinction() * bound, bound };
        return result;
    }

    // Fog, rain and snow in the air:
    //
    //   sigma = 3.912 / V + a R^0.67 + b S
    //
    // V is the distance at which a black thing is 2 % darker than the sky, R rain and S snow in millimetres of water
    // per hour. Koschmieder 1924; Atlas 1953, "Optical Extinction by Rainfall"; snow takes several times as much.
    static constexpr f32 kKoschmieder{ 3.912f };
    static constexpr f32 kRainExtinction{ 2.5e-4f };
    static constexpr f32 kRainPower{ 0.67f };
    static constexpr f32 kSnowExtinction{ 1.6e-3f };
    static constexpr f32 kWeatherAnisotropy{ 0.45f };

    // The weather of the whole world thins out upwards, or no light would come through it: the thicker, the lower.
    static constexpr f32 kWeatherReach{ 30'000.0f };
    static constexpr f32 kWeatherDepth{ 2.0f }; // optical, from the ground to the sky
    static constexpr f32 kLowestWeather{ 100.0f };
    static constexpr f32 kHighestWeather{ 900.0f };

    static auto GetWeatherExtinction( const WeatherState &state ) -> f32 {
        const auto snow{ state.mPrecipitation * state.GetSnowShare() };
        const auto fog{ state.mVisibility < kClearVisibility ? kKoschmieder / state.mVisibility : 0.0f };
        return fog + kRainExtinction * glm::pow( state.mPrecipitation - snow, kRainPower ) + kSnowExtinction * snow;
    }

    static auto MakeWeatherRecord( const WeatherZone &zone, const f32 extinction ) -> VolumeRecord {
        const auto world{ glm::inverse( zone.mWorldToBox ) };
        const float3 dimensions{ zone.mIsEverywhere ? float3{ 2.0f * kWeatherReach } : 2.0f * zone.mHalfSize };
        const auto place{ zone.mIsEverywhere ? glm::translate( float4x4{ 1.0f }, float3{ world[3] } ) : world };
        const auto height{ glm::clamp( kWeatherDepth / extinction, kLowestWeather, kHighestWeather ) };
        const auto model{ zone.mIsEverywhere ? static_cast<u32>( VolumeDensityModel::eExponentialHeight ) : kVolumeWeather };

        VolumeRecord record{};
        record.mWorldToLocal = glm::inverse( place * glm::scale( float4x4{ 1.0f }, dimensions ) );
        record.mAbsorptionDensity = { extinction * ( 1.0f - zone.mState.mFogColor ), 1.0f };
        record.mScatteringPhase = { extinction * zone.mState.mFogColor, kWeatherAnisotropy };
        record.mDimensionsHeight = { dimensions, world[3].y };
        record.mNoise.x = zone.mIsEverywhere ? 1.0f / height : zone.mBlendDistance;
        record.mFlags = { zone.mIsEverywhere ? 1u : 0u, model, 1u, 1u };
        record.mExtinctionMajorant = { float3{ extinction }, 1.0f };
        return record;
    }

    auto ReadVolumes( FGTask &task, const FrameGraph &graph, const FGPipelineStage stage ) -> FGTask & {
        if ( const auto *volumes{ graph.TryGetData<VolumeModuleInfo>() } ) {
            task.Reads( stage, volumes->mData ).Reads( stage, volumes->mSmoke );
        }

        return task;
    }

    auto ReadVolumes( FGTask &task, const FrameGraph &graph ) -> FGTask & {
        if ( const auto *volumes{ graph.TryGetData<VolumeModuleInfo>() } ) {
            task.Reads( volumes->mData ).Reads( volumes->mSmoke );
        }

        return task;
    }

    VolumeModule::VolumeModule() {
        mData.resize( 16, 0 );

        mNoSmoke = eastl::make_shared<FGSharedBufferStorage>();
        mNoSmoke->mDescription = BufferCreateDescription{}
            .SetName( "Smoke_Placeholder" )
            .SetByteSize( 16 )
            .SetBufferUsage( BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopyDest )
            .SetHeapType( HeapType::eDeviceLocal );
        mNoSmoke->mIsUnused = true;
    }

    auto VolumeModule::PrepareWorldGraph( const World *scene, const u64 frame ) -> void {
        auto *state{ scene ? scene->GetRenderState().GetPtr() : nullptr };
        mSmoke = state ? state->FindExtension<SmokeWorld>() : nullptr;

        if ( state && !mSmoke && !scene->GetRegistry().view<SmokeComponent>().empty() ) {
            mSmoke = &state->GetExtension<SmokeWorld>();
        }

        if ( mSmoke ) {
            mSmoke->Prepare( *scene, frame );
        }
    }

    auto VolumeModule::ExecuteWorldGraph( const u64 frame ) -> void {
        if ( mSmoke ) {
            mSmoke->Execute( frame );
        }
    }

    auto VolumeModule::GetData() const -> const eastl::vector<core::ubyte> & {
        return mData;
    }

    auto VolumeModule::Prepare( const ViewFrame &frame ) -> bool {
        MKT_BEGIN_PROFILER();
        const auto *scene{ frame.mWorld };

        eastl::vector<VolumeEntry> entries{};

        if ( scene ) {
            const auto &registry{ scene->GetRegistry() };
            // Clouds are not volumes here: raster marches them in CloudsModule, and the path tracer
            // reads the same density ( PathTracing_Clouds.slang ).
            for ( const auto [entity, tag, transform, source]: registry.view<TagComponent, TransformComponent, FogComponent>().each() ) {
                if ( !tag.IsActive() || !source.GetMaterial() ) {
                    continue;
                }
                const auto &fog{ source };
                auto world{ transform.GetWorldTransform() };
                float3 dimensions{ fog.GetDimensions() };
                if ( fog.GetShape() == FogShape::eGlobal ) {
                    world = glm::translate( float4x4{ 1 }, float3{ world[3] } );
                    dimensions = float3{ 2 * fog.GetHorizonRadius() };
                }
                if ( glm::abs( glm::determinant( world ) ) < 1e-12f ) {
                    continue;
                }
                entries.push_back( { tag.GetGuid(), MakeVolumeRecord( *fog.GetMaterial(), world, dimensions, world[3].y, fog.GetDensityMultiplier(), fog.GetShape() != FogShape::eBox, fog.IsShadowCaster(), fog.IsShadowReceiver(), float3{ 0 } ), fog.GetMaterial() } );
            }
        }

        // Stable entity order keeps save/load and EnTT compaction from resetting accumulation.
        eastl::sort( entries.begin(), entries.end(), []( const VolumeEntry &a, const VolumeEntry &b ) {
            return a.mID < b.mID;
        } );

        mWeatherRecords.clear();

        if ( scene ) {
            for ( const auto &zone: scene->GetWeather().GetZones() ) {
                if ( const auto extinction{ GetWeatherExtinction( zone.mState ) }; extinction > 0.0f ) {
                    mWeatherRecords.push_back( MakeWeatherRecord( zone, extinction ) );
                }
            }
        }

        mSmokeRecords.clear();

        if ( mSmoke ) {
            for ( const auto &visible: mSmoke->GetVisible() ) {
                mSmokeRecords.push_back( visible.mVolume->MakeRecord() );
            }
        }

        mSmokeCount = as<u32>( mSmokeRecords.size() );
        mCount = as<u32>( entries.size() + mWeatherRecords.size() ) + mSmokeCount;
        mVolumeSet = entries.size() + mWeatherRecords.size();
        mHasSampledShadowCasters = false;
        mMaterials.clear();

        for ( const auto &entry: entries ) {
            const auto &record{ entry.mRecord };
            const bool isSampled{ record.mFlags.y > static_cast<u32>( VolumeDensityModel::eExponentialHeight ) || record.mGraph.mConnectedMask != 0 };
            mHasSampledShadowCasters |= isSampled && record.mFlags.z != 0;
            mVolumeSet = ( mVolumeSet ^ entry.mID ) * 1099511628211ull;
            mMaterials.push_back( entry.mMaterial );
        }

        for ( const auto &record: mWeatherRecords ) {
            mHasSampledShadowCasters |= record.mFlags.y == kVolumeWeather;
        }

        for ( const auto &record: mSmokeRecords ) {
            mHasSampledShadowCasters |= record.mFlags.z != 0;
        }

        // The weather follows fog, and smoke the weather.
        const usize weatherBytes{ mWeatherRecords.size() * sizeof( VolumeRecord ) };
        const usize fogBytes{ entries.size() * sizeof( VolumeRecord ) + weatherBytes };
        const usize headerBytes{ 16 + fogBytes + mSmokeRecords.size() * sizeof( VolumeRecord ) };
        u64 payloadHash{ mCount };
        for ( const auto &entry: entries ) {
            const auto size{ entry.mMaterial->GetGridDimensions() };
            payloadHash = ( payloadHash ^ entry.mMaterial->GetGridHash() ^ VolumeHash( &size, sizeof( size ) ) ) * 1099511628211ull;
        }
        // A grid's numbers count from the start of the buffer, behind all records.
        payloadHash = ( payloadHash ^ headerBytes ) * 1099511628211ull;
        const bool payloadChanged{ payloadHash != mPayloadHash || mGridOffsets.size() != entries.size() };
        if ( payloadChanged || mData.size() < headerBytes ) {
            mPayloadDirty = true;
            mPayloadHash = payloadHash;
            mData.assign( headerBytes, 0 );
            mGridOffsets.assign( entries.size(), 0 );
            mMajorantLayouts.assign( entries.size(), uint4{} );
            for ( usize i{}; i < entries.size(); ++i ) {
                const auto &grid{ entries[i].mMaterial->GetDensityGrid() };
                if ( grid.empty() ) {
                    continue;
                }
                const usize offset{ mData.size() };
                mGridOffsets[i] = as<u32>( offset );
                mData.resize( offset + grid.size() * sizeof( f32 ) );
                std::memcpy( mData.data() + offset, grid.data(), grid.size() * sizeof( f32 ) );

                const auto bounds{ BuildVolumeMajorants( entries[i].mMaterial->GetGridDimensions(), grid ) };
                const usize majorantOffset{ mData.size() };
                mMajorantLayouts[i] = uint4{ bounds.mDimensions, as<u32>( majorantOffset ) };
                mData.resize( majorantOffset + bounds.mValues.size() * sizeof( f32 ) );
                std::memcpy( mData.data() + majorantOffset, bounds.mValues.data(), bounds.mValues.size() * sizeof( f32 ) );
            }
        }
        std::memcpy( mData.data(), &mCount, sizeof( mCount ) );
        for ( usize i{}; i < entries.size(); ++i ) {
            entries[i].mRecord.mGrid.w = mGridOffsets[i];
            entries[i].mRecord.mMajorantGrid = mMajorantLayouts[i];
            std::memcpy( mData.data() + 16 + i * sizeof( VolumeRecord ), &entries[i].mRecord, sizeof( VolumeRecord ) );
        }

        if ( !mWeatherRecords.empty() ) {
            std::memcpy( mData.data() + 16 + fogBytes - weatherBytes, mWeatherRecords.data(), weatherBytes );
        }

        if ( !mSmokeRecords.empty() ) {
            std::memcpy( mData.data() + 16 + fogBytes, mSmokeRecords.data(), mSmokeRecords.size() * sizeof( VolumeRecord ) );
        }

        // Animated placement invalidates accumulation, but does not recopy or
        // rehash immutable voxel payloads or rebuild their majorant grids.
        u64 graphRevision{};
        for ( const auto& material: mMaterials ) {
            graphRevision = ( graphRevision ^ material->GetGraph()->GetRevision() ) * 1099511628211ull;
        }
        const u64 hash{ VolumeHash( mData.data(), headerBytes ) ^ payloadHash ^ graphRevision };
        const bool changed{ hash != mHash };
        mHash = hash;
        mUploadDirty |= changed;

        const u64 fogHash{ VolumeHash( mData.data() + 16, fogBytes ) ^ payloadHash ^ graphRevision };
        mHasFogChanged = fogHash != mFogHash;
        mFogHash = fogHash;

        return changed;
    }

    // Graph programs can change with what their textures have resident, and smoke can get a new buffer, so volumes
    // ask every frame; without any, only a change ( the last one removed, a new buffer ) has to reach the GPU.
    auto VolumeModule::NeedsUpload() const -> bool {
        return mUploadDirty || mCount != 0;
    }

    auto VolumeModule::AddSmokeAddress( const u64 address ) -> void {
        const usize first{ 16 + ( mCount - mSmokeCount ) * sizeof( VolumeRecord ) };

        for ( usize index{}; index < mSmokeCount; ++index ) {
            VolumeRecord record{};
            auto *place{ mData.data() + first + index * sizeof( VolumeRecord ) };
            std::memcpy( &record, place, sizeof( record ) );
            record.mGraphOptions.z = as<u32>( address & 0xffffffffull );
            record.mGraphOptions.w = as<u32>( address >> 32u );
            std::memcpy( place, &record, sizeof( record ) );
        }

        mUploadDirty |= mSmokeCount != 0 && address != mSmokeAddress;
        mSmokeAddress = address;
    }

    auto VolumeModule::RegisterUpload( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();
        mUploadDirty = mPayloadDirty = true;

        auto &info{ graph.GetOrCreate<VolumeModuleInfo>() };
        info.mData = graph.Create( FGBufferDescription{}
            .SetName( "Volumes_Data" )
            .SetUsage( BufferUsageFlagsBits::Structured |
                           BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( 16 )
            .SetHeapType( HeapType::eDeviceLocal ) );

        info.mSmoke = graph.ImportBuffer( "Smoke_Voxels", [this] {
            return mSmoke ? mSmoke->GetVoxels() : mNoSmoke;
        } );

        info.mGraphSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Volume_MaterialGraphSampler" )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eRepeat ) );

        // Allocate before the upload pass records barriers for the new storage.
        graph.AddTask( FGTask::Transfer( "Pass_Volumes_Prepare", kPassGroup )
            .CopyDestination( graph.GetData<VolumeModuleInfo>().mData )
            .CopySource( graph.GetData<VolumeModuleInfo>().mSmoke )
            .RunsWhen( [this] { return NeedsUpload(); } )
            .Executes( [this]( TransferContext &context, Blackboard &b ) {
                const auto& info{ b.Get<VolumeModuleInfo>() };
                mGraphPayload.Begin();
                eastl::vector<material::MaterialGraphBinding> bindings{};
                for ( const auto& material: mMaterials ) {
                    bindings.push_back( mGraphPayload.Append( context, material->GetGraph()->GetProgram() ) );
                }
                const auto oldAddress{ context.GetAddress( info.mData ) };
                const auto address{ mGraphPayload.Prepare( context, info.mData, mData.size() ) };
                for ( usize index{}; index < bindings.size(); ++index ) {
                    auto& binding{ bindings[index] };
                    if ( binding.mProgram != 0 ) {
                        binding.mProgram += address - 1;
                    }
                    const auto offset{ 16 + index * sizeof( VolumeRecord ) };
                    VolumeRecord record{};
                    std::memcpy( &record, mData.data() + offset, sizeof( record ) );
                    // Prepare() rewrites address-free source records each time.
                    // Compare against the last resolved binding, not that source,
                    // so static graph volumes do not force an upload every frame.
                    if ( index >= mResolvedGraphBindings.size() ||
                         std::memcmp( &mResolvedGraphBindings[index], &binding, sizeof( binding ) ) != 0 ) {
                        mUploadDirty = true;
                    }
                    record.mGraph = binding;
                    record.mGraphOptions.x = context.GetSampler( info.mGraphSampler );
                    std::memcpy( mData.data() + offset, &record, sizeof( record ) );
                }
                mResolvedGraphBindings = eastl::move( bindings );
                AddSmokeAddress( context.GetAddress( info.mSmoke ) );
                mUploadDirty |= mGraphPayload.HasChanges();
                if ( oldAddress != context.GetAddress( info.mData ) ) {
                    mPayloadDirty = mUploadDirty = true;
                }
                if ( context.EnsureBufferCapacity( b.Get<VolumeModuleInfo>().mData, mData.size() ) ) {
                    mPayloadDirty = mUploadDirty = true;
                }
            } ) );

        graph.AddTask( FGTask::Transfer( "Pass_Volumes_Upload", kPassGroup )
            .CopyDestination( graph.GetData<VolumeModuleInfo>().mData )
            .RunsWhen( [this] { return NeedsUpload(); } )
            .Executes( [this]( TransferContext &context, Blackboard &b ) {
                mGraphPayload.Upload( context, b.Get<VolumeModuleInfo>().mData, mData.size() );
                if ( !mUploadDirty ) {
                    return;
                }

                const auto buffer{ b.Get<VolumeModuleInfo>().mData };
                const usize bytes{ mPayloadDirty ? mData.size() : 16 + mCount * sizeof( VolumeRecord ) };
                context.Upload( buffer, 0, mData.data(), bytes );
                mPayloadDirty = false;

                mUploadDirty = false;
            } ) );
    }

    // =================================================
    // Haze and fog
    // =================================================

    static constexpr u32 kNoAirTexture{ 0xffffffffu };

    // Group sizes of the shaders ( ShaderConstants.slang ).
    static constexpr u32 kGridGroup{ 4 };
    static constexpr u32 kImageGroup{ 8 };

    // Behind the near part this many slices reach to the far plane.
    static constexpr u32 kFarSlices{ 16 };

    static constexpr f32 kHistoryWeight{ 0.9f };
    // While volumes move or their density changes, the old picture must go sooner.
    static constexpr f32 kChangingHistoryWeight{ 0.75f };

    // The shadow boxes ( base/FogShadow.slang ).
    static constexpr u32 kFogShadowWidth{ 64 };
    static constexpr u32 kFogShadowDepth{ 32 };
    static constexpr f32 kFogShadowSmallest{ 64.0f };// metres, half a width
    static constexpr f32 kFogShadowScale{ 4.0f };

    static_assert( sizeof( AirFrame ) == 80 );
    static_assert( sizeof( FogFrame ) == 192 );
    static_assert( sizeof( FogShadowFrame ) == 112 );

    struct FogGrid {
        u32 mCellSize{};  // pixels
        u32 mMostCells{}; // across: larger pictures get larger cells instead of more memory
        u32 mNearSlices{};
        f32 mRange{};     // metres
    };

    static auto GetFogGrid( const FogQuality quality ) -> FogGrid {
        switch ( quality ) {
            case FogQuality::eLow:
                return { .mCellSize = 24, .mMostCells = 120, .mNearSlices = 48, .mRange = 100.0f };
            case FogQuality::eHigh:
                return { .mCellSize = 8, .mMostCells = 240, .mNearSlices = 96, .mRange = 500.0f };
            case FogQuality::eEpic:
                return { .mCellSize = 8, .mMostCells = 320, .mNearSlices = 128, .mRange = 1'000.0f };
            default:
                return { .mCellSize = 16, .mMostCells = 160, .mNearSlices = 64, .mRange = 200.0f };
        }
    }

    struct SmokeSteps {
        f32 mLength{};        // voxels
        u32 mLightInterval{}; // steps between two looks at the lamps
    };

    static auto GetSmokeSteps( const FogQuality quality ) -> SmokeSteps {
        switch ( quality ) {
            case FogQuality::eLow:
                return { .mLength = 3.0f, .mLightInterval = 8 };
            case FogQuality::eHigh:
                return { .mLength = 1.0f, .mLightInterval = 3 };
            case FogQuality::eEpic:
                return { .mLength = 0.75f, .mLightInterval = 2 };
            default:
                return { .mLength = 1.5f, .mLightInterval = 4 };
        }
    }

    auto ReadAirLight( FGTask &task, const FrameGraph &graph ) -> FGTask & {
        const auto *air{ graph.TryGetData<AirInfo>() };

        if ( !air ) {
            return task;
        }

        task.Reads( air->mFrame );

        if ( const auto *atmosphere{ graph.TryGetData<AtmosphereModuleInfo>() }; atmosphere && atmosphere->mHazeRadiance.mHandle ) {
            task.Reads( atmosphere->mParameters )
                .Reads( atmosphere->mHazeRadiance )
                .Reads( atmosphere->mHazeTransmittance );
        }

        if ( air->mRadiance.mHandle ) {
            task.Reads( air->mRadiance ).Reads( air->mTransmittance );
        }

        if ( air->mSmoke.mHandle && !air->mIsDrawingSmoke ) {
            task.Reads( air->mSmoke ).Reads( air->mSmokeRange );
        }

        return task;
    }

    auto ReadLightShafts( FGTask &task, const FrameGraph &graph ) -> FGTask & {
        ReadAirLight( task, graph );

        if ( const auto *air{ graph.TryGetData<AirInfo>() }; air && air->mShafts.mHandle ) {
            task.Reads( air->mShafts );
        }

        return task;
    }

    auto ReadAirShadow( FGTask &task, const FrameGraph &graph ) -> FGTask & {
        if ( const auto *clouds{ graph.TryGetData<CloudsModuleInfo>() } ) {
            DeclareCloudShadowReads( task, *clouds );
        }

        ReadVolumes( task, graph );

        if ( const auto *air{ graph.TryGetData<AirInfo>() }; air && air->mShadowDepth.mHandle ) {
            task.Reads( air->mShadowFrame ).Reads( air->mShadowDepth );
        }

        return task;
    }

    AirModule::AirModule( const RenderResolution resolution, const FogQuality quality )
        : mResolution{ resolution },
          mQuality{ quality } {
    }

    auto AirModule::ResetHistory() -> void {
        mIsHistoryValid = false;
    }

    auto AirModule::HasFog() const -> bool {
        return mInputs.mCamera && mInputs.mVolumes && mInputs.mVolumes->GetCount() > mInputs.mVolumes->GetSmokeCount();
    }

    auto AirModule::HasSmoke() const -> bool {
        return mInputs.mCamera && mInputs.mVolumes && mInputs.mVolumes->GetSmokeCount() != 0;
    }

    auto AirModule::HasSharpShafts() const -> bool {
        return mQuality >= FogQuality::eHigh;
    }

    auto AirModule::NeedsShadow() const -> bool {
        return ( HasFog() || HasSmoke() ) && mInputs.mToSun && mInputs.mVolumes->HasSampledShadowCasters();
    }

    auto AirModule::Prepare( const ViewFrame &frame, const AtmosphereModule &atmosphere, const VolumeModule &volumes ) -> void {
        const bool hasAtmosphere{ atmosphere.IsEnabled() };

        AirInputs inputs{
            .mWorld = frame.mWorld,
            .mCamera = frame.mCamera,
            .mVolumes = MKT_ADDRESSOF( volumes ),
            .mAmbientScale = frame.mEnvironment.mIntensity,
            .mHasHaze = hasAtmosphere && frame.mWorld->GetAtmosphereSettings().mAerialPerspective,
            .mIsAtmosphere = hasAtmosphere,
            .mAveragesFrames = frame.mKey.mTemporal,
        };

        if ( hasAtmosphere ) {
            inputs.mToSun = core::float3{ atmosphere.GetData().mSunDirection };
        }
        else if ( const auto sun{ frame.mWorld ? frame.mWorld->FindSunLight() : eastl::nullopt } ) {
            inputs.mToSun = sun->mDirection;
        }

        const auto set{ volumes.GetVolumeSet() };
        mIsHistoryValid &= mInputs.mWorld == inputs.mWorld && mInputs.mCamera == inputs.mCamera && mVolumeSet == set;
        mFrame.mHistoryWeight = volumes.HasFogChanged() || mInputs.mAmbientScale != inputs.mAmbientScale ? kChangingHistoryWeight : kHistoryWeight;
        mVolumeSet = set;
        mInputs = inputs;
    }

    auto AirModule::RegisterResources( FrameGraph &graph, const bool hasFog, const bool hasSmoke ) -> void {
        MKT_BEGIN_PROFILER();

        mIsHistoryValid = false;
        auto &info{ graph.GetOrCreate<AirInfo>() };
        info = {};

        const auto buffer{ [&graph]( cstr name, const usize bytes ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetSizeBytes( bytes )
                .SetUsage( BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopyDest )
                .SetHeapType( HeapType::eDeviceLocal ) );
        } };

        info.mFrame = buffer( "Air_Frame", sizeof( FogFrame ) );
        info.mSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Air_Sampler" )
            .SetFilter( SamplerFilter::eLinear )
            .SetWrap( SamplerWrapMode::eClampToEdge ) );

        auto task{ FGTask::Transfer( "Air_Upload", kPassGroup ) };
        task.CopyDestination( info.mFrame );

        const auto [width, height]{ InferDimensions( mResolution ) };

        if ( hasFog ) {
            const auto grid{ GetFogGrid( mQuality ) };
            const auto cell{ glm::max( grid.mCellSize, DivideUp( static_cast<u32>( width ), grid.mMostCells ) ) };
            mFrame.mAir.mGrid = { DivideUp( static_cast<u32>( width ), cell ), DivideUp( static_cast<u32>( height ), cell ), grid.mNearSlices + kFarSlices, grid.mNearSlices };

            auto cells{ FGTextureDescription{}
                .SetWidth( mFrame.mAir.mGrid.x )
                .SetHeight( mFrame.mAir.mGrid.y )
                .SetDepth( mFrame.mAir.mGrid.z )
                .SetDimensions( TextureDimension::eTexture3D )
                .SetFormat( Format::eRGBA16_FLOAT )
                .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess ) };
            auto light{ cells };
            light.SetFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat );

            info.mLighting = graph.Create( light.SetName( "Fog_Lighting" ) );
            info.mExtinction = graph.Create( cells.SetName( "Fog_Extinction" ) );
            info.mLightingHistory = graph.Create( light.SetName( "Fog_LightingHistory" ) );
            info.mExtinctionHistory = graph.Create( cells.SetName( "Fog_ExtinctionHistory" ) );
            info.mRadiance = graph.Create( light.SetName( "Fog_Radiance" ) );
            info.mTransmittance = graph.Create( cells.SetName( "Fog_Transmittance" ) );

            if ( HasSharpShafts() ) {
                info.mSun = graph.Create( light.SetName( "Fog_Sun" ) );
                info.mSunHistory = graph.Create( light.SetName( "Fog_SunHistory" ) );
                info.mShafts = graph.Create( FGTextureDescription{}
                    .SetName( "Fog_Shafts" )
                    .SetWidth( DivideUp( static_cast<u32>( width ), 2 ) )
                    .SetHeight( DivideUp( static_cast<u32>( height ), 2 ) )
                    .SetFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
                    .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess ) );
            }

        }

        if ( hasSmoke ) {
            auto image{ FGTextureDescription{}
                .SetWidth( DivideUp( static_cast<u32>( width ), 2 ) )
                .SetHeight( DivideUp( static_cast<u32>( height ), 2 ) )
                .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess ) };
            info.mSmoke = graph.Create( image.SetName( "Smoke_Light" ).SetFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat ) );
            info.mSmokeRange = graph.Create( image.SetName( "Smoke_Range" ).SetFormat( Format::eRG16_FLOAT ) );
        }

        if ( hasFog || hasSmoke ) {
            info.mShadowFrame = buffer( "Fog_ShadowFrame", sizeof( FogShadowFrame ) );
            info.mShadowDepth = graph.Create( FGTextureDescription{}
                .SetName( "Fog_ShadowDepth" )
                .SetWidth( kFogShadowWidth )
                .SetHeight( kFogShadowWidth )
                .SetDepth( kFogShadowDepth * static_cast<u32>( kFogShadowCascades ) )
                .SetDimensions( TextureDimension::eTexture3D )
                .SetFormat( Format::eRGBA16_FLOAT )
                .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess ) );
            task.CopyDestination( info.mShadowFrame );
        }

        graph.AddTask( task.RunsWhen( [this] { return mInputs.mCamera != nullptr; } )
            .Executes( [this]( TransferContext &context, Blackboard &blackboard ) {
                Upload( context, blackboard );
            } ) );
    }

    auto AirModule::Upload( TransferContext &context, const Blackboard &blackboard ) -> void {
        const auto &info{ blackboard.Get<AirInfo>() };
        const auto &camera{ *mInputs.mCamera };
        auto &air{ mFrame.mAir };

        const auto *atmosphere{ mInputs.mHasHaze ? blackboard.TryGet<AtmosphereModuleInfo>() : nullptr };
        air.mAtmosphere = atmosphere ? context.GetAddress( atmosphere->mParameters ) : 0;
        air.mHazeRadiance = atmosphere ? context.GetSRV( atmosphere->mHazeRadiance ) : kNoAirTexture;
        air.mHazeTransmittance = atmosphere ? context.GetSRV( atmosphere->mHazeTransmittance ) : kNoAirTexture;
        air.mHazeSampler = atmosphere ? context.GetSampler( atmosphere->mSampler ) : 0;

        const bool hasGrid{ info.mRadiance.mHandle != FGResources::kInvalidResourceHandle };
        air.mHasFog = hasGrid && HasFog() ? 1 : 0;
        air.mShafts = kNoAirTexture;
        air.mSampler = context.GetSampler( info.mSampler );

        const bool showsSmoke{ info.mSmoke.mHandle != FGResources::kInvalidResourceHandle && HasSmoke() };
        air.mSmoke = showsSmoke ? context.GetSRV( info.mSmoke ) : kNoAirTexture;
        air.mSmokeRange = showsSmoke ? context.GetSRV( info.mSmokeRange ) : kNoAirTexture;

        if ( hasGrid ) {
            const auto end{ glm::max( camera.GetFarPlane(), 0.001f ) };
            air.mRange = { glm::min( GetFogGrid( mQuality ).mRange, 0.5f * end ), end, 0.0f, 0.0f };
            air.mFogRadiance = context.GetSRV( info.mRadiance );
            air.mFogTransmittance = context.GetSRV( info.mTransmittance );
            air.mShafts = info.mShafts.mHandle ? context.GetSRV( info.mShafts ) : kNoAirTexture;
        }

        if ( !mIsHistoryValid ) {
            mFrame.mHistoryWeight = 0.0f;
        }

        mFrame.mAnimatesNoise = mInputs.mAveragesFrames ? 1 : 0;
        ++mFrame.mFrameIndex;
        context.UploadValue( info.mFrame, 0, mFrame );

        const auto &view{ camera.GetViewMatrix() };
        mFrame.mPreviousViewProjection = camera.GetViewProjection();
        mFrame.mPreviousCamera = float4{ camera.GetPosition(), camera.IsOrthographic() ? 1.0f : 0.0f };
        mFrame.mPreviousForward = float4{ -view[0][2], -view[1][2], -view[2][2], air.mRange.y };
        mIsHistoryValid = air.mHasFog != 0;

        if ( info.mShadowFrame.mHandle != FGResources::kInvalidResourceHandle ) {
            UploadShadow( context, info );
        }
    }

    // Three boxes around the camera, turned along the sunlight, each four times as wide as the one before. They
    // move by whole cells, so that the shadow of a cloud of smoke doesn't swim while the camera moves.
    auto AirModule::UploadShadow( TransferContext &context, const AirInfo &info ) const -> void {
        FogShadowFrame frame{
            .mOpticalDepth = context.GetSRV( info.mShadowDepth ),
            .mOutput = context.GetUAV( info.mShadowDepth ),
            .mSampler = context.GetSampler( info.mSampler ),
            .mIsEnabled = NeedsShadow() ? 1u : 0u,
        };

        if ( frame.mIsEnabled != 0 ) {
            const auto toSun{ *mInputs.mToSun };
            const auto right{ glm::normalize( glm::cross( glm::abs( toSun.y ) < 0.99f ? float3{ 0.0f, 1.0f, 0.0f } : float3{ 1.0f, 0.0f, 0.0f }, toSun ) ) };
            const auto up{ glm::cross( toSun, right ) };
            const auto eye{ mInputs.mCamera->GetPosition() };
            auto halfWidth{ kFogShadowSmallest };

            for ( auto &cascade: frame.mCascades ) {
                const auto across{ 2.0f * halfWidth / static_cast<f32>( kFogShadowWidth ) };
                const auto along{ 2.0f * halfWidth / static_cast<f32>( kFogShadowDepth ) };
                const float3 cell{ glm::round( glm::dot( eye, right ) / across ) * across, glm::round( glm::dot( eye, up ) / across ) * across,
                    glm::round( glm::dot( eye, toSun ) / along ) * along };
                cascade = float4{ right * cell.x + up * cell.y + toSun * cell.z, halfWidth };
                halfWidth *= kFogShadowScale;
            }

            frame.mRight = float4{ right, 0.0f };
            frame.mUp = float4{ up, 0.0f };
            frame.mToSun = float4{ toSun, 0.0f };
        }

        context.UploadValue( info.mShadowFrame, 0, frame );
    }

    auto AirModule::RegisterShadow( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.CreateCompute( "Fog_Shadow", "FogShadow_Comp.slang" ) };
        const auto &info{ graph.GetData<AirInfo>() };

        graph.AddTask( FGTask::Compute( "Fog_Shadow", kPassGroup )
            .Reads( info.mShadowFrame )
            .Reads( graph.GetData<VolumeModuleInfo>().mData )
            .Writes( info.mShadowDepth )
            .RunsWhen( [this] { return NeedsShadow(); } )
            .Executes( [pipeline]( ComputeContext &context, Blackboard &blackboard ) {
                struct Parameters {
                    u64 mFrame{};
                    u64 mVolumes{};
                    u32 mCascade{};
                } parameters{
                    .mFrame = context.GetAddress( blackboard.Get<AirInfo>().mShadowFrame ),
                    .mVolumes = context.GetAddress( blackboard.Get<VolumeModuleInfo>().mData ),
                };
                context.Bind( pipeline );

                for ( ; parameters.mCascade < kFogShadowCascades; ++parameters.mCascade ) {
                    context.SetParameters( parameters );
                    context.DispatchThreads( uint2{ kFogShadowWidth }, kImageGroup );
                }
            } ) );
    }

    auto AirModule::RegisterGrid( FrameGraph &graph ) -> void {
        RegisterLighting( graph );
        RegisterIntegration( graph );
    }

    auto AirModule::RegisterLighting( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.CreateCompute( "Fog_Lighting", "FogLighting_Comp.slang" ) };
        const auto &info{ graph.GetData<AirInfo>() };
        const auto &shadows{ graph.GetData<ShadowMapInfo>() };

        auto task{ FGTask::Compute( "Fog_Lighting", kPassGroup ) };
        task.Reads( info.mFrame )
            .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .Reads( graph.GetData<GeomShadingModuleInfo>().mIrradianceCubeRT )
            .Reads( info.mLightingHistory )
            .Reads( info.mExtinctionHistory )
            .Writes( info.mLighting )
            .Writes( info.mExtinction );

        if ( HasSharpShafts() ) {
            task.Reads( info.mSunHistory ).Writes( info.mSun );
        }

        if ( const auto *atmosphere{ graph.TryGetData<AtmosphereModuleInfo>() } ) {
            task.Reads( atmosphere->mParameters ).Reads( atmosphere->mTransmittance );
        }

        ReadLights( task, graph );
        ReadAmbientLight( task, graph );
        ReadAirShadow( task, graph );

        ReadShadowMaps( task, shadows );

        graph.AddTask( task.RunsWhen( [this] { return HasFog(); } )
            .Executes( [this, pipeline]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<AirInfo>() };
                const auto &shadows{ blackboard.Get<ShadowMapInfo>() };
                const bool isSharp{ HasSharpShafts() };
                struct Parameters {
                    u64 mFrame{};
                    u64 mCamera{};
                    u64 mShadows{};
                    u32 mShadowCount{};
                    u32 mLighting{};
                    u32 mExtinction{};
                    u32 mSun{ kNoAirTexture };
                    u32 mHistory{};
                    u32 mExtinctionHistory{};
                    u32 mSunHistory{ kNoAirTexture };
                    u32 mIrradiance{};
                    u32 mSampler{};
                    f32 mAmbientScale{};
                } parameters{
                    .mFrame = context.GetAddress( info.mFrame ),
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mShadows = context.GetAddress( shadows.mRecordsBuffer ),
                    .mShadowCount = shadows.mRecordCount,
                    .mLighting = context.GetUAV( info.mLighting ),
                    .mExtinction = context.GetUAV( info.mExtinction ),
                    .mSun = isSharp ? context.GetUAV( info.mSun ) : kNoAirTexture,
                    .mHistory = context.GetSRV( info.mLightingHistory ),
                    .mExtinctionHistory = context.GetSRV( info.mExtinctionHistory ),
                    .mSunHistory = isSharp ? context.GetSRV( info.mSunHistory ) : kNoAirTexture,
                    .mIrradiance = context.GetSRV( blackboard.Get<GeomShadingModuleInfo>().mIrradianceCubeRT ),
                    .mSampler = context.GetSampler( info.mSampler ),
                    .mAmbientScale = mInputs.mAmbientScale,
                };
                const auto &grid{ mFrame.mAir.mGrid };
                context.Bind( pipeline );
                context.SetParameters( parameters );
                context.DispatchThreads( uint3{ grid }, kGridGroup );
            } ) );
    }

    auto AirModule::RegisterIntegration( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.CreateCompute( "Fog_Integration", "FogIntegrate_Comp.slang" ) };
        const auto &info{ graph.GetData<AirInfo>() };

        auto task{ FGTask::Compute( "Fog_Integration", kPassGroup ) };
        task.Reads( info.mFrame )
            .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .Reads( info.mLighting )
            .Reads( info.mExtinction )
            .Writes( info.mRadiance )
            .Writes( info.mTransmittance );

        if ( const auto *atmosphere{ graph.TryGetData<AtmosphereModuleInfo>() }; atmosphere && atmosphere->mHazeRadiance.mHandle ) {
            task.Reads( atmosphere->mParameters )
                .Reads( atmosphere->mHazeRadiance )
                .Reads( atmosphere->mHazeTransmittance );
        }

        graph.AddTask( task.RunsWhen( [this] { return HasFog(); } )
            .Executes( [this, pipeline]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<AirInfo>() };
                struct Parameters {
                    u64 mFrame{};
                    u64 mCamera{};
                    u32 mLighting{};
                    u32 mExtinction{};
                    u32 mRadiance{};
                    u32 mTransmittance{};
                } parameters{
                    .mFrame = context.GetAddress( info.mFrame ),
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mLighting = context.GetSRV( info.mLighting ),
                    .mExtinction = context.GetSRV( info.mExtinction ),
                    .mRadiance = context.GetUAV( info.mRadiance ),
                    .mTransmittance = context.GetUAV( info.mTransmittance ),
                };
                const auto &grid{ mFrame.mAir.mGrid };
                context.Bind( pipeline );
                context.SetParameters( parameters );
                context.DispatchThreads( uint2{ grid }, kImageGroup );
            } ) );

        // This frame's cells become the next one's history by trading places, not by copies.
        graph.SwapTexturesAfterPass( "Fog_Lighting", info.mLighting, info.mLightingHistory );
        graph.SwapTexturesAfterPass( "Fog_Lighting", info.mExtinction, info.mExtinctionHistory );

        if ( HasSharpShafts() ) {
            graph.SwapTexturesAfterPass( "Fog_Lighting", info.mSun, info.mSunHistory );
        }
    }

    auto AirModule::RegisterSmoke( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.CreateCompute( "Smoke_Render", "smoke/SmokeRender_Comp.slang" ) };
        auto &info{ graph.GetOrCreate<AirInfo>() };
        const auto &shadows{ graph.GetData<ShadowMapInfo>() };

        auto task{ FGTask::Compute( "Smoke_Render", kPassGroup ) };
        task.Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .Reads( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget )
            .Reads( graph.GetData<GeomShadingModuleInfo>().mIrradianceCubeRT )
            .Writes( info.mSmoke )
            .Writes( info.mSmokeRange );

        if ( const auto *atmosphere{ graph.TryGetData<AtmosphereModuleInfo>() } ) {
            task.Reads( atmosphere->mTransmittance );
        }

        // It draws what the others read of the air.
        info.mIsDrawingSmoke = true;
        ReadAirLight( task, graph );
        info.mIsDrawingSmoke = false;

        ReadLights( task, graph );
        ReadAmbientLight( task, graph );
        ReadAirShadow( task, graph );

        ReadShadowMaps( task, shadows );

        graph.AddTask( task.RunsWhen( [this] { return HasSmoke(); } )
            .Executes( [this, pipeline]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<AirInfo>() };
                const auto &shadows{ blackboard.Get<ShadowMapInfo>() };
                const auto steps{ GetSmokeSteps( mQuality ) };
                struct Parameters {
                    u64 mCamera{};
                    u64 mShadows{};
                    u32 mShadowCount{};
                    u32 mDepth{};
                    u32 mOutput{};
                    u32 mRange{};
                    u32 mIrradiance{};
                    u32 mSampler{};
                    f32 mAmbientScale{};
                    f32 mStepScale{};
                    u32 mLightInterval{};
                    u32 mFrameIndex{};
                    u32 mPadding{};
                    u32 mPaddingEnd{};
                } parameters{
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mShadows = context.GetAddress( shadows.mRecordsBuffer ),
                    .mShadowCount = shadows.mRecordCount,
                    .mDepth = context.GetSRV( blackboard.Get<PrepassModuleInfo>().mPrepassDepthTarget ),
                    .mOutput = context.GetUAV( info.mSmoke ),
                    .mRange = context.GetUAV( info.mSmokeRange ),
                    .mIrradiance = context.GetSRV( blackboard.Get<GeomShadingModuleInfo>().mIrradianceCubeRT ),
                    .mSampler = context.GetSampler( info.mSampler ),
                    .mAmbientScale = mInputs.mAmbientScale,
                    .mStepScale = steps.mLength,
                    .mLightInterval = steps.mLightInterval,
                    .mFrameIndex = mInputs.mAveragesFrames ? mFrame.mFrameIndex : 0,
                };
                const auto [width, height]{ InferDimensions( mResolution ) };
                context.Bind( pipeline );
                context.SetParameters( parameters );
                context.DispatchThreads( uint2{ static_cast<u32>( width ), static_cast<u32>( height ) }, 2 * kImageGroup );
            } ) );
    }

    auto AirModule::RegisterShafts( FrameGraph &graph ) -> void {
        if ( !HasSharpShafts() ) {
            return;
        }

        const auto pipeline{ graph.CreateCompute( "Fog_Shafts", "FogShafts_Comp.slang" ) };
        const auto &info{ graph.GetData<AirInfo>() };
        const auto &shadows{ graph.GetData<ShadowMapInfo>() };

        auto task{ FGTask::Compute( "Fog_Shafts", kPassGroup ) };
        task.Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .Reads( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget )
            .Reads( info.mSun )
            .Writes( info.mShafts );
        ReadLights( task, graph );
        ReadAirLight( task, graph );

        ReadShadowMaps( task, shadows );

        graph.AddTask( task.RunsWhen( [this] { return HasFog(); } )
            .Executes( [this, pipeline]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<AirInfo>() };
                const auto &shadows{ blackboard.Get<ShadowMapInfo>() };
                struct Parameters {
                    u64 mFrame{};
                    u64 mCamera{};
                    u64 mShadows{};
                    u32 mShadowCount{};
                    u32 mSun{};
                    u32 mDepth{};
                    u32 mOutput{};
                } parameters{
                    .mFrame = context.GetAddress( info.mFrame ),
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mShadows = context.GetAddress( shadows.mRecordsBuffer ),
                    .mShadowCount = shadows.mRecordCount,
                    .mSun = context.GetSRV( info.mSun ),
                    .mDepth = context.GetSRV( blackboard.Get<PrepassModuleInfo>().mPrepassDepthTarget ),
                    .mOutput = context.GetUAV( info.mShafts ),
                };
                const auto [width, height]{ InferDimensions( mResolution ) };
                context.Bind( pipeline );
                context.SetParameters( parameters );
                context.DispatchThreads( uint2{ static_cast<u32>( width ), static_cast<u32>( height ) }, 2 * kImageGroup );
            } ) );
    }

    // Shared by the composite and the copy into every sample.
    struct FogCompositeParameters {
        u64 mCamera{};
        u32 mSource{};
        u32 mDepth{};
        u32 mSampler{};
        u32 mCopies{};
    };

    static auto GetCompositePipeline( const FrameGraph &graph, cstr name ) -> FGPipelineDescription {
        return FGPipelineDescription{}
            .SetName( name )
            .SetPipelineType( PipelineType::eGraphics )
            .SetTopology( PrimitiveTopology::eTriangleList )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .AddColorFormat( graph.GetData<GeomShadingModuleInfo>().mLightFormat )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "FogComposite_Frag.slang", FGStageType::ePixel );
    }

    static auto DrawPicture( RasterContext &context, const FGPipelineHandle pipeline, const FGTextureHandle target, const RenderResolution resolution ) -> void {
        const auto [width, height]{ InferDimensions( resolution ) };

        context.BeginRender( RenderBeginDescription{}
            .SetRenderArea( Rect{ static_cast<i32>( width ), static_cast<i32>( height ) } )
            .AddRenderTarget( target, Color{}, LoadOp::eClear ) );
        context.SetViewport( ViewportState{}.AddViewportAndScissorRect( Viewport{ width, height } ) );
        context.Bind( pipeline );
        context.Draw( 3 );
        context.EndRender();
    }

    auto AirModule::RegisterComposite( FrameGraph &graph ) -> void {
        const auto [width, height]{ InferDimensions( mResolution ) };
        const auto pipeline{ graph.Create( GetCompositePipeline( graph, "Fog_Composite" ) ) };

        auto &info{ graph.GetOrCreate<AirInfo>() };
        info.mSceneCopy = graph.CreateTransient( FGTextureDescription{}
            .SetName( "Fog_SceneCopy" )
            .SetWidth( static_cast<u32>( width ) )
            .SetHeight( static_cast<u32>( height ) )
            .SetFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::CopyDest ) );

        const auto color{ graph.GetData<GeomShadingModuleInfo>().mColorImage };
        const auto runs{ [this] { return ( HasFog() || HasSmoke() ) && !mInputs.mIsAtmosphere; } };

        graph.AddTask( FGTask::Transfer( "Fog_SceneCopy", kPassGroup )
            .CopySource( color )
            .CopyDestination( info.mSceneCopy )
            .RunsWhen( runs )
            .Executes( [this, color]( TransferContext &context, Blackboard &blackboard ) {
                const auto [width, height]{ InferDimensions( mResolution ) };
                const TextureSlice slice{ .mWidth = static_cast<u32>( width ), .mHeight = static_cast<u32>( height ), .mDepth = 1 };
                context.CopyTexture( color, slice, blackboard.Get<AirInfo>().mSceneCopy, slice );
            } ) );

        auto task{ FGTask::Raster( "Fog_Composite", kPassGroup ) };
        task.Reads( info.mSceneCopy )
            .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .Reads( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget )
            .ColorAttachment( color );
        ReadLightShafts( task, graph );

        graph.AddTask( task.RunsWhen( runs )
            .Executes( [this, pipeline, color]( RasterContext &context, Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<AirInfo>() };
                context.SetParameters( FogCompositeParameters{
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mSource = context.GetSRV( info.mSceneCopy ),
                    .mDepth = context.GetSRV( blackboard.Get<PrepassModuleInfo>().mPrepassDepthTarget ),
                    .mSampler = context.GetSampler( info.mSampler ),
                } );
                DrawPicture( context, pipeline, color, mResolution );
            } ) );
    }

    auto AirModule::RegisterMultisample( FrameGraph &graph, const Multisampling samples ) -> void {
        const auto pipeline{ graph.Create( GetCompositePipeline( graph, "Air_Multisample" ).SetMultisampling( samples ) ) };
        const auto &shading{ graph.GetData<GeomShadingModuleInfo>() };

        graph.AddTask( FGTask::Raster( "Air_Multisample", kPassGroup )
            .Reads( shading.mColorImage )
            .ColorAttachment( shading.mRasterColorImage )
            .Executes( [this, pipeline]( RasterContext &context, Blackboard &blackboard ) {
                const auto &shading{ blackboard.Get<GeomShadingModuleInfo>() };
                context.SetParameters( FogCompositeParameters{
                    .mSource = context.GetSRV( shading.mColorImage ),
                    .mSampler = context.GetSampler( blackboard.Get<AirInfo>().mSampler ),
                    .mCopies = 1,
                } );
                DrawPicture( context, pipeline, shading.mRasterColorImage, mResolution );
            } ) );
    }

}// namespace mikoto::graphics
