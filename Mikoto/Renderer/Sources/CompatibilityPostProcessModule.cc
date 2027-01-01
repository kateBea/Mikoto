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
#include <glm/trigonometric.hpp>

#include <Core/Profiler.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/CompatibilityRenderer/CompatibilityPassResources.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityPostProcessModule.hh>
#include <Renderer/ForwardRenderer/Passes/SmaaModule.hh>

namespace mikoto::renderer {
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
}// namespace mikoto::renderer
