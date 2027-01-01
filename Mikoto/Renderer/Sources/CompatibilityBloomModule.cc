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
#include <Core/String.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/CompatibilityRenderer/CompatibilityPassResources.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityBloomModule.hh>

namespace mikoto::renderer {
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
}// namespace mikoto::renderer
