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
#include <EASTL/hash_set.h>

#include <glm/common.hpp>

#include <Core/Profiler.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/CompatibilityRenderer/CompatibilityPassResources.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityEnvironmentModule.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityFrameModule.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityGeometryModule.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilitySelectionModule.hh>

namespace mikoto::renderer {
    // Matches CompatibilityOutline_Frag.slang.
    struct CompatibilityOutlineStyle {
        core::float4 mColor{};
        core::float4 mRadius{};// x: pixels, y: OutlineStyle::mFade
    };

    struct alignas( 16 ) CompatibilityOutlineParameters {
        CompatibilityOutlineStyle mSelection{};
        core::i32 mMaxSceneRadius{};
        core::u32 mOutputForPreview{};
        core::uint2 mPadding{};
        CompatibilityOutlineStyle mStyles[kMaxCompatibilityOutlineStyles]{};
    };

    MKT_NODISCARD static auto MakeStyle( const OutlineStyle &style ) -> CompatibilityOutlineStyle {
        return { .mColor = style.mColor, .mRadius = { glm::round( style.mWidth ), style.mFade, 0.0f, 0.0f } };
    }

    MKT_NODISCARD static auto MapSelectionPixel( const ReadPixelViewportInfo &viewport, rhi::Extent2D size ) -> eastl::optional<core::uint2> {
        if ( viewport.mViewportWidth <= 0 || viewport.mViewportHeight <= 0 || !size.mWidth || !size.mHeight ) {
            return {};
        }

        const core::float2 uv{
            ( viewport.mX - viewport.mViewportX ) / viewport.mViewportWidth,
            ( viewport.mY - viewport.mViewportY ) / viewport.mViewportHeight,
        };

        if ( !( uv.x >= 0.0f && uv.x < 1.0f && uv.y >= 0.0f && uv.y < 1.0f ) ) {
            return {};
        }

        return glm::min( core::uint2{ uv * core::float2{ size.mWidth, size.mHeight } }, core::uint2{ size.mWidth - 1, size.mHeight - 1 } );
    }

    MKT_NODISCARD static auto GetExtent( const rhi::TextureHandle &image ) -> rhi::Extent2D {
        return image ? rhi::Extent2D{ .mWidth = image->GetWidth(), .mHeight = image->GetHeight() } : rhi::Extent2D{};
    }

    auto CompatibilitySelectionModule::Register( FrameGraph &graph, CompatibilityTargets &targets, FGTextureHandle display,
        const CompatibilityGeometryModule &geometry, const CompatibilityEnvironmentModule &environment,
        const CompatibilityFrameModule &frame ) -> void {
        MKT_BEGIN_PROFILER();

        mImage.Reset();

        const auto &size{ targets.mSize };
        targets.mSelection = graph.Create( FGTextureDescription{}
            .SetName( "Compatibility.SelectionIds" )
            .SetWidth( size.mWidth )
            .SetHeight( size.mHeight )
            .SetFormat( kCompatibilitySelectionFormat )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::CopySource ) );
        targets.mSelectionDepth = graph.Create( FGTextureDescription{}
            .SetName( "Compatibility.SelectionDepth" )
            .SetWidth( size.mWidth )
            .SetHeight( size.mHeight )
            .SetFormat( kCompatibilityDepthFormat )
            .SetUsage( rhi::TextureUsageFlagsBits::DepthTarget ) );
        targets.mOutline = graph.Create( FGTextureDescription{}
            .SetName( "Compatibility.Outline" )
            .SetWidth( size.mWidth )
            .SetHeight( size.mHeight )
            .SetFormat( kCompatibilityOutputFormat )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::CopySource ) );

        mOutlinePipeline = CreateCompatibilityFullscreenPipeline( graph, "Compatibility.OutlinePipeline",
            "../compatibility/slang/CompatibilityOutline_Frag.slang", kCompatibilityOutputFormat, true );

        auto ids{ FGTask::Raster( kSelectionPass, kPassGroup ) };
        CompatibilityEnvironmentModule::DeclareReads( ids, targets );
        geometry.DeclareMeshReads( ids );

        graph.AddTask( ids
            .DepthAttachment( targets.mSelectionDepth )
            .ColorAttachment( targets.mSelection )
            .Executes( [&targets, &geometry, &environment, &frame]( RasterContext &context ) {
                BeginCompatibilityTarget( context, targets.mSelection, targets.mSelectionDepth, targets.mSize );
                geometry.DrawSelection( context, targets, environment, frame.GetConstants() );
                context.EndRender();
            } ) );

        graph.AddTask( FGTask::Raster( kOutlinePass, kPassGroup )
            .Samples( display )
            .Samples( targets.mSelection )
            .ColorAttachment( targets.mOutline )
            .Executes( [this, &targets, display]( RasterContext &context ) {
                CompatibilityOutlineParameters parameters{
                    .mMaxSceneRadius = mSceneOutlines.IsEmpty() ? 0 : core::as<core::i32>( glm::round( mSceneOutlines.GetMaxWidth() ) ),
                    .mOutputForPreview = mOutputForPreview ? 1u : 0u,
                };

                if ( !mSelection.GetStyles().empty() ) {
                    parameters.mSelection = MakeStyle( mSelection.GetStyles().front() );
                }

                const auto &styles{ mSceneOutlines.GetStyles() };

                for ( core::usize index{}; index < glm::min<core::usize>( styles.size(), kMaxCompatibilityOutlineStyles ); ++index ) {
                    parameters.mStyles[index] = MakeStyle( styles[index] );
                }

                BeginCompatibilityTarget( context, targets.mOutline, {}, targets.mSize );
                context.Bind( mOutlinePipeline );
                context.BindConstants( kFullscreenParameterSlot, parameters );
                context.BindTexture( kFullscreenSourceSlot, display );
                context.BindSampler( kFullscreenSamplerSlot, targets.mClampSampler );
                context.BindTexture( kFullscreenExtraSourceSlot, targets.mSelection );
                context.Draw( kFullscreenTriangleVertexCount );
                context.EndRender();
            } ) );
    }

    auto CompatibilitySelectionModule::SetImage( rhi::TextureHandle image ) -> void {
        mImage = eastl::move( image );
    }

    auto CompatibilitySelectionModule::Cancel() -> void {
        mPending.reset();
    }

    auto CompatibilitySelectionModule::Request( const ReadPixelViewportInfo &viewport, rhi::Extent2D size ) -> bool {
        if ( !mDevice || !mDevice->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::TextureRegionReadback ) ||
             !MapSelectionPixel( viewport, size ) ) {
            return false;
        }

        // Answered after the next frame draws the IDs.
        mPending = viewport;
        mImage.Reset();
        return true;
    }

    auto CompatibilitySelectionModule::GetPickResult() -> eastl::optional<core::u32> {
        if ( !mPending || !mImage ) {
            return {};
        }

        const auto location{ MapSelectionPixel( *mPending, GetExtent( mImage ) ) };
        mPending.reset();

        core::uint2 pixel{};

        if ( !location || !ReadRegion( *location, { .mWidth = 1, .mHeight = 1 }, { &pixel, 1 } ) ) {
            return core::u32{};
        }

        return pixel.x;
    }

    auto CompatibilitySelectionModule::ReadRectangle( const ReadPixelViewportInfo &first, const ReadPixelViewportInfo &last ) const -> eastl::vector<core::u32> {
        const auto extent{ GetExtent( mImage ) };
        const auto a{ MapSelectionPixel( first, extent ) };
        const auto b{ MapSelectionPixel( last, extent ) };

        if ( !a || !b ) {
            return {};
        }

        const auto origin{ glm::min( *a, *b ) };
        const auto end{ glm::max( *a, *b ) };
        const rhi::Extent2D size{ .mWidth = end.x - origin.x + 1, .mHeight = end.y - origin.y + 1 };
        eastl::vector<core::uint2> pixels( core::usize{ size.mWidth } * size.mHeight );

        if ( !ReadRegion( origin, size, pixels ) ) {
            return {};
        }

        eastl::hash_set<core::u32> seen{};
        eastl::vector<core::u32> ids{};

        for ( const auto &pixel: pixels ) {
            if ( pixel.x && seen.insert( pixel.x ).second ) {
                ids.push_back( pixel.x );
            }
        }

        return ids;
    }

    auto CompatibilitySelectionModule::ReadRegion( core::uint2 offset, rhi::Extent2D size, eastl::span<core::uint2> pixels ) const -> bool {
        MKT_BEGIN_PROFILER();

        // The graph has submitted the frame that drew these IDs.
        const rhi::Rect region{
            core::as<core::i32>( offset.x ), core::as<core::i32>( offset.x + size.mWidth ),
            core::as<core::i32>( offset.y ), core::as<core::i32>( offset.y + size.mHeight ),
        };

        return mDevice->ReadTextureRegion( mImage.GetPtr(), region,
            { reinterpret_cast<core::u8 *>( pixels.data() ), pixels.size() * sizeof( core::uint2 ) } );
    }
}// namespace mikoto::renderer
