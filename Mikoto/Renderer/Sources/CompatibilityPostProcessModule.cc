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

namespace mikoto::renderer {
    // Match CompatibilityTonemap_Frag.slang and CompatibilityChromaticAberration_Frag.slang.
    struct alignas( 16 ) CompatibilityToneMapParameters {
        core::float4 mClearColor{};
        core::f32 mExposure{};
        core::f32 mGamma{};
        core::i32 mToneMapper{};
        core::u32 mOutputForPreview{};
    };

    struct alignas( 16 ) CompatibilityAberrationParameters {
        core::float2 mTexelSize{};
        core::f32 mIntensity{};
        core::f32 mDirection{};// Radians.
    };

    static constexpr auto kDisplayUsage{ rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource |
                                         rhi::TextureUsageFlagsBits::CopySource };

    MKT_NODISCARD static auto CreateDisplayTarget( FrameGraph &graph, eastl::string_view name, rhi::Extent2D size ) -> FGTextureHandle {
        return graph.Create( FGTextureDescription{}
            .SetName( name )
            .SetWidth( size.mWidth )
            .SetHeight( size.mHeight )
            .SetFormat( kCompatibilityOutputFormat )
            .SetUsage( kDisplayUsage ) );
    }

    auto CompatibilityPostProcessModule::GetDisplay( const CompatibilityTargets &targets ) -> FGTextureHandle {
        return targets.mAberrationEnabled ? targets.mAberration : targets.mToneMapped;
    }

    auto CompatibilityPostProcessModule::Register( FrameGraph &graph, CompatibilityTargets &targets ) -> void {
        MKT_BEGIN_PROFILER();

        targets.mToneMapped = CreateDisplayTarget( graph, "Compatibility.ToneMapped", targets.mSize );
        mToneMapPipeline = CreateCompatibilityFullscreenPipeline( graph, "Compatibility.ToneMapPipeline",
            "../compatibility/slang/CompatibilityTonemap_Frag.slang", kCompatibilityOutputFormat );

        graph.AddTask( FGTask::Raster( "Compatibility.ToneMap" )
            .Samples( targets.mSceneColor )
            .ColorAttachment( targets.mToneMapped )
            .Executes( [this, &targets]( RasterContext &context ) {
                const auto &clear{ mSettings.mClearColor };
                BeginCompatibilityTarget( context, targets.mToneMapped, {}, targets.mSize );
                context.Bind( mToneMapPipeline );
                context.BindConstants( kFullscreenParameterSlot, CompatibilityToneMapParameters{
                    .mClearColor = { clear.mR, clear.mG, clear.mB, clear.mA },
                    .mExposure = mSettings.mExposure,
                    .mGamma = mSettings.mGamma,
                    .mToneMapper = mSettings.mToneMapper,
                    .mOutputForPreview = mSettings.mOutputForPreview ? 1u : 0u,
                } );
                context.BindTexture( kFullscreenSourceSlot, targets.mSceneColor );
                context.BindSampler( kFullscreenSamplerSlot, targets.mClampSampler );
                context.Draw( kFullscreenTriangleVertexCount );
                context.EndRender();
            } ) );

        if ( !targets.mAberrationEnabled ) {
            return;
        }

        targets.mAberration = CreateDisplayTarget( graph, "Compatibility.ChromaticAberration", targets.mSize );
        mAberrationPipeline = CreateCompatibilityFullscreenPipeline( graph, "Compatibility.ChromaticAberrationPipeline",
            "../compatibility/slang/CompatibilityChromaticAberration_Frag.slang", kCompatibilityOutputFormat );

        graph.AddTask( FGTask::Raster( "Compatibility.ChromaticAberration" )
            .Samples( targets.mToneMapped )
            .ColorAttachment( targets.mAberration )
            .Executes( [this, &targets]( RasterContext &context ) {
                const auto &size{ targets.mSize };
                BeginCompatibilityTarget( context, targets.mAberration, {}, size );
                context.Bind( mAberrationPipeline );
                context.BindConstants( kFullscreenParameterSlot, CompatibilityAberrationParameters{
                    .mTexelSize = { 1.0f / core::as<core::f32>( size.mWidth ), 1.0f / core::as<core::f32>( size.mHeight ) },
                    .mIntensity = mSettings.mAberrationIntensity,
                    .mDirection = glm::radians( mSettings.mAberrationDirection ),
                } );
                context.BindTexture( kFullscreenSourceSlot, targets.mToneMapped );
                context.BindSampler( kFullscreenSamplerSlot, targets.mClampSampler );
                context.Draw( kFullscreenTriangleVertexCount );
                context.EndRender();
            } ) );
    }
}// namespace mikoto::renderer
