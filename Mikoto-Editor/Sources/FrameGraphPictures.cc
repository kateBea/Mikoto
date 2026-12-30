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

#include <chrono>

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

#include <Assets/TextureUploader.hh>

#include <Core/Profiler.hh>

#include <Diagnostics/FrameGraphPictures.hh>

#include <Logging/Logger.hh>

#include <Math/Math.hh>

#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Rhi/CommandList.hh>
#include <Renderer/Rhi/CommandQueue.hh>
#include <Renderer/Rhi/DescriptorHeap.hh>
#include <Renderer/Rhi/Utility.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using namespace mikoto::renderer;

    static constexpr uint2 kSmallSize{ 256, 144 };
    static constexpr u32 kLargeImageSide{ 1024 };
    static constexpr u32 kSmallColumns{ FrameGraphPictures::kSheetSide / kSmallSize.x };
    MKT_STATIC_ASSERT( FrameGraphPictures::kSheetPictures == kSmallColumns * ( FrameGraphPictures::kSheetSide / kSmallSize.y ), "A picture for each place." );
    static constexpr usize kNewPerFrame{ 16 };
    static constexpr usize kAgainPerFrame{ 4 };
    static constexpr std::chrono::milliseconds kSmallInterval{ 66 }; /**< Fast enough to look alive. */
    static constexpr u32 kGroupSide{ 8 };
    static constexpr f32 kMapAspect{ 2.0f }; /**< An unrolled cube is twice as wide as high. */

    // More frames than are ever on their way, so that what the oldest one wrote has arrived.
    static constexpr u64 kFindingsFrames{ 4 };
    static constexpr usize kSheetBytes{ usize{ FrameGraphPictures::kSheetSide } * FrameGraphPictures::kSheetSide * 4 };

    /** Of the image's type in FrameGraphPicture_Comp.slang. */
    enum class PictureShape : u32 {
        eFlat,
        eLayers,
        eSamples,
        eVolume,
        eCube,
        eNumbers,
        eNumberLayers,
        eNumberVolume,
        eSignedNumbers,
    };

    /** What the values mean, there as well. */
    enum class PictureContents : u32 {
        eColor,
        eLinear,
        eLight,
        eValue,
        eVector,
        eDepth,
        eNumbers,
    };

    // Matches Parameters in FrameGraphPicture_Comp.slang.
    struct PictureParameters {
        u64 mFindings{};
        u32 mImage{};
        u32 mPicture{};
        uint2 mOffset{};
        uint2 mSize{};
        u32 mSampler{};
        PictureShape mShape{};
        PictureContents mContents{};
        u32 mChannels{};
        float2 mPoint{};
        f32 mBrightness{};
        i32 mLayer{};
        u32 mMip{};
    };

    // What it writes into the findings.
    struct PictureFindings {
        float4 mValue{};
        f32 mLeast{};
        f32 mMost{};
        f32 mSum{};
        f32 mCount{};
        u32 mLayerCount{};
        uint3 mPadding{};
    };

    MKT_NODISCARD static auto IsWholeNumber( const rhi::Format format ) -> bool {
        return rhi::GetFormatInfo( format ).mKind == rhi::FormatKind::Integer;
    }

    /** Nothing for an image that the shader has no way to read. */
    MKT_NODISCARD static auto FindShape( const rhi::ITexture &image ) -> eastl::optional<PictureShape> {
        const bool isNumber{ IsWholeNumber( image.GetFormat() ) };
        const bool isSigned{ isNumber && rhi::GetFormatInfo( image.GetFormat() ).mIsSigned };

        if ( image.GetFormat() == rhi::Format::eNV12 ) {
            return {};
        }

        if ( image.GetSampleCount() != rhi::Multisampling::eMsaaX1 ) {
            return isNumber ? eastl::nullopt : eastl::optional{ PictureShape::eSamples };
        }

        switch ( image.GetDimension() ) {
            case rhi::TextureDimension::eTexture2D:
                return isSigned ? PictureShape::eSignedNumbers : isNumber ? PictureShape::eNumbers : PictureShape::eFlat;
            case rhi::TextureDimension::eTexture2DArray:
                return isSigned ? eastl::nullopt : eastl::optional{ isNumber ? PictureShape::eNumberLayers : PictureShape::eLayers };
            case rhi::TextureDimension::eTexture3D:
                return isSigned ? eastl::nullopt : eastl::optional{ isNumber ? PictureShape::eNumberVolume : PictureShape::eVolume };
            case rhi::TextureDimension::eTextureCube:
                return isNumber ? eastl::nullopt : eastl::optional{ PictureShape::eCube };
            default:
                return {};
        }
    }

    MKT_NODISCARD static auto FindContents( const rhi::Format format ) -> PictureContents {
        const auto &info{ rhi::GetFormatInfo( format ) };

        if ( info.mHasDepth ) {
            return PictureContents::eDepth;
        }

        if ( info.mKind == rhi::FormatKind::Integer ) {
            return PictureContents::eNumbers;
        }

        // Between 0 and 1 already.
        if ( info.mKind == rhi::FormatKind::Normalized && !info.mIsSigned ) {
            return info.mIsSRGB ? PictureContents::eLinear : PictureContents::eColor;
        }

        return info.mHasBlue ? PictureContents::eLight : info.mHasGreen ? PictureContents::eVector : PictureContents::eValue;
    }

    /** Of the image as it is laid out in its picture. */
    MKT_NODISCARD static auto GetAspect( const rhi::ITexture &image ) -> f32 {
        return image.GetDimension() == rhi::TextureDimension::eTextureCube ? kMapAspect : static_cast<f32>( image.GetWidth() ) / static_cast<f32>( glm::max( image.GetHeight(), 1u ) );
    }

    /** The largest size of this shape with room in @p most. */
    MKT_NODISCARD static auto FitInto( const f32 aspect, const uint2 &most ) -> uint2 {
        const float2 room{ most };
        const auto fitted{ aspect > room.x / room.y ? float2{ room.x, room.x / aspect } : float2{ room.y * aspect, room.y } };
        return glm::max( uint2{ glm::round( fitted ) }, uint2{ 1 } );
    }

    FrameGraphPictures::FrameGraphPictures()
        : mDevice{ RenderSystem::Get()->GetGpuDevice() },
          mIsDirect{ !mDevice->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::BindlessDescriptorTables ) } {
        if ( !mIsDirect ) {
            CreateResources();
        }
    }

    FrameGraphPictures::~FrameGraphPictures() {
        RenderSystem::Get()->GetFrameGraphs().Observe( nullptr, nullptr );
    }

    auto FrameGraphPictures::CreateResources() -> void {
        const auto createImage{ [this]( const cstr name, const u32 side, const rhi::TextureUsageFlags usage = {} ) {
            return mDevice->CreateTexture( rhi::TextureCreateDescription{}
                .SetName( name )
                .SetWidth( side )
                .SetHeight( side )
                .SetDimensions( rhi::TextureDimension::eTexture2D )
                .SetFormat( rhi::Format::eRGBA8_UNORM )
                .SetUsage( usage | rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess ) );
        } };
        mSmallImage = createImage( "FrameGraphPictures_Small", kSheetSide, rhi::TextureUsageFlagsBits::CopySource );
        mLargeImage = createImage( "FrameGraphPictures_Large", kLargeImageSide );

        // Taking a picture starts from the state it leaves the images in.
        auto commands{ mDevice->CreateCommandList( rhi::QueueType::eGraphics ) };
        commands->Open( { .mScopeName = "Frame graph pictures" } );

        for ( auto *image: { mSmallImage.GetPtr(), mLargeImage.GetPtr() } ) {
            commands->SetBarrier( rhi::BarrierDescription{}.AddTexture( rhi::GetTextureBarrier( image, { .mLayout = image->GetInitialLayout() }, asset::kUploadedUsage ) ) );
        }

        commands->Close();
        mDevice->GetQueue( rhi::QueueType::eGraphics )->ExecuteCommandLists( rhi::SubmitInfo{}
            .AddCommandList( commands ) );

        mSampler = mDevice->CreateSampler( rhi::SamplerCreateDescription{}
            .SetFilter( rhi::SamplerFilter::eLinear ) );

        mFindingsMemory.mBuffer = mDevice->CreateBuffer( rhi::BufferCreateDescription{}
            .SetName( "FrameGraphPictures_Findings" )
            .SetByteSize( sizeof( PictureFindings ) )
            .SetBufferUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopySource ) );
        mFindingsMemory.mReadback = mDevice->CreateBuffer( rhi::BufferCreateDescription{}
            .SetName( "FrameGraphPictures_Readback" )
            .SetByteSize( sizeof( PictureFindings ) * kFindingsFrames )
            .SetBufferUsage( rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eReadback ) );

        mCompiling = std::async( std::launch::async, [device = mDevice]() -> rhi::PipelineHandle {
            try {
                auto shader{ RenderSystem::Get()->GetShaderLibrary()->LoadShader( "FrameGraphPicture_Comp.slang", rhi::ShaderType::eCompute ) };
                return device->CreatePipeline( rhi::ComputePipelineDescription{}
                    .SetPipelineLayout( device->GetDescriptorHeap()->GetPipelineLayout() )
                    .SetComputeStage( eastl::move( shader ) ) );
            } catch ( const std::exception &error ) {
                MKT_CORE_LOGGER_ERROR( "The frame graph has no pictures: {}", error.what() );
                return {};
            }
        } );
    }

    auto FrameGraphPictures::Begin( const FrameGraph *graph, const bool isHeld ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mCompiling.valid() && mCompiling.wait_for( std::chrono::seconds{} ) == std::future_status::ready ) {
            mPipeline = mCompiling.get();
        }

        if ( graph != mGraph ) {
            mGraph = graph;
            mSmall.clear();
            mLarge = {};
        }

        // Holding a graph takes everything in sight once more, all from the same frame.
        const bool takesAll{ isHeld && !mIsHeld };
        mIsHeld = isHeld;

        const auto now{ std::chrono::steady_clock::now() };
        eastl::vector<Picture *> wanted{};

        for ( auto &picture: mSmall ) {
            picture.mIsDue = false;

            if ( picture.mWanted == mFrame && ( takesAll || picture.mTaken == 0 || ( !isHeld && now - picture.mTime >= kSmallInterval ) ) ) {
                wanted.push_back( MKT_ADDRESSOF( picture ) );
            }
        }

        eastl::sort( wanted.begin(), wanted.end(), []( const Picture *left, const Picture *right ) { return left->mTaken < right->mTaken; } );

        // Those that never were taken come first.
        for ( usize index{}; index < wanted.size(); ++index ) {
            wanted[index]->mIsDue = takesAll || index < ( wanted[index]->mTaken == 0 ? kNewPerFrame : kAgainPerFrame );
        }

        mLarge.mIsDue = mLarge.mWanted == mFrame && ( !isHeld || takesAll || mLarge.mTaken == 0 || mOptions != mTakenOptions );
        ++mFrame;

        ReadFindings();
        RenderSystem::Get()->GetFrameGraphs().Observe( mIsDirect || mPipeline ? graph : nullptr, this );
    }

    auto FrameGraphPictures::ReadFindings() -> void {
        if ( mFindingsMemory.mCount < kFindingsFrames ) {
            return;
        }

        const auto *data{ static_cast<const PictureFindings *>( mDevice->Map( mFindingsMemory.mReadback.GetPtr() ) ) };

        if ( data ) {
            // The next one to be written is the oldest.
            const auto &found{ data[mFindingsMemory.mCount % kFindingsFrames] };
            mFindings = {
                .mValue = found.mValue,
                .mLeast = found.mLeast,
                .mMost = found.mMost,
                .mLayerCount = glm::max( found.mLayerCount, 1u ),
            };
        }
    }

    auto FrameGraphPictures::GetFindings() const -> const FrameGraphFindings & {
        return mFindings;
    }

    auto FrameGraphPictures::GetOffset( const Picture &picture ) const -> uint2 {
        const auto place{ static_cast<u32>( MKT_ADDRESSOF( picture ) - mSmall.data() ) };
        return uint2{ place % kSmallColumns, place / kSmallColumns } * kSmallSize;
    }

    auto FrameGraphPictures::GetSmall( const eastl::string_view pass, const FGSnapshotResource &texture ) -> eastl::optional<FrameGraphPicture> {
        auto found{ eastl::find_if( mSmall.begin(), mSmall.end(), [&]( const Picture &picture ) { return picture.mTexture == texture.mHandle && picture.mPass == pass; } ) };

        if ( found == mSmall.end() && mSmall.size() < kSheetPictures ) {
            found = mSmall.insert( mSmall.end(), Picture{} );
        }
        else if ( found == mSmall.end() ) {
            // The place of the one that wasn't in sight for the longest time.
            found = eastl::min_element( mSmall.begin(), mSmall.end(), []( const Picture &left, const Picture &right ) { return left.mWanted < right.mWanted; } );

            if ( found->mWanted + 1 >= mFrame ) {
                return {};
            }

            *found = {};
        }

        if ( found->mPass.empty() ) {
            found->mPass = pass;
            found->mTexture = texture.mHandle;
        }

        found->mWanted = mFrame;

        if ( found->mTaken == 0 ) {
            return {};
        }

        if ( found->mWhole ) {
            return FrameGraphPicture{ .mImage = found->mWhole, .mAspect = GetAspect( *found->mWhole ) };
        }

        // Half a pixel less, or its neighbors would show at the edges.
        const float2 offset{ GetOffset( *found ) };
        const float2 size{ found->mSize };
        const auto side{ static_cast<f32>( FrameGraphPictures::kSheetSide ) };
        return FrameGraphPicture{
            .mImage = mSmallImage,
            .mStart = ( offset + 0.5f ) / side,
            .mEnd = ( offset + size - 0.5f ) / side,
            .mAspect = size.x / size.y,
            .mOffset = GetOffset( *found ),
            .mSize = found->mSize,
        };
    }

    auto FrameGraphPictures::GetLarge( const eastl::string_view pass, const FGSnapshotResource &texture, const FrameGraphPictureOptions &options )
        -> eastl::optional<FrameGraphPicture> {
        if ( mLarge.mTexture != texture.mHandle || mLarge.mPass != pass ) {
            mLarge = {
                .mPass = eastl::string{ pass },
                .mTexture = texture.mHandle,
            };
            mFindings = {};
            mFindingsMemory.mCount = 0;
        }

        mLarge.mWanted = mFrame;
        mOptions = options;

        if ( mLarge.mTaken == 0 ) {
            return {};
        }

        if ( mLarge.mWhole ) {
            return FrameGraphPicture{ .mImage = mLarge.mWhole, .mAspect = GetAspect( *mLarge.mWhole ) };
        }

        const float2 size{ mLarge.mSize };
        return FrameGraphPicture{
            .mImage = mLargeImage,
            .mEnd = ( size - 0.5f ) / static_cast<f32>( kLargeImageSide ),
            .mAspect = size.x / size.y,
            .mSize = mLarge.mSize,
        };
    }

    auto FrameGraphPictures::Forget() -> void {
        mSmall.clear();
    }

    auto FrameGraphPictures::HasSheet() const -> bool {
        return !mIsDirect;
    }

    auto FrameGraphPictures::RequestSheet() -> void {
        if ( mIsDirect ) {
            return;
        }

        if ( !mSheet.mReadback ) {
            mSheet.mReadback = mDevice->CreateBuffer( rhi::BufferCreateDescription{}
                .SetName( "FrameGraphPictures_Sheet" )
                .SetByteSize( kSheetBytes )
                .SetBufferUsage( rhi::BufferUsageFlagsBits::CopyDest )
                .SetHeapType( rhi::HeapType::eReadback ) );
        }

        mSheet.mIsWanted = true;
        mSheet.mCopied = 0;
    }

    auto FrameGraphPictures::TakeSheet() -> eastl::vector<u8> {
        if ( mSheet.mCopied == 0 || mFrame <= mSheet.mCopied + kFindingsFrames ) {
            return {};
        }

        mSheet.mCopied = 0;
        const auto *data{ static_cast<const u8 *>( mDevice->Map( mSheet.mReadback.GetPtr() ) ) };
        return data ? eastl::vector<u8>( data, data + kSheetBytes ) : eastl::vector<u8>{};
    }

    auto FrameGraphPictures::CopySheet( rhi::ICommandList *commands ) -> void {
        static constexpr auto kReaders{ rhi::PipelineStageFlagsBits::ComputeShader | rhi::PipelineStageFlagsBits::PixelShader };
        const auto change{ [&]( const bool isCopied ) {
            commands->SetBarrier( rhi::BarrierDescription{}.AddTexture( rhi::TextureBarrierDescription{}
                .SetTexture( mSmallImage.GetPtr() )
                .SetBeforeLayout( isCopied ? rhi::TextureLayoutBits::ShaderResource : rhi::TextureLayoutBits::CopySource )
                .SetBeforeStage( isCopied ? kReaders : rhi::PipelineStageFlags{ rhi::PipelineStageFlagsBits::Copy } )
                .SetBeforeAccess( isCopied ? rhi::BarrierAccessFlagsBits::ShaderSampledRead : rhi::BarrierAccessFlagsBits::TransferRead )
                .SetAfterLayout( isCopied ? rhi::TextureLayoutBits::CopySource : rhi::TextureLayoutBits::ShaderResource )
                .SetAfterStage( isCopied ? rhi::PipelineStageFlags{ rhi::PipelineStageFlagsBits::Copy } : kReaders )
                .SetAfterAccess( isCopied ? rhi::BarrierAccessFlagsBits::TransferRead : rhi::BarrierAccessFlagsBits::ShaderSampledRead ) ) );
        } };

        change( true );
        commands->Copy( mSheet.mReadback.GetPtr(), mSmallImage.GetPtr(), rhi::TextureSlice{
            .mWidth = kSheetSide,
            .mHeight = kSheetSide,
        } );
        change( false );
        mSheet.mIsWanted = false;
        mSheet.mCopied = mFrame;
    }

    auto FrameGraphPictures::Wants( const eastl::string_view pass, const FGResourceHandle texture ) const -> bool {
        const auto isIt{ [&]( const Picture &picture ) { return ( picture.mIsDue || mSheet.mIsWanted ) && picture.mTexture == texture && picture.mPass == pass; } };
        return isIt( mLarge ) || eastl::any_of( mSmall.begin(), mSmall.end(), isIt );
    }

    auto FrameGraphPictures::OnWritten( rhi::ICommandList *commands, const eastl::string_view pass, const FGResourceHandle texture, const rhi::TextureHandle &image ) -> void {
        if ( mSheet.mIsWanted ) {
            CopySheet( commands );
        }

        const auto shape{ FindShape( *image ) };

        // As it is, ImGui can only show what it could also draw a button with.
        if ( !shape || ( mIsDirect && *shape != PictureShape::eFlat ) ) {
            return;
        }

        const auto take{ [&]( Picture &picture, const rhi::TextureHandle &target, const uint2 &offset, const uint2 &room, const FrameGraphPictureOptions &options, const bool hasFindings ) {
            if ( !picture.mIsDue || picture.mTexture != texture || picture.mPass != pass ) {
                return;
            }

            if ( mIsDirect ) {
                picture.mWhole = image;
            }
            else {
                picture.mSize = FitInto( GetAspect( *image ), room );
                Take( commands, *rhi::TextureHandle{ image }, *rhi::TextureHandle{ target }, offset, picture.mSize, options, hasFindings );
            }

            picture.mTaken = mFrame;
            picture.mTime = std::chrono::steady_clock::now();
            picture.mIsDue = false;
        } };

        for ( auto &picture: mSmall ) {
            take( picture, mSmallImage, GetOffset( picture ), kSmallSize, {}, false );
        }

        if ( mLarge.mIsDue ) {
            mTakenOptions = mOptions;
        }

        take( mLarge, mLargeImage, {}, uint2{ kLargeImageSide }, mOptions, true );
    }

    auto FrameGraphPictures::Take( rhi::ICommandList *commands, rhi::ITexture &image, rhi::ITexture &target, const uint2 offset, const uint2 size,
        const FrameGraphPictureOptions &options, const bool hasFindings ) -> void {
        static constexpr auto kShader{ rhi::PipelineStageFlagsBits::ComputeShader };
        static constexpr auto kReaders{ rhi::PipelineStageFlagsBits::ComputeShader | rhi::PipelineStageFlagsBits::PixelShader };
        auto &descriptors{ *mDevice->GetDescriptorHeap() };
        auto *layout{ rhi::PipelineLayoutHandle{ descriptors.GetPipelineLayout() }.GetPtr() };
        const auto &format{ rhi::GetFormatInfo( image.GetFormat() ) };

        // What only has red would be red. Channels that a number doesn't have aren't zero when they are read.
        const u32 own{ 1u | ( format.mHasGreen ? 2u : 0u ) | ( format.mHasBlue ? 4u : 0u ) | ( format.mHasAlpha ? 8u : 0u ) };
        const auto channels{ format.mHasDepth ? FrameGraphPictureOptions::kAllChannels : IsWholeNumber( image.GetFormat() ) || own == 1u ? own : options.mChannels };

        const PictureParameters parameters{
            .mFindings = hasFindings ? static_cast<u64>( mFindingsMemory.mBuffer->GetShaderDeviceAddress() ) : 0,
            .mImage = descriptors.GetIndex( image ),
            .mPicture = descriptors.GetStorageIndex( target ),
            .mOffset = offset,
            .mSize = size,
            .mSampler = descriptors.GetIndex( *mSampler ),
            .mShape = *FindShape( image ),
            .mContents = FindContents( image.GetFormat() ),
            .mChannels = channels,
            .mPoint = options.mPoint,
            .mBrightness = options.mStops ? glm::exp2( *options.mStops ) : 0.0f,
            .mLayer = options.mLayer,
            .mMip = glm::min( options.mMip, image.GetMipLevelCount() - 1 ),
        };

        // Between two pictures the image is ready to be drawn. What was in the others stays.
        const auto change{ [&]( const bool isWritten ) {
            commands->SetBarrier( rhi::BarrierDescription{}.AddTexture( rhi::TextureBarrierDescription{}
                .SetTexture( MKT_ADDRESSOF( target ) )
                .SetBeforeLayout( isWritten ? rhi::TextureLayoutBits::ShaderResource : rhi::TextureLayoutBits::UnorderedAccess )
                .SetBeforeStage( isWritten ? kReaders : kShader )
                .SetBeforeAccess( isWritten ? rhi::BarrierAccessFlagsBits::ShaderSampledRead : rhi::BarrierAccessFlagsBits::ShaderStorageWrite )
                .SetAfterLayout( isWritten ? rhi::TextureLayoutBits::UnorderedAccess : rhi::TextureLayoutBits::ShaderResource )
                .SetAfterStage( isWritten ? kShader : kReaders )
                .SetAfterAccess( isWritten ? rhi::BarrierAccessFlagsBits::ShaderStorageWrite : rhi::BarrierAccessFlagsBits::ShaderSampledRead ) ) );
        } };

        change( true );
        commands->BindPipelineResources( rhi::BindResourcesDescription{}
            .AddResourceSet( 0, rhi::DescriptorTableHandle{ descriptors.GetTable() }.GetPtr() )
            .SetPipelineLayout( layout )
            .SetBindPoint( rhi::PipelineType::eCompute ) );
        commands->BindPipeline( mPipeline.GetPtr() );
        commands->SetPushConstants( layout, MKT_ADDRESSOF( parameters ), sizeof( parameters ), rhi::ShaderFlagsBits::All );
        commands->Dispatch( ( size.x + kGroupSide - 1 ) / kGroupSide, ( size.y + kGroupSide - 1 ) / kGroupSide, 1 );
        change( false );

        if ( !hasFindings ) {
            return;
        }

        auto *buffer{ mFindingsMemory.mBuffer.GetPtr() };
        const auto changeFindings{ [&]( const bool isCopied ) {
            commands->SetBarrier( rhi::BarrierDescription{}.AddBuffer( rhi::BufferBarrierDescription{}
                .SetBuffer( buffer )
                .SetBeforeStage( isCopied ? kShader : rhi::PipelineStageFlagsBits::Copy )
                .SetBeforeAccess( isCopied ? rhi::BarrierAccessFlagsBits::ShaderStorageWrite : rhi::BarrierAccessFlagsBits::TransferRead )
                .SetAfterStage( isCopied ? rhi::PipelineStageFlagsBits::Copy : kShader )
                .SetAfterAccess( isCopied ? rhi::BarrierAccessFlagsBits::TransferRead : rhi::BarrierAccessFlagsBits::ShaderStorageWrite ) ) );
        } };
        changeFindings( true );
        commands->Copy( buffer, 0, mFindingsMemory.mReadback.GetPtr(), sizeof( PictureFindings ) * ( mFindingsMemory.mCount % kFindingsFrames ), sizeof( PictureFindings ) );
        changeFindings( false );
        ++mFindingsMemory.mCount;
    }
}// namespace mikoto::editor
