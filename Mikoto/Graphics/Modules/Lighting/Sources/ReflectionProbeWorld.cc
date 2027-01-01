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
#include <cmath>
#include <filesystem>

#include <glm/common.hpp>
#include <glm/gtc/packing.hpp>

#include <EASTL/algorithm.h>
#include <EASTL/vector.h>

#include <Assets/ImageProcessing.hh>
#include <Assets/TextureCook.hh>
#include <Assets/TextureUploader.hh>

#include <Core/Blackboard.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <FrameGraph/CommandContext.hh>
#include <FrameGraph/FrameGraph.hh>

#include <Graphics/Core/RenderSystem.hh>
#include <Graphics/Core/SceneRenderer.hh>
#include <Graphics/Core/WorldRenderGraph.hh>
#include <Graphics/Modules/Lighting/ReflectionProbeWorld.hh>

#include <Logging/Logger.hh>

#include <Memory/HeapAllocator.hh>

#include <Rhi/GpuDevice.hh>

#include <Threading/TaskService.hh>

namespace mikoto::graphics {

    // =================================================
    // The views of a probe
    // =================================================

    // The key packs the resolution above the slot.
    static constexpr core::u32 kSlotBits{ 32 };

    ReflectionCaptureViews::ReflectionCaptureViews() = default;

    ReflectionCaptureViews::~ReflectionCaptureViews() {
        Shutdown();
    }

    auto ReflectionCaptureViews::GetKey( rhi::RenderResolution resolution, core::u32 slot ) -> core::u64 {
        return ( static_cast<core::u64>( resolution ) << kSlotBits ) | slot;
    }

    auto ReflectionCaptureViews::Contains( rhi::RenderResolution resolution, core::u32 slot ) const -> bool {
        return mViews.contains( GetKey( resolution, slot ) );
    }

    auto ReflectionCaptureViews::Acquire( rhi::RenderResolution resolution, core::u32 slot ) -> ISceneRenderer * {
        const auto found{ mViews.find( GetKey( resolution, slot ) ) };

        if ( found == mViews.end() ) {
            return nullptr;
        }

        auto &entry{ found->second };
        const auto frame{ RenderSystem::Get().GetFrameIndex() };

        if ( entry.mRendered && entry.mFrame == frame ) {
            return nullptr;
        }

        entry.mFrame = frame;
        entry.mRendered = true;
        return entry.mView.get();
    }

    auto ReflectionCaptureViews::Add( rhi::RenderResolution resolution, core::u32 slot, eastl::unique_ptr<ISceneRenderer> view ) -> void {
        auto &entry{ mViews[GetKey( resolution, slot )] };

        if ( entry.mView ) {
            entry.mView->Shutdown();
        }

        entry = Entry{ .mView = eastl::move( view ), .mFrame = 0, .mRendered = false };
    }

    auto ReflectionCaptureViews::Shutdown() -> void {
        for ( auto &[key, entry]: mViews ) {
            if ( entry.mView ) {
                entry.mView->Shutdown();
            }
        }

        mViews.clear();
    }

    // =================================================
    // Kept pictures
    // =================================================

    // The smallest cell of a face: one compressed block.
    static constexpr core::u32 kMinCell{ 4 };
    static constexpr core::u32 kChannels{ 4 };
    static constexpr core::f32 kMaxHalf{ 65504.0f };

    auto GetReflectionProbeAtlasSize( core::u32 size ) -> core::uint2 {
        core::u32 height{};

        for ( core::u32 mip{}; mip < static_cast<core::u32>( std::bit_width( size ) ); ++mip ) {
            height += glm::max( size >> mip, kMinCell );
        }

        return { size * kReflectionProbeFaceCount, height };
    }

    auto WriteReflectionProbeBake( const ReflectionProbeBakeFile &file, core::u32 size, eastl::span<const core::u16> texels ) -> bool {
        MKT_BEGIN_PROFILER();

        try {
            const auto extent{ GetReflectionProbeAtlasSize( size ) };
            const auto count{ core::usize{ extent.x } * extent.y * kChannels };

            if ( texels.size() < count ) {
                MKT_THROW_RUNTIME_ERROR( "The cube was not read back whole." );
            }

            // BC6H holds nonnegative finite RGB; the encoder takes floats with an opaque alpha.
            eastl::vector<core::f32> pixels( count );

            for ( core::usize index{}; index < count; ++index ) {
                const auto value{ glm::unpackHalf1x16( texels[index] ) };
                pixels[index] = index % kChannels == kChannels - 1 ? 1.0f : std::isfinite( value ) ? glm::clamp( value, 0.0f, kMaxHalf ) : 0.0f;
            }

            auto image{ asset::ImageHandle::New() };
            image->mWidth = extent.x;
            image->mHeight = extent.y;
            image->mChannels = kChannels;
            image->mFormat = asset::ImageFormat::eRGBA32_FLOAT;
            image->mBufferSpan = memory::BufferSpanHandle::New( pixels.data(), pixels.size() * sizeof( core::f32 ) );

            std::filesystem::create_directories( file.mPath.GetPathTyped<std::filesystem::path>().parent_path() );
            asset::WriteImageCompressed( file.mPath, asset::CompressImage( image ), file.mStamp );
            return true;
        } catch ( const std::exception &error ) {
            MKT_CORE_LOGGER_ERROR( "Reflection probe not saved to '{}': {}", file.mPath.GetC_Str(), error.what() );
            return false;
        }
    }

    auto LoadReflectionProbeBake( const ReflectionProbeBakeFile &file, core::u32 size ) -> rhi::TextureHandle {
        MKT_BEGIN_PROFILER();
        auto image{ asset::LoadCachedImage( file.mPath, file.mStamp ) };
        const auto extent{ GetReflectionProbeAtlasSize( size ) };

        if ( !image || image->mWidth != extent.x || image->mHeight != extent.y ) {
            return {};
        }

        auto *device{ RenderSystem::Get().GetGpuDevice() };
        image = asset::PrepareImageForUpload( image, *device );
        return asset::CreateImageTexture( *device, *image, "ReflectionProbe_Atlas" );
    }

    // =================================================
    // The probes of a world
    // =================================================

    static constexpr rhi::Format kProbeFormat{ rhi::Format::eRGBA16_FLOAT };
    static constexpr core::u32 kAllFaces{ ( 1u << kReflectionProbeFaceCount ) - 1 };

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
    static constexpr auto kUnpackPass{ "ReflectionProbe_Unpack" };
    static constexpr auto kPackPass{ "ReflectionProbe_Pack" };
    static constexpr auto kReadbackPass{ "ReflectionProbe_Readback" };
    static constexpr auto kPublishPass{ "ReflectionProbe_Publish" };

    // An RGBA16F texel, and the readback buffer's size before the first bake.
    static constexpr core::usize kTexelBytes{ 8 };
    static constexpr core::usize kIdleReadbackBytes{ 16 };

    // Matches AtlasParams in base/ReflectionProbeAtlas_Helpers.slang.
    struct AtlasParams {
        core::u32 mSource{};
        core::u32 mSampler{};
        core::u32 mSize{};
        core::u32 mMips{};
        core::u32 mMip{};
        core::u32 mFace{};
    };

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

    // Where a bake's atlas lands for the CPU; replaced by one of the right size for each bake.
    MKT_NODISCARD static auto CreateReadbackStorage( core::usize bytes ) -> eastl::shared_ptr<FGSharedBufferStorage> {
        auto storage{ eastl::make_shared<FGSharedBufferStorage>() };
        storage->mDescription = rhi::BufferCreateDescription{}
            .SetName( "ReflectionProbe_BakeReadback" )
            .SetByteSize( bytes )
            .SetBufferUsage( rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eReadback );
        return storage;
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
        std::erase_if( mBakeStates, removed );
    }

    auto ReflectionProbeWorld::LoadBake( core::u64 probe, core::u32 size, const ReflectionProbeBakeFile &file ) -> bool {
        auto atlas{ LoadReflectionProbeBake( file, size ) };

        if ( !atlas ) {
            return false;
        }

        const std::lock_guard lock{ mMutex };
        mUnpacks.push_back( { .mProbe = probe, .mSize = size, .mAtlas = eastl::move( atlas ) } );
        return true;
    }

    auto ReflectionProbeWorld::SetBakeState( core::u64 probe, ReflectionProbeBakeState state ) -> void {
        const std::lock_guard lock{ mMutex };
        mBakeStates[probe] = state;
    }

    auto ReflectionProbeWorld::GetBakeState( core::u64 probe ) const -> ReflectionProbeBakeState {
        const std::lock_guard lock{ mMutex };
        const auto found{ mBakeStates.find( probe ) };
        return found == mBakeStates.end() ? ReflectionProbeBakeState::eMissing : found->second;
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
        const memory::AllocationScope memoryOwner{ "Renderer/Reflection probes" };

        const std::lock_guard lock{ mMutex };
        mFrame = {};
        BeginPack();

        for ( auto &unpack: mUnpacks ) {
            unpack.mTarget = AcquireCube( unpack.mProbe, unpack.mSize ).mCube;
        }

        mFrame.mUnpacks = eastl::move( mUnpacks );
        mUnpacks.clear();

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

        mFrame.mTarget = AcquireCube( face.mProbe, face.mSize ).mCube;

        // Saved from the next frame on, once this one published the cube.
        if ( const auto &last{ mFrame.mFaces.back() }; last.mBake ) {
            mPacks.push_back( { .mProbe = last.mProbe, .mSize = last.mSize, .mFile = *last.mBake, .mCube = mFrame.mTarget } );
        }
    }

    // A cube is written in place when its size is unchanged: shading reads it after this graph.
    auto ReflectionProbeWorld::AcquireCube( core::u64 probe, core::u32 size ) -> ProbeCube & {
        auto &cube{ mCubes[probe] };

        if ( !cube.mCube || cube.mSize != size ) {
            cube = ProbeCube{
                .mCube = CreateCube( "ReflectionProbe_Cube", size, rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::RenderTarget ),
                .mSize = size,
            };
        }

        return cube;
    }

    // The oldest bake, in two frames: its atlas and a readback buffer it fits in, which the graph
    // imports at the start of the next frame, then the copies.
    auto ReflectionProbeWorld::BeginPack() -> void {
        if ( mPacks.empty() || mPacks.front().mRecorded || !mGraph ) {
            return;
        }

        auto &pack{ mPacks.front() };

        if ( pack.mAtlas ) {
            pack.mRecorded = true;
            mFrame.mPack = true;
            mGraph->RegisterReadback( [this]( core::Blackboard &, const FGResources &resources ) {
                FinishPack( resources.GetBufferMappedAddress( mReadback ) );
            } );
            return;
        }

        const auto extent{ GetReflectionProbeAtlasSize( pack.mSize ) };
        const auto bytes{ core::usize{ extent.x } * extent.y * kTexelBytes };
        auto *device{ RenderSystem::Get().GetGpuDevice() };
        pack.mAtlas = device->CreateTexture( rhi::TextureCreateDescription{}
            .SetName( "ReflectionProbe_BakeAtlas" )
            .SetWidth( extent.x )
            .SetHeight( extent.y )
            .SetDimensions( rhi::TextureDimension::eTexture2D )
            .SetFormat( kProbeFormat )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::CopySource ) );
        mReadbackStorage = CreateReadbackStorage( bytes );
    }

    auto ReflectionProbeWorld::FinishPack( const void *texels ) -> void {
        const std::lock_guard lock{ mMutex };

        if ( mPacks.empty() ) {
            return;
        }

        const auto pack{ mPacks.front() };
        mPacks.erase( mPacks.begin() );
        const auto extent{ GetReflectionProbeAtlasSize( pack.mSize ) };
        const auto *first{ static_cast<const core::u16 *>( texels ) };
        eastl::vector<core::u16> pixels{};

        if ( first ) {
            pixels.assign( first, first + core::usize{ extent.x } * extent.y * kTexelBytes / sizeof( core::u16 ) );
        }

        mReadbackStorage = CreateReadbackStorage( kIdleReadbackBytes );

        // Encoding takes a while: a worker does it, and the main thread hears about it.
        threading::TaskService::Get()->ExecuteWorkerTask( [alive = eastl::weak_ptr<bool>{ mAlive }, this, pack, pixels = eastl::move( pixels )]() {
            const bool saved{ WriteReflectionProbeBake( pack.mFile, pack.mSize, pixels ) };

            threading::TaskService::Get()->PushMainThreadTask( [alive, this, probe = pack.mProbe, saved]() {
                // A probe changed since is out of date again, which its system has said.
                if ( alive.lock() && GetBakeState( probe ) == ReflectionProbeBakeState::eBaking ) {
                    SetBakeState( probe, saved ? ReflectionProbeBakeState::eSaved : ReflectionProbeBakeState::eMissing );
                }
            } );
        } );
    }

    auto ReflectionProbeWorld::GetFrameSource( const bool isNeeded ) const -> eastl::vector<FGFrameTexture> {
        if ( !isNeeded ) {
            return {};
        }

        return { { .mTexture = mFrame.mSource.mCube, .mInitialUsage = mFrame.mSource.mInitialized ? kSampledUsage : rhi::ResourceUsage{} } };
    }

    auto ReflectionProbeWorld::DescribeCube( const core::u64 probe, const rhi::TextureHandle &cube ) const -> FGFrameTexture {
        const auto known{ mCubes.find( probe ) };
        const bool isPublished{ known != mCubes.end() && known->second.mPublished };

        return { .mTexture = cube, .mInitialUsage = isPublished ? kSampledUsage : rhi::ResourceUsage{} };
    }

    auto ReflectionProbeWorld::GetFrameCubes() const -> eastl::vector<FGFrameTexture> {
        const std::lock_guard lock{ mMutex };
        eastl::vector<FGFrameTexture> cubes{};

        for ( const auto &unpack: mFrame.mUnpacks ) {
            cubes.push_back( DescribeCube( unpack.mProbe, unpack.mTarget ) );
        }

        if ( mFrame.mFilter ) {
            cubes.push_back( DescribeCube( mFrame.mProbe, mFrame.mTarget ) );
        }

        return cubes;
    }

    auto ReflectionProbeWorld::GetSources() const -> eastl::vector<FGFrameTexture> {
        const std::lock_guard lock{ mMutex };
        eastl::vector<FGFrameTexture> cubes{};
        const auto add{ [&cubes]( const SourceCube &source ) {
            cubes.push_back( { .mTexture = source.mCube, .mInitialUsage = source.mInitialized ? kSampledUsage : rhi::ResourceUsage{} } );
        } };

        for ( const auto &[size, source]: mSources ) {
            add( source );
        }

        for ( const auto &[probe, source]: mProbeSources ) {
            add( source );
        }

        return cubes;
    }

    auto ReflectionProbeWorld::MarkPublished() -> void {
        const std::lock_guard lock{ mMutex };

        for ( auto &[size, source]: mSources ) {
            source.mInitialized = true;
        }

        for ( auto &[probe, source]: mProbeSources ) {
            source.mInitialized = true;
        }

        for ( const auto &unpack: mFrame.mUnpacks ) {
            mCubes[unpack.mProbe].mPublished = true;
        }

        if ( mFrame.mFilter ) {
            mCubes[mFrame.mProbe].mPublished = true;
        }
    }

    auto ReflectionProbeWorld::Register( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        // A rebuilt graph drops the readbacks of the old one: a bake under way starts again.
        mGraph = &graph;

        if ( !mPacks.empty() ) {
            mPacks.front().mRecorded = false;
        }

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

        RegisterUnpack( graph );

        // The captured face into the source cube's base level.
        const auto faces{ graph.ImportTextures( "ReflectionProbe_Faces", [this] {
            eastl::vector<FGFrameTexture> images{};

            for ( const auto &face: mFrame.mFaces ) {
                images.push_back( { .mTexture = face.mImage, .mInitialUsage = kSampledUsage } );
            }

            return images;
        } ) };
        const auto faceSource{ graph.ImportTextures( "ReflectionProbe_Source", [this] {
            return GetFrameSource( !mFrame.mFaces.empty() );
        } ) };

        graph.AddTask( FGTask::Raster( kFacePass, kPassGroup )
            .Reads( faces )
            .ColorAttachment( faceSource )
            .KeepAlive()
            .Executes( [this]( RasterContext &ctx ) {
                RecordFace( ctx );
            } ) );

        // The source's mips, each averaged from the one above, through the scratch.
        for ( core::u32 mip{ 1 }; mip < kReflectionProbeMaxMips; ++mip ) {
            const auto active = [this, mip] {
                return mFrame.mFilter && mip < mFrame.mMips;
            };

            const auto source{ graph.ImportTextures( "ReflectionProbe_Source", [this, active] {
                return GetFrameSource( active() );
            } ) };

            graph.AddTask( FGTask::Raster( string::Format( "ReflectionProbe_Mip{}_Render", mip ), kPassGroup )
                .Reads( source )
                .ColorAttachment( mScratch )
                .KeepAlive()
                .Executes( [this, mip, active]( RasterContext &ctx ) {
                    if ( active() ) {
                        RecordMip( ctx, mip );
                    }
                } ) );

            graph.AddTask( FGTask::Transfer( string::Format( "ReflectionProbe_Mip{}_Copy", mip ), kPassGroup )
                .CopySource( mScratch )
                .CopyDestination( source )
                .KeepAlive()
                .Executes( [this, mip, active]( TransferContext &ctx ) {
                    if ( !active() ) {
                        return;
                    }

                    const auto size{ std::max( 1u, mFrame.mSize >> mip ) };
                    const auto cube{ ctx.Find( mFrame.mSource.mCube ) };

                    for ( core::u32 face{}; face < kReflectionProbeFaceCount; ++face ) {
                        ctx.CopyTexture( mScratch, rhi::TextureSlice{ .mWidth = size, .mHeight = size, .mArrayLayer = face },
                            cube, rhi::TextureSlice{ .mWidth = size, .mHeight = size, .mMipLevel = mip, .mArrayLayer = face } );
                    }
                } ) );

        }

        // One roughness per mip of the probe's cube.
        const auto filterSource{ graph.ImportTextures( "ReflectionProbe_Source", [this] {
            return GetFrameSource( mFrame.mFilter );
        } ) };
        const auto filterTarget{ graph.ImportTextures( "ReflectionProbe_Cube", [this]() -> eastl::vector<FGFrameTexture> {
            const std::lock_guard lock{ mMutex };

            if ( !mFrame.mFilter ) {
                return {};
            }

            return { DescribeCube( mFrame.mProbe, mFrame.mTarget ) };
        } ) };

        graph.AddTask( FGTask::Raster( kPrefilterPass, kPassGroup )
            .Reads( filterSource )
            .ColorAttachment( filterTarget )
            .KeepAlive()
            .Executes( [this]( RasterContext &ctx ) {
                RecordPrefilter( ctx );
            } ) );

        RegisterPack( graph );

        // Every cube leaves sampled-ready: views read the probe cubes through bindless indices, and
        // the sources stay imported each frame so their access history carries on.
        const auto sources{ graph.ImportTextures( "ReflectionProbe_Sources", [this] {
            return GetSources();
        } ) };
        const auto cubes{ graph.ImportTextures( "ReflectionProbe_Cubes", [this] {
            return GetFrameCubes();
        } ) };

        graph.AddTask( FGTask::General( kPublishPass, kPassGroup )
            .Reads( FGPipelineStage::ePixelShader, sources )
            .Reads( FGPipelineStage::ePixelShader, cubes )
            .Reads( FGPipelineStage::eComputeShader, cubes )
            .KeepAlive()
            .Executes( [this]( GeneralContext & ) {
                MarkPublished();
            } ) );

    }

    // Saved atlases into their probes' cubes, a draw per face and mip.
    auto ReflectionProbeWorld::RegisterUnpack( FrameGraph &graph ) -> void {
        mUnpackPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "ReflectionProbe_UnpackPipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .AddColorFormat( kProbeFormat )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "ReflectionProbeUnpack_Frag.slang", FGStageType::ePixel ) );

        const auto atlases{ graph.ImportTextures( "ReflectionProbe_SavedAtlases", [this] {
            eastl::vector<FGFrameTexture> images{};

            for ( const auto &unpack: mFrame.mUnpacks ) {
                images.push_back( { .mTexture = unpack.mAtlas, .mInitialUsage = kSampledUsage } );
            }

            return images;
        } ) };
        const auto targets{ graph.ImportTextures( "ReflectionProbe_Cubes", [this] {
            const std::lock_guard lock{ mMutex };
            eastl::vector<FGFrameTexture> images{};

            for ( const auto &unpack: mFrame.mUnpacks ) {
                images.push_back( DescribeCube( unpack.mProbe, unpack.mTarget ) );
            }

            return images;
        } ) };

        graph.AddTask( FGTask::Raster( kUnpackPass, kPassGroup )
            .Reads( atlases )
            .ColorAttachment( targets )
            .KeepAlive()
            .Executes( [this]( RasterContext &ctx ) {
                for ( const auto &unpack: mFrame.mUnpacks ) {
                    AtlasParams params{ .mSource = ctx.GetSRV( ctx.Find( unpack.mAtlas ) ), .mSize = unpack.mSize, .mMips = GetMipCount( unpack.mSize ) };

                    for ( ; params.mMip < params.mMips; ++params.mMip ) {
                        const auto size{ std::max( 1u, unpack.mSize >> params.mMip ) };
                        const auto extent{ static_cast<core::f32>( size ) };

                        for ( params.mFace = 0; params.mFace < kReflectionProbeFaceCount; ++params.mFace ) {
                            ctx.SetParameters( params );
                            ctx.BeginRender( RenderBeginDescription{}
                                .SetRenderArea( rhi::Rect{ static_cast<core::i32>( size ), static_cast<core::i32>( size ) } )
                                .AddRenderTarget( ctx.Find( unpack.mTarget ), rhi::kColorBlack, rhi::LoadOp::eClear, params.mFace, params.mMip ) );
                            ctx.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport( extent, extent ) ) );
                            ctx.Bind( mUnpackPipeline );
                            ctx.Draw( 3 );
                            ctx.EndRender();
                        }
                    }
                }
            } ) );

    }

    // A finished cube into its atlas, and the atlas to the CPU.
    auto ReflectionProbeWorld::RegisterPack( FrameGraph &graph ) -> void {
        if ( !mReadbackStorage ) {
            mReadbackStorage = CreateReadbackStorage( kIdleReadbackBytes );
        }

        mReadback = graph.ImportBuffer( "ReflectionProbe_BakeReadback", [this] {
            return mReadbackStorage;
        } );
        mPackPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "ReflectionProbe_PackPipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .AddColorFormat( kProbeFormat )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "ReflectionProbePack_Frag.slang", FGStageType::ePixel ) );

        const auto cube{ graph.ImportTextures( "ReflectionProbe_BakedCube", [this]() -> eastl::vector<FGFrameTexture> {
            if ( !mFrame.mPack ) {
                return {};
            }

            return { { .mTexture = mPacks.front().mCube, .mInitialUsage = kSampledUsage } };
        } ) };
        const auto atlas{ graph.ImportTextures( "ReflectionProbe_BakeAtlas", [this]() -> eastl::vector<FGFrameTexture> {
            if ( !mFrame.mPack ) {
                return {};
            }

            return { { .mTexture = mPacks.front().mAtlas } };
        } ) };

        graph.AddTask( FGTask::Raster( kPackPass, kPassGroup )
            .Reads( cube )
            .ColorAttachment( atlas )
            .KeepAlive()
            .Executes( [this]( RasterContext &ctx ) {
                if ( !mFrame.mPack ) {
                    return;
                }

                const auto size{ mPacks.front().mSize };
                const auto extent{ GetReflectionProbeAtlasSize( size ) };
                ctx.SetParameters( AtlasParams{
                    .mSource = ctx.GetSRV( ctx.Find( mPacks.front().mCube ) ),
                    .mSampler = ctx.GetSampler( mSampler ),
                    .mSize = size,
                    .mMips = GetMipCount( size ),
                } );
                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ static_cast<core::i32>( extent.x ), static_cast<core::i32>( extent.y ) } )
                    .AddRenderTarget( ctx.Find( mPacks.front().mAtlas ), rhi::kColorBlack ) );
                ctx.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect(
                    rhi::Viewport( static_cast<core::f32>( extent.x ), static_cast<core::f32>( extent.y ) ) ) );
                ctx.Bind( mPackPipeline );
                ctx.Draw( 3 );
                ctx.EndRender();
            } ) );

        graph.AddTask( FGTask::Transfer( kReadbackPass, kPassGroup )
            .CopySource( atlas )
            .CopyDestination( mReadback )
            .KeepAlive()
            .Executes( [this]( TransferContext &ctx ) {
                if ( mFrame.mPack ) {
                    ctx.CopyTextureToBuffer( ctx.Find( mPacks.front().mAtlas ), mReadback );
                }
            } ) );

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
                .mImage = ctx.GetSRV( ctx.Find( face.mImage ) ),
                .mSampler = ctx.GetSampler( mSampler ),
                .mFace = face.mFace,
                .mSize = face.mSize,
            };

            const auto extent{ static_cast<core::f32>( face.mSize ) };
            ctx.SetParameters( params );
            ctx.BeginRender( RenderBeginDescription{}
                .SetRenderArea( rhi::Rect{ static_cast<core::i32>( face.mSize ), static_cast<core::i32>( face.mSize ) } )
                .AddRenderTarget( ctx.Find( mFrame.mSource.mCube ), rhi::kColorBlack, rhi::LoadOp::eClear, face.mFace ) );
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
            .mCube = ctx.GetSRV( ctx.Find( mFrame.mSource.mCube ) ),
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
            .mCube = ctx.GetSRV( ctx.Find( mFrame.mSource.mCube ) ),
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
                    .AddRenderTarget( ctx.Find( mFrame.mTarget ), rhi::kColorBlack, rhi::LoadOp::eClear, face, mip ) );
                ctx.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport( extent, extent ) ) );
                ctx.Bind( mPrefilterPipeline );
                ctx.Draw( 3 );
                ctx.EndRender();
            }
        }
    }

}// namespace mikoto::graphics
