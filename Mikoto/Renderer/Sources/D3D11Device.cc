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

#include <limits>

#include <bit>
#include <cstring>
#include <thread>

#include <EASTL/utility.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Platform.hh>
#include <Core/Profiler.hh>
#include <Core/Exception.hh>

#include <Logging/Assert.hh>
#include <Logging/Logger.hh>

#include <Memory/Allocator.hh>

#include <Filesystem/Path.hh>

#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/Utility.hh>
#include <Renderer/Rhi/GpuAllocator.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )

#include <Platform/Windows/Windows.hh>

#include <Renderer/Rhi/D3D11/D3D11Buffer.hh>
#include <Renderer/Rhi/D3D11/D3D11Device.hh>
#include <Renderer/Rhi/D3D11/D3D11Texture.hh>
#include <Renderer/Rhi/D3D11/D3D11Pipeline.hh>
#include <Renderer/Rhi/D3D11/Direct3D11Helpers.hh>

#if !defined( NDEBUG )
#include <dxgidebug.h>

#pragma comment( lib, "dxguid.lib" )
#endif

#include <dxgi1_4.h>

namespace mikoto::renderer::d3d11 {

    static auto GetRangeEnd( core::u32 base, core::u32 count ) -> core::u64 {
        if ( count == std::numeric_limits<core::u32>::max() ) {
            return std::numeric_limits<core::u64>::max();
        }
        return core::u64{ base } + count;
    }

    static auto Covers( const rhi::TextureSubresourceSet& outer, const rhi::TextureSubresourceSet& inner ) -> bool {
        return outer.mBaseMipLevel <= inner.mBaseMipLevel &&
               outer.mBaseArraySlice <= inner.mBaseArraySlice &&
               GetRangeEnd( outer.mBaseMipLevel, outer.mNumMipLevels ) >= GetRangeEnd( inner.mBaseMipLevel, inner.mNumMipLevels ) &&
               GetRangeEnd( outer.mBaseArraySlice, outer.mNumArraySlices ) >= GetRangeEnd( inner.mBaseArraySlice, inner.mNumArraySlices );
    }

    static auto Overlaps( const rhi::TextureSubresourceSet& left, const rhi::TextureSubresourceSet& right ) -> bool {
        return left.mBaseMipLevel < GetRangeEnd( right.mBaseMipLevel, right.mNumMipLevels ) &&
               right.mBaseMipLevel < GetRangeEnd( left.mBaseMipLevel, left.mNumMipLevels ) &&
               left.mBaseArraySlice < GetRangeEnd( right.mBaseArraySlice, right.mNumArraySlices ) &&
               right.mBaseArraySlice < GetRangeEnd( left.mBaseArraySlice, left.mNumArraySlices );
    }

    auto CommandListResources::Reserve( core::usize count ) -> void {
        mResources.reserve( count );
    }

    auto CommandListResources::Retain( const rhi::DeviceObject* resource ) -> void {
        if ( !resource ) {
            return;
        }

        const auto [entry, inserted]{ mResources.try_emplace( resource ) };
        if ( inserted ) {
            entry->second.mResource = const_cast<rhi::DeviceObject*>( resource );
        }
    }

    auto CommandListResources::Record( const rhi::BarrierDescription& barriers ) -> void {
        for ( const auto& barrier: barriers.mBuffers ) {
            if ( !barrier.mBuffer ) {
                continue;
            }
            Retain( barrier.mBuffer );
            auto& record{ mResources.at( barrier.mBuffer ) };
            rhi::ResourceUsage next{
                .mStages = barrier.mStageAfter,
                .mAccess = barrier.mAccessAfter,
            };
            // Preserve outstanding readers when a later write needs to wait for
            // more than the most recently recorded shader/transfer stage.
            if ( record.mUsage &&
                 ( barrier.mRange.mByteOffset != 0 ||
                     ( barrier.mRange.mByteSize != 0 && barrier.mRange.mByteSize != ~core::u64{} ) ||
                     ( !( record.mUsage->mAccess & rhi::BarrierAccessFlagsBits::Writes ) && !( next.mAccess & rhi::BarrierAccessFlagsBits::Writes ) ) ) ) {
                next.mStages |= record.mUsage->mStages;
                next.mAccess |= record.mUsage->mAccess;
            }
            record.mUsage = next;
        }

        for ( const auto& barrier: barriers.mTextures ) {
            if ( !barrier.mTexture ) {
                continue;
            }
            Retain( barrier.mTexture );
            auto& record{ mResources.at( barrier.mTexture ) };
            rhi::ResourceUsage next{
                .mStages = barrier.mStageAfter,
                .mAccess = barrier.mAccessAfter,
                .mLayout = barrier.mLayoutAfter,
            };
            auto& uses{ record.mTextureUsages };
            for ( const auto& previous: uses ) {
                if ( Overlaps( previous.mSubresources, barrier.mSubresourceSet ) &&
                     previous.mUsage.mLayout == next.mLayout &&
                     !( previous.mUsage.mAccess & rhi::BarrierAccessFlagsBits::Writes ) &&
                     !( next.mAccess & rhi::BarrierAccessFlagsBits::Writes ) ) {
                    next.mStages |= previous.mUsage.mStages;
                    next.mAccess |= previous.mUsage.mAccess;
                }
            }
            // Keep overlapping partial uses: changing one mip must not claim
            // that the remaining mips acquired its layout. A whole-range use
            // replaces covered records and bounds storage during long recordings.
            for ( auto entry{ uses.begin() }; entry != uses.end(); ) {
                if ( Covers( barrier.mSubresourceSet, entry->mSubresources ) ) {
                    entry = uses.erase( entry );
                }
                else {
                    ++entry;
                }
            }
            uses.push_back( RecordedTextureUsage{
                .mSubresources = barrier.mSubresourceSet,
                .mUsage = next,
            } );
        }
    }

    auto CommandListResources::Clear() -> void {
        // Backends call this only after the recording's GPU work has retired,
        // or when discarding an unsubmitted recording. Usage never lives on
        // rhi::DeviceObject and cannot advance merely because another list records.
        mResources.clear();
    }

    auto CommandListResources::GetUsage( const rhi::DeviceObject* resource ) const -> eastl::optional<rhi::ResourceUsage> {
        const auto found{ mResources.find( resource ) };
        if ( found == mResources.end() ) {
            return eastl::nullopt;
        }
        if ( !found->second.mTextureUsages.empty() ) {
            return GetTextureUsage( static_cast<const rhi::ITexture*>( resource ), rhi::kAllSubResources );
        }
        return found->second.mUsage;
    }

    auto CommandListResources::GetTextureUsage( const rhi::ITexture* texture, const rhi::TextureSubresourceSet& range ) const -> eastl::optional<rhi::ResourceUsage> {
        const auto found{ mResources.find( texture ) };
        if ( found == mResources.end() ) {
            return eastl::nullopt;
        }
        const auto& uses{ found->second.mTextureUsages };
        for ( auto entry{ uses.rbegin() }; entry != uses.rend(); ++entry ) {
            if ( !Overlaps( entry->mSubresources, range ) ) {
                continue;
            }
            if ( Covers( entry->mSubresources, range ) ) {
                return entry->mUsage;
            }
            // A newer partial use overlaps the request. Returning an older
            // whole-texture layout here would silently invent a source layout.
            return eastl::nullopt;
        }
        return eastl::nullopt;
    }

    auto CommandListResources::GetSize() const -> core::usize {
        return mResources.size();
    }


    using namespace mikoto::renderer::rhi;

    auto CommandList::GetStatistics() const -> const rhi::CommandListStatistics& {
        return mStatistics;
    }

    auto CommandList::DecodeVideo( const rhi::VideoDecodeDescription& ) -> void {
        MKT_THROW_RUNTIME_ERROR( "Video decoding is not supported by the D3D11 command-list backend." );
    }

    auto CommandList::WriteVideoPicture( rhi::IVideoSurface *, rhi::ITexture *, rhi::ITexture * ) -> void {
        MKT_THROW_RUNTIME_ERROR( "Video encoding is not supported by the D3D11 command-list backend." );
    }

    auto CommandList::EncodeVideo( const rhi::VideoEncodeDescription & ) -> void {
        MKT_THROW_RUNTIME_ERROR( "Video encoding is not supported by the D3D11 command-list backend." );
    }

    auto CommandList::ReadVideoPicture( rhi::IVideoEncoder *, core::u32 ) -> void {
        MKT_THROW_RUNTIME_ERROR( "Video encoding is not supported by the D3D11 command-list backend." );
    }

    auto CommandList::AcquireResource( const rhi::BufferBarrierDescription &, rhi::IQueue * ) -> void {
        // This backend has no explicit queue-family ownership to transfer.
    }

    auto CommandList::ReleaseResource( const rhi::BufferBarrierDescription &, rhi::IQueue * ) -> void {
        // This backend has no explicit queue-family ownership to transfer.
    }

    auto CommandList::AcquireResource( const rhi::TextureBarrierDescription &, rhi::IQueue * ) -> void {
        // This backend has no explicit queue-family ownership to transfer.
    }

    auto CommandList::ReleaseResource( const rhi::TextureBarrierDescription &, rhi::IQueue * ) -> void {
        // This backend has no explicit queue-family ownership to transfer.
    }

    auto CommandList::BeginQuery( rhi::IQueryPool *, core::u32 ) -> void {
        MKT_THROW_RUNTIME_ERROR( "The D3D11 backend only has timestamps." );
    }

    auto CommandList::EndQuery( rhi::IQueryPool *, core::u32 ) -> void {
        MKT_THROW_RUNTIME_ERROR( "The D3D11 backend only has timestamps." );
    }

    auto CommandList::WriteTimestamp( rhi::IQueryPool *queryPool, const core::u32 index ) -> void {
        const auto *pool{ core::checked_cast<QueryPool *>( queryPool ) };
        rhi::ValidateQueries( pool->GetDescription(), index, 1 );

        if ( !mRecording ) {
            MKT_THROW_RUNTIME_ERROR( "Queries need a recording command list." );
        }

        RetainResource( pool );
        mDeviceContextDeferred->End( pool->GetQuery( index ) );
    }

    auto CommandList::Build( eastl::span<const rhi::AccelStructureBuild> ) -> void {
        MKT_THROW_RUNTIME_ERROR( "Build is unsupported by this backend." );
    }

    auto CommandList::Compact( rhi::IAccelerationStructure *, rhi::IAccelerationStructure * ) -> void {
        MKT_THROW_RUNTIME_ERROR( "Build is unsupported by this backend." );
    }

    auto CommandList::MeasureClusters( eastl::span<const rhi::ClusterGeometry>, rhi::IBuffer * ) -> void {
        MKT_THROW_RUNTIME_ERROR( "Clusters are unsupported by this backend." );
    }

    auto CommandList::BuildClusters( eastl::span<const rhi::ClusterGeometry> ) -> void {
        MKT_THROW_RUNTIME_ERROR( "Clusters are unsupported by this backend." );
    }

    auto CommandList::WriteInstances( rhi::IAccelerationStructure *, eastl::span<const rhi::PartitionedInstance> ) -> void {
        MKT_THROW_RUNTIME_ERROR( "Partitioned scenes are unsupported by this backend." );
    }

    auto CommandList::WriteCompactedSizes( eastl::span<rhi::IAccelerationStructure *const>, rhi::IQueryPool *, core::u32 ) -> void {
        MKT_THROW_RUNTIME_ERROR( "Build is unsupported by this backend." );
    }

    // SDK denoiser recording is unavailable on this backend.
    auto CommandList::InitializeDenoiser( rhi::DenoiserBase* ) -> bool {
        return false;
    }

    auto CommandList::DispatchDenoiser( rhi::DenoiserBase*, const rhi::DenoiserDispatch& ) -> rhi::DenoiserResult {
        return rhi::DenoiserResult::eUnavailable;
    }

    auto CommandList::CollectGpuProfile() -> void {
    }

    auto CommandList::BeginGpuProfileZone( eastl::string_view, std::source_location ) -> void {
    }

    auto CommandList::EndGpuProfileZone() -> void {
    }

    auto CommandList::GetResourceUsage( const rhi::DeviceObject* resource ) const -> eastl::optional<rhi::ResourceUsage> {
        return mCurrentRecordingContext ? mCurrentRecordingContext->mResources.GetUsage( resource ) : eastl::nullopt;
    }

    auto CommandList::GetTextureUsage( const rhi::ITexture* texture, const rhi::TextureSubresourceSet& range ) const -> eastl::optional<rhi::ResourceUsage> {
        return mCurrentRecordingContext ? mCurrentRecordingContext->mResources.GetTextureUsage( texture, range ) : eastl::nullopt;
    }

    auto CommandList::SetBarrier( const renderer::rhi::BarrierDescription& desc ) -> void {
        GetRecordingContext().mResources.Record( desc );
    }

    auto Fence::GetCompletionValue() const -> core::u64 {
        MKT_BEGIN_PROFILER();
        return 0;
    }

    auto Fence::Signal( core::u64 fenceValue ) -> bool {
        MKT_BEGIN_PROFILER();
        return true;
    }

    auto Fence::Wait( core::u64 fenceValue, core::u64 timeoutMs ) -> bool {
        MKT_BEGIN_PROFILER();
        return true;
    }

    Fence::~Fence() {
        MKT_BEGIN_PROFILER();

        if ( mIsAllocated ) {
            Destroy();
        }
    }

    auto Fence::Initialize() -> void {
        MKT_BEGIN_PROFILER();
        mIsAllocated = true;
    }

    auto Fence::Destroy() -> void {
        MKT_BEGIN_PROFILER();
        mIsAllocated = false;
    }

    BindingLayout::BindingLayout( const renderer::rhi::BindingLayoutDescription &desc )
        : mBindingLayoutDesc{ desc } {
    }

    BindingLayout::BindingLayout( const renderer::rhi::DescriptorTableLayoutDescription &desc )
        : mBindlessLayoutDesc{ desc } {
    }

    auto BindingLayout::IsBindless() const -> bool {
        MKT_BEGIN_PROFILER();
        return mIsBindless;
    }

    auto BindingLayout::GetRegisterSpace() const -> core::u32 {
        MKT_BEGIN_PROFILER();
        return 0;//TODO
    }

    BindingLayout::~BindingLayout() {
        MKT_BEGIN_PROFILER();

        if ( mIsAllocated ) {
            Destroy();
        }
    }

    auto BindingLayout::Initialize() -> void {
        MKT_BEGIN_PROFILER();
        mIsAllocated = true;
    }

    auto BindingLayout::Destroy() -> void {
        MKT_BEGIN_PROFILER();
        mIsAllocated = false;
    }

    BindingTable::BindingTable( const renderer::rhi::BindingTableDescription &desc, renderer::rhi::BindingLayoutHandle layout )
        : mBindingLayout{ eastl::move( layout ) }, mBindingDescription{ desc } {
    }

    BindingTable::~BindingTable() {
        MKT_BEGIN_PROFILER();

        if ( mIsAllocated ) {
            Destroy();
        }
    }

    auto BindingTable::Initialize() -> void {
        MKT_BEGIN_PROFILER();
        mResolvedBindings.clear();
        mResolvedBindings.resize( mBindingDescription.mBindings.size() );

        for ( core::usize i{}; i < mBindingDescription.mBindings.size(); ++i ) {
            const auto &item = mBindingDescription.mBindings[i];
            auto &out = mResolvedBindings[i];

            switch ( item.mResourceType ) {
                case renderer::rhi::ResourceType::eTexture_SRV:
                    out.mSrv = core::checked_cast<Texture *>( item.mResource )->GetNativeHandle( renderer::rhi::ObjectType::D3D11_SRV );
                    break;

                case renderer::rhi::ResourceType::eConstantBuffer:
                    out.mConstantBuffer = core::checked_cast<Buffer *>( item.mResource )->GetNativeHandle( renderer::rhi::ObjectType::D3D11_Buffer );
                    break;

                case renderer::rhi::ResourceType::eSampler:
                    out.mSampler = core::checked_cast<Sampler *>( item.mResource )->GetNativeHandle( renderer::rhi::ObjectType::D3D11_Sampler );
                    break;

                default:
                    break;
            }
        }

        mIsAllocated = true;
    }

    auto BindingTable::RetainResources( CommandListResources& resources ) const -> void {
        // Native views refer to their backing allocations. Keep the matching RHI
        // owners from this binding version alive in the submitted recording too.
        resources.Retain( this );
        resources.Retain( mBindingLayout.GetPtr() );
        for ( const auto& binding: mBindingDescription.mBindings ) {
            resources.Retain( core::checked_cast<const rhi::DeviceObject*>( binding.mResource ) );
        }
    }

    auto BindingTable::Bind( ID3D11DeviceContext *ctx, renderer::rhi::ShaderFlags visibility ) const -> void {
        MKT_BEGIN_PROFILER();

        for ( core::usize i{ 0 }; i < mBindingDescription.mBindings.size(); ++i ) {
            const auto &item{ mBindingDescription.mBindings[i] };
            const auto &data{ mResolvedBindings[i] };

            // Each resource type has its own register slots. Use the slot declared by the binding.
            // https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11devicecontext-pssetshaderresources
            const UINT slot{ item.mBindingIndex };

            auto bindSRV = [&]( auto fn ) {
                if ( data.mSrv ) {
                    fn( slot, 1, &data.mSrv );
                }
            };

            auto bindCB = [&]( auto fn ) {
                if ( data.mConstantBuffer ) {
                    fn( slot, 1, &data.mConstantBuffer );
                }
            };

            auto bindSampler = [&]( auto fn ) {
                if ( data.mSampler ) {
                    fn( slot, 1, &data.mSampler );
                }
            };

            switch ( item.mResourceType ) {
                case renderer::rhi::ResourceType::eTexture_SRV:
                    if ( visibility & renderer::rhi::ShaderFlagsBits::Vertex ) {
                        bindSRV( [&]( auto... args ) {
                            ctx->VSSetShaderResources( args... );
                        } );
                    }

                    if ( visibility & renderer::rhi::ShaderFlagsBits::Pixel ) {
                        bindSRV( [&]( auto... args ) {
                            ctx->PSSetShaderResources( args... );
                        } );
                    }

                    if ( visibility & renderer::rhi::ShaderFlagsBits::Geometry ) {
                        bindSRV( [&]( auto... args ) {
                            ctx->GSSetShaderResources( args... );
                        } );
                    }

                    if ( visibility & renderer::rhi::ShaderFlagsBits::Hull ) {
                        bindSRV( [&]( auto... args ) {
                            ctx->HSSetShaderResources( args... );
                        } );
                    }

                    if ( visibility & renderer::rhi::ShaderFlagsBits::Domain ) {
                        bindSRV( [&]( auto... args ) {
                            ctx->DSSetShaderResources( args... );
                        } );
                    }

                    if ( visibility & renderer::rhi::ShaderFlagsBits::Compute ) {
                        bindSRV( [&]( auto... args ) {
                            ctx->CSSetShaderResources( args... );
                        } );
                    }

                    break;

                case renderer::rhi::ResourceType::eConstantBuffer:
                    if ( visibility & renderer::rhi::ShaderFlagsBits::Vertex ) {
                        bindCB( [&]( auto... args ) {
                            ctx->VSSetConstantBuffers( args... );
                        } );
                    }

                    if ( visibility & renderer::rhi::ShaderFlagsBits::Pixel ) {
                        bindCB( [&]( auto... args ) {
                            ctx->PSSetConstantBuffers( args... );
                        } );
                    }

                    if ( visibility & renderer::rhi::ShaderFlagsBits::Geometry ) {
                        bindCB( [&]( auto... args ) {
                            ctx->GSSetConstantBuffers( args... );
                        } );
                    }

                    if ( visibility & renderer::rhi::ShaderFlagsBits::Hull ) {
                        bindCB( [&]( auto... args ) {
                            ctx->HSSetConstantBuffers( args... );
                        } );
                    }

                    if ( visibility & renderer::rhi::ShaderFlagsBits::Domain ) {
                        bindCB( [&]( auto... args ) {
                            ctx->DSSetConstantBuffers( args... );
                        } );
                    }

                    if ( visibility & renderer::rhi::ShaderFlagsBits::Compute ) {
                        bindCB( [&]( auto... args ) {
                            ctx->CSSetConstantBuffers( args... );
                        } );
                    }

                    break;

                case renderer::rhi::ResourceType::eSampler:
                    if ( visibility & renderer::rhi::ShaderFlagsBits::Vertex ) {
                        bindSampler( [&]( auto... args ) {
                            ctx->VSSetSamplers( args... );
                        } );
                    }

                    if ( visibility & renderer::rhi::ShaderFlagsBits::Pixel ) {
                        bindSampler( [&]( auto... args ) {
                            ctx->PSSetSamplers( args... );
                        } );
                    }

                    if ( visibility & renderer::rhi::ShaderFlagsBits::Geometry ) {
                        bindSampler( [&]( auto... args ) {
                            ctx->GSSetSamplers( args... );
                        } );
                    }

                    if ( visibility & renderer::rhi::ShaderFlagsBits::Hull ) {
                        bindSampler( [&]( auto... args ) {
                            ctx->HSSetSamplers( args... );
                        } );
                    }

                    if ( visibility & renderer::rhi::ShaderFlagsBits::Domain ) {
                        bindSampler( [&]( auto... args ) {
                            ctx->DSSetSamplers( args... );
                        } );
                    }

                    if ( visibility & renderer::rhi::ShaderFlagsBits::Compute ) {
                        bindSampler( [&]( auto... args ) {
                            ctx->CSSetSamplers( args... );
                        } );
                    }

                    break;

                default:
                    break;
            }
        }
    }

    auto BindingTable::Destroy() -> void {
        MKT_BEGIN_PROFILER();
        mIsAllocated = false;
    }

    PipelineLayout::PipelineLayout( const renderer::rhi::PipelineLayoutCreateDescription &desc )
        : mDesc{ desc } {
    }

    auto PipelineLayout::GetDescription() const -> const renderer::rhi::PipelineLayoutCreateDescription & {
        MKT_BEGIN_PROFILER();
        return mDesc;
    }

    PipelineLayout::~PipelineLayout() {
        MKT_BEGIN_PROFILER();

        if ( mIsAllocated ) {
            Destroy();
        }
    }

    auto PipelineLayout::Initialize() -> void {
        MKT_BEGIN_PROFILER();
        mIsAllocated = true;
    }

    auto PipelineLayout::Destroy() -> void {
        MKT_BEGIN_PROFILER();
        mIsAllocated = false;
    }

    Queue::Queue( renderer::rhi::QueueType type, renderer::rhi::QueueOpSupportFlags flags )
        : mType{ type },
          mOpSupportFlags{ flags } {
    }

    auto Queue::ExecuteCommandLists( const renderer::rhi::SubmitInfo &submitInfo ) -> void {
        MKT_BEGIN_PROFILER();
        CollectGarbage();
        std::lock_guard lock{ mSubmitMutex };
        CompletionMarker pending{ .mValue = mSubmissionValue + 1 };

        eastl::vector<const CommandList*> recordings{};
        recordings.reserve( submitInfo.mCommands.size() );
        for ( auto command: submitInfo.mCommands ) {
            core::checked_cast<CommandList *>( command.GetPtr() )->ValidateSubmission( this );
            const auto* recording{ core::checked_cast<const CommandList*>( command.GetPtr() ) };
            if ( eastl::find( recordings.begin(), recordings.end(), recording ) != recordings.end() ) {
                MKT_THROW_INVALID_ARGUMENT( "A submission cannot contain the same recording twice." );
            }
            recordings.push_back( recording );
        }

        const D3D11_QUERY_DESC description{ D3D11_QUERY_EVENT, 0 };

        if ( FAILED( core::checked_cast<Device *>( mDevice )->GetDevice()->CreateQuery( &description, &pending.mCompletion ) ) ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot track D3D11 submission completion." );
        }

        mCompletionMarkers.reserve( mCompletionMarkers.size() + 1 );

        // Timestamps only mean something inside such a query, which also tells how long a tick is.
        const D3D11_QUERY_DESC clock{ D3D11_QUERY_TIMESTAMP_DISJOINT, 0 };

        if ( SUCCEEDED( core::checked_cast<Device *>( mDevice )->GetDevice()->CreateQuery( &clock, &pending.mClock ) ) ) {
            mDeviceContext->Begin( pending.mClock.Get() );
        }

        for ( auto command: submitInfo.mCommands ) {
            ID3D11CommandList *native{ command->GetNativeHandle( renderer::rhi::ObjectType::D3D11_CommandList ) };
            MKT_ASSERT( native, "Command list is null" );
            mDeviceContext->ExecuteCommandList( native, TRUE );
        }

        if ( pending.mClock ) {
            mDeviceContext->End( pending.mClock.Get() );
        }

        mDeviceContext->End( pending.mCompletion.Get() );
        mSubmissionValue = pending.mValue;
        mCompletionMarkers.push_back( eastl::move( pending ) );
        mSubmittedWork.Add( mSubmissionValue, submitInfo );

        for ( auto command: submitInfo.mCommands ) {
            core::checked_cast<CommandList *>( command.GetPtr() )->MarkExecuted( this, mSubmissionValue );
        }
    }

    auto Queue::GetCurrentTimeline() const -> core::u64 {
        return mCompletedValue.load( std::memory_order_acquire );
    }

    auto Queue::WaitForSubmission( core::u64 value ) -> void {
        if ( value <= GetCurrentTimeline() ) {
            return;
        }
        {
            std::lock_guard lock{ mSubmitMutex };
            mDeviceContext->Flush();
        }
        // DONOTFLUSH is appropriate after the one explicit flush. Polling only
        // advances completion; the command list owns every retained resource.
        // https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11devicecontext-getdata
        while ( GetCurrentTimeline() < value ) {
            CollectGarbage();
            std::this_thread::yield();
        }
    }

    auto Queue::CollectGarbage( const bool wait ) -> void {
        UpdateCompletedValue( wait );
        mSubmittedWork.Collect( GetCurrentTimeline() );
    }

    auto Queue::UpdateCompletedValue( const bool wait ) -> void {
        std::lock_guard lock{ mSubmitMutex };

        if ( wait ) {
            mDeviceContext->Flush();
        }

        for ( auto it{ mCompletionMarkers.begin() }; it != mCompletionMarkers.end(); ) {
            HRESULT result{};
            do {
                result = mDeviceContext->GetData( it->mCompletion.Get(), nullptr, 0, D3D11_ASYNC_GETDATA_DONOTFLUSH );

                if ( wait && result == S_FALSE ) {
                    std::this_thread::yield();
                }
            } while ( wait && result == S_FALSE );

            if ( FAILED( result ) ) {
                MKT_THROW_RUNTIME_ERROR( "Failed querying D3D11 submission completion." );
            }

            if ( result == S_FALSE ) {
                break;
            }

            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT clock{};

            if ( it->mClock && mDeviceContext->GetData( it->mClock.Get(), &clock, sizeof( clock ), D3D11_ASYNC_GETDATA_DONOTFLUSH ) == S_OK && !clock.Disjoint ) {
                mTimestampFrequency = clock.Frequency;
            }

            mCompletedValue.store( it->mValue, std::memory_order_release );
            it = mCompletionMarkers.erase( it );
        }
    }

    auto Queue::ReadQuery( ID3D11Query *query, void *data, const core::u32 size ) -> bool {
        std::lock_guard lock{ mSubmitMutex };
        return mDeviceContext->GetData( query, data, size, D3D11_ASYNC_GETDATA_DONOTFLUSH ) == S_OK;
    }

    auto Queue::GetTimestampCalibration() const -> rhi::TimestampCalibration {
        constexpr core::f64 kNanosecondsPerSecond{ 1e9 };
        const auto frequency{ mTimestampFrequency.load() };

        return rhi::TimestampCalibration{
            .mTickNanoseconds = frequency ? kNanosecondsPerSecond / static_cast<core::f64>( frequency ) : 0.0,
        };
    }

    auto Queue::GetPendingSubmissionCount() const -> core::usize {
        return mSubmittedWork.GetCount();
    }

    Queue::~Queue() {
        MKT_BEGIN_PROFILER();

        if ( mIsAllocated ) {
            Destroy();
        }
    }

    auto Queue::Destroy() -> void {
        MKT_BEGIN_PROFILER();
        mSubmittedWork.Clear();
        mIsAllocated = false;
    }

    auto Queue::Initialize() -> void {
        MKT_BEGIN_PROFILER();
        Device *device{ core::checked_cast<Device *>( mDevice ) };
        mDeviceContext = device->GetDeviceContext();
        mDeviceContext3 = device->GetDeviceContext3();

        mIsAllocated = true;
    }

    CommandList::CommandList( renderer::rhi::QueueType type )
        : mQueueType{ type } {
    }

    auto CommandList::Open( const renderer::rhi::CommandListBeginDescription &desc ) -> void {
        MKT_BEGIN_PROFILER();

        std::lock_guard lock{ mRecordingMutex };

        if ( mRecording || mExecutable ) {
            MKT_THROW_RUNTIME_ERROR( "The previous D3D11 recording has not been submitted." );
        }

        SelectRecordingContext();

        ClearState();

        mRecording = true;
    }

    auto CommandList::Close() -> void {
        MKT_BEGIN_PROFILER();

        if ( !mRecording ) {
            MKT_THROW_RUNTIME_ERROR( "D3D11 command list is not recording." );
        }

        MKT_ASSERT( mDeviceContextDeferred, "Deferred context is null" );
        GetRecordingContext().mCommandList.Reset();

        if ( FAILED( mDeviceContextDeferred->FinishCommandList( FALSE, &GetRecordingContext().mCommandList ) ) ) {
            MKT_THROW_RUNTIME_ERROR( "Failed to finish D3D11 command list." );
        }

        mRecording = false;
        mExecutable = true;
    }

    auto CommandList::MarkExecuted( Queue* queue, core::u64 submission ) -> void {
        std::lock_guard lock{ mRecordingMutex };
        if ( queue != mQueue.GetPtr() || !mExecutable ) {
            MKT_THROW_LOGIC_ERROR( "Command recording must be submitted once to its owning queue." );
        }
        GetRecordingContext().mSubmissionID = submission;
        mExecutable = false;
    }

    auto CommandList::GetRecordingContext() -> RecordingContext& {
        MKT_ASSERT( mCurrentRecordingContext, "Command list has no active recording context." );
        return *mCurrentRecordingContext;
    }

    auto CommandList::GetRecordingContext() const -> const RecordingContext& {
        MKT_ASSERT( mCurrentRecordingContext, "Command list has no active recording context." );
        return *mCurrentRecordingContext;
    }

    auto CommandList::RetainResource( const rhi::DeviceObject* resource ) -> void {
        GetRecordingContext().mResources.Retain( resource );
    }

    auto CommandList::ReleaseCompletedResources() -> void {
        std::lock_guard lock{ mRecordingMutex };
        const auto completed{ mQueue->GetCurrentTimeline() };
        for ( auto& context: mRecordingContexts ) {
            // Zero denotes a recording not yet submitted; its references must
            // survive even when a garbage-collection pass runs before submission.
            if ( context->mSubmissionID && context->mSubmissionID <= completed ) {
                context->mResources.Clear();
                context->mSubmissionID = 0;
                context->mCommandList.Reset();
            }
        }
    }

    auto CommandList::SelectRecordingContext() -> void {
        const auto completed{ mQueue->GetCurrentTimeline() };
        // Retire every completed slot, including ones no longer selected during
        // steady-state rendering. Otherwise an old burst could pin its resources.
        for ( auto& context: mRecordingContexts ) {
            if ( context->mSubmissionID && context->mSubmissionID <= completed ) {
                context->mResources.Clear();
                context->mSubmissionID = 0;
                context->mCommandList.Reset();
            }
        }
        for ( const auto& context: mRecordingContexts ) {
            if ( !context->mSubmissionID ) {
                mCurrentRecordingContext = context;
                return;
            }
        }

        // Bound native command-list storage when the CPU outruns the GPU.
        // Wait only for this recorder's oldest slot, not for the entire queue.
        if ( mRecordingContexts.size() >= mSelfManagedCommandListCount ) {
            auto oldest{ mRecordingContexts.front() };
            for ( const auto& context: mRecordingContexts ) {
                if ( context->mSubmissionID < oldest->mSubmissionID ) {
                    oldest = context;
                }
            }
            mQueue->WaitForSubmission( oldest->mSubmissionID );
            oldest->mResources.Clear();
            oldest->mSubmissionID = 0;
            oldest->mCommandList.Reset();
            mCurrentRecordingContext = eastl::move( oldest );
            return;
        }

        auto context{ eastl::make_shared<RecordingContext>() };
        mRecordingContexts.push_back( context );
        mCurrentRecordingContext = eastl::move( context );
    }

    auto CommandList::ValidateSubmission( const Queue* queue ) const -> void {
        if ( queue != mQueue.GetPtr() || !mExecutable ) {
            MKT_THROW_RUNTIME_ERROR( "The closed recording must be submitted once to its owning queue." );
        }
    }

    auto CommandList::SetClearColor( renderer::rhi::ITexture *renderTarget, renderer::rhi::Color color ) -> void {
        RetainResource( renderTarget );

        MKT_BEGIN_PROFILER();

        if ( !renderTarget ) {
            return;
        }

        ID3D11RenderTargetView *rtv{ *core::checked_cast<Texture *>( renderTarget ) };
        eastl::array float4Color{ color.mR, color.mG, color.mB, color.mA };

        mDeviceContextDeferred->ClearRenderTargetView( rtv, float4Color.data() );
    }

    auto CommandList::ClearState() -> void {
        mStatistics = {};
        MKT_BEGIN_PROFILER();
        mDeviceContextDeferred->ClearState();
        mExecutable = false;

        mCurrentGraphicsStateValid = false;
        mCurrentComputeStateValid = false;

        mCurrentGraphicsPipeline = nullptr;
        mCurrentVertexBuffers.resize( 0 );
        mCurrentIndexBuffer = nullptr;
        mCurrentComputePipeline = nullptr;
        mCurrentIndirectBuffer = nullptr;
        mCurrentClearColor = renderer::rhi::Color{};
    }

    auto CommandList::Copy( rhi::IBuffer *, rhi::ITexture *, eastl::span<const rhi::BufferTextureRegion> ) -> void {
        MKT_THROW_LOGIC_ERROR( "D3D11 cannot copy from a buffer to a texture; write the texture instead." );
    }

    auto CommandList::Write( renderer::rhi::ITexture *target, const void *data, core::usize byteSize ) -> void {
        MKT_BEGIN_PROFILER();

        RetainResource( target );

        //https://eatplayhate.me/2013/09/29/d3d11-texture-update-costs/
        ID3D11Resource *texture{ *core::checked_cast<Texture *>( target ) };
        
        for ( const auto &region: rhi::GetTextureUploadRegions( *target, byteSize ) ) {
            const UINT subresource{ region.mLayer * target->GetMipLevelCount() + region.mMip };
            mDeviceContextDeferred->UpdateSubresource( texture, subresource, nullptr,
                static_cast<const core::u8 *>( data ) + region.mOffset,
                static_cast<UINT>( region.mRowPitch ), static_cast<UINT>( region.mSlicePitch ) );
        }
    }

    auto CommandList::Copy( renderer::rhi::ITexture *src, const renderer::rhi::TextureSlice &srcSlice, renderer::rhi::ITexture *dest, const renderer::rhi::TextureSlice &destSlice ) -> void {
        MKT_BEGIN_PROFILER();
        RetainResource( src );
        RetainResource( dest );

        ID3D11Resource *source{ *core::checked_cast<Texture *>( src ) };
        ID3D11Resource *destination{ *core::checked_cast<Texture *>( dest ) };
        const D3D11_BOX region{ srcSlice.x, srcSlice.y, 0, srcSlice.x + srcSlice.mWidth, srcSlice.y + srcSlice.mHeight, 1 };

        mDeviceContextDeferred->CopySubresourceRegion(
            destination, D3D11CalcSubresource( destSlice.mMipLevel, destSlice.mArrayLayer, dest->GetMipLevelCount() ), destSlice.x, destSlice.y, 0,
            source, D3D11CalcSubresource( srcSlice.mMipLevel, srcSlice.mArrayLayer, src->GetMipLevelCount() ), &region );
    }

    auto CommandList::Resolve( renderer::rhi::ITexture *src, const renderer::rhi::TextureSlice &srcSlice, renderer::rhi::ITexture *dest, const renderer::rhi::TextureSlice &destSlice ) -> void {
    }

    auto CommandList::Write( renderer::rhi::IBuffer *target, const void *data, core::usize byteSize ) -> void {
        Write( target, 0, data, byteSize );
    }

    auto CommandList::Write( renderer::rhi::IBuffer *target, core::usize destOffset, const void *data, core::usize byteSize ) -> void {
        MKT_BEGIN_PROFILER();

        if ( byteSize == 0 ) {
            return;
        }

        RetainResource( target );
        ID3D11Buffer *buffer{ target->GetNativeHandle( renderer::rhi::ObjectType::D3D11_Buffer ) };
        D3D11_BUFFER_DESC description{};
        buffer->GetDesc( &description );

        if ( destOffset > description.ByteWidth || byteSize > description.ByteWidth - destOffset ) {
            MKT_THROW_OUT_OF_RANGE( "Buffer write exceeds allocation." );
        }

        const bool isWhole{ byteSize == description.ByteWidth };

        // Discarding a dynamic buffer loses the bytes this write doesn't cover, and constant buffers take whole updates only.
        if ( !isWhole && destOffset != 0 && description.Usage != D3D11_USAGE_DEFAULT ) {
            MKT_THROW_INVALID_ARGUMENT( "D3D11 writes a buffer of the upload heap from its start." );
        }

        if ( !isWhole && description.Usage == D3D11_USAGE_DEFAULT && ( description.BindFlags & D3D11_BIND_CONSTANT_BUFFER ) != 0 ) {
            MKT_THROW_INVALID_ARGUMENT( "D3D11 writes a device-local constant buffer whole." );
        }

        // Mesh uploads target DEFAULT buffers. Dynamic uniform buffers use DISCARD.
        // https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11devicecontext-updatesubresource
        if ( description.Usage == D3D11_USAGE_DEFAULT ) {
            const auto *source{ static_cast<const core::ubyte *>( data ) };

            // Without the driver's own command lists, the runtime adds the range's start to the source as well.
            if ( mAreCommandListsEmulated ) {
                source -= destOffset;
            }

            const D3D11_BOX range{ core::as<UINT>( destOffset ), 0, 0, core::as<UINT>( destOffset + byteSize ), 1, 1 };
            mDeviceContextDeferred->UpdateSubresource( buffer, 0, isWhole ? nullptr : &range, source, 0, 0 );
            return;
        }

        D3D11_MAPPED_SUBRESOURCE mappedResource{};
        if ( FAILED( mDeviceContextDeferred->Map( buffer, 0, D3D11_MAP::D3D11_MAP_WRITE_DISCARD, 0, &mappedResource ) ) ) {
            MKT_ASSERT( false, "Failed to map buffer" );
        }
        else {
            std::memcpy( mappedResource.pData, data, byteSize );
            mDeviceContextDeferred->Unmap( buffer, 0 );
        }
    }

    auto CommandList::Copy( renderer::rhi::IBuffer *src, renderer::rhi::IBuffer *dest ) -> void {
        Copy( src, 0, dest, 0, src->GetSizeBytes() );
    }

    auto CommandList::Copy( rhi::IBuffer *src, const core::usize srcOffset, rhi::IBuffer *dest, const core::usize destOffset, const core::usize byteSize ) -> void {
        MKT_BEGIN_PROFILER();

        if ( src == dest || srcOffset > src->GetSizeBytes() || byteSize > src->GetSizeBytes() - srcOffset ||
             destOffset > dest->GetSizeBytes() || byteSize > dest->GetSizeBytes() - destOffset ) {
            MKT_THROW_OUT_OF_RANGE( "Invalid D3D11 buffer copy range." );
        }

        RetainResource( src );
        RetainResource( dest );

        ID3D11Resource *source{ *core::checked_cast<Buffer *>( src ) };
        ID3D11Resource *target{ *core::checked_cast<Buffer *>( dest ) };

        const D3D11_BOX range{ core::as<UINT>( srcOffset ), 0, 0, core::as<UINT>( srcOffset + byteSize ), 1, 1 };
        mDeviceContextDeferred->CopySubresourceRegion( target, 0, core::as<UINT>( destOffset ), 0, 0, source, 0, &range );
    }

    auto CommandList::Copy( renderer::rhi::IBuffer *dest, renderer::rhi::ITexture *src ) -> void {
    }

    auto CommandList::Copy( rhi::IBuffer *dest, rhi::ITexture *src, const renderer::rhi::TextureSlice &srcSlice ) -> void {
    }

    auto CommandList::BeginRenderPass( renderer::rhi::RenderPassDescription &state ) -> void {
        MKT_BEGIN_PROFILER();
        for ( const auto& target: state.mCurrentRenderTargets ) {
            RetainResource( target.mRenderTarget.GetPtr() );
        }
        RetainResource( state.mDepthTarget.mRenderTarget.GetPtr() );
        // Render targets
        eastl::fixed_vector<ID3D11RenderTargetView *, renderer::rhi::kMaxRenderTargets> renderTargetViews{};

        for ( const auto &v: state.mCurrentRenderTargets ) {
            auto &rtv{ renderTargetViews.emplace_back( core::as<ID3D11RenderTargetView *>( v.mRenderTarget->GetNativeHandle( renderer::rhi::ObjectType::D3D11_RTV ) ) ) };

            if ( v.mLoadOp == renderer::rhi::LoadOp::eClear ) {
                const eastl::array clearColor{ v.mClearColor.mR, v.mClearColor.mG, v.mClearColor.mB, v.mClearColor.mA };
                mDeviceContextDeferred->ClearRenderTargetView( rtv, clearColor.data() );
            }
        }

        ID3D11DepthStencilView *dsv{ nullptr };

        if ( !state.mDepthTarget.mRenderTarget.IsEmpty() ) {
            dsv = state.mDepthTarget.mRenderTarget->GetNativeHandle( renderer::rhi::ObjectType::D3D11_DSV );

            if ( state.mDepthTarget.mLoadOp == renderer::rhi::LoadOp::eClear ) {
                mDeviceContextDeferred->ClearDepthStencilView( dsv, D3D11_CLEAR_FLAG::D3D11_CLEAR_DEPTH, 1.0f, 0 );
            }
        }

        mDeviceContextDeferred->OMSetRenderTargets(
            core::as<UINT>( renderTargetViews.size() ),
            renderTargetViews.data(),
            dsv );
    }

    auto CommandList::EndRenderPass() -> void {
        MKT_BEGIN_PROFILER();
        // Unbind all render targets + depth
        mDeviceContextDeferred->OMSetRenderTargets( 0, nullptr, nullptr );
    }

    auto CommandList::BindPipeline( renderer::rhi::IPipeline *pipeline ) -> void {
        RetainResource( pipeline );

        MKT_BEGIN_PROFILER();

        if ( pipeline->GetPipelineType() != renderer::rhi::PipelineType::eGraphics ) {
            return;
        }

        ++mStatistics.mPipelineBindCount;

        GraphicsPipeline *d3d11Pipeline{ core::checked_cast<GraphicsPipeline *>( pipeline ) };
        const auto &description{ d3d11Pipeline->GetDescription() };

        // Buffers and input layout
        ID3D11InputLayout *inputLayout{ description.mInputLayout
            ? description.mInputLayout->GetNativeHandle( renderer::rhi::ObjectType::D3D11_InputLayout )
            : renderer::rhi::Object{} };
        mDeviceContextDeferred->IASetInputLayout( inputLayout );

        // Primitive topology
        mDeviceContextDeferred->IASetPrimitiveTopology( GetPrimitiveTopology( description.mPrimitiveTopology ) );

        // Pipeline states state
        ID3D11BlendState *bs{ d3d11Pipeline->GetNativeHandle( renderer::rhi::ObjectType::D3D11_BlendState ) };
        ID3D11RasterizerState *rs{ d3d11Pipeline->GetNativeHandle( renderer::rhi::ObjectType::D3D11_RasterizerState ) };
        ID3D11DepthStencilState *dss{ d3d11Pipeline->GetNativeHandle( renderer::rhi::ObjectType::D3D11_DepthStencilState ) };

        mDeviceContextDeferred->RSSetState( rs );
        mDeviceContextDeferred->OMSetBlendState( bs, nullptr, 0xFFFFFFFF );
        mDeviceContextDeferred->OMSetDepthStencilState( dss, 0 );

        // Shaders
        MKT_ASSERT( description.mShaders.contains( renderer::rhi::ShaderType::eVertex ), "No vertex shader found" );

        auto vertexShaderHandle{ description.mShaders.at( renderer::rhi::ShaderType::eVertex ) };
        auto pixelShaderHandle{ description.mShaders.at( renderer::rhi::ShaderType::ePixel ) };

        ID3D11VertexShader *vertexShader{ vertexShaderHandle->GetNativeHandle( renderer::rhi::ObjectType::D3D11_Shader ) };
        ID3D11PixelShader *pixelShader{ pixelShaderHandle->GetNativeHandle( renderer::rhi::ObjectType::D3D11_Shader ) };

        mDeviceContextDeferred->VSSetShader(
            vertexShader,
            nullptr,
            0 );

        mDeviceContextDeferred->PSSetShader(
            pixelShader,
            nullptr,
            0 );
    }

    auto CommandList::SetViewport( eastl::span<const renderer::rhi::Viewport> viewports ) -> void {
        MKT_BEGIN_PROFILER();
        // Viewports
        eastl::fixed_vector<D3D11_VIEWPORT, renderer::rhi::kMaxViewports> d3d11Viewports{};

        for ( const auto &v: viewports ) {
            d3d11Viewports.emplace_back( D3D11_VIEWPORT{
                .TopLeftX = v.mMinX,
                .TopLeftY = v.mMinY,
                .Width = v.GetWidth(),
                .Height = v.GetHeight(),
                .MinDepth = v.mMinZ,
                .MaxDepth = v.mMaxZ } );
        }

        mDeviceContextDeferred->RSSetViewports(
            core::as<UINT>( d3d11Viewports.size() ),
            d3d11Viewports.data() );
    }

    auto CommandList::SetScissors( eastl::span<const renderer::rhi::Rect> scissorRects ) -> void {
        MKT_BEGIN_PROFILER();
        eastl::fixed_vector<D3D11_RECT, renderer::rhi::kMaxViewports> d3d11Rects{};

        for ( const auto &r: scissorRects ) {
            d3d11Rects.emplace_back( D3D11_RECT{
                .left = r.mMinX,
                .top = r.mMinY,
                .right = r.mMaxX,
                .bottom = r.mMaxY } );
        }

        mDeviceContextDeferred->RSSetScissorRects(
            core::as<UINT>( d3d11Rects.size() ),
            d3d11Rects.data() );
    }

    auto CommandList::SetViewportState( const renderer::rhi::ViewportState &vs ) -> void {
        MKT_BEGIN_PROFILER();
        SetViewport( vs.mViewports );
        SetScissors( vs.mScissorRects );
    }

    auto CommandList::SetPolygonLineWidth( core::f32 width ) -> void {
        // Not supported
    }

    auto CommandList::BindIndexBuffer( renderer::rhi::IBuffer *buffer ) -> void {
        RetainResource( buffer );

        MKT_BEGIN_PROFILER();

        if ( !buffer ) {
            mDeviceContextDeferred->IASetIndexBuffer( nullptr, DXGI_FORMAT_UNKNOWN, 0 );
            return;
        }

        ID3D11Buffer *d3dBuffer{ buffer->GetNativeHandle( renderer::rhi::ObjectType::D3D11_Buffer ) };
        const DXGI_FORMAT format{ d3d11::GetFormat( buffer->GetFormat() ) };
        mDeviceContextDeferred->IASetIndexBuffer(
            d3dBuffer,
            format,
            0 );
    }

    auto CommandList::BindVertexBuffer( const renderer::rhi::VertexBufferBinding &binding ) -> void {
        MKT_BEGIN_PROFILER();
        BindVertexBuffers( eastl::span<const renderer::rhi::VertexBufferBinding>{ &binding, 1 } );
    }

    auto CommandList::BindVertexBuffers( eastl::span<const renderer::rhi::VertexBufferBinding> bindings ) -> void {
        MKT_BEGIN_PROFILER();

        if ( bindings.empty() ) {
            return;
        }

        // Each binding goes to its own input slot, as on the other backends.
        for ( const auto &binding: bindings ) {
            RetainResource( binding.mBuffer );
            ID3D11Buffer *buffer{ binding.mBuffer->GetNativeHandle( renderer::rhi::ObjectType::D3D11_Buffer ) };
            const auto stride{ core::as<UINT>( binding.mElementStride ) };
            const auto offset{ core::as<UINT>( binding.mOffset ) };

            mDeviceContextDeferred->IASetVertexBuffers( core::as<UINT>( binding.mSlot ), 1, &buffer, &stride, &offset );
        }
    }

    auto CommandList::BindPipelineResources( const renderer::rhi::BindResourcesDescription &desc ) -> void {
        MKT_BEGIN_PROFILER();
        RetainResource( desc.mPipelineLayout );
        PipelineLayout *pl{ core::checked_cast<PipelineLayout *>( desc.mPipelineLayout ) };

        for ( const auto &resourceSet: desc.mResourceSets ) {
            const BindingTable *set{ core::checked_cast<const BindingTable *>( resourceSet.second ) };

            set->RetainResources( GetRecordingContext().mResources );

            // For D3D11 we default to making resources visible to all stages
            set->Bind( mDeviceContextDeferred.Get(), renderer::rhi::ShaderFlagsBits::All );
        }
    }

    auto CommandList::Draw( const renderer::rhi::DrawArguments &args ) -> void {
        ++mStatistics.mDrawCallCount;
        MKT_BEGIN_PROFILER();
        mDeviceContextDeferred->DrawInstanced( args.mVertexCount, args.mInstanceCount, args.mFirstVertex, args.mFirstInstance );
    }

    auto CommandList::BindIndirectBuffer( renderer::rhi::IBuffer *buffer ) -> void {
        RetainResource( buffer );

        MKT_BEGIN_PROFILER();
        mCurrentIndirectBuffer = buffer;
    }

    auto CommandList::DrawIndexed( const renderer::rhi::DrawArguments &args ) -> void {
        ++mStatistics.mDrawCallCount;
        MKT_BEGIN_PROFILER();
        mDeviceContextDeferred->DrawIndexedInstanced(
            args.mIndexCount,   // IndexCountPerInstance
            args.mInstanceCount,// InstanceCount
            args.mFirstIndex,   // StartIndexLocation
            args.mVertexOffset, // BaseVertexLocation
            args.mFirstInstance // StartInstanceLocation
        );
    }

    auto CommandList::DrawIndirect( core::u32 offset, core::u32 drawCount ) -> void {
        MKT_BEGIN_PROFILER();
        ++mStatistics.mDrawCallCount;
        ID3D11Buffer *d3dBuffer{ mCurrentIndirectBuffer->GetNativeHandle( renderer::rhi::ObjectType::D3D11_Buffer ) };
        mDeviceContextDeferred->DrawInstancedIndirect( d3dBuffer, 0 );
    }

    auto CommandList::DrawIndexedIndirect( core::u32 offset, core::u32 drawCount ) -> void {
        MKT_BEGIN_PROFILER();
        ++mStatistics.mDrawCallCount;
        ID3D11Buffer *d3dBuffer{ mCurrentIndirectBuffer->GetNativeHandle( renderer::rhi::ObjectType::D3D11_Buffer ) };
        mDeviceContextDeferred->DrawIndexedInstancedIndirect( d3dBuffer, 0 );
    }

    auto CommandList::BindShaderTable( rhi::IShaderTable * ) -> void {
        MKT_THROW_RUNTIME_ERROR( "D3D11 does not support ray-tracing shader tables." );
    }

    auto CommandList::DispatchRays( const rhi::RayTracingDispatchDescription & ) -> void {
        MKT_THROW_RUNTIME_ERROR( "D3D11 does not support ray-tracing dispatch." );
    }

    auto CommandList::DrawIndexedIndirectCount( rhi::IBuffer*, core::u32, core::u32, core::u32 ) -> void {
        MKT_THROW_RUNTIME_ERROR( "This backend does not support GPU indirect draw counts." );
    }

    auto CommandList::DispatchMeshIndirect( rhi::IBuffer *arguments, core::u32 offset ) -> void {
        MKT_THROW_LOGIC_ERROR( "This backend does not support mesh shader dispatch." );
    }

    auto CommandList::DispatchMesh( core::u32 groupsX, core::u32 groupsY, core::u32 groupsZ ) -> void {
        MKT_BEGIN_PROFILER();
        MKT_THROW_RUNTIME_ERROR( "Mesh shaders are not supported by this backend." );
    }

    auto CommandList::Dispatch( core::u32 groupsX, core::u32 groupsY, core::u32 groupsZ ) -> void {
        ++mStatistics.mDispatchCallCount;
        MKT_BEGIN_PROFILER();
        mDeviceContextDeferred->Dispatch( groupsX, groupsY, groupsZ );
    }

    auto CommandList::DispatchIndirect( rhi::IBuffer *arguments, core::u32 offset ) -> void {
        MKT_BEGIN_PROFILER();
        RetainResource( arguments );
        ++mStatistics.mDispatchCallCount;
        ID3D11Buffer *d3dBuffer{ arguments->GetNativeHandle( renderer::rhi::ObjectType::D3D11_Buffer ) };
        mDeviceContextDeferred->DispatchIndirect( d3dBuffer, offset );
    }

    auto CommandList::SetPushConstants( renderer::rhi::IPipelineLayout *pipelineLayout, const void *data, core::usize byteSize, renderer::rhi::ShaderFlags visibility ) -> void {
    }

    auto CommandList::SetDebugName( eastl::string_view name ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mCurrentRecordingContext && GetRecordingContext().mCommandList ) {
            GetRecordingContext().mCommandList->SetPrivateData( WKPDID_D3DDebugObjectName, core::as<UINT>( name.size() ), name.data() );
        }

        if ( mDeviceContextDeferred ) {
            mDeviceContextDeferred->SetPrivateData( WKPDID_D3DDebugObjectName, core::as<UINT>( name.size() ), name.data() );
        }
    }

    auto CommandList::GetNativeHandle( renderer::rhi::ObjectType type ) -> renderer::rhi::Object {
        MKT_BEGIN_PROFILER();

        if ( type != renderer::rhi::ObjectType::D3D11_CommandList ) {
            return renderer::rhi::Object( nullptr );
        }

        return renderer::rhi::Object( mCurrentRecordingContext ? GetRecordingContext().mCommandList.Get() : nullptr );
    }

    auto CommandList::BeginDebugLabel( eastl::string_view name, renderer::rhi::Color color ) -> void {

    }

    auto CommandList::EndDebugLabel() -> void {
    
    }

    CommandList::~CommandList() {
        MKT_BEGIN_PROFILER();

        if ( mIsAllocated ) {
            Destroy();
        }
    }

    auto CommandList::Destroy() -> void {
        MKT_BEGIN_PROFILER();

        core::checked_cast<Device *>( mDevice )->UnregisterCommandList( this );
        mCurrentRecordingContext.reset();
        mRecordingContexts.clear();
        mIsAllocated = false;
    }

    auto CommandList::Initialize() -> void {
        MKT_BEGIN_PROFILER();
        auto device{ core::checked_cast<Device *>( mDevice )->GetDevice() };

        if ( FAILED( device->CreateDeferredContext( 0, &mDeviceContextDeferred ) ) ) {
            MKT_THROW_RUNTIME_ERROR( "Failed to create deferred context" );
        }

        D3D11_FEATURE_DATA_THREADING threading{};
        mAreCommandListsEmulated = SUCCEEDED( device->CheckFeatureSupport( D3D11_FEATURE_THREADING, &threading, sizeof( threading ) ) ) &&
                                   !threading.DriverCommandLists;

        mQueue = core::checked_cast<Queue*>( mDevice->GetQueue( mQueueType ) );
        mRecordingContexts.reserve( mSelfManagedCommandListCount );
        core::checked_cast<Device *>( mDevice )->RegisterCommandList( this );
        mIsAllocated = true;
    }

    InputLayout::InputLayout( const renderer::rhi::InputLayoutCreateDescription &desc )
        : mDesc{ desc } {
    }

    auto InputLayout::GetNativeHandle( renderer::rhi::ObjectType type ) -> renderer::rhi::Object {
        MKT_BEGIN_PROFILER();

        switch ( type ) {
            case renderer::rhi::ObjectType::D3D11_InputLayout:
                return renderer::rhi::Object( mInputLayout.Get() );
            default:
                return renderer::rhi::Object( nullptr );
        }
    }

    auto InputLayout::GetNativeHandle( renderer::rhi::ObjectType type ) const -> renderer::rhi::Object {
        MKT_BEGIN_PROFILER();

        switch ( type ) {
            case renderer::rhi::ObjectType::D3D11_InputLayout:
                return renderer::rhi::Object( mInputLayout.Get() );
            default:
                return renderer::rhi::Object( nullptr );
        }
    }

    auto InputLayout::GetNumAttributes() const -> core::u32 {
        MKT_BEGIN_PROFILER();
        return core::as<core::u32>( mDesc.mVertexAttributeDescriptions.size() );
    }

    auto InputLayout::GetAttributeDescription( core::u32 index ) const -> const renderer::rhi::VertexAttributeDescription & {
        MKT_ASSERT( index < mDesc.mVertexAttributeDescriptions.size(), "Index out of range" );
        return mDesc.mVertexAttributeDescriptions[index];
    }

    InputLayout::~InputLayout() {
        MKT_BEGIN_PROFILER();

        if ( mIsAllocated ) {
            Destroy();
        }
    }

    auto InputLayout::Initialize() -> void {
        MKT_BEGIN_PROFILER();
        mInputDescriptions.clear();
        mInputDescriptions.reserve( mDesc.mVertexAttributeDescriptions.size() );

        // Semantic name -> semantic index
        ankerl::unordered_dense::map<eastl::string, core::u32> semantics{};

        for ( auto &attr: mDesc.mVertexAttributeDescriptions ) {
            const auto &binding{ mDesc.mVertexBindingDescriptions[attr.mBinding] };

            // Properly format semantics
            const auto semantic{ ParseSemantic( attr.mName ) };
            attr.mName = semantic.mName;

            core::u32 &currIndex{ semantics[attr.mName] };
            attr.mLocation = currIndex++;

            auto &v{ mInputDescriptions.emplace_back( GetInputElementDescription( attr, binding.mRate ) ) };
        }

        ID3DBlob *byteCode{ mDesc.mShaderModule->GetNativeHandle( renderer::rhi::ObjectType::D3D11_D3DBlob ) };
        if ( FAILED( core::checked_cast<Device *>( mDevice )->GetDevice()->CreateInputLayout(
                 mInputDescriptions.data(),
                 mInputDescriptions.size(),
                 byteCode->GetBufferPointer(),
                 byteCode->GetBufferSize(),
                 &mInputLayout ) ) ) {
            MKT_CORE_LOGGER_ERROR( "D3D11: Failed to create default vertex input layout" );
        }
        else {
            mIsAllocated = true;
        }
    }

    auto InputLayout::Destroy() -> void {
        mIsAllocated = false;
    }

    Device::Device( const renderer::rhi::GpuDeviceCreateInfo &createInfo )
        : mApi{ createInfo.mApi },
          mValidation{ createInfo.mValidation },
          mDeviceType{ createInfo.mDeviceType },
          mCrashReporter{ createInfo.mApi, createInfo.mCrashDiagnostics },
          mFeatureSupportFlags{ createInfo.mFeatureSupportFlags } {
    }

    auto Device::GetCrashDiagnostics() -> renderer::rhi::ICrashDiagnostics & {
        return mCrashReporter;
    }

    auto Device::GetGraphicsApi() const -> renderer::rhi::GraphicsAPI {
        return mApi;
    }

    auto Device::IsInitialized() const -> bool {
        return mIsInitialized;
    }

    auto Device::IsGraphicsApi( renderer::rhi::GraphicsAPI api ) const -> bool {
        return mApi == api;
    }

    auto Device::GetDeviceName() const -> eastl::string_view {
        return mDeviceName;
    }

    auto Device::GetVendorID() const -> eastl::string_view {
        return mVendorID;
    }

    auto Device::GetDriverVersion() const -> eastl::string_view {
        return mDriverVersion;
    }

    auto Device::GetClocks() const -> rhi::GpuClocks {
        return mClocks.Read();
    }

    auto Device::Initialize() -> void {
        MKT_BEGIN_PROFILER();
        UINT deviceFlags{ D3D11_CREATE_DEVICE_FLAG::D3D11_CREATE_DEVICE_BGRA_SUPPORT };

        // Enable debug messages
        if ( mValidation != rhi::ValidationLevel::eOff ) {
            deviceFlags |= D3D11_CREATE_DEVICE_FLAG::D3D11_CREATE_DEVICE_DEBUG;
        }

        D3D_FEATURE_LEVEL chosenDeviceFeatureLevel{};

        if ( FAILED( D3D11CreateDevice(
                 nullptr,
                 D3D_DRIVER_TYPE::D3D_DRIVER_TYPE_HARDWARE,
                 nullptr,
                 deviceFlags,
                 mDeviceFeatureLevel.data(),
                 core::as<UINT>( mDeviceFeatureLevel.size() ),
                 D3D11_SDK_VERSION,
                 &mDevice,
                 &chosenDeviceFeatureLevel,
                 &mDeviceContext ) ) ) {
            MKT_THROW_RUNTIME_ERROR( "Failed to create device and device Context" );
        }

        // Upload workers submit through the same immediate context as ImGui and presentation.
        // https://learn.microsoft.com/en-us/windows/win32/api/d3d11_4/nn-d3d11_4-id3d11multithread
        Microsoft::WRL::ComPtr<ID3D11Multithread> multithread{};
        if ( FAILED( mDeviceContext.As( &multithread ) ) ) {
            MKT_THROW_RUNTIME_ERROR( "Failed to enable D3D11 immediate-context thread protection." );
        }
        multithread->SetMultithreadProtected( TRUE );

        // In the case we did not select one query the one selected by d3d11
        if ( !mAdapter || mAdapter3 ) {
            mDevice->QueryInterface( IID_PPV_ARGS( &mDevice3 ) );
            mDeviceContext->QueryInterface( IID_PPV_ARGS( &mDeviceContext3 ) );

            mDevice->QueryInterface( IID_PPV_ARGS( &mDxgiDevice ) );

            mDxgiDevice->GetAdapter( &mAdapter );
            mAdapter.As( &mAdapter3 );
        }

        DXGI_ADAPTER_DESC desc{};

        if ( SUCCEEDED( mAdapter->GetDesc( &desc ) ) ) {
            eastl::wstring wideDeviceName{ desc.Description };
            mDeviceName = string::FromWChar( wideDeviceName.c_str() );
            mClocks.Open( static_cast<core::u64>( static_cast<core::u32>( desc.AdapterLuid.HighPart ) ) << 32 | desc.AdapterLuid.LowPart );
        }

        mQueue = core::Ref<Queue>::New( renderer::rhi::QueueType::eGraphics,
            renderer::rhi::QueueOpSupportFlagsBits::Graphics |
                renderer::rhi::QueueOpSupportFlagsBits::Compute |
                renderer::rhi::QueueOpSupportFlagsBits::Transfer |
                renderer::rhi::QueueOpSupportFlagsBits::Presentation );

        mQueue->Initialize( this );
    }

    auto Device::Shutdown() -> void {
        MKT_BEGIN_PROFILER();
        WaitIdle();
        mQueue.Reset();
    }

    auto Device::CreateBuffer( const renderer::rhi::BufferCreateDescription &description ) -> renderer::rhi::BufferHandle {
        MKT_BEGIN_PROFILER();
        renderer::rhi::BufferHandle buffer{ core::Ref<Buffer>::New( description ) };

        if ( buffer.IsEmpty() ) {
            MKT_CORE_LOGGER_ERROR( "CreateBuffer - Failed to allocate texture resource." );
            return renderer::rhi::BufferHandle::CreateEmpty();
        }

        buffer->Initialize( this );

        return buffer;
    }

    auto Device::CreateTexture( const renderer::rhi::TextureCreateDescription &description ) -> renderer::rhi::TextureHandle {
        MKT_BEGIN_PROFILER();
        renderer::rhi::TextureHandle texture{ core::Ref<Texture>::New( description ) };

        if ( texture.IsEmpty() ) {
            MKT_CORE_LOGGER_ERROR( "CreateTexture - Failed to allocate texture resource." );
            return renderer::rhi::TextureHandle::CreateEmpty();
        }

        texture->Initialize( this );

        return texture;
    }

    auto Device::CreateTextureNative( renderer::rhi::ObjectType type, renderer::rhi::Object object, const renderer::rhi::TextureCreateDescription &description ) -> renderer::rhi::TextureHandle {
        return renderer::rhi::TextureHandle::CreateEmpty();
    }

    auto Device::CreateSampler( const renderer::rhi::SamplerCreateDescription &description ) -> renderer::rhi::SamplerHandle {
        MKT_BEGIN_PROFILER();
        renderer::rhi::SamplerHandle sampler{ core::Ref<Sampler>::New( description ) };

        if ( sampler.IsEmpty() ) {
            MKT_CORE_LOGGER_ERROR( "Failed to allocate sampler resource." );
            return renderer::rhi::SamplerHandle::CreateEmpty();
        }

        sampler->Initialize( this );

        return sampler;
    }

    auto Device::CreateAccelStructure( const renderer::rhi::AccelStructureCreateDescription &description ) -> renderer::rhi::AccelStructureHandle {
        return renderer::rhi::AccelStructureHandle::CreateEmpty();
    }

    auto Device::GetRayTracingLimits() const -> renderer::rhi::RayTracingLimits {
        return {};
    }

    auto Device::CreateOpacityMicromap( const renderer::rhi::OpacityMicromapCreateDescription & ) -> renderer::rhi::OpacityMicromapHandle {
        return renderer::rhi::OpacityMicromapHandle::CreateEmpty();
    }

    auto Device::CreateCommandList( renderer::rhi::QueueType type ) -> renderer::rhi::CommandListHandle {
        MKT_BEGIN_PROFILER();
        renderer::rhi::CommandListHandle cmd{ core::Ref<CommandList>::New( type ) };

        if ( cmd.IsEmpty() ) {
            MKT_CORE_LOGGER_ERROR( "Failed to allocate command list resource." );
            return renderer::rhi::CommandListHandle::CreateEmpty();
        }

        cmd->Initialize( this );

        return cmd;
    }

    auto Device::CreateCommandList( const rhi::CommandListCreateDescription &desc ) -> rhi::CommandListHandle {
        MKT_BEGIN_PROFILER();
        renderer::rhi::CommandListHandle cmd{ core::Ref<CommandList>::New( desc.mQueueType ) };

        if ( cmd.IsEmpty() ) {
            MKT_CORE_LOGGER_ERROR( "Failed to allocate command list resource." );
            return renderer::rhi::CommandListHandle::CreateEmpty();
        }

        cmd->Initialize( this );
        cmd->SetDebugName( desc.mName );

        return cmd;
    }

    auto Device::CreateShader( const renderer::rhi::ShaderModuleCreateDescription &desc ) -> renderer::rhi::ShaderModuleHandle {
        MKT_BEGIN_PROFILER();
        renderer::rhi::ShaderModuleHandle shader{ core::Ref<Shader>::New( desc ) };

        if ( shader.IsEmpty() ) {
            MKT_CORE_LOGGER_ERROR( "CreateShader - Failed to allocate shader resource." );
            return renderer::rhi::ShaderModuleHandle::CreateEmpty();
        }

        shader->Initialize( this );

        return shader;
    }

    auto Device::CreateInputLayout( const renderer::rhi::InputLayoutCreateDescription &desc ) -> renderer::rhi::InputLayoutHandle {
        MKT_BEGIN_PROFILER();
        renderer::rhi::InputLayoutHandle layout{ core::Ref<InputLayout>::New( desc ) };

        if ( layout.IsEmpty() ) {
            MKT_CORE_LOGGER_ERROR( "Failed to allocate binding layout resource." );
            return renderer::rhi::InputLayoutHandle::CreateEmpty();
        }

        layout->Initialize( this );

        return layout;
    }

    auto Device::CreateBindingLayout( const renderer::rhi::BindingLayoutDescription &desc ) -> renderer::rhi::BindingLayoutHandle {
        MKT_BEGIN_PROFILER();
        renderer::rhi::BindingLayoutHandle layout{ core::Ref<BindingLayout>::New( desc ) };

        if ( layout.IsEmpty() ) {
            MKT_CORE_LOGGER_ERROR( "Failed to allocate binding layout resource." );
            return renderer::rhi::BindingLayoutHandle::CreateEmpty();
        }

        layout->Initialize( this );

        return layout;
    }

    auto Device::CreatePipelineLayout( const renderer::rhi::PipelineLayoutCreateDescription &desc ) -> renderer::rhi::PipelineLayoutHandle {
        MKT_BEGIN_PROFILER();

        // Keep the RHI layout metadata for resources bound through D3D11 shader-stage slots.
        renderer::rhi::PipelineLayoutHandle layout{ core::Ref<PipelineLayout>::New( desc ) };
        if ( layout.IsEmpty() ) {
            MKT_CORE_LOGGER_ERROR( "Failed to allocate D3D11 pipeline layout." );
            return {};
        }

        layout->Initialize( this );
        return layout;
    }

    auto Device::CreateBindingTable( const renderer::rhi::BindingTableDescription &desc, renderer::rhi::BindingLayoutHandle layout ) -> renderer::rhi::BindingTableHandle {
        MKT_BEGIN_PROFILER();
        renderer::rhi::BindingTableHandle set{ core::Ref<BindingTable>::New( desc, layout ) };

        if ( set.IsEmpty() ) {
            MKT_CORE_LOGGER_ERROR( "Failed to allocate binding layout resource." );
            return renderer::rhi::BindingTableHandle::CreateEmpty();
        }

        set->Initialize( this );

        return set;
    }

    auto Device::UpdateBindingTable( const rhi::BindingTableDescription &desc, rhi::BindingTableHandle table ) -> void {

    }

    auto Device::CreateSwapChain( const renderer::rhi::SwapChainDescription &description ) -> rhi::SwapChainHandle {
        MKT_BEGIN_PROFILER();
        rhi::SwapChainHandle swapChain{ core::Ref<SwapChain>::New( description ) };
        swapChain->Initialize( this );

        return swapChain;
    }

    auto Device::CreateQueryPool( const renderer::rhi::QueryPoolDescription &description ) -> renderer::rhi::QueryPoolHandle {
        if ( !GetQueryCapabilities( description.mType, description.mQueue ).mSupported ) {
            return renderer::rhi::QueryPoolHandle::CreateEmpty();
        }

        renderer::rhi::QueryPoolHandle queryPool{ core::Ref<QueryPool>::New( description ) };
        queryPool->Initialize( this );

        return queryPool;
    }

    auto Device::GetQueryCapabilities( const renderer::rhi::QueryType type, MKT_UNUSED_VAR renderer::rhi::QueueType queue ) const -> renderer::rhi::QueryCapabilities {
        if ( type != renderer::rhi::QueryType::eTimestamp ) {
            return { .mReason = "The D3D11 backend only has timestamps." };
        }

        // The length of a tick is only known once something was measured ( Queue::GetTimestampCalibration ).
        return {
            .mSupported = true,
            .mReason = "",
            .mTimestampValidBits = 64,
        };
    }

    auto Device::GetDenoiserInputSizes( const rhi::DenoiserDescription &description ) -> rhi::DenoiserInputSizes {
        // No denoiser upscales here: inputs have the output's size.
        return {
            .mOptimal = description.mOutputSize,
            .mMinimum = description.mOutputSize,
            .mMaximum = description.mOutputSize,
        };
    }

    auto Device::CreateDenoiser( const rhi::DenoiserDescription &description ) -> rhi::DenoiserHandle {
        // Never ready; its error says the backend has no denoiser.
        auto denoiser{ rhi::DenoiserHandle::New( description ) };
        denoiser->Initialize( this );

        return denoiser;
    }

    auto Device::CreateVideoDecoder( const rhi::VideoDecoderDescription & ) -> rhi::VideoDecoderHandle {
        return {};
    }

    auto Device::CreateVideoEncoder( const rhi::VideoEncoderDescription & ) -> rhi::VideoEncoderHandle {
        return {};
    }

    auto Device::SupportsPlacedResources() const -> bool {
        return false;
    }

    auto Device::CreateMemoryBlock( const rhi::GpuMemoryBlockDescription & ) -> rhi::GpuMemoryBlockHandle {
        return {};
    }

    auto Device::GetMemoryRequirements( const rhi::TextureCreateDescription & ) const -> rhi::GpuMemoryRequirements {
        return {};
    }

    auto Device::CreatePlacedTexture( const rhi::TextureCreateDescription &description, rhi::GpuMemoryBlockHandle, core::usize ) -> rhi::TextureHandle {
        // Without placement every texture has its own allocation.
        return CreateTexture( description );
    }

    auto Device::GetMaxSceneMultisampling() const -> rhi::Multisampling {
        return rhi::Multisampling::eMsaaX1;
    }

    auto Device::SupportsSceneMultisampling( renderer::rhi::Multisampling samples ) const -> bool {
        return samples == renderer::rhi::Multisampling::eMsaaX1;
    }

    auto Device::SupportsBCTextureCompression() const -> bool {
        return false;
    }

    auto Device::SupportsASTCTextureCompression() const -> bool {
        // Graphics cards of computers don't have it.
        return false;
    }

    auto Device::CreateFence( MKT_UNUSED_VAR core::u64 fenceInitialValue ) -> renderer::rhi::FenceHandle {
        MKT_BEGIN_PROFILER();
        renderer::rhi::FenceHandle fence{ core::Ref<Fence>::New() };

        if ( fence.IsEmpty() ) {
            MKT_CORE_LOGGER_ERROR( "Failed to allocate fence resource." );
            return renderer::rhi::FenceHandle::CreateEmpty();
        }

        fence->Initialize( this );

        return fence;
    }

    auto Device::UnMap( renderer::rhi::IBuffer *buffer ) -> void {

    }

    auto Device::Map( renderer::rhi::IBuffer *buffer ) -> void * {
        return nullptr;
    }

    auto Device::GetCopyAlignment() const -> rhi::CopyAlignment {
        return {};
    }

    auto Device::ReadTextureRegion( const rhi::ITexture* texture, const rhi::Rect& region, eastl::span<core::u8> destination ) -> bool {
        MKT_BEGIN_PROFILER();

        if ( !mDevice || !texture || texture->GetOwningDevice() != this ) {
            return false;
        }

        const auto rowSize{ rhi::GetTextureReadbackRowSize( *texture, region, destination.size() ) };
        ID3D11Texture2D* source{ texture->GetNativeHandle( rhi::ObjectType::D3D11_Texture2D ) };
        if ( !rowSize || !source ) {
            return false;
        }

        D3D11_TEXTURE2D_DESC sourceDesc{};
        source->GetDesc( &sourceDesc );
        const D3D11_TEXTURE2D_DESC description{
            .Width = core::as<UINT>( region.mMaxX - region.mMinX ),
            .Height = core::as<UINT>( region.mMaxY - region.mMinY ),
            .MipLevels = 1,
            .ArraySize = 1,
            .Format = sourceDesc.Format,
            .SampleDesc = { .Count = 1 },
            .Usage = D3D11_USAGE_STAGING,
            .CPUAccessFlags = D3D11_CPU_ACCESS_READ
        };

        Microsoft::WRL::ComPtr<ID3D11Texture2D> staging{};
        if ( FAILED( mDevice->CreateTexture2D( &description, nullptr, &staging ) ) ) {
            return false;
        }

        // Copy only the requested texels. Mapping on the immediate context waits for the copy.
        // https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11devicecontext-copysubresourceregion
        const D3D11_BOX box{
            .left = core::as<UINT>( region.mMinX ),
            .top = core::as<UINT>( region.mMinY ),
            .front = 0,
            .right = core::as<UINT>( region.mMaxX ),
            .bottom = core::as<UINT>( region.mMaxY ),
            .back = 1
        };
        mDeviceContext->CopySubresourceRegion( staging.Get(), 0, 0, 0, 0, source, 0, &box );

        // The staging row pitch can include padding.
        // https://learn.microsoft.com/en-us/windows/win32/api/d3d11/ns-d3d11-d3d11_mapped_subresource
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if ( FAILED( mDeviceContext->Map( staging.Get(), 0, D3D11_MAP_READ, 0, &mapped ) ) ) {
            return false;
        }

        const auto* bytes{ static_cast<const core::u8*>( mapped.pData ) };
        for ( core::usize row{}; row < description.Height; ++row ) {
            std::memcpy( destination.data() + row * rowSize, bytes + row * mapped.RowPitch, rowSize );
        }
        mDeviceContext->Unmap( staging.Get(), 0 );
        return true;
    }

    auto Device::CreateDescriptorTableLayout( const renderer::rhi::DescriptorTableLayoutDescription &desc ) -> renderer::rhi::BindingLayoutHandle {
        return renderer::rhi::BindingLayoutHandle::CreateEmpty();
    }

    auto Device::CreateDescriptorTable( renderer::rhi::BindingLayoutHandle layout ) -> renderer::rhi::DescriptorTableHandle {
        return renderer::rhi::DescriptorTableHandle::CreateEmpty();
    }

    auto Device::ReleaseDescriptorTableIndex( rhi::DescriptorTableHandle, core::u32, rhi::DescriptorTableIndex ) -> void {
        // This backend does not allocate bindless descriptor table indices.
    }

    auto Device::GetDescriptorHeap() -> rhi::DescriptorHeap * {
        return nullptr;
    }

    auto Device::WriteDescriptorTable( rhi::DescriptorTableHandle, rhi::DescriptorTableIndex, const rhi::BindingTableItem & ) -> void {
        // This backend does not allocate bindless descriptor table indices.
    }

    auto Device::WriteDescriptorTable( renderer::rhi::DescriptorTableHandle descriptorTable, const renderer::rhi::BindingTableItem &item ) -> rhi::DescriptorTableIndex {
        return rhi::kInvalidBindingItemIndex;
    }

    auto Device::GetQueue( renderer::rhi::QueueType type ) -> renderer::rhi::IQueue * {
        return mQueue.GetPtr();
    }

    auto Device::GetProcessMemoryUsage() const -> rhi::ProcessGpuMemory {
        if ( !mAdapter3 ) {
            return {};
        }

        DXGI_QUERY_VIDEO_MEMORY_INFO local{};
        DXGI_QUERY_VIDEO_MEMORY_INFO shared{};

        if ( FAILED( mAdapter3->QueryVideoMemoryInfo( 0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &local ) ) ||
             FAILED( mAdapter3->QueryVideoMemoryInfo( 0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &shared ) ) ) {
            return {};
        }

        return { core::as<core::usize>( local.CurrentUsage ), core::as<core::usize>( shared.CurrentUsage ), true };
    }

    auto Device::GetMemoryUsage() const -> core::usize {
        MKT_BEGIN_PROFILER();

        if ( mAdapter3 ) {
            DXGI_QUERY_VIDEO_MEMORY_INFO memInfo{};
            mAdapter3->QueryVideoMemoryInfo( 0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &memInfo );

            core::u64 currentVramUsage{ memInfo.CurrentUsage };
            return core::as<core::usize>( currentVramUsage );
        }

        return 0;
    }

    auto Device::GetMemoryTotal() const -> core::usize {
        MKT_BEGIN_PROFILER();
        DXGI_ADAPTER_DESC desc{};

        if ( SUCCEEDED( mAdapter3->GetDesc( &desc ) ) ) {
            core::u64 totalVRAM{ desc.DedicatedVideoMemory };

            return totalVRAM;
        }

        return 0;
    }

    auto Device::GetMemoryAvailable() const -> core::usize {
        MKT_BEGIN_PROFILER();

        if ( mAdapter3 ) {
            DXGI_QUERY_VIDEO_MEMORY_INFO memInfo{};
            mAdapter3->QueryVideoMemoryInfo( 0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &memInfo );

            core::u64 currentVramUsage{ memInfo.CurrentUsage };// Bytes currently used
            core::u64 vramBudget{ memInfo.Budget };            // OS recommended VRAM limit

            return vramBudget > currentVramUsage ? core::as<core::usize>( vramBudget - currentVramUsage ) : 0;
        }

        return 0;
    }

    auto Device::IsFeatureSupported( rhi::GpuFeatureSupportFlags supportFlags ) const -> bool {
        MKT_BEGIN_PROFILER();
        rhi::GpuFeatureSupportFlags supported{ rhi::GpuFeatureSupportFlagsBits::None };

        // Feature level 11_0 provides these paths independently of creation requests.
        // BC uploads, ray tracing, mesh shaders, bindless tables and video encoding
        // are not implemented by this backend and must not be advertised as usable.
        if ( mDevice ) {
            supported = rhi::GpuFeatureSupportFlagsBits::AnisotropicFiltering |
                        rhi::GpuFeatureSupportFlagsBits::HardwareWireframe |
                        rhi::GpuFeatureSupportFlagsBits::WindowPresentation |
                        rhi::GpuFeatureSupportFlagsBits::TextureRegionReadback |
                        rhi::GpuFeatureSupportFlagsBits::OrderedUniformBufferWrites;
        }

        return ( supported & supportFlags ) == supportFlags;
    }

    auto Device::IsFeatureRequested( rhi::GpuFeatureSupportFlags requestFlags ) const -> bool {
        return ( mFeatureSupportFlags & requestFlags ) == requestFlags;
    }

    auto Device::SavePipelines() -> void {
        // The driver keeps its own.
    }

    auto Device::WaitIdle() -> void {
        if ( mQueue ) {
            core::checked_cast<Queue *>( mQueue.GetPtr() )->CollectGarbage( true );
        }

        // Finished recordings keep their resources until they are reused, and ResizeBuffers needs
        // every reference to the back buffer gone.
        std::scoped_lock lock{ mCommandListsMutex };

        for ( auto *commandList: mCommandLists ) {
            commandList->ReleaseCompletedResources();
        }
    }

    auto Device::RegisterCommandList( CommandList *commandList ) -> void {
        std::scoped_lock lock{ mCommandListsMutex };
        mCommandLists.emplace( commandList );
    }

    auto Device::UnregisterCommandList( CommandList *commandList ) -> void {
        std::scoped_lock lock{ mCommandListsMutex };
        mCommandLists.erase( commandList );
    }

    auto Device::CreateShaderTable( const rhi::ShaderTableDescription & ) -> rhi::ShaderTableHandle {
        return rhi::ShaderTableHandle::CreateEmpty();
    }

    auto Device::CreatePipeline( const renderer::rhi::ComputePipelineDescription &description ) -> renderer::rhi::PipelineHandle {
        MKT_BEGIN_PROFILER();
        renderer::rhi::PipelineHandle computePipeline{ core::Ref<ComputePipeline>::New( description ) };

        if ( computePipeline.IsEmpty() ) {
            MKT_CORE_LOGGER_ERROR( "Failed to allocate compute pipeline resource." );
            return renderer::rhi::PipelineHandle::CreateEmpty();
        }

        computePipeline->Initialize( this );

        return computePipeline;
    }

    auto Device::CreatePipeline( const renderer::rhi::GraphicsPipelineDescription &description ) -> renderer::rhi::PipelineHandle {
        MKT_BEGIN_PROFILER();
        renderer::rhi::PipelineHandle graphicsPipeline{ core::Ref<GraphicsPipeline>::New( description ) };

        if ( graphicsPipeline.IsEmpty() ) {
            MKT_CORE_LOGGER_ERROR( "Failed to allocate graphics pipeline resource." );
            return renderer::rhi::PipelineHandle::CreateEmpty();
        }

        graphicsPipeline->Initialize( this );

        return graphicsPipeline;
    }

    auto Device::GetLifetimes() -> rhi::ResourceLifetimes * {
        // Direct3D 11 keeps what its commands use.
        return nullptr;
    }

    auto Device::RunGarbageCollection() -> void {
        if ( mQueue ) {
            core::checked_cast<Queue *>( mQueue.GetPtr() )->CollectGarbage();
        }

        if ( mValidation != rhi::ValidationLevel::eOff ) {
            DumpErrorMessages();
        }
    }

    auto Device::GetDevice() const -> ID3D11Device * {
        return mDevice.Get();
    }

    auto Device::GetDevice3() const -> ID3D11Device3 * {
        return mDevice3.Get();
    }

    auto Device::GetDeviceContext() -> ID3D11DeviceContext * {
        return mDeviceContext.Get();
    }

    auto Device::GetDeviceContext3() -> ID3D11DeviceContext3 * {
        return mDeviceContext3.Get();
    }

    auto Device::DumpErrorMessages() -> void {
        MKT_BEGIN_PROFILER();
        Microsoft::WRL::ComPtr<ID3D11InfoQueue> infoQueue{};

        if ( FAILED( mDevice->QueryInterface( IID_PPV_ARGS( &infoQueue ) ) ) ) {
            return;
        }

        const auto messageCount{ infoQueue->GetNumStoredMessages() };

        for ( UINT64 i{}; i < messageCount; ++i ) {
            core::usize messageLength{};
            infoQueue->GetMessage( i, nullptr, &messageLength );

            auto bytes{ std::make_unique<std::byte[]>( messageLength ) };
            auto *message{ reinterpret_cast<D3D11_MESSAGE *>( bytes.get() ) };

            if ( SUCCEEDED( infoQueue->GetMessage( i, message, &messageLength ) ) ) {
                switch ( message->Severity ) {

                    case D3D11_MESSAGE_SEVERITY_CORRUPTION:
                        MKT_CORE_LOGGER_CRITICAL( "[D3D11Device Corruption] {}", message->pDescription );
                        break;
                    case D3D11_MESSAGE_SEVERITY_ERROR:
                        MKT_CORE_LOGGER_ERROR( "[D3D11Device Error] {}", message->pDescription );
                        break;
                    case D3D11_MESSAGE_SEVERITY_WARNING:
                        MKT_CORE_LOGGER_WARN( "[D3D11Device Warning] {}", message->pDescription );
                        break;
                    case D3D11_MESSAGE_SEVERITY_INFO:
                        MKT_CORE_LOGGER_INFO( "[D3D11Device Info] {}", message->pDescription );
                        break;
                    case D3D11_MESSAGE_SEVERITY_MESSAGE:
                        MKT_CORE_LOGGER_TRACE( "[D3D11Device Message] {}", message->pDescription );
                        break;
                }
            }
        }

        infoQueue->ClearStoredMessages();
    }

    auto Queue::GetType() const -> rhi::QueueType {
        return mType;
    }

    auto Queue::GetOpSupportFlags() const -> rhi::QueueOpSupportFlags {
        return mOpSupportFlags;
    }

    auto CommandList::GetQueueType() const -> rhi::QueueType {
        return mQueueType;
    }

    auto Device::CreatePipeline( const rhi::RayTracingPipelineDescription & ) -> rhi::RayTracingPipelineHandle {
        return rhi::RayTracingPipelineHandle::CreateEmpty();
    }
}
#endif
