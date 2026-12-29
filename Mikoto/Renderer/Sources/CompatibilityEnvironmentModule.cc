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
#include <limits>

#include <EASTL/algorithm.h>

#include <Core/Profiler.hh>

#include <Material/SkyboxMaterial.hh>

#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/FrameGraphTask.hh>
#include <Renderer/CompatibilityRenderer/CompatibilityPassResources.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityEnvironmentModule.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityFrameModule.hh>

namespace mikoto::renderer {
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
            mNoProbes = RenderSystem::Get().GetGpuDevice()->CreateTexture( rhi::TextureCreateDescription{}
                .SetName( "Compatibility.NoProbes" )
                .SetWidth( 1 )
                .SetHeight( 1 )
                .SetDepth( 1 )
                .SetDimensions( rhi::TextureDimension::eTexture3D )
                .SetFormat( rhi::Format::eRGBA8_UNORM )
                .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource )
                .SetInitialData( rhi::TextureData{
                    .mBytes = memory::BufferSpanHandle::New( &kNothing, sizeof( kNothing ) ),
                    .mFormat = rhi::Format::eRGBA8_UNORM,
                } ) );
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
            .Executes( [fallback = targets.mFallback]( TransferContext &context ) {
                context.UploadTexture( fallback, kWhiteTexel.data(), kWhiteTexel.size() );
            } ) );
        graph.SetExecutionPolicy( "Compatibility.Fallback", FGExecutionPolicy::eOnce );

        graph.AddTask( FGTask::Raster( "Compatibility.BrdfLut", kPassGroup )
            .ColorAttachment( targets.mBrdfLut )
            .Executes( [this, lut = targets.mBrdfLut]( RasterContext &context ) {
                BeginCompatibilityTarget( context, lut, {}, kBrdfLutSize );
                context.Bind( mBrdfPipeline );
                context.Draw( kFullscreenTriangleVertexCount );
                context.EndRender();
            } ) );
        graph.SetExecutionPolicy( "Compatibility.BrdfLut", FGExecutionPolicy::eOnce );

        mAtmosphere.Register( graph, targets );

        graph.AddTask( FGTask::Raster( kBakePass, kPassGroup )
            .Reads( targets.mFallback )
            .Reads( targets.mAtmosphereSky )
            .ColorAttachment( targets.mEnvironmentLighting )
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
        graph.SetExecutionPolicy( kBakePass, FGExecutionPolicy::eOnWake );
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
        context.Draw( kFullscreenTriangleVertexCount );
    }
}// namespace mikoto::renderer
