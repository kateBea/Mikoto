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

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Renderer/Rhi/CommandList.hh>
#include <Renderer/Rhi/CommandQueue.hh>
#include <Renderer/Rhi/DescriptorHeap.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Utility.hh>

namespace mikoto::renderer::rhi {
    using namespace mikoto::core;

    // At most, by kind: a device may allow fewer. A place takes 16 to 128 bytes on the GPU Device.
    static constexpr eastl::array<u32, static_cast<usize>( DescriptorKind::eCount )> kCapacities{
        1'024,  // samplers
        131'072,// textures
        32'768, // storage textures
        32'768, // buffers
        32'768, // storage buffers
        4'096,  // acceleration structures
    };

    static constexpr eastl::array<u32, static_cast<usize>( DescriptorKind::eCount )> kBindings{
        MKT_SAMPLER_BINDING,
        MKT_TEXTURE_SRV_BINDING,
        MKT_TEXTURE_UAV_BINDING,
        MKT_STRUCTURED_SRV_BINDING,
        MKT_STRUCTURED_UAV_BINDING,
        MKT_ACCELERATION_STRUCTURE_BINDING,
    };

    static constexpr usize kEmptyBufferBytes{ 256 };
    static constexpr u64 kWaitMilliseconds{ 1000 };

    // Magenta where a mistake should show, black where a player would see it.
#if MIKOTO_DEBUG
    static constexpr eastl::array<u8, 4> kEmptyColor{ 255, 0, 255, 255 };
#else
    static constexpr eastl::array<u8, 4> kEmptyColor{ 0, 0, 0, 255 };
#endif

    static auto GetBinding( const DescriptorKind kind ) -> u32 {
        return kBindings[as<usize>( kind )];
    }

    static auto GetCapacity( const DescriptorKind kind ) -> u32 {
        return kCapacities[as<usize>( kind )];
    }

    ShaderResource::~ShaderResource() {
        for ( const auto &descriptor: mDescriptors ) {
            mHeap->Release( descriptor.mKind, descriptor.mIndex );
        }
    }

    auto ShaderResource::MarkCopied() -> void {
        mIsCopied.store( true, eastl::memory_order_relaxed );
    }

    auto ShaderResource::IsCopied() const -> bool {
        return mIsCopied.load( eastl::memory_order_relaxed );
    }

    DescriptorHeap::DescriptorHeap( IGpuDevice &device )
        : mDevice{ MKT_ADDRESSOF( device ) } {
    }

    auto DescriptorHeap::Initialize() -> void {
        MKT_BEGIN_PROFILER();

        if ( !mDevice->IsFeatureSupported( GpuFeatureSupportFlagsBits::BindlessDescriptorTables ) ) {
            return;
        }

        auto layout{ DescriptorTableLayoutDescription{}
            .SetVisibility( ShaderFlagsBits::All )
            .SetRegisterSpace( MKT_DEFAULT_REGISTER_SPACE )
            .AddBindlessItem( BindlessLayoutItem::Samplers( MKT_SAMPLER_BINDING, GetCapacity( DescriptorKind::eSampler ) ) )
            .AddBindlessItem( BindlessLayoutItem::TextureSRV( MKT_TEXTURE_SRV_BINDING, GetCapacity( DescriptorKind::eTexture ) ) )
            .AddBindlessItem( BindlessLayoutItem::TextureUAV( MKT_TEXTURE_UAV_BINDING, GetCapacity( DescriptorKind::eStorageTexture ) ) )
            .AddBindlessItem( BindlessLayoutItem::RawBufferSRV( MKT_STRUCTURED_SRV_BINDING, GetCapacity( DescriptorKind::eBuffer ) ) )
            .AddBindlessItem( BindlessLayoutItem::RawBufferUAV( MKT_STRUCTURED_UAV_BINDING, GetCapacity( DescriptorKind::eStorageBuffer ) ) ) };

        const auto isUsed{ [this]( const GpuFeatureSupportFlags feature ) {
            return mDevice->IsFeatureSupported( feature ) && mDevice->IsFeatureRequested( feature );
        } };

        if ( isUsed( GpuFeatureSupportFlagsBits::RayTracingPipelines ) || isUsed( GpuFeatureSupportFlagsBits::RayQueries ) ) {
            layout.AddBindlessItem( BindlessLayoutItem::AccelerationStructure( MKT_ACCELERATION_STRUCTURE_BINDING, GetCapacity( DescriptorKind::eAccelerationStructure ) ) );
        }

        const auto bindings{ mDevice->CreateDescriptorTableLayout( layout ) };
        mTable = mDevice->CreateDescriptorTable( bindings );
        mTable->SetDebugName( "Descriptor heap" );
        mPipelineLayout = mDevice->CreatePipelineLayout( PipelineLayoutCreateDescription{}
            .AddBindingLayout( bindings ) );

        for ( usize kind{}; kind < kBindings.size(); ++kind ) {
            mStatistics.mCapacity[kind] = mTable->GetCapacity( kBindings[kind] );
        }

        CreateEmptyResources();
    }

    auto DescriptorHeap::CreateEmptyResources() -> void {
        mEmptyTexture = mDevice->CreateTexture( TextureCreateDescription{}
            .SetName( "Empty texture" )
            .SetWidth( 1 )
            .SetHeight( 1 )
            .SetMipCount( 1 )
            .SetDimensions( TextureDimension::eTexture2D )
            .SetFormat( Format::eRGBA8_UNORM )
            .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess | TextureUsageFlagsBits::CopyDest ) );
        FillEmptyTexture();

        mEmptyBuffer = mDevice->CreateBuffer( BufferCreateDescription{}
            .SetName( "Empty buffer" )
            .SetByteSize( kEmptyBufferBytes )
            .SetBufferUsage( BufferUsageFlagsBits::Structured ) );

        mEmptySampler = mDevice->CreateSampler( SamplerCreateDescription{} );
    }

    auto DescriptorHeap::FillEmptyTexture() -> void {
        constexpr ResourceUsage copy{
            .mStages = PipelineStageFlagsBits::Copy,
            .mAccess = BarrierAccessFlagsBits::TransferWrite,
            .mLayout = TextureLayoutBits::CopyDest,
        };
        constexpr ResourceUsage sampled{
            .mStages = PipelineStageFlagsBits::AllCommands,
            .mAccess = BarrierAccessFlagsBits::ShaderSampledRead,
            .mLayout = TextureLayoutBits::ShaderResource,
        };

        auto *texture{ mEmptyTexture.GetPtr() };
        auto commands{ mDevice->CreateCommandList( QueueType::eGraphics ) };
        commands->Open( { .mScopeName = "Empty texture" } );
        commands->SetBarrier( BarrierDescription{}.AddTexture( GetTextureBarrier( texture, { .mLayout = texture->GetInitialLayout() }, copy ) ) );
        commands->Write( texture, kEmptyColor.data(), kEmptyColor.size() );
        commands->SetBarrier( BarrierDescription{}.AddTexture( GetTextureBarrier( texture, copy, sampled ) ) );
        commands->Close();

        auto fence{ mDevice->CreateFence( 0 ) };
        mDevice->GetQueue( QueueType::eGraphics )->ExecuteCommandLists( SubmitInfo{}
            .AddCommandList( commands )
            .AddSignal( fence, 1 ) );

        // Every queue may read it from now on.
        while ( !fence->Wait( 1, kWaitMilliseconds ) ) {
        }
    }

    auto DescriptorHeap::Shutdown() -> void {
        mEmptySampler.Reset();
        mEmptyTexture.Reset();
        mEmptyBuffer.Reset();

        // What is destroyed from here on has nothing to give back to.
        mTable.Reset();
        mPipelineLayout.Reset();
    }

    auto DescriptorHeap::Release( const DescriptorKind kind, const u32 index ) -> void {
        if ( !mTable ) {
            return;
        }

        const auto binding{ GetBinding( kind ) };

        switch ( kind ) {
            case DescriptorKind::eSampler:
                mDevice->WriteDescriptorTable( mTable, index, BindingTableItem::Sampler( binding, mEmptySampler.GetPtr() ) );
                break;
            case DescriptorKind::eTexture:
                mDevice->WriteDescriptorTable( mTable, index, BindingTableItem::TextureSRV( binding, mEmptyTexture.GetPtr() ) );
                break;
            case DescriptorKind::eStorageTexture:
                mDevice->WriteDescriptorTable( mTable, index, BindingTableItem::TextureUAV( binding, mEmptyTexture.GetPtr() ) );
                break;
            case DescriptorKind::eBuffer:
                mDevice->WriteDescriptorTable( mTable, index, BindingTableItem::RawBufferSRV( binding, mEmptyBuffer.GetPtr() ) );
                break;
            case DescriptorKind::eStorageBuffer:
                mDevice->WriteDescriptorTable( mTable, index, BindingTableItem::RawBufferUAV( binding, mEmptyBuffer.GetPtr() ) );
                break;
            default:
                // An empty acceleration structure would have to be built first; a ray has nothing to show anyway.
                break;
        }

        mDevice->ReleaseDescriptorTableIndex( mTable, binding, index );

        const std::lock_guard lock{ mStatisticsMutex };
        --mStatistics.mUsed[as<usize>( kind )];
    }

    auto DescriptorHeap::Find( ShaderResource &resource, const DescriptorKind kind, const u32 mip, const BindingTableItem &item ) -> u32 {
        const bool isWritten{ kind == DescriptorKind::eStorageTexture || kind == DescriptorKind::eStorageBuffer };
        auto &known{ isWritten ? resource.mWriteIndex : resource.mReadIndex };

        if ( mip == 0 ) {
            if ( const auto index{ known.load( eastl::memory_order_acquire ) }; index != ShaderResource::kNoDescriptor ) {
                return index;
            }
        }

        const std::lock_guard lock{ resource.mDescriptorMutex };
        const auto found{ eastl::find_if( resource.mDescriptors.begin(), resource.mDescriptors.end(), [&]( const ShaderResource::Descriptor &entry ) {
            return entry.mKind == kind && entry.mMip == mip;
        } ) };

        if ( found != resource.mDescriptors.end() ) {
            return found->mIndex;
        }

        if ( !mTable ) {
            MKT_THROW_LOGIC_ERROR( "This device has no descriptor heap; bind resources by slot." );
        }

        const auto index{ as<u32>( mDevice->WriteDescriptorTable( mTable, item ) ) };

        resource.mHeap = this;
        resource.mDescriptors.push_back( ShaderResource::Descriptor{
            .mKind = kind,
            .mMip = mip,
            .mIndex = index,
        } );

        if ( mip == 0 ) {
            known.store( index, eastl::memory_order_release );
        }

        const std::lock_guard statisticsLock{ mStatisticsMutex };
        ++mStatistics.mUsed[as<usize>( kind )];
        return index;
    }

    auto DescriptorHeap::GetIndex( ISampler &sampler ) -> u32 {
        return Find( sampler, DescriptorKind::eSampler, 0, BindingTableItem::Sampler( MKT_SAMPLER_BINDING, &sampler ) );
    }

    auto DescriptorHeap::GetIndex( IAccelerationStructure &structure ) -> u32 {
        return Find( structure, DescriptorKind::eAccelerationStructure, 0, BindingTableItem::AccelerationStructure( MKT_ACCELERATION_STRUCTURE_BINDING, &structure ) );
    }

    auto DescriptorHeap::GetIndex( ITexture &texture ) -> u32 {
        return Find( texture, DescriptorKind::eTexture, 0,
            BindingTableItem::TextureSRV( MKT_TEXTURE_SRV_BINDING, &texture, texture.GetFormat(), kAllSubResources, texture.GetDimension() ) );
    }

    auto DescriptorHeap::GetIndex( IBuffer &buffer ) -> u32 {
        return Find( buffer, DescriptorKind::eBuffer, 0, BindingTableItem::RawBufferSRV( MKT_STRUCTURED_SRV_BINDING, &buffer ) );
    }

    auto DescriptorHeap::GetStorageIndex( ITexture &texture, const u32 mip ) -> u32 {
        if ( mip >= texture.GetMipLevelCount() ) {
            MKT_THROW_INVALID_ARGUMENT( "A storage index needs a mip the texture has." );
        }

        return Find( texture, DescriptorKind::eStorageTexture, mip,
            BindingTableItem::TextureUAV( MKT_TEXTURE_UAV_BINDING, &texture, texture.GetFormat(),
                TextureSubresourceSet( mip, 1, 0, TextureSubresourceSet::kAllArraySlices ), texture.GetDimension() ) );
    }

    auto DescriptorHeap::GetStorageIndex( IBuffer &buffer ) -> u32 {
        return Find( buffer, DescriptorKind::eStorageBuffer, 0, BindingTableItem::RawBufferUAV( MKT_STRUCTURED_UAV_BINDING, &buffer ) );
    }

    auto DescriptorHeap::GetTable() const -> const DescriptorTableHandle & {
        return mTable;
    }

    auto DescriptorHeap::GetPipelineLayout() const -> const PipelineLayoutHandle & {
        return mPipelineLayout;
    }

    auto DescriptorHeap::GetStatistics() const -> DescriptorHeapStatistics {
        const std::lock_guard lock{ mStatisticsMutex };
        return mStatistics;
    }
}
