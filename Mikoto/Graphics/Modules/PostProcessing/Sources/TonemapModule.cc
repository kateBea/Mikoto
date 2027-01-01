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

#include <cstring>
#include <filesystem>
#include <fstream>

#include <EASTL/array.h>
#include <EASTL/fixed_vector.h>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>
#include <Core/Types.hh>

#include <FrameGraph/CommandContext.hh>

#include <Graphics/Forward/ViewFrame.hh>
#include <Graphics/Modules/Geometry/PrepassModule.hh>
#include <Graphics/Modules/PostProcessing/CameraModule.hh>
#include <Graphics/Modules/PostProcessing/DepthOfFieldModule.hh>
#include <Graphics/Modules/PostProcessing/PostProcessModule.hh>
#include <Graphics/Modules/PostProcessing/TonemapModule.hh>
#include <Graphics/Modules/Surfaces/GeometryShadingModule.hh>

#include <Logging/Logger.hh>

#include <Math/Math.hh>
#include <Math/Random.hh>

#include <Memory/BufferSpan.hh>

#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Material/PostProcessMaterial.hh>

namespace mikoto::graphics {

    using namespace mikoto::core;
    using namespace mikoto::rhi;

    // =================================================
    // The curve of the picture
    // =================================================

    // A LUT index that names no texture, as kInvalidToneMapLut in Tonemap_Helpers.slang.
    static constexpr u32 kInvalidToneMapLut{ 0xffffffffu };

    // kNoLocalGrid in Tonemap_Frag.slang.
    static constexpr u32 kNoLocalGrid{ 0xffffffffu };

    TonemapModule::TonemapModule( rhi::RenderResolution resolution )
        : mResolution{ resolution } {
    }

    // An active post-process material with its own chromatic aberration replaces the renderer-wide one.
    static auto HasChromaticAberrationMaterial( const scene::World *scene ) -> bool {
        if ( !scene ) {
            return false;
        }

        for ( const auto [entity, tag, component]: scene->GetRegistry().view<scene::TagComponent, scene::PostProcessMaterialComponent>().each() ) {
            const auto handle{ component.GetMaterial() };
            const auto *material{ dynamic_cast<const material::PostProcessMaterial *>( handle.GetPtr() ) };

            if ( tag.IsActive() && material && material->IsChromaticAberrationEnabled() ) {
                return true;
            }
        }

        return false;
    }

    static auto GetLuminanceView( const FinalImageType type ) -> LuminanceView {
        switch ( type ) {
            case FinalImageType::eLuminance: return LuminanceView::eLuminance;
            case FinalImageType::eLightness: return LuminanceView::eLightness;
            case FinalImageType::eLightnessDifference: return LuminanceView::eDifference;
            case FinalImageType::eExposureColors: return LuminanceView::eExposure;
            default: return LuminanceView::eOff;
        }
    }

    auto TonemapModule::Prepare( const ViewFrame &frame ) -> void {
        mExposure = frame.mCameraExposure;
        mToneMapType = frame.mEnvironment.mToneMapper;
        mDisplay = frame.mSettings.mDisplay;
        mLuminanceView = GetLuminanceView( frame.mFinalImage );

        mChromaticAberration = frame.mSettings.mChromaticAberration.Clamped();
        mChromaticAberration.mEnabled &= !HasChromaticAberrationMaterial( frame.mWorld );
    }

    // Aces2Luts.bin: magic, version, LUT count, size, log2 range, then the floats.
    static constexpr char kToneMapLutsMagic[4]{ 'M', 'K', 'T', 'L' };
    static constexpr u32 kToneMapLutsVersion{ 1 };
    static constexpr u32 kToneMapLutChannels{ 3 };

    auto LoadToneMapLuts( const filesystem::Path &path ) -> ToneMapLuts {
        std::ifstream file{ path.GetPathTyped<std::filesystem::path>(), std::ios::binary };
        if ( !file ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Cannot open {}.", path.GetC_Str() ) );
        }

        char magic[4]{};
        u32 version{};
        u32 count{};
        ToneMapLuts luts{};
        file.read( magic, sizeof( magic ) );
        file.read( reinterpret_cast<char *>( &version ), sizeof( version ) );
        file.read( reinterpret_cast<char *>( &count ), sizeof( count ) );
        file.read( reinterpret_cast<char *>( &luts.mSize ), sizeof( luts.mSize ) );
        file.read( reinterpret_cast<char *>( &luts.mLogMin ), sizeof( luts.mLogMin ) );
        file.read( reinterpret_cast<char *>( &luts.mLogMax ), sizeof( luts.mLogMax ) );

        if ( !file || std::memcmp( magic, kToneMapLutsMagic, sizeof( magic ) ) != 0 || version != kToneMapLutsVersion ||
             count != kToneMapLutCount || luts.mSize < 2 || luts.mLogMax <= luts.mLogMin ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "{} is not a tone-map LUT file Mikoto reads.", path.GetC_Str() ) );
        }

        luts.mValues.resize( usize{ kToneMapLutCount } * luts.mSize * luts.mSize * luts.mSize * kToneMapLutChannels );
        file.read( reinterpret_cast<char *>( luts.mValues.data() ), static_cast<std::streamsize>( luts.mValues.size() * sizeof( f32 ) ) );
        if ( !file ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "{} ends early.", path.GetC_Str() ) );
        }
        return luts;
    }

    // OpenPbrTables_Comp.slang unpacks any table of floats into a texture: its group size.
    static constexpr u32 kLutUnpackGroupSize{ 4 };

    auto TonemapModule::RegisterLuts( FrameGraph &graph ) -> void {
        mLuts = {};
        ToneMapLuts luts{};

        try {
            luts = LoadToneMapLuts();
        } catch ( const std::exception &error ) {
            MKT_CORE_LOGGER_ERROR( "Tone mapping: {}; ACES falls back to AgX.", error.what() );
            return;
        }

        mLutSize = luts.mSize;
        mLutLogMin = luts.mLogMin;
        mLutLogMax = luts.mLogMax;
        mLutSource = graph.Create( FGBufferDescription{}
            .SetName( "Tonemap_LutSource" )
            .SetSizeBytes( luts.mValues.size() * sizeof( f32 ) )
            .SetUsage( BufferUsageFlagsBits::Structured )
            .SetInitialData( memory::BufferSpanHandle::New( luts.mValues.data(), luts.mValues.size() * sizeof( f32 ) ) ) );

        constexpr cstr kLutNames[kToneMapLutCount]{ "Tonemap_Aces2Sdr", "Tonemap_Aces2Hdr" };
        for ( u32 lut{}; lut < kToneMapLutCount; ++lut ) {
            mLuts[lut] = graph.Create( FGTextureDescription{}
                .SetName( kLutNames[lut] )
                .SetWidth( luts.mSize )
                .SetHeight( luts.mSize )
                .SetDepth( luts.mSize )
                .SetDimensions( TextureDimension::eTexture3D )
                .SetFormat( Format::eRGBA32_FLOAT )
                .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess ) );
        }

        mLutSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Tonemap_LutSampler" )
            .SetFilter( SamplerFilter::eLinear )
            .SetWrap( SamplerWrapMode::eClampToEdge ) );

        mLutPipeline = graph.CreateCompute( "Tonemap_LutPipeline", "OpenPbrTables_Comp.slang" );

        auto task{ FGTask::Compute( "Tonemap_UnpackLuts", kPassGroup ) };
        task.Reads( mLutSource );
        for ( const auto lut: mLuts ) {
            task.Writes( lut );
        }

        graph.AddTask( task.RunsOnce().Executes( [this]( ComputeContext &context ) {
            // Mirrors OpenPbrTables_Comp.slang's Parameters.
            struct Parameters {
                u32 mSource{};
                u32 mOffset{};
                u32 mChannels{};
                u32 mOutput{};
                uint3 mSize{};
                u32 mVolume{};
            };

            const uint3 size{ mLutSize };
            const auto groups{ ( size + uint3{ kLutUnpackGroupSize - 1 } ) / uint3{ kLutUnpackGroupSize } };
            const u32 floatsPerLut{ mLutSize * mLutSize * mLutSize * kToneMapLutChannels };
            context.Bind( mLutPipeline );

            for ( u32 lut{}; lut < kToneMapLutCount; ++lut ) {
                context.SetParameters( Parameters{
                    .mSource = context.GetSRV( mLutSource ),
                    .mOffset = lut * floatsPerLut,
                    .mChannels = kToneMapLutChannels,
                    .mOutput = context.GetUAV( mLuts[lut] ),
                    .mSize = size,
                    .mVolume = 1u,
                } );
                context.Dispatch( groups.x, groups.y, groups.z );
            }
        } ) );
    }

    auto TonemapModule::RegisterTonemapPass( FrameGraph& graph, const DisplayEncoding encoding ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        mEncoding = encoding;
        RegisterLuts( graph );

        // HDR10's PQ signal needs ten bits a channel; SDR keeps eight.
        const auto targetFormat{ encoding == DisplayEncoding::ePq ? Format::eR10G10B10A2_UNORM : Format::eRGBA8_UNORM };

        auto& info{ graph.GetOrCreate<GeomShadingModuleInfo>() };

        const auto sampler{ graph.Create( FGSamplerDescription{}
            .SetName( "Tonemap_LinearClamp" )
            .SetFilter( SamplerFilter::eLinear )
            .SetWrap( SamplerWrapMode::eClampToEdge ) ) };

        const auto dimensions{ InferDimensions( mResolution ) };

        auto colorImage{ FGTextureDescription{}
            .SetName( "Tonemap_ColorImage01" )
            .SetWidth( core::as<core::i32>( dimensions.first ) )
            .SetHeight( core::as<core::i32>( dimensions.second ) )
            .SetDimensions( rhi::TextureDimension::eTexture2D )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget |
                           rhi::TextureUsageFlagsBits::ShaderResource )
            .SetFormat( targetFormat ) };
        info.mTonemapColor = graph.Create( colorImage );

        auto pipelineBuilder{ FGPipelineDescription{}
            .SetName( "Tonemap_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetBlendEnable( false )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .AddColorFormat( targetFormat )
            .SetCullMode( rhi::CullMode::eNone )
            .PushShader( "Tonemap_Vert.slang", FGStageType::eVertex )
            .PushShader( "Tonemap_Frag.slang", FGStageType::ePixel ) };
        info.mTonemapPipeline = graph.Create( pipelineBuilder );

        const auto &geometryData{ graph.GetData<GeomShadingModuleInfo>() };
        const auto &postProcessData{ graph.GetData<PostProcessModuleInfo>() };

        auto task{ FGTask::Raster( "Tonemap", kPassGroup ) };

        if ( postProcessData.mExposureHistory.mHandle ) {
            task.Reads( postProcessData.mExposureHistory );
        }

        // The before-stage input can be raster camera effects or accumulated path-traced HDR.
        task.Reads( postProcessData.mBloomResult )
            .Reads( postProcessData.mBeforeToneMapping.mColorImage );

        for ( const auto lut: mLuts ) {
            if ( lut.mHandle ) {
                task.Samples( lut );
            }
        }

        if ( const auto *local{ graph.TryGetData<LocalExposureModuleInfo>() } ) {
            task.Samples( local->mGrid );
        }

        task.ColorAttachment( geometryData.mTonemapColor );

        // Kept: anti-aliasing may put another picture in its place.
        const auto target{ geometryData.mTonemapColor };

        graph.AddTask( task.Executes( [this, sampler, target]( RasterContext& ctx, core::Blackboard& blackboard ) {
            const auto& geometryData{ blackboard.Get<GeomShadingModuleInfo>() };
            const auto& postProcessData{ blackboard.Get<PostProcessModuleInfo>() };

            struct DrawParams {
                core::u32 mFinalImageID{};
                core::u32 mBasicSamplerID{};

                core::f32 mExposure{};
                core::i32 mToneMapType{};
                core::u32 mBloomImageID{};
                core::u32 mBloomSamplerID{};
                core::f32 mBloomStrength{};
                core::f32 mBloomRemainder{};
                core::u32 mVisualizeDepthOfField{};
                core::u64 mExposureHistory{};
                core::u32 mAutoExposureEnabled{};
                LuminanceView mLuminanceView{};

                // Mirrors DisplayOutput ( Tonemap_Helpers.slang ).
                core::u32 mEncoding{};
                core::f32 mPaperWhite{};
                core::f32 mPeak{};
                core::u32 mLutSampler{};
                core::u32 mSdrLut{};
                core::u32 mHdrLut{};
                core::f32 mLutLogMin{};
                core::f32 mLutLogMax{};
                core::f32 mAberrationWidth{};
                core::f32 mAberrationStart{};
                core::float2 mLocalTiles{};
                core::float2 mLocalStrength{};
                core::u32 mLocalGrid{ kNoLocalGrid };
                core::u32 mLocalSampler{};
            } params{
                .mFinalImageID = ctx.GetSRV( postProcessData.mBeforeToneMapping.mColorImage ),
                .mBasicSamplerID = ctx.GetSampler( sampler ),
                .mExposure = mExposure,
                .mToneMapType = core::as<core::i32>( mToneMapType ),
                .mBloomImageID = ctx.GetSRV( postProcessData.mBloomResult ),
                .mBloomSamplerID = ctx.GetSampler( postProcessData.mBloomSampler ),
                .mBloomStrength = GetBloomStrength( postProcessData.mBloomSettings ),
                .mBloomRemainder = GetBloomRemainder( postProcessData.mBloomSettings ),
                .mVisualizeDepthOfField = blackboard.Get<DepthOfFieldModuleInfo>().mVisualized ? 1u : 0u,
                .mExposureHistory = postProcessData.mExposureHistory.mHandle
                    ? ctx.GetAddress( postProcessData.mExposureHistory ) : 0u,
                .mAutoExposureEnabled = postProcessData.mExposureSettings.mMode == scene::ExposureMode::eAutomatic ? 1u : 0u,
                .mLuminanceView = mLuminanceView,
                .mEncoding = core::as<core::u32>( mEncoding ),
                .mPaperWhite = mDisplay.mPaperWhite,
                .mPeak = mDisplay.mPeak,
                .mLutSampler = mLuts[0].mHandle ? ctx.GetSampler( mLutSampler ) : 0u,
                .mSdrLut = mLuts[0].mHandle ? ctx.GetSRV( mLuts[0] ) : kInvalidToneMapLut,
                .mHdrLut = mLuts[1].mHandle ? ctx.GetSRV( mLuts[1] ) : kInvalidToneMapLut,
                .mLutLogMin = mLutLogMin,
                .mLutLogMax = mLutLogMax,
                .mAberrationWidth = mChromaticAberration.IsActive() ? mChromaticAberration.mIntensity : 0.0f,
                .mAberrationStart = mChromaticAberration.mStartOffset,
            };

            const auto *local{ blackboard.TryGet<LocalExposureModuleInfo>() };
            const auto &exposure{ postProcessData.mExposureSettings };

            if ( local && ( exposure.mLocalShadows > 0.0f || exposure.mLocalHighlights > 0.0f ) ) {
                params.mLocalTiles = local->mTiles;
                params.mLocalStrength = { exposure.mLocalShadows, exposure.mLocalHighlights };
                params.mLocalGrid = ctx.GetSRV( local->mGrid );
                params.mLocalSampler = ctx.GetSampler( local->mSampler );
            }

            ctx.SetParameters( params );

            const auto dimensions{ InferDimensions( mResolution ) };
            const auto graphicsState{ RenderBeginDescription{}
                .SetRenderArea( rhi::Rect{ core::as<core::i32>( dimensions.first ), core::as<core::i32>( dimensions.second ) } )
                .AddRenderTarget( target, rhi::kColorCyan, rhi::LoadOp::eClear ) };
            ctx.BeginRender( graphicsState );

            ctx.SetViewport( rhi::ViewportState{}
                .AddViewportAndScissorRect( rhi::Viewport( core::as<core::f32>( dimensions.first ), core::as<core::f32>( dimensions.second ) ) ) );

            ctx.Bind( geometryData.mTonemapPipeline );

            ctx.Draw( 3 );

            ctx.EndRender();
        } ) );
    }

    auto TonemapModule::RegisterColorGradientPass( FrameGraph& graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        auto& info{ graph.GetOrCreate<GeomShadingModuleInfo>() };

        const auto dimensions{ InferDimensions( mResolution ) };

        auto colorImage{ FGTextureDescription{}
            .SetName( "ColorGradient_ColorImage01" )
            .SetWidth( core::as<core::i32>( dimensions.first ) )
            .SetHeight( core::as<core::i32>( dimensions.second ) )
            .SetDimensions( rhi::TextureDimension::eTexture2D )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource )
            .SetFormat( info.mLightFormat ) };
        info.mColorGradientRenderTarget = graph.Create( colorImage );

        auto pipelineBuilder{ FGPipelineDescription{}
            .SetName( "ColorGradient_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetBlendEnable( false )
            .AddColorFormat( info.mLightFormat )
            .SetCullMode( rhi::CullMode::eNone )
            .PushShader( "ColorGradient_Vert.slang", FGStageType::eVertex )
            .PushShader( "ColorGradient_Frag.slang", FGStageType::ePixel ) };
        info.mColorGradientPipeline = graph.Create( pipelineBuilder );

        const auto &geometryData{ graph.GetData<GeomShadingModuleInfo>() };

        graph.AddTask( FGTask::Raster( "ColorGradient", kPassGroup )
            .Reads( geometryData.mColorImage )
            .ColorAttachment( geometryData.mColorGradientRenderTarget )
            .Executes( [this]( RasterContext& ctx, core::Blackboard& blackboard ) {
                const auto& cameraData{ blackboard.Get<CameraModuleInfo>() };
                const auto& geometryData{ blackboard.Get<GeomShadingModuleInfo>() };

                struct DrawParams {
                    core::u32 mSamplerID{};
                    core::u32 mFinalImageID{};

                    core::u32 mCameraBufferID{};

                    core::f32 mExposure{};
                    core::f32 mContrast{};
                    core::f32 mSaturation{};
                    core::float4 mColorTint{ 0.2f, 0.3f, 0.5f, 1.0f };
                } params{
                    .mSamplerID = ctx.GetSampler( geometryData.mDefaultSampler ),
                    .mFinalImageID = ctx.GetSRV( geometryData.mColorImage ),

                    .mCameraBufferID = ctx.GetSRV( cameraData.mCameraData ),

                    .mExposure = 2.3f,
                    .mContrast = 3.5f,
                    .mSaturation = 2.1f
                };

                ctx.SetParameters( params );

                const auto dimensions{ InferDimensions( mResolution ) };
                const auto graphicsState{ RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ core::as<core::i32>( dimensions.first ), core::as<core::i32>( dimensions.second ) } )
                    .AddRenderTarget( geometryData.mColorGradientRenderTarget, rhi::kColorCyan, rhi::LoadOp::eClear ) };
                ctx.BeginRender( graphicsState );

                ctx.SetViewport( rhi::ViewportState{}
                    .AddViewportAndScissorRect( rhi::Viewport( core::as<core::f32>( dimensions.first ), core::as<core::f32>( dimensions.second ) ) ) );

                ctx.Bind( geometryData.mColorGradientPipeline );

                ctx.Draw( 3 );

                ctx.EndRender();
            } ) );
    }

    // =================================================
    // Exposure by place
    // =================================================

    // Matches LocalExposure_Comp.slang and base/LocalExposure.slang.
    static constexpr u32 kGroupSize{ 4 };
    static constexpr u32 kPixelStride{ 2 };
    static constexpr u32 kLayers{ 32 };
    static constexpr u32 kNumbersPerCell{ 2 };

    // The picture's height in tiles, so that a picture of any size looks the same.
    static constexpr u32 kRows{ 16 };

    /** LocalExposure_Comp.slang's kStage*. */
    enum class LocalExposureStage : u32 {
        eClear,
        eGather,
        eBlur,
    };

    struct LocalExposureParameters {
        u64 mCells{};
        u32 mSource{};
        u32 mTarget{};
        uint3 mGridSize{};
        LocalExposureStage mStage{};
        glm::ivec3 mDirection{};
        u32 mReadsCells{};
        u32 mTileSize{};
    };

    static auto GetGroups( const uint3 &size ) -> uint3 {
        return ( size + kGroupSize - 1u ) / kGroupSize;
    }

    auto LocalExposureModule::RegisterPasses( FrameGraph &graph, const uint2 &size, const FGTextureHandle picture ) -> void {
        const auto tileSize{ glm::max( ( size.y + kRows - 1 ) / kRows, kPixelStride ) };
        const uint3 gridSize{ ( size + tileSize - 1u ) / tileSize, kLayers };

        auto &info{ graph.GetOrCreate<LocalExposureModuleInfo>() };
        info.mTiles = float2{ size } / static_cast<f32>( tileSize );

        info.mCells = graph.Create( FGBufferDescription{}
            .SetName( "LocalExposure_Cells" )
            .SetSizeBytes( gridSize.x * gridSize.y * gridSize.z * kNumbersPerCell * sizeof( u32 ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured ) );

        const auto createGrid{ [&]( const cstr name ) {
            return graph.Create( FGTextureDescription{}
                .SetName( name )
                .SetWidth( gridSize.x )
                .SetHeight( gridSize.y )
                .SetDepth( gridSize.z )
                .SetDimensions( rhi::TextureDimension::eTexture3D )
                .SetFormat( rhi::Format::eRGBA16_FLOAT )
                .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess ) );
        } };

        info.mGrid = createGrid( "LocalExposure_Grid" );
        info.mScratch = createGrid( "LocalExposure_Scratch" );
        info.mSampler = graph.Create( FGSamplerDescription{}
            .SetName( "LocalExposure_Sampler" )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eClampToEdge ) );

        const auto pipeline{ graph.CreateCompute( "LocalExposure_Pipeline", "LocalExposure_Comp.slang" ) };

        const auto runs{ [&graph] {
            const auto &settings{ graph.GetData<PostProcessModuleInfo>().mExposureSettings };
            return settings.mLocalShadows > 0.0f || settings.mLocalHighlights > 0.0f;
        } };

        const LocalExposureParameters common{
            .mGridSize = gridSize,
            .mTileSize = tileSize,
        };

        graph.AddTask( FGTask::Compute( "LocalExposure_Clear", kPassGroup )
            .Writes( info.mCells )
            .RunsWhen( runs )
            .Executes( [pipeline, common]( ComputeContext &context, Blackboard &blackboard ) {
                auto parameters{ common };
                parameters.mCells = context.GetAddress( blackboard.Get<LocalExposureModuleInfo>().mCells );
                parameters.mStage = LocalExposureStage::eClear;

                context.Bind( pipeline );
                context.SetParameters( parameters );

                const auto groups{ GetGroups( parameters.mGridSize ) };
                context.Dispatch( groups.x, groups.y, groups.z );
            } ) );

        graph.AddTask( FGTask::Compute( "LocalExposure_Gather", kPassGroup )
            .Reads( picture )
            .Writes( info.mCells )
            .RunsWhen( runs )
            .Executes( [pipeline, common, size, picture]( ComputeContext &context, Blackboard &blackboard ) {
                auto parameters{ common };
                parameters.mCells = context.GetAddress( blackboard.Get<LocalExposureModuleInfo>().mCells );
                parameters.mStage = LocalExposureStage::eGather;
                parameters.mSource = context.GetSRV( picture );

                context.Bind( pipeline );
                context.SetParameters( parameters );

                // A group's four layers each take a quarter of its rows.
                static constexpr uint2 kGroupPixels{ kGroupSize * kPixelStride, kGroupSize * kGroupSize * kPixelStride };
                const auto groups{ ( size + kGroupPixels - 1u ) / kGroupPixels };
                context.Dispatch( groups.x, groups.y, 1 );
            } ) );

        // Along every axis in turn.
        struct Blur {
            cstr mName{};
            FGTextureHandle mTarget{};
            glm::ivec3 mDirection{};
        };

        const Blur blurs[]{
            { "LocalExposure_BlurAcross", info.mGrid, { 1, 0, 0 } },
            { "LocalExposure_BlurDown", info.mScratch, { 0, 1, 0 } },
            { "LocalExposure_BlurLayers", info.mGrid, { 0, 0, 1 } },
        };

        for ( const auto &blur: blurs ) {
            const bool readsCells{ &blur == blurs };
            const auto source{ blur.mTarget.mHandle == info.mGrid.mHandle ? info.mScratch : info.mGrid };

            auto task{ FGTask::Compute( blur.mName, kPassGroup ) };
            task.Writes( blur.mTarget );

            if ( readsCells ) {
                task.Reads( info.mCells );
            } else {
                task.Reads( source );
            }

            graph.AddTask( task
                .RunsWhen( runs )
                .Executes( [pipeline, common, blur, source, readsCells]( ComputeContext &context, Blackboard &blackboard ) {
                    auto parameters{ common };
                    parameters.mStage = LocalExposureStage::eBlur;
                    parameters.mTarget = context.GetUAV( blur.mTarget );
                    parameters.mDirection = blur.mDirection;
                    parameters.mReadsCells = readsCells ? 1u : 0u;

                    if ( readsCells ) {
                        parameters.mCells = context.GetAddress( blackboard.Get<LocalExposureModuleInfo>().mCells );
                    } else {
                        parameters.mSource = context.GetSRV( source );
                    }

                    context.Bind( pipeline );
                    context.SetParameters( parameters );

                    const auto groups{ GetGroups( parameters.mGridSize ) };
                    context.Dispatch( groups.x, groups.y, groups.z );
                } ) );
        }
    }

}// namespace mikoto::graphics
