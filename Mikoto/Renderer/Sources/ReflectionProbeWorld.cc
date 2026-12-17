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

#include <EASTL/algorithm.h>

#include <Core/Blackboard.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/WorldRenderGraph.hh>
#include <Renderer/ReflectionProbes/ReflectionProbeWorld.hh>
#include <Renderer/Rhi/GpuDevice.hh>

namespace mikoto::renderer {

    static constexpr rhi::Format kProbeFormat{ rhi::Format::eRGBA16_FLOAT };
    static constexpr core::u32 kAllFaces{ ( 1u << kReflectionProbeFaceCount ) - 1 };

    // A face target's key packs its size above its slot.
    static constexpr core::u32 kSlotBits{ 32 };

    // GGX importance samples per prefiltered texel ( PrefilterEnvMap ). Filtered importance sampling
    // reads source mips matched to each sample's footprint, so a few dozen give smooth lobes.
    static constexpr core::u32 kPrefilterSamples{ 64 };

    // The layout every probe cube leaves the world graph in, and other graphs' capture images arrive in.
    static constexpr rhi::ResourceUsage kSampledUsage{
        .mStages = rhi::PipelineStageFlagsBits::AllCommands,
        .mAccess = rhi::BarrierAccessFlagsBits::ShaderSampledRead,
        .mLayout = rhi::TextureLayoutBits::ShaderResource,
    };

    static constexpr auto kWorkName{ "ReflectionProbes" };
    static constexpr auto kFacePass{ "ReflectionProbe_Face" };
    static constexpr auto kPrefilterPass{ "ReflectionProbe_Prefilter" };
    static constexpr auto kPublishPass{ "ReflectionProbe_Publish" };

    MKT_NODISCARD static auto GetMipCount( core::u32 size ) -> core::u32 {
        return static_cast<core::u32>( std::bit_width( size ) );
    }

    MKT_NODISCARD static auto CreateCube( eastl::string_view name, core::u32 size, rhi::TextureUsageFlags usage ) -> rhi::TextureHandle {
        return RenderSystem::Get().GetGpuDevice()->CreateTexture( rhi::TextureCreateDescription{}
            .SetName( name )
            .SetWidth( size )
            .SetHeight( size )
            .SetMipCount( GetMipCount( size ) )
            .SetDimensions( rhi::TextureDimension::eTextureCube )
            .SetFormat( kProbeFormat )
            .SetUsage( usage ) );
    }

    MKT_NODISCARD static auto CreateSourceCube( core::u32 size ) -> rhi::TextureHandle {
        return CreateCube( string::Format( "ReflectionProbe_Source{}", size ), size,
            rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::CopyDest );
    }

    auto ReflectionProbeWorld::CanSubmitFace() const -> bool {
        const std::lock_guard lock{ mMutex };
        return mPending.empty();
    }

    MKT_NODISCARD static auto GetFaceTargetKey( core::u32 size, core::u32 slot ) -> core::u64 {
        return ( static_cast<core::u64>( size ) << kSlotBits ) | slot;
    }

    auto ReflectionProbeWorld::SubmitFace( const ReflectionProbeFace &face ) -> void {
        const std::lock_guard lock{ mMutex };

        // The capture view's copy left the target sampled-ready.
        mFaceTargets[GetFaceTargetKey( face.mSize, face.mSlot )].mInitialized = true;

        if ( mPending.size() < kReflectionProbeFaceCount ) {
            mPending.push_back( face );
        }
    }

    auto ReflectionProbeWorld::AcquireFaceTarget( core::u32 size, core::u32 slot ) -> ReflectionProbeFaceTarget {
        const std::lock_guard lock{ mMutex };
        auto &target{ mFaceTargets[GetFaceTargetKey( size, slot )] };

        if ( !target.mTexture ) {
            target.mTexture = RenderSystem::Get().GetGpuDevice()->CreateTexture( rhi::TextureCreateDescription{}
                .SetName( string::Format( "ReflectionProbe_Face{}_{}", size, slot ) )
                .SetWidth( size )
                .SetHeight( size )
                .SetDimensions( rhi::TextureDimension::eTexture2D )
                .SetFormat( kProbeFormat )
                .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::CopyDest ) );
        }

        return target;
    }

    auto ReflectionProbeWorld::FindCube( core::u64 probe ) const -> rhi::TextureHandle {
        const std::lock_guard lock{ mMutex };
        const auto found{ mCubes.find( probe ) };
        return found != mCubes.end() && found->second.mPublished ? found->second.mCube : rhi::TextureHandle{};
    }

    auto ReflectionProbeWorld::Retain( eastl::span<const core::u64> probes ) -> void {
        const std::lock_guard lock{ mMutex };
        const auto removed = [&]( const auto &entry ) {
            return eastl::find( probes.begin(), probes.end(), entry.first ) == probes.end();
        };

        std::erase_if( mCubes, removed );
        std::erase_if( mProbeSources, removed );
    }

    auto ReflectionProbeWorld::RegisterWork( WorldRenderGraph &graph ) -> void {
        graph.AddWork( kWorkName,
            [this]( FrameGraph &frameGraph ) {
                Register( frameGraph );
            },
            [this]( FGResourcePreparationContext &, core::Blackboard & ) {
                Prepare();
            } );
    }

    auto ReflectionProbeWorld::GetSource( core::u32 size ) -> SourceCube & {
        auto &source{ mSources[size] };

        if ( !source.mCube ) {
            source = SourceCube{ .mCube = CreateSourceCube( size ), .mSize = size };
        }

        return source;
    }

    auto ReflectionProbeWorld::GetProbeSource( core::u64 probe, core::u32 size ) -> SourceCube & {
        auto &source{ mProbeSources[probe] };

        // A new resolution starts over with a new cube, without the faces of the old one.
        if ( !source.mCube || source.mSize != size ) {
            source = SourceCube{ .mCube = CreateSourceCube( size ), .mSize = size, .mProbe = probe };
        }

        return source;
    }

    auto ReflectionProbeWorld::Prepare() -> void {
        const std::lock_guard lock{ mMutex };
        mFrame = {};

        if ( mPending.empty() ) {
            return;
        }

        mFrame.mFaces = mPending;
        mPending.clear();

        const auto &face{ mFrame.mFaces.front() };
        auto &source{ face.mRefilterEachFace ? GetProbeSource( face.mProbe, face.mSize ) : GetSource( face.mSize ) };

        // A new probe in a shared source starts over: its faces arrive in order from here.
        if ( source.mProbe != face.mProbe ) {
            source.mProbe = face.mProbe;
            source.mFaces = 0;
        }

        for ( const auto &arrived: mFrame.mFaces ) {
            source.mFaces |= 1u << arrived.mFace;
        }

        // A copy: the maps may move their entries before the graph runs ( Retain ).
        mFrame.mSource = source;
        mFrame.mSize = face.mSize;
        mFrame.mMips = GetMipCount( face.mSize );
        mFrame.mFilter = source.mFaces == kAllFaces;
        mFrame.mProbe = face.mProbe;

        if ( !mFrame.mFilter ) {
            return;
        }

        // A shared source collects the next probe from nothing; an own one keeps its faces, so the
        // probe is refiltered after each new face from then on.
        if ( !face.mRefilterEachFace ) {
            source.mFaces = 0;
        }

        // The cube is written in place when its size is unchanged: shading reads it after this graph.
        auto &cube{ mCubes[face.mProbe] };

        if ( !cube.mCube || cube.mSize != face.mSize ) {
            cube = ProbeCube{
                .mCube = CreateCube( "ReflectionProbe_Cube", face.mSize, rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::RenderTarget ),
                .mSize = face.mSize,
            };
        }

        mFrame.mTarget = cube.mCube;
    }

    auto ReflectionProbeWorld::ImportSource( FGNodeBuilder &builder ) -> FGTextureHandle {
        mFrame.mSourceHandle = builder.ImportTexture( mFrame.mSource.mCube, mFrame.mSource.mInitialized ? kSampledUsage : rhi::ResourceUsage{} );
        return mFrame.mSourceHandle;
    }

    auto ReflectionProbeWorld::Register( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        // A source mip is rendered here, then copied into the source cube: whole-texture tracking
        // cannot read one mip of a texture while writing another ( GeometryShadingModule::RegisterSkyboxMipmaps ).
        mScratch = graph.CreateTransient( FGTextureDescription{}
            .SetName( "ReflectionProbe_Scratch" )
            .SetWidth( kReflectionProbeMaxFaceSize / 2 )
            .SetHeight( kReflectionProbeMaxFaceSize / 2 )
            .SetDimensions( rhi::TextureDimension::eTextureCube )
            .SetFormat( kProbeFormat )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::CopySource ) );

        const auto pipeline = [&]( const char *name, const char *fragment ) {
            return graph.Create( FGPipelineDescription{}
                .SetName( name )
                .SetPipelineType( rhi::PipelineType::eGraphics )
                .SetTopology( rhi::PrimitiveTopology::eTriangleList )
                .AddColorFormat( kProbeFormat )
                .SetCullMode( rhi::CullMode::eNone )
                .SetDepthTest( false )
                .SetDepthWrite( false )
                .PushShader( "SkyboxProjectionGraphics_Vert.slang", FGStageType::eVertex )
                .PushShader( fragment, FGStageType::ePixel ) );
        };

        mFacePipeline = pipeline( "ReflectionProbe_FacePipeline", "ReflectionProbeFace_Frag.slang" );
        mMipPipeline = pipeline( "ReflectionProbe_MipPipeline", "SkyboxMip_Frag.slang" );
        mPrefilterPipeline = pipeline( "ReflectionProbe_PrefilterPipeline", "ReflectionProbePrefilter_Frag.slang" );
        mSampler = graph.Create( FGSamplerDescription{}
            .SetName( "ReflectionProbe_Sampler" )
            .SetMipLevels( static_cast<core::f32>( kReflectionProbeMaxMips - 1 ) )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eClampToEdge )
            .SetBorderColor( rhi::kColorBlack ) );

        // The captured face into the source cube's base level.
        graph.AddTask( FGTask::Raster( kFacePass )
            .KeepAlive()
            .Executes( [this]( RasterContext &ctx, core::Blackboard & ) {
                RecordFace( ctx );
            } ) );

        graph.SetFrameResourceSetup( kFacePass, [this]( FGNodeBuilder &builder, core::Blackboard & ) {
            if ( mFrame.mFaces.empty() ) {
                return;
            }

            for ( core::usize index{}; index < mFrame.mFaces.size(); ++index ) {
                mFrame.mImageHandles[index] = builder.ImportTexture( mFrame.mFaces[index].mImage, kSampledUsage );
                builder.UseResource( mFrame.mImageHandles[index], FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
            }

            builder.UseResource( ImportSource( builder ), FGPipelineStage::eRenderTarget, FGResourceAccess::eWrite );
        } );

        // The source's mips, each averaged from the one above, through the scratch.
        for ( core::u32 mip{ 1 }; mip < kReflectionProbeMaxMips; ++mip ) {
            const auto active = [this, mip] {
                return mFrame.mFilter && mip < mFrame.mMips;
            };

            const auto render{ string::Format( "ReflectionProbe_Mip{}_Render", mip ) };
            graph.AddTask( FGTask::Raster( render )
                .ColorAttachment( mScratch )
                .KeepAlive()
                .Executes( [this, mip, active]( RasterContext &ctx, core::Blackboard & ) {
                    if ( active() ) {
                        RecordMip( ctx, mip );
                    }
                } ) );

            graph.SetFrameResourceSetup( render, [this, active]( FGNodeBuilder &builder, core::Blackboard & ) {
                if ( active() ) {
                    builder.UseResource( ImportSource( builder ), FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                }
            } );

            const auto copy{ string::Format( "ReflectionProbe_Mip{}_Copy", mip ) };
            graph.AddTask( FGTask::Transfer( copy )
                .CopySource( mScratch )
                .KeepAlive()
                .Executes( [this, mip, active]( TransferContext &ctx, core::Blackboard & ) {
                    if ( !active() ) {
                        return;
                    }

                    const auto size{ std::max( 1u, mFrame.mSize >> mip ) };

                    for ( core::u32 face{}; face < kReflectionProbeFaceCount; ++face ) {
                        ctx.CopyTexture( mScratch, rhi::TextureSlice{ .mWidth = size, .mHeight = size, .mArrayLayer = face },
                            mFrame.mSourceHandle, rhi::TextureSlice{ .mWidth = size, .mHeight = size, .mMipLevel = mip, .mArrayLayer = face } );
                    }
                } ) );

            graph.SetFrameResourceSetup( copy, [this, active]( FGNodeBuilder &builder, core::Blackboard & ) {
                if ( active() ) {
                    builder.UseResource( ImportSource( builder ), FGPipelineStage::eCopy, FGResourceAccess::eWrite );
                }
            } );
        }

        // One roughness per mip of the probe's cube.
        graph.AddTask( FGTask::Raster( kPrefilterPass )
            .KeepAlive()
            .Executes( [this]( RasterContext &ctx, core::Blackboard & ) {
                RecordPrefilter( ctx );
            } ) );

        graph.SetFrameResourceSetup( kPrefilterPass, [this]( FGNodeBuilder &builder, core::Blackboard & ) {
            if ( !mFrame.mFilter ) {
                return;
            }

            const std::lock_guard lock{ mMutex };
            const auto &cube{ mCubes[mFrame.mProbe] };
            builder.UseResource( ImportSource( builder ), FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
            mFrame.mTargetHandle = builder.ImportTexture( mFrame.mTarget, cube.mPublished ? kSampledUsage : rhi::ResourceUsage{} );
            builder.UseResource( mFrame.mTargetHandle, FGPipelineStage::eRenderTarget, FGResourceAccess::eWrite );
        } );

        // Every cube leaves sampled-ready: views read the probe cubes through bindless indices, and
        // the sources stay imported each frame so their access history carries on.
        graph.AddTask( FGTask::General( kPublishPass )
            .KeepAlive()
            .Executes( []( GeneralContext &, core::Blackboard & ) {
            } ) );

        graph.SetFrameResourceSetup( kPublishPass, [this]( FGNodeBuilder &builder, core::Blackboard & ) {
            const std::lock_guard lock{ mMutex };

            const auto publish = [&]( SourceCube &source ) {
                const auto handle{ builder.ImportTexture( source.mCube, source.mInitialized ? kSampledUsage : rhi::ResourceUsage{} ) };
                builder.UseResource( handle, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                source.mInitialized = true;
            };

            for ( auto &[size, source]: mSources ) {
                publish( source );
            }

            for ( auto &[probe, source]: mProbeSources ) {
                publish( source );
            }

            if ( mFrame.mFilter ) {
                // The same import as the prefilter's ( imports are deduplicated per graph ).
                const auto target{ builder.ImportTexture( mFrame.mTarget ) };
                builder.UseResource( target, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                builder.UseResource( target, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                mCubes[mFrame.mProbe].mPublished = true;
            }
        } );
    }

    auto ReflectionProbeWorld::RecordFace( RasterContext &ctx ) -> void {
        // Matches FaceParams in ReflectionProbeFace_Frag.slang.
        struct FaceParams {
            core::float4x4 mViewProjection{};
            core::u32 mImage{};
            core::u32 mSampler{};
            core::u32 mFace{};
            core::u32 mSize{};
        };

        for ( core::usize index{}; index < mFrame.mFaces.size(); ++index ) {
            const auto &face{ mFrame.mFaces[index] };
            const FaceParams params{
                .mViewProjection = face.mViewProjection,
                .mImage = ctx.GetSRV( mFrame.mImageHandles[index] ),
                .mSampler = ctx.GetSampler( mSampler ),
                .mFace = face.mFace,
                .mSize = face.mSize,
            };

            const auto extent{ static_cast<core::f32>( face.mSize ) };
            ctx.SetParameters( params );
            ctx.BeginRender( RenderBeginDescription{}
                .SetRenderArea( rhi::Rect{ static_cast<core::i32>( face.mSize ), static_cast<core::i32>( face.mSize ) } )
                .AddRenderTarget( mFrame.mSourceHandle, rhi::kColorBlack, rhi::LoadOp::eClear, face.mFace ) );
            ctx.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport( extent, extent ) ) );
            ctx.Bind( mFacePipeline );
            ctx.Draw( 3 );
            ctx.EndRender();
        }
    }

    auto ReflectionProbeWorld::RecordMip( RasterContext &ctx, core::u32 mip ) -> void {
        const auto size{ std::max( 1u, mFrame.mSize >> mip ) };
        const auto extent{ static_cast<core::f32>( size ) };

        // Matches DrawParams in SkyboxMip_Frag.slang.
        struct MipParams {
            core::u32 mCube{};
            core::u32 mSampler{};
            core::u32 mSourceMip{};
            core::u32 mFace{};
            core::u32 mSourceDimension{};
            core::u32 mDestinationDimension{};
        } params{
            .mCube = ctx.GetSRV( mFrame.mSourceHandle ),
            .mSampler = ctx.GetSampler( mSampler ),
            .mSourceMip = mip - 1,
            .mSourceDimension = std::max( 1u, mFrame.mSize >> ( mip - 1 ) ),
            .mDestinationDimension = size,
        };

        for ( core::u32 face{}; face < kReflectionProbeFaceCount; ++face ) {
            params.mFace = face;
            ctx.SetParameters( params );
            ctx.BeginRender( RenderBeginDescription{}
                .SetRenderArea( rhi::Rect{ static_cast<core::i32>( size ), static_cast<core::i32>( size ) } )
                .AddRenderTarget( mScratch, rhi::kColorBlack, rhi::LoadOp::eClear, face ) );
            ctx.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport( extent, extent ) ) );
            ctx.Bind( mMipPipeline );
            ctx.Draw( 3 );
            ctx.EndRender();
        }
    }

    auto ReflectionProbeWorld::RecordPrefilter( RasterContext &ctx ) -> void {
        if ( !mFrame.mFilter ) {
            return;
        }

        // Matches PrefilterParams in ReflectionProbePrefilter_Frag.slang.
        struct PrefilterParams {
            core::u32 mCube{};
            core::u32 mSampler{};
            core::u32 mFace{};
            core::u32 mSamples{};
            core::u32 mSize{};
            core::f32 mRoughness{};
        } params{
            .mCube = ctx.GetSRV( mFrame.mSourceHandle ),
            .mSampler = ctx.GetSampler( mSampler ),
            .mSamples = kPrefilterSamples,
        };

        // Roughness rises linearly with the mip, as shading reads it ( lod = roughness ( mips - 1 ) ).
        const auto lastMip{ static_cast<core::f32>( std::max( mFrame.mMips, 2u ) - 1 ) };

        for ( core::u32 mip{}; mip < mFrame.mMips; ++mip ) {
            const auto size{ std::max( 1u, mFrame.mSize >> mip ) };
            const auto extent{ static_cast<core::f32>( size ) };
            params.mRoughness = static_cast<core::f32>( mip ) / lastMip;
            params.mSize = size;

            for ( core::u32 face{}; face < kReflectionProbeFaceCount; ++face ) {
                params.mFace = face;
                ctx.SetParameters( params );
                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ static_cast<core::i32>( size ), static_cast<core::i32>( size ) } )
                    .AddRenderTarget( mFrame.mTargetHandle, rhi::kColorBlack, rhi::LoadOp::eClear, face, mip ) );
                ctx.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport( extent, extent ) ) );
                ctx.Bind( mPrefilterPipeline );
                ctx.Draw( 3 );
                ctx.EndRender();
            }
        }
    }
}// namespace mikoto::renderer
