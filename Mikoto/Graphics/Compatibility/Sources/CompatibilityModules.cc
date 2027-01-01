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

#include <bit>
#include <cstddef>
#include <cstring>
#include <limits>
#include <numbers>

#include <glm/common.hpp>
#include <glm/glm.hpp>
#include <glm/trigonometric.hpp>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <Assets/TextureUploader.hh>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <FrameGraph/CommandContext.hh>
#include <FrameGraph/FGTask.hh>
#include <FrameGraph/FrameGraph.hh>

#include <Graphics/Compatibility/CompatibilityFrameModule.hh>
#include <Graphics/Compatibility/CompatibilityModules.hh>
#include <Graphics/Core/RenderSystem.hh>
#include <Graphics/Core/WorldRenderState.hh>
#include <Graphics/Modules/Atmosphere/AtmosphereParameters.hh>
#include <Graphics/Modules/PostProcessing/TemporalModule.hh>

#include <Material/SkyboxMaterial.hh>

#include <Scene/Camera.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

namespace mikoto::graphics {

    using namespace mikoto::core;
    using namespace core;

    // =================================================
    // Light of the sky
    // =================================================

    // Match CompatibilityEnvironment.slang.
    static constexpr core::u32 kSourceSamplerSlot{ 3 };
    static constexpr core::u32 kFirstSourceSlot{ 9 };
    static constexpr core::u32 kLightingAtlasSlot{ 17 };
    static constexpr core::u32 kBrdfSlot{ 18 };
    // Red, green, blue, the sky's share, validity, index ( CompatibilityIBL.slang ).
    static constexpr core::u32 kFirstProbeSlot{ 24 };
    static constexpr core::u32 kProbeTextureCount{ 6 };
    static constexpr core::u32 kBakeParameterSlot{};

    // Match the atlas layout in CompatibilityIBL.slang: one tile per roughness level plus
    // the diffuse tile, each with a one-texel gutter, in plain 2D targets.
    static constexpr core::u32 kAtlasGutter{ 1 };
    static constexpr core::u32 kSpecularLevels{ 5 };
    static constexpr rhi::Extent2D kAtlasTileSize{ .mWidth = 256, .mHeight = 128 };
    static constexpr rhi::Extent2D kAtlasSize{
        .mWidth = kAtlasTileSize.mWidth + 2 * kAtlasGutter,
        .mHeight = ( kAtlasTileSize.mHeight + 2 * kAtlasGutter ) * ( kSpecularLevels + 1 ),
    };
    static constexpr rhi::Extent2D kBrdfLutSize{ .mWidth = 128, .mHeight = 128 };
    static constexpr rhi::Format kBrdfLutFormat{ rhi::Format::eRG16_FLOAT };

    static constexpr core::usize kPanoramaSource{};
    static constexpr core::usize kFirstFaceSource{ 1 };
    static constexpr eastl::array kFaces{
        material::SkyboxFace::eRight, material::SkyboxFace::eLeft,
        material::SkyboxFace::eTop, material::SkyboxFace::eBottom,
        material::SkyboxFace::eBack, material::SkyboxFace::eFront,
    };

    static constexpr eastl::array<core::u8, 4> kWhiteTexel{ 255, 255, 255, 255 };

    enum class EnvironmentSource : core::u32 {
        eNone,
        ePanorama,
        eFaces,
        eAtmosphere,
    };

    struct alignas( 16 ) EnvironmentBakeParameters {
        core::uint2 mTileSize{};
        core::f32 mSource{};
        core::f32 mLastSourceMip{};
    };

    MKT_NODISCARD static auto CreateTarget( FrameGraph &graph, eastl::string_view name, rhi::Extent2D size, rhi::Format format,
        rhi::TextureUsageFlags usage ) -> FGTextureHandle {
        return graph.Create( FGTextureDescription{}
            .SetName( name )
            .SetWidth( size.mWidth )
            .SetHeight( size.mHeight )
            .SetFormat( format )
            .SetUsage( usage ) );
    }

    auto CompatibilityEnvironmentModule::AddSourceBindings( FGPipelineDescription &pipeline ) -> void {
        pipeline.AddBinding( rhi::BindingLayoutItem::Sampler( kSourceSamplerSlot ) );

        for ( core::u32 i{}; i < CompatibilityEnvironment::kSourceCount; ++i ) {
            pipeline.AddBinding( rhi::BindingLayoutItem::TextureSRV( kFirstSourceSlot + i ) );
        }
    }

    auto CompatibilityEnvironmentModule::AddLightingBindings( FGPipelineDescription &pipeline ) -> void {
        pipeline.AddBinding( rhi::BindingLayoutItem::TextureSRV( kLightingAtlasSlot ) );
        pipeline.AddBinding( rhi::BindingLayoutItem::TextureSRV( kBrdfSlot ) );

        for ( core::u32 texture{}; texture < kProbeTextureCount; ++texture ) {
            pipeline.AddBinding( rhi::BindingLayoutItem::TextureSRV( kFirstProbeSlot + texture ) );
        }
    }

    auto CompatibilityEnvironmentModule::DeclareReads( FGTask &task, const CompatibilityTargets &targets ) -> void {
        task.Reads( targets.mFallback )
            .Reads( targets.mEnvironmentLighting )
            .Reads( targets.mBrdfLut )
            .Reads( targets.mAtmosphereSky );
    }

    auto CompatibilityEnvironmentModule::BindSources( ShaderContext &context, const CompatibilityTargets &targets ) const -> void {
        context.BindSampler( kSourceSamplerSlot, targets.mClampSampler );

        for ( core::u32 i{}; i < CompatibilityEnvironment::kSourceCount; ++i ) {
            if ( i == kPanoramaSource && mEnvironment.mIsAtmosphere ) {
                context.BindTexture( kFirstSourceSlot + i, targets.mAtmosphereSky );
            }
            else if ( const auto &source{ mEnvironment.mSources[i] } ) {
                context.BindExternalTexture( kFirstSourceSlot + i, source );
            }
            else {
                context.BindTexture( kFirstSourceSlot + i, targets.mFallback );
            }
        }
    }

    auto CompatibilityEnvironmentModule::BindLighting( ShaderContext &context, const CompatibilityTargets &targets ) const -> void {
        context.BindTexture( kLightingAtlasSlot, mEnvironment.mLit ? targets.mEnvironmentLighting : targets.mFallback );
        context.BindTexture( kBrdfSlot, targets.mBrdfLut );

        const auto &probes{ mProbes.mTextures };
        const eastl::array<rhi::TextureHandle, kProbeTextureCount> textures{ probes.mColors[0], probes.mColors[1], probes.mColors[2], probes.mSky,
            probes.mValidity, probes.mIndex };

        for ( core::u32 texture{}; texture < kProbeTextureCount; ++texture ) {
            context.BindExternalTexture( kFirstProbeSlot + texture, textures[texture] ? textures[texture] : mNoProbes );
        }
    }

    auto CompatibilityEnvironmentModule::PrepareProbes( const scene::World *world, const core::float3 &eye, const bool isEnabled ) -> void {
        mProbes = {};

        if ( !world || !isEnabled ) {
            return;
        }

        core::f32 nearest{ std::numeric_limits<core::f32>::max() };

        // They come smallest first, so of several the camera is in, the first stays.
        for ( const auto &volume: GetProbeVolumes( *world ) ) {
            const auto &shape{ volume.mShape };
            core::float3 outside{};

            for ( core::i32 axis{}; axis < 3; ++axis ) {
                const core::f32 local{ glm::dot( shape.mRows[axis], core::float4{ eye, 1.0f } ) };
                outside[axis] = glm::max( glm::max( -local, local - shape.mSize[axis] ), 0.0f );
            }

            if ( const auto distance{ glm::length( outside ) }; distance < nearest ) {
                nearest = distance;
                mProbes = volume;
            }
        }
    }

    auto CompatibilityEnvironmentModule::Register( FrameGraph &graph, CompatibilityTargets &targets ) -> void {
        MKT_BEGIN_PROFILER();

        // A new graph has empty targets: everything is baked again.
        mBakedSources = {};
        mBaked = false;

        if ( !mNoProbes ) {
            constexpr core::u32 kNothing{};
            auto &device{ *RenderSystem::Get().GetGpuDevice() };
            mNoProbes = device.CreateTexture( rhi::TextureCreateDescription{}
                .SetName( "Compatibility.NoProbes" )
                .SetWidth( 1 )
                .SetHeight( 1 )
                .SetDepth( 1 )
                .SetDimensions( rhi::TextureDimension::eTexture3D )
                .SetFormat( rhi::Format::eRGBA8_UNORM )
                .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::CopyDest ) );

            asset::TextureUploader uploads{ device };
            uploads.Write( mNoProbes, &kNothing, sizeof( kNothing ) );
            uploads.Submit();
        }

        const auto renderTarget{ rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource };
        targets.mFallback = CreateTarget( graph, "Compatibility.Fallback", { .mWidth = 1, .mHeight = 1 }, rhi::Format::eRGBA8_UNORM,
            rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::CopyDest );
        targets.mBrdfLut = CreateTarget( graph, "Compatibility.BrdfLut", kBrdfLutSize, kBrdfLutFormat, renderTarget );
        targets.mEnvironmentLighting = CreateTarget( graph, "Compatibility.EnvironmentLighting", kAtlasSize, kCompatibilitySceneFormat, renderTarget );

        auto skybox{ FGPipelineDescription{}
            .SetName( "Compatibility.SkyboxPipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .AddColorFormat( kCompatibilitySceneFormat )
            .SetDepthFormat( kCompatibilityDepthFormat )
            .PushShader( "../compatibility/slang/CompatibilitySkybox_Vert.slang", FGStageType::eVertex )
            .PushShader( "../compatibility/slang/CompatibilitySkybox_Frag.slang", FGStageType::ePixel )
            .SetBindingVisibility( rhi::ShaderFlagsBits::Vertex | rhi::ShaderFlagsBits::Pixel )
            .AddBinding( rhi::BindingLayoutItem::ConstantBuffer( kCompatibilityFrameSlot ) ) };
        AddSourceBindings( skybox );
        AddLightingBindings( skybox );// the fog in front of it
        mSkyboxPipeline = graph.Create( skybox );

        // The bake reads the same sources as the skybox, with its own constants.
        auto bake{ FGPipelineDescription{}
            .SetName( "Compatibility.EnvironmentBakePipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .AddColorFormat( kCompatibilitySceneFormat )
            .PushShader( "../compatibility/slang/CompatibilityFullscreen_Vert.slang", FGStageType::eVertex )
            .PushShader( "../compatibility/slang/CompatibilityEnvironmentBake_Frag.slang", FGStageType::ePixel )
            .SetBindingVisibility( rhi::ShaderFlagsBits::Pixel )
            .AddBinding( rhi::BindingLayoutItem::ConstantBuffer( kBakeParameterSlot ) ) };
        AddSourceBindings( bake );
        mBakePipeline = graph.Create( bake );

        mBrdfPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Compatibility.BrdfLutPipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .AddColorFormat( kBrdfLutFormat )
            .PushShader( "BRDFLut_Vert.slang", FGStageType::eVertex )
            .PushShader( "BRDFLut_Frag.slang", FGStageType::ePixel ) );

        graph.AddTask( FGTask::Transfer( "Compatibility.Fallback", kPassGroup )
            .CopyDestination( targets.mFallback )
            .RunsOnce()
            .Executes( [fallback = targets.mFallback]( TransferContext &context ) {
                context.UploadTexture( fallback, kWhiteTexel.data(), kWhiteTexel.size() );
            } ) );

        graph.AddTask( FGTask::Raster( "Compatibility.BrdfLut", kPassGroup )
            .ColorAttachment( targets.mBrdfLut )
            .RunsOnce()
            .Executes( [this, lut = targets.mBrdfLut]( RasterContext &context ) {
                BeginCompatibilityTarget( context, lut, {}, kBrdfLutSize );
                context.Bind( mBrdfPipeline );
                context.Draw( kFullscreenTriangleVertexCount );
                context.EndRender();
            } ) );

        mAtmosphere.Register( graph, targets );

        graph.AddTask( FGTask::Raster( kBakePass, kPassGroup )
            .Reads( targets.mFallback )
            .Reads( targets.mAtmosphereSky )
            .ColorAttachment( targets.mEnvironmentLighting )
            .RunsWhenWoken()
            .Executes( [this, &targets]( RasterContext &context ) {
                // All roughness levels in one pass, written as atlas tiles.
                BeginCompatibilityTarget( context, targets.mEnvironmentLighting, {}, kAtlasSize );
                context.Bind( mBakePipeline );
                context.BindConstants( kBakeParameterSlot, EnvironmentBakeParameters{
                    .mTileSize = { kAtlasTileSize.mWidth, kAtlasTileSize.mHeight },
                    .mSource = mEnvironment.mParameters.w,
                    .mLastSourceMip = mEnvironment.mParameters.z,
                } );
                BindSources( context, targets );
                context.Draw( kFullscreenTriangleVertexCount );
                context.EndRender();
            } ) );
        graph.DisablePass( kBakePass );
    }

    auto CompatibilityEnvironmentModule::Prepare( FrameGraph &graph, const scene::World *world, const material::SkyboxMaterial *skybox,
        core::f32 strength, core::f32 blur ) -> void {
        MKT_BEGIN_PROFILER();

        mAtmosphere.Prepare( graph, world );
        mEnvironment = {};
        EnvironmentSource source{};
        core::u32 mipCount{ 1 };

        if ( mAtmosphere.IsEnabled() ) {
            source = EnvironmentSource::eAtmosphere;
            mEnvironment.mIsAtmosphere = true;
        }
        else if ( skybox ) {
            if ( auto panorama{ skybox->GetEquirectangular() } ) {
                source = EnvironmentSource::ePanorama;
                mipCount = eastl::max( mipCount, panorama->GetMipLevelCount() );
                mEnvironment.mSources[kPanoramaSource] = eastl::move( panorama );
            }
            else {
                for ( core::usize i{}; i < kFaces.size(); ++i ) {
                    if ( auto face{ skybox->GetFace( kFaces[i] ) } ) {
                        source = EnvironmentSource::eFaces;
                        mipCount = eastl::max( mipCount, face->GetMipLevelCount() );
                        mEnvironment.mSources[kFirstFaceSource + i] = eastl::move( face );
                    }
                }
            }
        }

        mEnvironment.mParameters = { strength, blur, core::as<core::f32>( mipCount - 1 ), core::as<core::f32>( source ) };
        mEnvironment.mHasSky = source != EnvironmentSource::eNone;

        if ( !mEnvironment.mHasSky || strength <= 0.0f ) {
            return;
        }

        if ( !mBaked || mBakedSources != mEnvironment.mSources || mBakedAtmosphere != mAtmosphere.GetRevision() ) {
            graph.EnablePass( kBakePass );
            mBakedSources = mEnvironment.mSources;
            mBakedAtmosphere = mAtmosphere.GetRevision();
            mBaked = true;
        }

        mEnvironment.mLit = true;
    }

    auto CompatibilityEnvironmentModule::DrawSkybox( RasterContext &context, const CompatibilityTargets &targets,
        const CompatibilityFrameConstants &frame ) const -> void {
        context.Bind( mSkyboxPipeline );
        context.BindConstants( kCompatibilityFrameSlot, frame );
        BindSources( context, targets );
        BindLighting( context, targets );
        context.Draw( kFullscreenTriangleVertexCount );
    }

    // =================================================
    // The atmosphere
    // =================================================

    // Match CompatibilityAtmosphere_Frag.slang.
    enum class CompatibilityAtmosphereStage : core::u32 {
        eTransmittance,
        eScattering,
        eSky,
        eCount,
    };

    // The table sizes match Atmosphere_Common.slang.
    static constexpr eastl::array<rhi::Extent2D, static_cast<core::usize>( CompatibilityAtmosphereStage::eCount )> kStageSizes{ {
        { .mWidth = 256, .mHeight = 64 },
        { .mWidth = 32, .mHeight = 32 },
        { .mWidth = 512, .mHeight = 256 },
    } };

    // The brightest value the panorama and the sun's disk hold, inside FP16 ( kAtmosMaxRadiance ).
    static constexpr core::f32 kMaxRadiance{ 60000.0f };
    static constexpr core::f32 kMinimumSolidAngle{ 1.0e-6f };

    struct alignas( 16 ) CompatibilityAtmosphereParameters {
        AtmosphereData mAtmosphere{};
        core::uint2 mSize{};
        core::u32 mStage{};
        core::u32 mPadding{};
    };

    MKT_NODISCARD static auto CreateAtmosphereTarget( FrameGraph &graph, eastl::string_view name,
        CompatibilityAtmosphereStage stage ) -> FGTextureHandle {
        const auto size{ kStageSizes[core::as<core::usize>( stage )] };

        return graph.Create( FGTextureDescription{}
            .SetName( name )
            .SetWidth( size.mWidth )
            .SetHeight( size.mHeight )
            .SetFormat( kCompatibilitySceneFormat )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource ) );
    }

    auto CompatibilityAtmosphereModule::Register( FrameGraph &graph, CompatibilityTargets &targets ) -> void {
        MKT_BEGIN_PROFILER();

        using enum CompatibilityAtmosphereStage;

        // A new graph has empty tables: everything is drawn again.
        mReady = false;

        targets.mAtmosphereTransmittance = CreateAtmosphereTarget( graph, "Compatibility.AtmosphereTransmittance", eTransmittance );
        targets.mAtmosphereScattering = CreateAtmosphereTarget( graph, "Compatibility.AtmosphereScattering", eScattering );
        targets.mAtmosphereSky = CreateAtmosphereTarget( graph, "Compatibility.AtmosphereSky", eSky );

        mPipeline = CreateCompatibilityFullscreenPipeline( graph, "Compatibility.AtmospherePipeline",
            "../compatibility/slang/CompatibilityAtmosphere_Frag.slang", kCompatibilitySceneFormat, true );

        RegisterPass( graph, targets, kTransmittancePass, targets.mAtmosphereTransmittance, eTransmittance );
        RegisterPass( graph, targets, kScatteringPass, targets.mAtmosphereScattering, eScattering );
        RegisterPass( graph, targets, kSkyPass, targets.mAtmosphereSky, eSky );
    }

    auto CompatibilityAtmosphereModule::RegisterPass( FrameGraph &graph, const CompatibilityTargets &targets, eastl::string_view name,
        FGTextureHandle output, CompatibilityAtmosphereStage stage ) -> void {
        using enum CompatibilityAtmosphereStage;

        // A stage reads the tables of the stages before it.
        const auto transmittance{ stage > eTransmittance ? targets.mAtmosphereTransmittance : targets.mFallback };
        const auto scattering{ stage > eScattering ? targets.mAtmosphereScattering : targets.mFallback };
        auto task{ FGTask::Raster( name, kPassGroup ) };
        task.Samples( transmittance );

        // The first stage has the fallback in both slots; one pass declares a texture once.
        if ( stage > eTransmittance ) {
            task.Samples( scattering );
        }

        graph.AddTask( task
            .ColorAttachment( output )
            .RunsWhenWoken()
            .Executes( [this, output, transmittance, scattering, stage, sampler = targets.mClampSampler]( RasterContext &context ) {
                const auto size{ kStageSizes[core::as<core::usize>( stage )] };
                BeginCompatibilityTarget( context, output, {}, size );
                context.Bind( mPipeline );
                context.BindConstants( kFullscreenParameterSlot, CompatibilityAtmosphereParameters{
                    .mAtmosphere = mData,
                    .mSize = { size.mWidth, size.mHeight },
                    .mStage = core::as<core::u32>( stage ),
                } );
                context.BindTexture( kFullscreenSourceSlot, transmittance );
                context.BindSampler( kFullscreenSamplerSlot, sampler );
                context.BindTexture( kFullscreenExtraSourceSlot, scattering );
                context.Draw( kFullscreenTriangleVertexCount );
                context.EndRender();
            } ) );
        graph.DisablePass( name );
    }

    auto CompatibilityAtmosphereModule::Prepare( FrameGraph &graph, const scene::World *world ) -> void {
        MKT_BEGIN_PROFILER();

        mEnabled = world && world->GetSkySource() == scene::SkyLightSource::eAtmosphere;
        mSunLight.reset();

        if ( !mEnabled ) {
            return;
        }

        auto settings{ world->GetAtmosphereSettings() };
        settings.Sanitize();

        const auto sun{ FindAtmosphereSun( *world, settings ) };
        const auto data{ MakeAtmosphereData( settings, sun ) };
        const bool mediumChanged{ !mReady || !IsSameAtmosphereMedium( settings, mSettings ) };
        const bool skyChanged{ mediumChanged || core::float3{ data.mSunDirection } != core::float3{ mData.mSunDirection } ||
                               data.mSunIlluminance != mData.mSunIlluminance };

        mSunLight = sun.mLight;
        mSettings = settings;
        mData = data;
        mReady = true;

        if ( mediumChanged ) {
            graph.EnablePass( kTransmittancePass );
            graph.EnablePass( kScatteringPass );
        }

        if ( skyChanged ) {
            graph.EnablePass( kSkyPass );
            mSunTransmittance = GetGroundSunTransmittance( mData );
            ++mRevision;
        }
    }

    auto CompatibilityAtmosphereModule::GetSunRadiance() const -> core::float3 {
        const core::f32 radius{ glm::sin( mData.mSunDirection.w ) };
        const core::f32 solidAngle{ glm::max( std::numbers::pi_v<core::f32> * radius * radius, kMinimumSolidAngle ) };
        const core::float3 radiance{ core::float3{ mData.mSunIlluminance } * mSunTransmittance / solidAngle };
        return glm::min( radiance, core::float3{ kMaxRadiance } );
    }

    // =================================================
    // Bloom
    // =================================================

    // Match CompatibilityBloomDown_Frag.slang and CompatibilityBloomUp_Frag.slang.
    struct alignas( 16 ) CompatibilityBloomDownParameters {
        core::float2 mTargetSize{};
        core::f32 mThreshold{};
        core::f32 mLimit{};
        core::u32 mIsFirst{};
    };

    struct alignas( 16 ) CompatibilityBloomUpParameters {
        core::float2 mTargetSize{};
        core::f32 mScatter{};
        core::f32 mRadius{};
    };

    MKT_NODISCARD static auto ToVector( const rhi::Extent2D size ) -> core::float2 {
        return { size.mWidth, size.mHeight };
    }

    auto CompatibilityBloomModule::Register( FrameGraph &graph, CompatibilityTargets &targets ) -> void {
        MKT_BEGIN_PROFILER();

        mLevels.clear();
        mPasses.clear();
        mDownPipeline = CreateCompatibilityFullscreenPipeline( graph, "Compatibility.BloomDownPipeline",
            "../compatibility/slang/CompatibilityBloomDown_Frag.slang", kCompatibilitySceneFormat );
        mUpPipeline = CreateCompatibilityFullscreenPipeline( graph, "Compatibility.BloomUpPipeline",
            "../compatibility/slang/CompatibilityBloomUp_Frag.slang", kCompatibilitySceneFormat, true );

        const auto create{ [&graph]( const eastl::string &name, const rhi::Extent2D size ) {
            return graph.Create( FGTextureDescription{}
                .SetName( name )
                .SetWidth( size.mWidth )
                .SetHeight( size.mHeight )
                .SetFormat( kCompatibilitySceneFormat )
                .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource ) );
        } };

        auto size{ targets.mSize };

        for ( core::usize index{}; index < kLevels; ++index ) {
            size = { .mWidth = eastl::max( size.mWidth / 2, 1u ), .mHeight = eastl::max( size.mHeight / 2, 1u ) };
            auto &level{ mLevels.emplace_back( Level{ .mSize = size } ) };
            level.mImage = create( string::Format( "Compatibility.Bloom{}", index ), size );
            level.mResult = index + 1 < kLevels ? create( string::Format( "Compatibility.BloomResult{}", index ), size ) : level.mImage;
        }

        for ( core::usize index{}; index < kLevels; ++index ) {
            const auto source{ index == 0 ? targets.mSceneColor : mLevels[index - 1].mImage };
            graph.AddTask( FGTask::Raster( mPasses.emplace_back( string::Format( "Compatibility.BloomDown{}", index ) ), kPassGroup )
                .Samples( source )
                .ColorAttachment( mLevels[index].mImage )
                .Executes( [this, &targets, index, source]( RasterContext &context ) {
                    const auto &level{ mLevels[index] };
                    BeginCompatibilityTarget( context, level.mImage, {}, level.mSize );
                    context.Bind( mDownPipeline );
                    context.BindConstants( kFullscreenParameterSlot, CompatibilityBloomDownParameters{
                        .mTargetSize = ToVector( level.mSize ),
                        .mThreshold = GetBloomThreshold( mSettings, mExposure ),
                        .mLimit = kBrightestBloom / mExposure,
                        .mIsFirst = index == 0 ? 1u : 0u,
                    } );
                    context.BindTexture( kFullscreenSourceSlot, source );
                    context.BindSampler( kFullscreenSamplerSlot, targets.mClampSampler );
                    context.Draw( kFullscreenTriangleVertexCount );
                    context.EndRender();
                } ) );
        }

        for ( core::usize index{ kLevels - 1 }; index-- > 0; ) {
            graph.AddTask( FGTask::Raster( mPasses.emplace_back( string::Format( "Compatibility.BloomUp{}", index ) ), kPassGroup )
                .Samples( mLevels[index].mImage )
                .Samples( mLevels[index + 1].mResult )
                .ColorAttachment( mLevels[index].mResult )
                .Executes( [this, &targets, index]( RasterContext &context ) {
                    const auto &level{ mLevels[index] };
                    BeginCompatibilityTarget( context, level.mResult, {}, level.mSize );
                    context.Bind( mUpPipeline );
                    context.BindConstants( kFullscreenParameterSlot, CompatibilityBloomUpParameters{
                        .mTargetSize = ToVector( level.mSize ),
                        .mScatter = mSettings.mScatter,
                        .mRadius = mSettings.mRadius,
                    } );
                    context.BindTexture( kFullscreenSourceSlot, mLevels[index + 1].mResult );
                    context.BindSampler( kFullscreenSamplerSlot, targets.mClampSampler );
                    context.BindTexture( kFullscreenExtraSourceSlot, level.mImage );
                    context.Draw( kFullscreenTriangleVertexCount );
                    context.EndRender();
                } ) );
        }

        targets.mBloom = mLevels.front().mResult;
    }

    auto CompatibilityBloomModule::Prepare( FrameGraph &graph, const BloomSettings &settings, const core::f32 exposure ) -> void {
        mSettings = settings;
        mExposure = exposure;
        const bool isEnabled{ GetBloomStrength( settings ) > 0.0f };

        for ( const auto &pass: mPasses ) {
            SetPassEnabled( graph, pass, isEnabled );
        }
    }

    // =================================================
    // The finished picture
    // =================================================

    // Match CompatibilityTonemap_Frag.slang, the CompatibilitySmaa*_Frag.slang and CompatibilityChromaticAberration_Frag.slang.
    struct alignas( 16 ) CompatibilityToneMapParameters {
        core::float4 mClearColor{};
        core::f32 mExposure{};
        core::i32 mToneMapper{};
        core::f32 mBloomStrength{};
        core::f32 mBloomRemainder{ 1.0f };
    };

    struct alignas( 16 ) CompatibilitySmaaParameters {
        glm::ivec2 mLastPixel{};
        core::f32 mThreshold{};
    };

    struct alignas( 16 ) CompatibilityAberrationParameters {
        core::float2 mTexelSize{};
        core::f32 mWidth{};
        core::f32 mStartOffset{};
    };

    static constexpr auto kDisplayUsage{ rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource |
                                         rhi::TextureUsageFlagsBits::CopySource };

    MKT_NODISCARD static auto CreateDisplayTarget( FrameGraph &graph, eastl::string_view name, rhi::Extent2D size,
        const rhi::Format format = kCompatibilityOutputFormat ) -> FGTextureHandle {
        return graph.Create( FGTextureDescription{}
            .SetName( name )
            .SetWidth( size.mWidth )
            .SetHeight( size.mHeight )
            .SetFormat( format )
            .SetUsage( kDisplayUsage ) );
    }

    // The picture before the lens.
    static auto GetSmoothed( const CompatibilityTargets &targets ) -> FGTextureHandle {
        return targets.mSmaaEnabled ? targets.mSmaa : targets.mToneMapped;
    }

    auto CompatibilityPostProcessModule::GetDisplay( const CompatibilityTargets &targets ) -> FGTextureHandle {
        return targets.mAberrationEnabled ? targets.mAberration : GetSmoothed( targets );
    }

    auto CompatibilityPostProcessModule::Register( FrameGraph &graph, CompatibilityTargets &targets ) -> void {
        MKT_BEGIN_PROFILER();

        targets.mToneMapped = CreateDisplayTarget( graph, "Compatibility.ToneMapped", targets.mSize );
        mToneMapPipeline = CreateCompatibilityFullscreenPipeline( graph, "Compatibility.ToneMapPipeline",
            "../compatibility/slang/CompatibilityTonemap_Frag.slang", kCompatibilityOutputFormat, true );

        const auto bloom{ targets.mBloomEnabled ? targets.mBloom : targets.mFallback };
        graph.AddTask( FGTask::Raster( "Compatibility.ToneMap", kPassGroup )
            .Samples( targets.mSceneColor )
            .Samples( bloom )
            .ColorAttachment( targets.mToneMapped )
            .Executes( [this, &targets, bloom]( RasterContext &context ) {
                const auto &clear{ mSettings.mClearColor };
                BeginCompatibilityTarget( context, targets.mToneMapped, {}, targets.mSize );
                context.Bind( mToneMapPipeline );
                context.BindConstants( kFullscreenParameterSlot, CompatibilityToneMapParameters{
                    .mClearColor = { clear.mR, clear.mG, clear.mB, clear.mA },
                    .mExposure = mSettings.mExposure,
                    .mToneMapper = mSettings.mToneMapper,
                    .mBloomStrength = targets.mBloomEnabled ? mSettings.mBloomStrength : 0.0f,
                    .mBloomRemainder = mSettings.mBloomRemainder,
                } );
                context.BindTexture( kFullscreenSourceSlot, targets.mSceneColor );
                context.BindSampler( kFullscreenSamplerSlot, targets.mClampSampler );
                context.BindTexture( kFullscreenExtraSourceSlot, bloom );
                context.Draw( kFullscreenTriangleVertexCount );
                context.EndRender();
            } ) );

        if ( targets.mSmaaEnabled ) {
            RegisterSmaa( graph, targets );
        }

        if ( targets.mAberrationEnabled ) {
            RegisterAberration( graph, targets );
        }
    }

    // Fragment shaders, unlike the forward renderer's: OpenGL 4.1 and Direct3D 11 draw them like everything else.
    auto CompatibilityPostProcessModule::RegisterSmaa( FrameGraph &graph, CompatibilityTargets &targets ) -> void {
        targets.mSmaaEdges = CreateDisplayTarget( graph, "Compatibility.SmaaEdges", targets.mSize, rhi::Format::eRG8_UNORM );
        targets.mSmaaWeights = CreateDisplayTarget( graph, "Compatibility.SmaaWeights", targets.mSize, rhi::Format::eRGBA8_UNORM );
        targets.mSmaa = CreateDisplayTarget( graph, "Compatibility.Smaa", targets.mSize );

        mSmaaEdgePipeline = CreateCompatibilityFullscreenPipeline( graph, "Compatibility.SmaaEdgePipeline",
            "../compatibility/slang/CompatibilitySmaaEdges_Frag.slang", rhi::Format::eRG8_UNORM );
        mSmaaWeightPipeline = CreateCompatibilityFullscreenPipeline( graph, "Compatibility.SmaaWeightPipeline",
            "../compatibility/slang/CompatibilitySmaaWeights_Frag.slang", rhi::Format::eRGBA8_UNORM );
        mSmaaBlendPipeline = CreateCompatibilityFullscreenPipeline( graph, "Compatibility.SmaaBlendPipeline",
            "../compatibility/slang/CompatibilitySmaaBlend_Frag.slang", kCompatibilityOutputFormat, true );

        const auto draw{ [&targets]( RasterContext &context, const FGPipelineHandle pipeline, const FGTextureHandle source, const FGTextureHandle weights,
            const FGTextureHandle target ) {
            const auto &size{ targets.mSize };
            BeginCompatibilityTarget( context, target, {}, size );
            context.Bind( pipeline );
            context.BindConstants( kFullscreenParameterSlot, CompatibilitySmaaParameters{
                .mLastPixel = { core::as<core::i32>( size.mWidth ) - 1, core::as<core::i32>( size.mHeight ) - 1 },
                .mThreshold = kSmaaThreshold,
            } );
            context.BindTexture( kFullscreenSourceSlot, source );
            context.BindSampler( kFullscreenSamplerSlot, targets.mClampSampler );

            if ( weights.mHandle ) {
                context.BindTexture( kFullscreenExtraSourceSlot, weights );
            }

            context.Draw( kFullscreenTriangleVertexCount );
            context.EndRender();
        } };

        graph.AddTask( FGTask::Raster( "Compatibility.SmaaEdges", kPassGroup )
            .Samples( targets.mToneMapped )
            .ColorAttachment( targets.mSmaaEdges )
            .Executes( [this, &targets, draw]( RasterContext &context ) {
                draw( context, mSmaaEdgePipeline, targets.mToneMapped, {}, targets.mSmaaEdges );
            } ) );
        graph.AddTask( FGTask::Raster( "Compatibility.SmaaWeights", kPassGroup )
            .Samples( targets.mSmaaEdges )
            .ColorAttachment( targets.mSmaaWeights )
            .Executes( [this, &targets, draw]( RasterContext &context ) {
                draw( context, mSmaaWeightPipeline, targets.mSmaaEdges, {}, targets.mSmaaWeights );
            } ) );
        graph.AddTask( FGTask::Raster( "Compatibility.SmaaBlend", kPassGroup )
            .Samples( targets.mToneMapped )
            .Samples( targets.mSmaaWeights )
            .ColorAttachment( targets.mSmaa )
            .Executes( [this, &targets, draw]( RasterContext &context ) {
                draw( context, mSmaaBlendPipeline, targets.mToneMapped, targets.mSmaaWeights, targets.mSmaa );
            } ) );
    }

    auto CompatibilityPostProcessModule::RegisterAberration( FrameGraph &graph, CompatibilityTargets &targets ) -> void {
        targets.mAberration = CreateDisplayTarget( graph, "Compatibility.ChromaticAberration", targets.mSize );
        mAberrationPipeline = CreateCompatibilityFullscreenPipeline( graph, "Compatibility.ChromaticAberrationPipeline",
            "../compatibility/slang/CompatibilityChromaticAberration_Frag.slang", kCompatibilityOutputFormat );

        graph.AddTask( FGTask::Raster( "Compatibility.ChromaticAberration", kPassGroup )
            .Samples( GetSmoothed( targets ) )
            .ColorAttachment( targets.mAberration )
            .Executes( [this, &targets]( RasterContext &context ) {
                const auto &size{ targets.mSize };
                BeginCompatibilityTarget( context, targets.mAberration, {}, size );
                context.Bind( mAberrationPipeline );
                context.BindConstants( kFullscreenParameterSlot, CompatibilityAberrationParameters{
                    .mTexelSize = { 1.0f / core::as<core::f32>( size.mWidth ), 1.0f / core::as<core::f32>( size.mHeight ) },
                    .mWidth = mSettings.mAberrationIntensity,
                    .mStartOffset = mSettings.mAberrationStartOffset,
                } );
                context.BindTexture( kFullscreenSourceSlot, GetSmoothed( targets ) );
                context.BindSampler( kFullscreenSamplerSlot, targets.mClampSampler );
                context.Draw( kFullscreenTriangleVertexCount );
                context.EndRender();
            } ) );
    }

    // =================================================
    // Shaders of the project
    // =================================================

    static constexpr eastl::string_view kUploadPass{ "Compatibility.ProjectShaderWords" };

    // The words' texture: four words a texel.
    static constexpr usize kTexelBytes{ 4 * sizeof( u32 ) };
    static constexpr usize kRowBytes{ kUserWordColumns * kTexelBytes };

    static auto GetEffectPass( const material::PostProcessStage stage ) -> eastl::string_view {
        return stage == material::PostProcessStage::eBeforeToneMapping ? "Compatibility.EffectsBeforeToneMapping" : "Compatibility.EffectsAfterToneMapping";
    }

    auto CompatibilityUserShaderModule::Register( FrameGraph &graph ) -> void {
        mRows = 1;
        mWords = graph.Create( FGTextureDescription{}
            .SetName( "Compatibility.ProjectShaderWords" )
            .SetWidth( kUserWordColumns )
            .SetHeight( mRows )
            .SetFormat( rhi::Format::eRGBA32_UINT )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::CopyDest ) );

        graph.AddTask( FGTask::Transfer( kUploadPass, kPassGroup )
            .CopyDestination( mWords )
            .Executes( [this]( TransferContext &context ) {
                context.UploadTexture( mWords, mBytes.data(), mBytes.size() );
            } ) );
    }

    auto CompatibilityUserShaderModule::DeclareReads( FGTask &task ) const -> void {
        task.Samples( mWords );
    }

    auto CompatibilityUserShaderModule::RegisterEffects( FrameGraph &graph, const CompatibilityTargets &targets, const material::PostProcessStage stage,
        const FGTextureHandle color, const rhi::Format format ) -> void {
        auto &state{ mStages[static_cast<usize>( stage )] };
        const eastl::string name{ GetEffectPass( stage ) };
        state.mFormat = format;
        state.mOther = graph.Create( FGTextureDescription{}
            .SetName( name + "_Other" )
            .SetWidth( targets.mSize.mWidth )
            .SetHeight( targets.mSize.mHeight )
            .SetFormat( format )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource ) );

        auto copy{ FGPipelineDescription{}
            .SetName( name + "_Copy" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .AddColorFormat( format )
            .PushShader( "UserScreenEffect_Vert.slang", FGStageType::eVertex )
            .PushShader( "UserScreenCopy_Frag.slang", FGStageType::ePixel )
            .SetBindingVisibility( rhi::ShaderFlagsBits::Vertex | rhi::ShaderFlagsBits::Pixel ) };

        for ( const auto &binding: GetUserSlotBindings() ) {
            copy.AddBinding( binding );
        }

        state.mCopyPipeline = graph.Create( copy );

        graph.AddTask( FGTask::Raster( name, kPassGroup )
            .SwitchableTarget( color )
            .SwitchableTarget( state.mOther )
            .Samples( targets.mSceneDepth )
            .Samples( targets.mFallback )
            .Samples( mWords )
            .Executes( [this, &targets, &state, color]( RasterContext &context ) {
                RunEffects( context, targets, state, color );
            } ) );
    }

    auto CompatibilityUserShaderModule::PlaceBytes( const eastl::span<const ubyte> bytes ) -> u32 {
        const auto first{ ( mBytes.size() + kTexelBytes - 1 ) / kTexelBytes * kTexelBytes };
        mBytes.resize( first + bytes.size() );
        eastl::copy( bytes.begin(), bytes.end(), mBytes.data() + first );
        return static_cast<u32>( first / kTexelBytes );
    }

    auto CompatibilityUserShaderModule::PlaceBuffer( const UserBuffer &buffer ) -> u32 {
        const auto placed{ eastl::find_if( mPlaced.begin(), mPlaced.end(), [&buffer]( const PlacedBuffer &other ) { return other.mBuffer == &buffer; } ) };

        if ( placed != mPlaced.end() ) {
            return placed->mFirst;
        }

        return mPlaced.emplace_back( PlacedBuffer{ .mBuffer = &buffer, .mFirst = PlaceBytes( buffer.mBytes ) } ).mFirst;
    }

    auto CompatibilityUserShaderModule::Place( const UserCallMemory &memory, const UserCallParameters &parameters, const u32 firstTexture, Item &item ) -> bool {
        item.mCall.mParameters = PlaceBytes( { memory.mBytes.data() + parameters.mFirstByte, parameters.mByteCount } );
        auto texture{ firstTexture };

        for ( const auto &use: memory.GetUses( parameters ) ) {
            u32 number{};

            if ( use.mBuffer ) {
                number = PlaceBuffer( *use.mBuffer );
            }
            else if ( texture == kUserTextureSlots ) {
                return false;
            }
            else {
                item.mImages[texture] = use.mImage;
                number = texture++;
            }

            std::memcpy( mBytes.data() + item.mCall.mParameters * kTexelBytes + use.mOffset, &number, sizeof( number ) );
        }

        return true;
    }

    auto CompatibilityUserShaderModule::GatherDraws( const UserShaderWorld &world, const scene::Camera &camera ) -> void {
        const auto viewProjection{ camera.GetViewProjection() };

        for ( const auto &draw: world.GetDraws() ) {
            // Counts from a buffer come from what computes, which doesn't run here.
            if ( draw.mArguments || !draw.IsShown( viewProjection ) ) {
                continue;
            }

            Item item{
                .mPipeline = draw.mShader->GetDrawPipeline( draw.mState ),
                .mCall = mFrame,
                .mVertexCount = draw.mVertexCount,
                .mInstanceCount = draw.mInstanceCount,
            };

            if ( !item.mPipeline ) {
                continue;
            }

            if ( !Place( world.GetDrawMemory(), draw.mParameters, 0, item ) ) {
                mScreenEffects.ReportOnce( string::Format( "'{}' uses more than {} textures, which Direct3D 11 and OpenGL have no room for.",
                    draw.mShader->GetPath().GetC_Str(), kUserTextureSlots ) );
                continue;
            }

            item.mCall.mTransform = draw.mTransform;

            if ( draw.mMesh ) {
                item.mCall.mVertices = PlaceBuffer( *draw.mMesh->mVertices );
                item.mCall.mIndices = PlaceBuffer( *draw.mMesh->mIndices );
            }

            mDraws.push_back( eastl::move( item ) );
        }
    }

    auto CompatibilityUserShaderModule::GatherEffects( const scene::World &world, const scene::Camera &camera, const material::PostProcessStage stage ) -> void {
        auto &state{ mStages[static_cast<usize>( stage )] };

        for ( const auto &found: mScreenEffects.Collect( &world, &camera, stage ) ) {
            UserCallParameters parameters{};

            if ( const auto problem{ mEffectMemory.Pack( found.mValues, *found.mLayout, parameters ) }; !problem.empty() ) {
                mScreenEffects.ReportOnce( DescribeEffectProblem( found, problem ) );
                continue;
            }

            Item item{
                .mPipeline = found.mShader->GetEffectPipeline( found.mLayout->mStruct, state.mFormat ),
                .mCall = mFrame,
                .mVertexCount = kFullscreenTriangleVertexCount,
            };
            item.mCall.mWeight = found.mWeight;
            item.mCall.mHasDepth = 1;

            if ( !item.mPipeline ) {
                continue;
            }

            if ( Place( mEffectMemory, parameters, kUserFirstOwnTexture, item ) ) {
                state.mEffects.push_back( eastl::move( item ) );
            }
            else {
                mScreenEffects.ReportOnce( DescribeEffectProblem( found, string::Format( "it uses more than {} textures, which Direct3D 11 and OpenGL have no room for",
                    kUserTextureSlots - kUserFirstOwnTexture ) ) );
            }
        }
    }

    auto CompatibilityUserShaderModule::Prepare( FrameGraph &graph, const scene::World *world, const scene::Camera *camera, const uint2 size, const f32 exposure ) -> void {
        MKT_BEGIN_PROFILER();

        mBytes.clear();
        mPlaced.clear();
        mDraws.clear();
        mEffectMemory.Clear();

        for ( auto &stage: mStages ) {
            stage.mEffects.clear();
        }

        if ( world && camera ) {
            const auto &projection{ camera->GetProjection() };
            const auto &view{ camera->GetViewMatrix() };
            mFrame = UserSlotCall{
                .mView = view,
                .mProjection = projection,
                .mInverseProjection = glm::inverse( projection ),
                .mInverseViewProjection = glm::inverse( projection * view ),
                .mViewPosition = float4{ camera->GetPosition(), 1.0f },
                .mTime = static_cast<f32>( world->GetTime().mPreviewTime ),
                .mDeltaTime = world->GetTime().mDelta,
                .mFrameIndex = static_cast<u32>( RenderSystem::Get().GetFrameIndex() ),
                .mViewSize = size,
                .mExposure = exposure,
            };

            if ( const auto *shaders{ world->GetRenderState()->FindExtension<UserShaderWorld>() } ) {
                GatherDraws( *shaders, *camera );
            }

            for ( const auto stage: { material::PostProcessStage::eBeforeToneMapping, material::PostProcessStage::eAfterToneMapping } ) {
                if ( mStages[static_cast<usize>( stage )].mOther.mHandle ) {
                    GatherEffects( *world, *camera, stage );
                }
            }
        }

        for ( const auto stage: { material::PostProcessStage::eBeforeToneMapping, material::PostProcessStage::eAfterToneMapping } ) {
            const auto &state{ mStages[static_cast<usize>( stage )] };

            if ( state.mOther.mHandle ) {
                SetPassEnabled( graph, GetEffectPass( stage ), !state.mEffects.empty() );
            }
        }

        SetPassEnabled( graph, kUploadPass, !mBytes.empty() );

        if ( mBytes.empty() ) {
            return;
        }

        // Whole rows, and no new texture for every little more.
        mRows = eastl::max( mRows, std::bit_ceil( static_cast<u32>( ( mBytes.size() + kRowBytes - 1 ) / kRowBytes ) ) );
        mBytes.resize( mRows * kRowBytes );
        graph.PrepareResources( [this]( FGResourcePreparationContext &context, Blackboard & ) {
            context.ResizeTexture( mWords, kUserWordColumns, mRows );
        } );
    }

    auto CompatibilityUserShaderModule::Bind( RasterContext &context, const CompatibilityTargets &targets, const Item &item ) const -> void {
        context.BindConstants( kUserCallSlot, item.mCall );
        context.BindSampler( kUserSamplerSlot, targets.mClampSampler );
        context.BindTexture( kUserWordSlot, mWords );

        for ( u32 texture{}; texture < kUserTextureSlots; ++texture ) {
            if ( item.mImages[texture] ) {
                context.BindExternalTexture( kUserFirstTextureSlot + texture, item.mImages[texture] );
            }
            else {
                context.BindTexture( kUserFirstTextureSlot + texture, targets.mFallback );
            }
        }
    }

    auto CompatibilityUserShaderModule::DrawScene( RasterContext &context, const CompatibilityTargets &targets ) const -> void {
        for ( const auto &draw: mDraws ) {
            context.Bind( draw.mPipeline );
            Bind( context, targets, draw );
            context.Draw( draw.mVertexCount, draw.mInstanceCount );
        }
    }

    auto CompatibilityUserShaderModule::RunEffects( RasterContext &context, const CompatibilityTargets &targets, const Stage &stage, const FGTextureHandle color ) const -> void {
        auto source{ color };
        auto target{ stage.mOther };

        const auto draw{ [&]( const Item &item, const auto &pipeline ) {
            context.MakeTargetReadable( source );
            BeginCompatibilityTarget( context, target, {}, targets.mSize );
            context.Bind( pipeline );
            Bind( context, targets, item );
            context.BindTexture( kUserFirstTextureSlot + kUserPictureTexture, source );
            context.BindTexture( kUserFirstTextureSlot + kUserDepthTexture, targets.mSceneDepth );
            context.Draw( kFullscreenTriangleVertexCount );
            context.EndRender();
            eastl::swap( source, target );
        } };

        for ( const auto &effect: stage.mEffects ) {
            draw( effect, effect.mPipeline );
        }

        // Everything after this reads the first texture.
        if ( source.mHandle != color.mHandle ) {
            draw( Item{ .mCall = mFrame }, stage.mCopyPipeline );
        }
    }

    // =================================================
    // Text
    // =================================================

    auto CompatibilityTextModule::Register( FrameGraph &graph, const CompatibilityTargets & ) -> void {
        MKT_BEGIN_PROFILER();

        mWorldPipelines = FixedCanvasStream::CreatePipelines( graph,
            FixedCanvasStream::DescribePipeline( "Compatibility.WorldText", kCompatibilitySceneFormat )
                .SetDepthTest( true )
                .SetDepthFormat( kCompatibilityDepthFormat ) );
        mScreenPipelines = FixedCanvasStream::CreatePipelines( graph,
            FixedCanvasStream::DescribePipeline( "Compatibility.ScreenText", kCompatibilityOutputFormat ) );
        mStream.Register( graph, "Compatibility.Text", kPassGroup );
    }

    auto CompatibilityTextModule::RegisterScreenText( FrameGraph &graph, const CompatibilityTargets &targets, FGTextureHandle display ) -> void {
        auto task{ FGTask::Raster( kScreenPass, kPassGroup ) };
        DeclareReads( task );

        graph.AddTask( task
            .Reads( targets.mFallback )
            .ColorAttachment( display )
            .Executes( [this, &targets, display]( RasterContext &context ) {
                ContinueCompatibilityTarget( context, display, {}, targets.mSize );
                mStream.Draw( context, MakeCompatibilityCanvasDraw( targets, mScreen, mScreenPipelines ) );
                context.EndRender();
            } ) );
    }

    auto CompatibilityTextModule::DeclareReads( FGTask &task ) const -> void {
        mStream.DeclareReads( task );
    }

    auto CompatibilityTextModule::Prepare( FrameGraph &graph, const scene::World *world, const scene::Camera *camera, rhi::Extent2D size ) -> void {
        MKT_BEGIN_PROFILER();

        mStream.Begin();
        mTexts.Gather( world );

        for ( const auto &item: mTexts.GetTexts() ) {
            const auto viewProjection{ item.mText->IsWorldText() ? SceneTexts::GetViewProjection( item, camera ) : eastl::nullopt };

            if ( viewProjection ) {
                mStream.AddText( mTexts.PlaceInWorld( item, *viewProjection, mStream.GetFreeCount() ) );
            }
        }

        mWorld = mStream.TakePart();
        AddScreenTexts( camera, size );
        mScreen = mStream.TakePart();
        mStream.Prepare( graph );
        SetPassEnabled( graph, kScreenPass, mScreen.mBatchCount != 0 );
    }

    auto CompatibilityTextModule::AddScreenTexts( const scene::Camera *camera, rhi::Extent2D size ) -> void {
        const auto projection{ SceneTexts::GetScreenProjection( camera, { size.mWidth, size.mHeight } ) };

        // Cards first, so one never covers another text.
        for ( const bool isCard: { true, false } ) {
            for ( const auto &item: mTexts.GetTexts() ) {
                if ( item.mText->IsWorldText() || ( isCard && !SceneTexts::HasCard( item ) ) ) {
                    continue;
                }

                const auto text{ mTexts.PlaceOnScreen( item, projection, mStream.GetFreeCount() ) };

                if ( text.mLayout->mGlyphs.empty() ) {
                    continue;
                }

                if ( isCard ) {
                    mStream.AddQuad( SceneTexts::MakeCard( item, text ), {} );
                }
                else {
                    mStream.AddText( text );
                }
            }
        }
    }

    auto CompatibilityTextModule::DrawWorldText( RasterContext &context, const CompatibilityTargets &targets ) const -> void {
        auto draw{ MakeCompatibilityCanvasDraw( targets, mWorld, mWorldPipelines ) };
        draw.mIsEncoded = false;
        mStream.Draw( context, draw );
    }

    // =================================================
    // The canvas
    // =================================================

    // Matches CompatibilityPixelArt_Frag.slang.
    struct alignas( 16 ) CompatibilityPixelArtParameters {
        core::float2 mSize{};
        core::f32 mBlock{};
    };

    auto CompatibilityCanvasModule::Register( FrameGraph &graph, const CompatibilityTargets &targets, const FGTextureHandle display ) -> void {
        MKT_BEGIN_PROFILER();

        mStream.Register( graph, "Compatibility.Canvas", kPassGroup );
        mWorldPipelines = FixedCanvasStream::CreatePipelines( graph,
            FixedCanvasStream::DescribePipeline( "Compatibility.WorldCanvas", kCompatibilityOutputFormat )
                .SetDepthTest( true )
                .SetDepthFormat( kCompatibilityDepthFormat ) );
        mScreenPipelines = FixedCanvasStream::CreatePipelines( graph,
            FixedCanvasStream::DescribePipeline( "Compatibility.ScreenCanvas", kCompatibilityOutputFormat ) );

        auto world{ FGTask::Raster( kWorldPass, kPassGroup ) };
        mStream.DeclareReads( world );
        graph.AddTask( world
            .Reads( targets.mFallback )
            .ColorAttachment( display )
            .DepthAttachment( targets.mSceneDepth, FGResourceAccess::eRead )
            .Executes( [this, &targets, display]( RasterContext &context ) {
                ContinueCompatibilityTarget( context, display, targets.mSceneDepth, targets.mSize );
                mStream.Draw( context, MakeCompatibilityCanvasDraw( targets, mWorld, mWorldPipelines ) );
                context.EndRender();
            } ) );

        RegisterPixelArt( graph, targets, display );

        auto screen{ FGTask::Raster( kScreenPass, kPassGroup ) };
        mStream.DeclareReads( screen );
        graph.AddTask( screen
            .Reads( targets.mFallback )
            .ColorAttachment( display )
            .Executes( [this, &targets, display]( RasterContext &context ) {
                ContinueCompatibilityTarget( context, display, {}, targets.mSize );
                mStream.Draw( context, MakeCompatibilityCanvasDraw( targets, mScreen, mScreenPipelines ) );
                context.EndRender();
            } ) );
    }

    // Every block of the screen's pixels takes the color in its middle, from a copy of the image ( GuiModule::RegisterPixelArtPasses ).
    auto CompatibilityCanvasModule::RegisterPixelArt( FrameGraph &graph, const CompatibilityTargets &targets, const FGTextureHandle display ) -> void {
        mPixelCopy = graph.Create( FGTextureDescription{}
            .SetName( "Compatibility.PixelArtCopy" )
            .SetWidth( targets.mSize.mWidth )
            .SetHeight( targets.mSize.mHeight )
            .SetFormat( kCompatibilityOutputFormat )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::CopyDest ) );
        mPixelPipeline = CreateCompatibilityFullscreenPipeline( graph, "Compatibility.PixelArtPipeline",
            "../compatibility/slang/CompatibilityPixelArt_Frag.slang", kCompatibilityOutputFormat );

        graph.AddTask( FGTask::Transfer( kPixelCopyPass, kPassGroup )
            .CopySource( display )
            .CopyDestination( mPixelCopy )
            .Executes( [this, &targets, display]( TransferContext &context ) {
                const rhi::TextureSlice slice{ .mWidth = targets.mSize.mWidth, .mHeight = targets.mSize.mHeight, .mDepth = 1 };
                context.CopyTexture( display, slice, mPixelCopy, slice );
            } ) );

        graph.AddTask( FGTask::Raster( kPixelPass, kPassGroup )
            .Samples( mPixelCopy )
            .ColorAttachment( display )
            .Executes( [this, &targets, display]( RasterContext &context ) {
                ContinueCompatibilityTarget( context, display, {}, targets.mSize );
                context.Bind( mPixelPipeline );
                context.BindConstants( kFullscreenParameterSlot, CompatibilityPixelArtParameters{
                    .mSize = { targets.mSize.mWidth, targets.mSize.mHeight },
                    .mBlock = mPixelBlock,
                } );
                context.BindTexture( kFullscreenSourceSlot, mPixelCopy );
                context.BindSampler( kFullscreenSamplerSlot, targets.mClampSampler );
                context.Draw( kFullscreenTriangleVertexCount );
                context.EndRender();
            } ) );
    }

    auto CompatibilityCanvasModule::Prepare( FrameGraph &graph, const scene::World *world, const scene::Camera *camera,
        const CompatibilityTargets &targets ) -> void {
        MKT_BEGIN_PROFILER();

        mStream.Begin();
        bool hasLargePixels{};

        if ( world && camera ) {
            // The image can have another size than the view it is shown in.
            const auto [width, height]{ camera->GetViewPort() };
            hasLargePixels = camera->GetPixelSize() > 1;
            mPixelBlock = core::as<core::f32>( camera->GetPixelSize() ) * core::as<core::f32>( targets.mSize.mHeight ) / height;

            mPainter.PaintWorld( mStream, *world, *camera );
            mWorld = mStream.TakePart();
            mPainter.PaintScreen( mStream, *world, { width, height } );
        }
        else {
            mWorld = {};
        }

        mScreen = mStream.TakePart();
        mStream.Prepare( graph );
        SetPassEnabled( graph, kWorldPass, mWorld.mBatchCount != 0 );
        SetPassEnabled( graph, kScreenPass, mScreen.mBatchCount != 0 );
        SetPassEnabled( graph, kPixelCopyPass, hasLargePixels );
        SetPassEnabled( graph, kPixelPass, hasLargePixels );
    }

    // =================================================
    // Interfaces of the game
    // =================================================

    // Match CompatibilityGameUi.slang and CompatibilityGameUiFilter.slang.
    static constexpr u32 kParameterSlot{};
    static constexpr u32 kPictureSlot{ 1 };
    static constexpr u32 kSamplerSlot{ 2 };
    static constexpr u32 kClipMaskSlot{ 3 };// a filter's second picture

    struct alignas( 16 ) CompatibilityGameUiParameters {
        GameUiDrawRecord mDraw{};
        ui::UiGradient mGradient{};
    };

    struct alignas( 16 ) CompatibilityGameUiFilterParameters {
        float4 mRectangle{};
        float4 mBounds{};
        float2 mScale{ 1.0f };
        float2 mOffset{};
        float2 mTargetSize{};
        float2 mDirection{};
        ui::UiFilter mFilter{};
        u32 mHasFilter{};
        u32 mMode{};
        u32 mClipLevel{};
        f32 mSigma{};
    };

    auto CompatibilityGameUiBinder::CreateBuffers( FrameGraph &graph ) -> void {
        CreateGeometryBuffers( graph, rhi::BufferUsageFlagsBits::Vertex, rhi::BufferUsageFlagsBits::Index );

        mFallback = graph.Create( FGTextureDescription{}
            .SetName( "GameUi_Fallback" )
            .SetWidth( 1 )
            .SetHeight( 1 )
            .SetFormat( rhi::Format::eRGBA8_UNORM )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::CopyDest ) );
    }

    auto CompatibilityGameUiBinder::DeclareUpload( FGTask &task ) const -> void {
        task.CopyDestination( mVertices ).CopyDestination( mIndices ).CopyDestination( mFallback );
    }

    auto CompatibilityGameUiBinder::DeclareReads( FGTask &task ) const -> void {
        task.VertexBuffer( mVertices ).IndexBuffer( mIndices ).Reads( mFallback );
    }

    auto CompatibilityGameUiBinder::Describe( FGPipelineDescription &description, const ShaderKind kind ) const -> void {
        description.SetBindingVisibility( rhi::ShaderFlagsBits::Vertex | rhi::ShaderFlagsBits::Pixel )
            .AddBinding( rhi::BindingLayoutItem::ConstantBuffer( kParameterSlot ) );

        if ( kind != ShaderKind::eClipShape ) {
            description.AddBinding( rhi::BindingLayoutItem::TextureSRV( kPictureSlot ) )
                .AddBinding( rhi::BindingLayoutItem::Sampler( kSamplerSlot ) )
                .AddBinding( rhi::BindingLayoutItem::TextureSRV( kClipMaskSlot ) );
        }

        if ( kind == ShaderKind::eFilter ) {
            description.PushShader( "../compatibility/slang/CompatibilityGameUiFilter_Vert.slang", FGStageType::eVertex )
                .PushShader( "../compatibility/slang/CompatibilityGameUiFilter_Frag.slang", FGStageType::ePixel );
            return;
        }

        description.PushShader( "../compatibility/slang/CompatibilityGameUi_Vert.slang", FGStageType::eVertex )
            .PushShader( kind == ShaderKind::eClipShape ? "../compatibility/slang/CompatibilityGameUiClip_Frag.slang"
                                                       : "../compatibility/slang/CompatibilityGameUi_Frag.slang", FGStageType::ePixel )
            .AddVertexStream( rhi::VertexBindingDescription{}
                .SetBinding( 0 )
                .SetStride( sizeof( ui::UiVertex ) )
                .SetInputRate( rhi::InputRate::ePerVertex ) )
            .AddVertexAttribute( rhi::VertexAttributeDescription{}
                .SetName( "TEXCOORD" )
                .SetLocation( 0 )
                .SetBinding( 0 )
                .SetFormat( rhi::Format::eRGBA32_FLOAT )
                .SetOffset( offsetof( ui::UiVertex, mPositionUv ) ) )
            .AddVertexAttribute( rhi::VertexAttributeDescription{}
                .SetName( "TEXCOORD" )
                .SetLocation( 1 )
                .SetBinding( 0 )
                .SetFormat( rhi::Format::eRGBA8_UNORM )
                .SetOffset( offsetof( ui::UiVertex, mColor ) ) );
    }

    auto CompatibilityGameUiBinder::Upload( TransferContext &context, const GameUiFrame &frame ) -> void {
        constexpr u32 kTransparent{};
        mFrame = &frame;
        UploadGeometry( context, frame );

        if ( !mHasFallback ) {
            context.UploadTexture( mFallback, &kTransparent, sizeof( kTransparent ) );
            mHasFallback = true;
        }
    }

    auto CompatibilityGameUiBinder::BindOptional( RasterContext &context, const u32 slot, const FGTextureHandle texture ) const -> void {
        context.BindTexture( slot, texture.mHandle ? texture : mFallback );
    }

    auto CompatibilityGameUiBinder::DrawTriangles( RasterContext &context, const GameUiPipeline pipeline, const u32 record, const FGTextureHandle clipMask ) -> void {
        const auto &draw{ mFrame->mRecords[record] };
        const bool isClipShape{ pipeline == GameUiPipeline::eClipAdd || pipeline == GameUiPipeline::eClipErase };

        context.Bind( GetPipeline( pipeline ) );
        context.BindConstants( kParameterSlot, CompatibilityGameUiParameters{
            .mDraw = draw,
            .mGradient = draw.mGradient == GameUiDrawRecord::kNone ? ui::UiGradient{} : mFrame->mGradients[draw.mGradient],
        } );

        if ( !isClipShape ) {
            context.BindSampler( kSamplerSlot, mSampler );
            BindOptional( context, kClipMaskSlot, clipMask );

            if ( draw.mTexture == GameUiDrawRecord::kNone ) {
                context.BindTexture( kPictureSlot, mFallback );
            }
            else {
                context.BindExternalTexture( kPictureSlot, mFrame->mTextures[draw.mTexture] );
            }
        }

        context.BindVertexBuffer( mVertices, sizeof( ui::UiVertex ) );
        context.BindIndexBuffer( mIndices );
        context.DrawIndexed( draw.mIndexCount, 1, draw.mFirstIndex, static_cast<i32>( draw.mFirstVertex ) );
    }

    auto CompatibilityGameUiBinder::DrawFilter( RasterContext &context, const GameUiPipeline pipeline, const GameUiFilterParameters parameters,
        const FGTextureHandle source, const FGTextureHandle second ) -> void {
        const bool hasFilter{ parameters.mFilter != ui::kUiInvalidIndex };

        context.Bind( GetPipeline( pipeline ) );
        context.BindConstants( kParameterSlot, CompatibilityGameUiFilterParameters{
            .mRectangle = parameters.mRectangle,
            .mBounds = parameters.mBounds,
            .mScale = parameters.mScale,
            .mOffset = parameters.mOffset,
            .mTargetSize = parameters.mTargetSize,
            .mDirection = parameters.mDirection,
            .mFilter = hasFilter ? mFrame->mFilters[parameters.mFilter] : ui::UiFilter{},
            .mHasFilter = hasFilter ? 1u : 0u,
            .mMode = parameters.mMode,
            .mClipLevel = parameters.mClipLevel,
            .mSigma = parameters.mSigma,
        } );
        context.BindTexture( kPictureSlot, source );
        context.BindSampler( kSamplerSlot, mSampler );
        BindOptional( context, kClipMaskSlot, second );
        context.Draw( kGameUiFilterVertices );
    }

}// namespace mikoto::graphics
