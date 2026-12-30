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
#include <numeric>

#include <EASTL/algorithm.h>
#include <EASTL/utility.h>

#include <Core/Profiler.hh>

#include <Renderer/Rhi/CommandQueue.hh>
#include <Renderer/Rhi/Utility.hh>

#include <Assets/Image.hh>
#include <Assets/ImageProcessing.hh>
#include <Assets/TextureUploader.hh>

namespace mikoto::asset {
    using namespace mikoto::core;
    using namespace mikoto::renderer;

    static constexpr u64 kWaitMilliseconds{ 1000 };

    // Staging buffers double from the first size, so that a few icons don't take megabytes.
    static constexpr usize kFirstStagingBytes{ MKT_MIBIBYTES( 1 ) };

    // A larger one goes back after its batch.
    static constexpr usize kKeptStagingBytes{ MKT_MIBIBYTES( 16 ) };

    // Enough for somebody with one submission a frame.
    static constexpr usize kIdleBatches{ 3 };

    static constexpr rhi::ResourceUsage kCopyUsage{
        .mStages = rhi::PipelineStageFlagsBits::Copy,
        .mAccess = rhi::BarrierAccessFlagsBits::TransferWrite,
        .mLayout = rhi::TextureLayoutBits::CopyDest,
    };

    MKT_NODISCARD static auto RoundUp( const usize value, const usize multiple ) -> usize {
        return ( value + multiple - 1 ) / multiple * multiple;
    }

    auto UploadPoint::IsReached() const -> bool {
        return !mFence || mFence->GetCompletionValue() >= mValue;
    }

    TextureUploader::TextureUploader( rhi::IGpuDevice &device )
        : mDevice{ MKT_ADDRESSOF( device ) },
          mAlignment{ device.GetCopyAlignment() } {
        if ( HasOwnStaging() ) {
            mFence = device.CreateFence( 0 );
        }
    }

    auto TextureUploader::HasOwnStaging() const -> bool {
        return mAlignment.mOffset != 0;
    }

    auto TextureUploader::Write( rhi::TextureHandle texture, const Image &image ) -> void {
        Write( eastl::move( texture ), image.mBufferSpan->GetData(), image.mBufferSpan->GetSize() );
    }

    auto TextureUploader::Write( rhi::TextureHandle texture, const void *data, const usize size ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !texture ) {
            return;
        }

        auto &target{ *texture };

        // Throws for a wrong size, before anything is recorded.
        const auto regions{ rhi::GetTextureUploadRegions( target, size ) };

        auto &batch{ PrepareBatch( size ) };
        auto &commands{ *batch.mCommands };
        batch.mBytes += size;

        commands.SetBarrier( rhi::BarrierDescription{}.AddTexture( rhi::GetTextureBarrier( &target, { .mLayout = target.GetInitialLayout() }, kCopyUsage ) ) );

        if ( HasOwnStaging() ) {
            CopyThroughStaging( batch, target, data, regions );
        }
        else {
            commands.Write( &target, data, size );
        }

        commands.SetBarrier( rhi::BarrierDescription{}.AddTexture( rhi::GetTextureBarrier( &target, kCopyUsage, kUploadedUsage ) ) );
    }

    auto TextureUploader::CopyThroughStaging( Batch &batch, rhi::ITexture &texture, const void *data, const eastl::span<const rhi::TextureUploadRegion> regions ) -> void {
        // A mip starts at a whole texel or block as well.
        const usize blockBytes{ rhi::GetFormatInfo( texture.GetFormat() ).mBytesPerBlock };
        const auto offsetAlignment{ std::lcm( mAlignment.mOffset, blockBytes ) };

        eastl::vector<rhi::BufferTextureRegion> copies{};
        copies.reserve( regions.size() );
        usize size{};

        for ( const auto &region: regions ) {
            const auto rowPitch{ RoundUp( region.mRowPitch, mAlignment.mRowPitch ) };
            const auto rows{ region.mSize / region.mRowPitch };

            size = RoundUp( size, offsetAlignment );
            copies.push_back( {
                .mBufferOffset = size,
                .mRowPitch = rowPitch,
                .mMip = region.mMip,
                .mLayer = region.mLayer,
            } );
            size += rowPitch * rows;
        }

        auto &staging{ FindStaging( batch, size + offsetAlignment ) };
        const auto start{ RoundUp( staging.mUsed, offsetAlignment ) };
        staging.mUsed = start + size;

        for ( usize i{}; i < regions.size(); ++i ) {
            const auto &region{ regions[i] };
            auto &copy{ copies[i] };
            copy.mBufferOffset += start;

            const auto *source{ static_cast<const ubyte *>( data ) + region.mOffset };
            auto *destination{ staging.mMemory + copy.mBufferOffset };

            if ( copy.mRowPitch == region.mRowPitch ) {
                std::memcpy( destination, source, region.mSize );
                continue;
            }

            for ( usize offset{}; offset < region.mSize; offset += region.mRowPitch, destination += copy.mRowPitch ) {
                std::memcpy( destination, source + offset, region.mRowPitch );
            }
        }

        batch.mCommands->Copy( staging.mBuffer.GetPtr(), &texture, copies );
    }

    auto TextureUploader::FindStaging( Batch &batch, const usize size ) -> StagingBuffer & {
        const usize newest{ batch.mStaging.empty() ? 0 : batch.mStaging.back().mBuffer->GetSizeBytes() };

        if ( newest != 0 && size <= newest - batch.mStaging.back().mUsed ) {
            return batch.mStaging.back();
        }

        const auto bytes{ eastl::max( size, eastl::clamp( newest * 2, kFirstStagingBytes, kBatchBytes ) ) };
        auto buffer{ mDevice->CreateBuffer( rhi::BufferCreateDescription{}
            .SetName( "Texture staging" )
            .SetByteSize( bytes )
            .SetHeapType( rhi::HeapType::eUpload )
            .SetBufferUsage( rhi::BufferUsageFlagsBits::CopySource ) ) };
        auto *memory{ static_cast<ubyte *>( mDevice->Map( buffer.GetPtr() ) ) };

        return batch.mStaging.emplace_back( StagingBuffer{
            .mBuffer = eastl::move( buffer ),
            .mMemory = memory,
        } );
    }

    auto TextureUploader::PrepareBatch( const usize size ) -> Batch & {
        if ( mRecording && mRecording->mBytes != 0 && mRecording->mBytes + size > kBatchBytes ) {
            Submit();
        }

        if ( !mRecording ) {
            OpenBatch( size );
        }

        return *mRecording;
    }

    auto TextureUploader::OpenBatch( const usize size ) -> void {
        CollectFinished();

        while ( !mInFlight.empty() && GetBytesInFlight() + size > kBytesInFlight ) {
            Wait( mInFlight.front().mSubmission );
            CollectFinished();
        }

        Batch batch{};

        if ( !mIdle.empty() ) {
            batch = eastl::move( mIdle.back() );
            mIdle.pop_back();
        }
        else {
            batch.mCommands = mDevice->CreateCommandList( rhi::QueueType::eGraphics );
        }

        for ( auto &staging: batch.mStaging ) {
            staging.mMemory = static_cast<ubyte *>( mDevice->Map( staging.mBuffer.GetPtr() ) );
        }

        batch.mCommands->Open( { .mScopeName = "Texture upload" } );
        mRecording = eastl::move( batch );
    }

    auto TextureUploader::Submit() -> void {
        if ( !mRecording ) {
            return;
        }

        auto batch{ eastl::move( *mRecording ) };
        mRecording.reset();

        // The writes reach the GPU Device with this, also where memory isn't coherent.
        for ( auto &staging: batch.mStaging ) {
            mDevice->UnMap( staging.mBuffer.GetPtr() );
            staging.mMemory = nullptr;
        }

        batch.mCommands->Close();

        auto submission{ rhi::SubmitInfo{}
            .AddCommandList( batch.mCommands ) };

        if ( !HasOwnStaging() ) {
            mDevice->GetQueue( rhi::QueueType::eGraphics )->ExecuteCommandLists( submission );
            batch.mBytes = 0;
            mIdle.push_back( eastl::move( batch ) );
            return;
        }

        batch.mSubmission = mSubmitted + 1;
        submission.AddSignal( mFence, batch.mSubmission );
        mDevice->GetQueue( rhi::QueueType::eGraphics )->ExecuteCommandLists( submission );

        ++mSubmitted;
        mInFlight.push_back( eastl::move( batch ) );
    }

    auto TextureUploader::Finish() -> void {
        Submit();

        if ( HasOwnStaging() ) {
            Wait( mSubmitted );
            CollectFinished();
        }
    }

    auto TextureUploader::IsFinished() const -> bool {
        return !HasOwnStaging() || mFence->GetCompletionValue() >= mSubmitted;
    }

    auto TextureUploader::GetLastSubmission() const -> UploadPoint {
        return {
            .mFence = mFence,
            .mValue = mSubmitted,
        };
    }

    auto TextureUploader::CollectFinished() -> void {
        if ( mInFlight.empty() ) {
            return;
        }

        const auto completed{ mFence->GetCompletionValue() };

        while ( !mInFlight.empty() && mInFlight.front().mSubmission <= completed ) {
            auto batch{ eastl::move( mInFlight.front() ) };
            mInFlight.pop_front();

            if ( mIdle.size() >= kIdleBatches ) {
                continue;
            }

            // Of the staging buffers the newest is the largest.
            if ( batch.mStaging.size() > 1 ) {
                batch.mStaging.erase( batch.mStaging.begin(), batch.mStaging.end() - 1 );
            }

            if ( !batch.mStaging.empty() && batch.mStaging.back().mBuffer->GetSizeBytes() > kKeptStagingBytes ) {
                batch.mStaging.clear();
            }

            for ( auto &staging: batch.mStaging ) {
                staging.mUsed = 0;
            }

            batch.mBytes = 0;
            mIdle.push_back( eastl::move( batch ) );
        }
    }

    auto TextureUploader::GetBytesInFlight() const -> usize {
        usize bytes{};

        for ( const auto &batch: mInFlight ) {
            bytes += batch.mBytes;
        }

        return bytes;
    }

    auto TextureUploader::Wait( const u64 submission ) -> void {
        while ( !mFence->Wait( submission, kWaitMilliseconds ) ) {
        }
    }

    auto CreateImageTexture( rhi::IGpuDevice &device, const Image &image, const eastl::string_view name ) -> rhi::TextureHandle {
        auto texture{ device.CreateTexture( DescribeTexture( image )
            .SetName( name )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource ) ) };

        TextureUploader uploads{ device };
        uploads.Write( texture, image );
        uploads.Submit();

        return texture;
    }
}
