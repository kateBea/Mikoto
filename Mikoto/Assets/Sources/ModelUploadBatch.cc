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

#include <Memory/Allocator.hh>

#include <Renderer/Rhi/Utility.hh>
#include <Renderer/Rhi/CommandQueue.hh>

#include <Assets/ModelUploadBatch.hh>

namespace mikoto::asset {
    using namespace core;
    using namespace renderer::rhi;

    ModelUploadBatch::ModelUploadBatch( renderer::rhi::IGpuDevice& device )
        : mDevice{ MKT_ADDRESSOF( device ) }, mFence{ device.CreateFence( 0 ) } {
    }

    ModelUploadBatch::~ModelUploadBatch() {
        // Unsubmitted work can be discarded. Submitted work must stop using destinations first.
        try {
            while ( !mPending.empty() ) {
                RetireOldest();
            }
        } catch ( ... ) {
            // Device loss can prevent fence completion. Drain the device before
            // unwinding retained resources; destructors must not mask the import error.
            try {
                mDevice->WaitIdle();
            } catch ( ... ) {
            }
        }
    }

    auto ModelUploadBatch::Prepare( core::usize size ) -> void {
        constexpr core::usize budget{ 64 * 1024 * 1024 };

        if ( mBytes && ( size > budget || mBytes > budget - size ) ) {
            Submit();
        }

        // The batch publishes sampled textures and geometry on the consumer
        // graphics queue; a dedicated transfer queue cannot name shader scopes.
        if ( !mRecording.mCommand ) {
            mRecording.mCommand = mDevice->CreateCommandList( renderer::rhi::QueueType::eGraphics );
            mRecording.mCommand->Open( {} );
        }

        mBytes += size;
    }

    auto ModelUploadBatch::Write( renderer::rhi::BufferHandle buffer, const void* data, core::usize size, const renderer::rhi::ResourceUsage& usage ) -> void {
        Prepare( size );

        mRecording.mBuffers.push_back( buffer );
        mRecording.mCommand->Write( buffer.GetPtr(), data, size );
        mRecording.mCommand->SetBarrier( renderer::rhi::BarrierDescription{}.AddBuffer(
            renderer::rhi::BufferBarrierDescription{}
                .SetBuffer( buffer.GetPtr() )
                .SetBeforeStage( renderer::rhi::PipelineStageFlagsBits::Copy | renderer::rhi::PipelineStageFlagsBits::Clear )
                .SetBeforeAccess( renderer::rhi::BarrierAccessFlagsBits::TransferWrite )
                .SetAfterStage( usage.mStages )
                .SetAfterAccess( usage.mAccess ) ) );
    }

    auto ModelUploadBatch::Write( renderer::rhi::TextureHandle texture, const void* data, core::usize size ) -> void {
        Prepare( size );
        mRecording.mTextures.push_back( texture );

        // A batch uploads newly created textures; discard only those new contents.
        mRecording.mCommand->SetBarrier( renderer::rhi::BarrierDescription{}.AddTexture(
            renderer::rhi::TextureBarrierDescription{}
                .SetTexture( texture.GetPtr() )
                .SetBeforeLayout( texture->GetInitialLayout() )
                .SetAfterStage( renderer::rhi::PipelineStageFlagsBits::Copy )
                .SetAfterAccess( renderer::rhi::BarrierAccessFlagsBits::TransferWrite )
                .SetAfterLayout( renderer::rhi::TextureLayoutBits::CopyDest ) ) );
        mRecording.mCommand->Write( texture.GetPtr(), data, size );

        mRecording.mCommand->SetBarrier( renderer::rhi::BarrierDescription{}
            .AddTexture( renderer::rhi::GetTextureBarrier(
                texture.GetPtr(),
                mRecording.mCommand->GetTextureUsage( texture.GetPtr() ).value_or(
                    renderer::rhi::ResourceUsage{
                        .mStages = renderer::rhi::PipelineStageFlagsBits::AllCommands,
                        .mAccess = renderer::rhi::BarrierAccessFlagsBits::MemoryRead | renderer::rhi::BarrierAccessFlagsBits::MemoryWrite,
                        .mLayout = renderer::rhi::TextureLayoutBits::ShaderResource,
                    } ),
                renderer::rhi::ResourceUsage{
                    .mStages = renderer::rhi::PipelineStageFlagsBits::AllCommands,
                    .mAccess = renderer::rhi::BarrierAccessFlagsBits::ShaderSampledRead,
                    .mLayout = renderer::rhi::TextureLayoutBits::ShaderResource,
                } ) ) );
    }

    auto ModelUploadBatch::Submit() -> void {
        if ( !mBytes ) {
            return;
        }
        // Backpressure bounds staging memory while CPU preparation overlaps prior uploads.
        if ( mPending.size() >= 2 ) {
            RetireOldest();
        }

        mRecording.mCommand->Close();
        mRecording.mCompletion = ++mSubmitted;
        mPending.push_back( eastl::move( mRecording ) );
        auto& batch{ mPending.back() };

        try {
            renderer::rhi::IQueue *graphicsQueue{ mDevice->GetQueue( renderer::rhi::QueueType::eGraphics ) };

            graphicsQueue->ExecuteCommandLists( renderer::rhi::SubmitInfo{}
                .AddCommandList( batch.mCommand )
                .AddSignal( mFence, batch.mCompletion ) );
        } catch ( ... ) {
            // No signal will arrive for a rejected submission. Keep only batches
            // that were accepted, otherwise cleanup would wait indefinitely.
            mPending.pop_back();
            --mSubmitted;
            throw;
        }

        mRecording = {};
        mBytes = 0;
    }

    auto ModelUploadBatch::RetireOldest() -> void {
        while ( !mFence->Wait( mPending.front().mCompletion, 1000 ) ) {
        }

        mPending.pop_front();
    }

    auto ModelUploadBatch::Finish() -> void {
        Submit();

        while ( !mPending.empty() ) {
            RetireOldest();
        }
    }
}// namespace mikoto::asset
