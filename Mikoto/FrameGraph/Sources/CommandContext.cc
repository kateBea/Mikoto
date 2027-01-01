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
#include <EASTL/fixed_hash_set.h>
#include <EASTL/hash_map.h>

#include <Core/Core.hh>
#include <Core/Platform.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>
#include <Core/Types.hh>

#include <Logging/Assert.hh>
#include <Logging/Logger.hh>

#include <Memory/HeapAllocator.hh>

#include <FrameGraph/CommandContext.hh>
#include <FrameGraph/FGDescriptions.hh>
#include <FrameGraph/FGResources.hh>
#include <FrameGraph/FGTask.hh>
#include <FrameGraph/FGTaskRecorder.hh>
#include <FrameGraph/FGTypes.hh>
#include <FrameGraph/FrameGraph.hh>

#include <Rhi/Denoiser.hh>
#include <Rhi/Utility.hh>

namespace mikoto::graphics {

    using namespace mikoto::core;
    using namespace mikoto::rhi;

#if MIKOTO_DEBUG
    // What passes write without a copy.
    static constexpr auto kDrawnUsage{ rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::DepthTarget | rhi::TextureUsageFlagsBits::StencilTarget |
                                       rhi::TextureUsageFlagsBits::DepthStencilTarget | rhi::TextureUsageFlagsBits::UnorderedAccess };
#endif

    // =================================================
    // Draw descriptions
    // =================================================

    RenderBeginDescription::RenderTargetState::operator FGTextureHandle() const {
        return mRenderTarget;
    }

    auto RenderBeginDescription::Clear() -> void {
        mCurrentRenderTargets.clear();
        mDepthTarget = {};
        mRenderArea = {};
    }

    auto RenderBeginDescription::SetRenderArea( const rhi::Rect &rec ) -> RenderBeginDescription & {
        mRenderArea = rec;
        return *this;
    }

    auto RenderBeginDescription::AddDepthTarget( FGTextureHandle target, rhi::LoadOp op ) -> RenderBeginDescription & {
        mDepthTarget = RenderTargetState{
            .mClearColor = rhi::kColorWhite,
            .mLoadOp = op,
            .mRenderTarget = target,
        };

        return *this;
    }

    auto RenderBeginDescription::AddRenderTarget( FGTextureHandle target, const rhi::Color &c, rhi::LoadOp op, core::u32 faceIndex, core::u32 mipLevel ) -> RenderBeginDescription & {
        mCurrentRenderTargets.emplace_back( RenderTargetState{
            .mClearColor = c,
            .mLoadOp = op,
            .mRenderTarget = target,
            .mFaceIndex = faceIndex,
            .mMipLevel = mipLevel,
        } );

        return *this;
    }

    auto DrawIndirectState::SetBuffer( FGBufferHandle handle ) -> DrawIndirectState & {
        mIndirectBuffer = handle;
        return *this;
    }

    auto DrawIndirectState::SetDrawCount( core::u32 count ) -> DrawIndirectState & {
        mInstanceCount = count;
        return *this;
    }

    auto DrawIndirectState::SetFirstDraw( core::u32 first ) -> DrawIndirectState & {
        mFirstDraw = first;
        return *this;
    }

    auto DrawIndexedIndirectState::SetCountBuffer( FGBufferHandle handle ) -> DrawIndexedIndirectState & {
        mCountBuffer = handle;
        return *this;
    }

    auto DrawIndexedIndirectState::SetCountOffset( core::u32 bytes ) -> DrawIndexedIndirectState & {
        mCountOffset = bytes;
        return *this;
    }

    auto DrawIndexedIndirectState::SetBuffer( FGBufferHandle handle ) -> DrawIndexedIndirectState & {
        mIndirectBuffer = handle;
        return *this;
    }

    auto DrawIndexedIndirectState::SetIndexBuffer( FGBufferHandle handle ) -> DrawIndexedIndirectState & {
        mIndexBuffer = handle;
        return *this;
    }

    auto DrawIndexedIndirectState::SetDrawCount( core::u32 count ) -> DrawIndexedIndirectState & {
        mDrawCount = count;
        return *this;
    }

    auto DrawIndexedIndirectState::SetFirstDraw( core::u32 first ) -> DrawIndexedIndirectState & {
        mFirstDraw = first;
        return *this;
    }

    // =================================================
    // Pass recording
    // =================================================

    FGPassRecording::FGPassRecording( FGPass &pass, rhi::ICommandList &commands, const FGFrameContext &frame )
        : mPass{ pass },
          mCommands{ commands },
          mFrame{ frame } {
        mPass.mPipelines.clear();
    }

    auto FGPassRecording::GetGpuProfiler() const -> GpuProfiler * {
        return mFrame.mProfiler;
    }

    auto FGPassRecording::GetPass() -> FGPass & {
        return mPass;
    }

    auto FGPassRecording::GetResources() -> FGResources & {
        return mFrame.mResources;
    }

    auto FGPassRecording::GetDescriptors() -> rhi::DescriptorHeap & {
        auto *heap{ mFrame.mDevice->GetDescriptorHeap() };

        if ( !heap ) {
            MKT_THROW_LOGIC_ERROR( "This device has no descriptor heap; bind resources by slot." );
        }

        return *heap;
    }

    auto FGPassRecording::GetLayout() -> rhi::IPipelineLayout & {
        if ( !mFrame.mLayout ) {
            MKT_THROW_LOGIC_ERROR( "This frame graph has no shared bindless layout." );
        }

        return *mFrame.mLayout;
    }

    auto FGPassRecording::GetDevice() -> rhi::IGpuDevice & {
        return *mFrame.mDevice;
    }

    auto FGPassRecording::IsBindless() const -> bool {
        return mFrame.mLayout != nullptr;
    }

    auto FGPassRecording::GetCommands() -> rhi::ICommandList & {
        return mCommands;
    }

    auto FGPassRecording::GetBuffer( FGBufferHandle handle ) -> rhi::IBuffer * {
        NoteUse( handle.mHandle );
        return core::checked_cast<rhi::IBuffer *>( mFrame.mResources.Get( handle.mHandle ).mResource.GetPtr() );
    }

    auto FGPassRecording::GetTexture( FGTextureHandle handle ) -> rhi::ITexture * {
        NoteUse( handle.mHandle );
        return core::checked_cast<rhi::ITexture *>( mFrame.mResources.Get( handle.mHandle ).mResource.GetPtr() );
    }

    auto FGPassRecording::LookUpBuffer( FGBufferHandle handle ) -> rhi::IBuffer * {
        NoteLookUp( handle.mHandle );
        return core::checked_cast<rhi::IBuffer *>( mFrame.mResources.Get( handle.mHandle ).mResource.GetPtr() );
    }

    auto FGPassRecording::LookUpTexture( FGTextureHandle handle ) -> rhi::ITexture * {
        NoteLookUp( handle.mHandle );
        return core::checked_cast<rhi::ITexture *>( mFrame.mResources.Get( handle.mHandle ).mResource.GetPtr() );
    }

    auto FGPassRecording::NoteLookUp( FGResourceHandle handle ) -> void {
        if ( mPass.mType != FGPassType::eTransfer ) {
            NoteUse( handle );
        }
    }

    auto FGPassRecording::NoteUse( FGResourceHandle handle ) -> void {
        if ( handle == FGResources::kInvalidResourceHandle ) {
            return;
        }

        // Declarations name the storage of a texture view.
        handle = mFrame.mResources.GetStorage( handle );

        // Declared uses are the common case and return here.
        if ( mPass.mUses.contains( handle ) || mPass.mFrameUses.contains( handle ) ) {
            return;
        }

        // A declaration bug: the graph records no barrier for the resource and cannot order
        // this pass against its other users, which barrier groups and reordering rely on.
        // Reported once per pass and resource in every build; debug builds stop on it.
        if ( mPass.mUndeclaredUses.insert( handle ).second ) {
            MKT_CORE_LOGGER_ERROR( "Frame graph pass '{}' uses resource '{}' ( handle {} ) without declaring it.",
                mPass.mName.c_str(), mFrame.mResources.Get( handle ).mName.c_str(), handle );
            MKT_ASSERT( false, "A frame graph pass uses a resource it did not declare." );
        }
    }

    auto FGPassRecording::NotePipeline( const FGPipelineHandle pipeline ) -> void {
        auto &pipelines{ mPass.mPipelines };

        if ( eastl::find( pipelines.begin(), pipelines.end(), pipeline.mHandle ) == pipelines.end() ) {
            pipelines.push_back( pipeline.mHandle );
        }
    }

    // The declared use each state of a switchable target stands for.
    static auto GetTargetUsage( const FGTargetUse use ) -> rhi::ResourceUsage {
        switch ( use ) {
            case FGTargetUse::eSampled:
                return GetResourceUsage( FGResourceType::eTexture, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
            case FGTargetUse::eCopySource:
                return GetResourceUsage( FGResourceType::eTexture, FGPipelineStage::eCopy, FGResourceAccess::eRead );
            default:
                return GetResourceUsage( FGResourceType::eTexture, FGPipelineStage::eRenderTarget, FGResourceAccess::eWrite );
        }
    }

    static auto SetTextureBarrier( rhi::ICommandList &commands, rhi::ITexture *texture, const rhi::ResourceUsage &before, const rhi::ResourceUsage &after ) -> void {
        commands.SetBarrier( rhi::BarrierDescription{}.AddTexture( rhi::GetTextureBarrier( texture, before, after ) ) );
    }

    auto FGPassRecording::SwitchTarget( const FGTextureHandle target, const FGTargetUse use ) -> void {
        const auto &switchable{ mPass.mSwitchableTargets };

        if ( eastl::find( switchable.begin(), switchable.end(), target.mHandle ) == switchable.end() ) {
            MKT_ASSERT( use == FGTargetUse::eAttachment, "Only a target declared with SwitchableTarget can be read while its pass records." );
            return;
        }

        auto entry{ eastl::find_if( mTargetUses.begin(), mTargetUses.end(), [target]( const auto &known ) { return known.first.mHandle == target.mHandle; } ) };

        if ( entry == mTargetUses.end() ) {
            // The graph's own barrier made it an attachment before the pass.
            entry = &mTargetUses.emplace_back( target, FGTargetUse::eAttachment );

            if ( use == FGTargetUse::eAttachment ) {
                return;
            }
        }

        // Two reads in a row need nothing; two render scopes still need the first one's writes.
        if ( entry->second == use && use != FGTargetUse::eAttachment ) {
            return;
        }

        SetTextureBarrier( mCommands, GetTexture( target ), GetTargetUsage( entry->second ), GetTargetUsage( use ) );
        entry->second = use;
    }

    auto FGPassRecording::RestoreTargets() -> void {
        for ( const auto &[target, use]: mTargetUses ) {
            if ( use != FGTargetUse::eAttachment ) {
                SetTextureBarrier( mCommands, GetTexture( target ), GetTargetUsage( use ), GetTargetUsage( FGTargetUse::eAttachment ) );
            }
        }

        mTargetUses.clear();
    }

    auto FGPassRecording::SetParameters( const void *data, core::u32 bytes ) -> void {
        if ( !IsBindless() ) {
            MKT_THROW_LOGIC_ERROR( "Graphs without bindless tables have no push constants; use BindConstants." );
        }

        MKT_ASSERT( bytes <= rhi::kMaxPushConstantSize, "Parameters exceed the push-constant block" );

        std::memcpy( mParameters.data(), data, bytes );
        mParameterBytes = bytes;
        mParametersPending = bytes > 0;
    }

    auto FGPassRecording::InvalidateParameters() -> void {
        mParametersPending = mParameterBytes > 0;
    }

    auto FGPassRecording::FlushParameters() -> void {
        if ( !mParametersPending ) {
            return;
        }

        mCommands.SetPushConstants( mFrame.mLayout, mParameters.data(), mParameterBytes, rhi::ShaderFlagsBits::All );
        mParametersPending = false;
    }

    auto FGPassRecording::SetExplicitPipeline( rhi::IPipeline &pipeline ) -> void {
        // Slots belong to the layout they were set for.
        mExplicitPipeline = &pipeline;
        mBindings.mBindings.clear();
        mBindingsPending = false;
    }

    auto FGPassRecording::SetBinding( const rhi::BindingTableItem &item ) -> void {
        if ( !mExplicitPipeline ) {
            MKT_THROW_LOGIC_ERROR( "Bind a fixed-slot pipeline before binding its resources." );
        }

        // Constant, texture and sampler slots are separate register ranges.
        auto &bindings{ mBindings.mBindings };
        const auto same{ eastl::find_if( bindings.begin(), bindings.end(), [&item]( const rhi::BindingTableItem &bound ) {
            return bound.mBindingIndex == item.mBindingIndex && bound.mResourceType == item.mResourceType;
        } ) };

        if ( same != bindings.end() ) {
            *same = item;
        }
        else {
            bindings.push_back( item );
        }

        mBindingsPending = true;
    }

    auto FGPassRecording::FlushBindings() -> void {
        if ( !mBindingsPending ) {
            return;
        }

        auto layout{ mExplicitPipeline->GetPipelineLayout() };
        const auto &layouts{ layout->GetDescription().mBindingLayouts };

        if ( layouts.empty() ) {
            MKT_THROW_LOGIC_ERROR( "Resources were bound to a pipeline that declares no slots." );
        }

        // A new table per change: an earlier draw keeps the table it was recorded with.
        auto table{ mFrame.mDevice->CreateBindingTable( mBindings, layouts.front() ) };

        if ( !table ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot create a fixed-slot binding table." );
        }

        mCommands.BindPipelineResources( rhi::BindResourcesDescription{}
                .AddResourceSet( 0, table.GetPtr() )
                .SetPipelineLayout( layout.GetPtr() )
                .SetBindPoint( mExplicitPipeline->GetPipelineType() ) );
        mBindingsPending = false;
    }

    auto FGPassRecording::PrepareWork() -> void {
        if ( IsBindless() ) {
            FlushParameters();
        }
        else {
            FlushBindings();
        }
    }

    // =================================================
    // PassContext
    // =================================================

    PassContext::PassContext( FGPassRecording &recording )
        : mRecording{ recording } {
    }

    auto PassContext::Find( const rhi::BufferHandle &buffer ) const -> FGBufferHandle {
        return { mRecording.GetResources().Find( buffer.GetPtr() ) };
    }

    auto PassContext::Find( const rhi::TextureHandle &texture ) const -> FGTextureHandle {
        return { mRecording.GetResources().Find( texture.GetPtr() ) };
    }

    auto PassContext::GetAddress( FGBufferHandle buffer ) -> core::u64 {
        return core::as<core::u64>( mRecording.LookUpBuffer( buffer )->GetShaderDeviceAddress() );
    }

    auto PassContext::GetSRV( FGTextureHandle texture ) -> core::u32 {
        return mRecording.GetDescriptors().GetIndex( *mRecording.LookUpTexture( texture ) );
    }

    auto PassContext::GetSRV( FGBufferHandle buffer ) -> core::u32 {
        return mRecording.GetDescriptors().GetIndex( *mRecording.LookUpBuffer( buffer ) );
    }

    auto PassContext::GetSRV( FGAccelerationStructureHandle structure ) -> core::u32 {
        mRecording.NoteLookUp( structure.mHandle );

        auto &resource{ mRecording.GetResources().Get( structure.mHandle ) };
        auto *native{ core::checked_cast<rhi::IAccelerationStructure *>( resource.mResource.GetPtr() ) };

        return mRecording.GetDescriptors().GetIndex( *native );
    }

    auto PassContext::GetRayScene( FGAccelerationStructureHandle structure ) -> core::u64 {
        if ( mRecording.GetCommands().GetOwningDevice()->IsGraphicsApi( rhi::GraphicsAPI::eD3D12 ) ) {
            return GetSRV( structure );
        }

        mRecording.NoteLookUp( structure.mHandle );

        const auto *native{ core::checked_cast<rhi::IAccelerationStructure *>( mRecording.GetResources().Get( structure.mHandle ).mResource.GetPtr() ) };

        return native ? native->GetAddress() : 0;
    }

    auto PassContext::GetUAV( FGTextureHandle texture, core::u32 mip ) -> core::u32 {
        return mRecording.GetDescriptors().GetStorageIndex( *mRecording.LookUpTexture( texture ), mip );
    }

    auto PassContext::GetUAV( FGBufferHandle buffer ) -> core::u32 {
        return mRecording.GetDescriptors().GetStorageIndex( *mRecording.LookUpBuffer( buffer ) );
    }

    auto PassContext::GetSampler( FGSamplerHandle sampler ) -> core::u32 {
        auto &resource{ mRecording.GetResources().Get( sampler.mHandle ) };
        auto *native{ core::checked_cast<rhi::ISampler *>( resource.mResource.GetPtr() ) };

        return mRecording.GetDescriptors().GetIndex( *native );
    }

    auto PassContext::GetExternalSRV( rhi::TextureHandle texture ) -> core::u32 {
        if ( !texture ) {
            MKT_THROW_INVALID_ARGUMENT( "An external texture index requires a texture." );
        }

#if MIKOTO_DEBUG
        // Its owner forgot the upload: only a copy could have filled it, and there was none.
        const auto usage{ texture->GetTextureUsage() };
        const bool needsCopy{ usage.Has( rhi::TextureUsageFlagsBits::CopyDest ) && !( usage & kDrawnUsage ) };

        if ( needsCopy && !texture->IsCopied() ) {
            MKT_CORE_LOGGER_ERROR( "The texture '{}' is sampled, but nothing was ever copied into it.", texture->GetDebugName() );
            texture->MarkCopied();
        }
#endif

        return mRecording.GetDescriptors().GetIndex( *texture );
    }

    auto PassContext::BeginDebugLabel( const eastl::string_view name ) -> void {
        mRecording.GetCommands().BeginDebugLabel( name, rhi::kColorTransparent );

        if ( auto *profiler{ mRecording.GetGpuProfiler() } ) {
            profiler->BeginScope( mRecording.GetCommands(), name );
        }
    }

    auto PassContext::EndDebugLabel() -> void {
        if ( auto *profiler{ mRecording.GetGpuProfiler() } ) {
            profiler->EndScope( mRecording.GetCommands() );
        }

        mRecording.GetCommands().EndDebugLabel();
    }

    // =================================================
    // TransferContext
    // =================================================

    auto TransferContext::Upload( FGBufferHandle buffer, core::usize offset, const void *data, core::usize bytes ) -> void {
        if ( bytes == 0 ) {
            return;
        }

        MKT_ASSERT( data, "A nonempty upload requires CPU data" );
        mRecording.GetCommands().Write( mRecording.GetBuffer( buffer ), offset, data, bytes );
    }

    auto TransferContext::UploadTexture( FGTextureHandle texture, const void *data, core::usize bytes ) -> void {
        MKT_ASSERT( data && bytes > 0, "A texture upload requires CPU data" );
        mRecording.GetCommands().Write( mRecording.GetTexture( texture ), data, bytes );
    }

    auto TransferContext::CopyBuffer( FGBufferHandle source, FGBufferHandle destination ) -> void {
        mRecording.GetCommands().Copy( mRecording.GetBuffer( source ), mRecording.GetBuffer( destination ) );
    }

    auto TransferContext::CopyTextureToBuffer( FGTextureHandle source, FGBufferHandle destination ) -> void {
        mRecording.GetCommands().Copy( mRecording.GetBuffer( destination ), mRecording.GetTexture( source ) );
    }

    auto TransferContext::CopyTexture( FGTextureHandle source, const rhi::TextureSlice &sourceSlice,
        FGTextureHandle destination, const rhi::TextureSlice &destinationSlice ) -> void {
        MKT_ASSERT( source.mHandle != destination.mHandle, "Whole-resource copy barriers require distinct textures" );

        MKT_ASSERT(
            sourceSlice.mWidth == destinationSlice.mWidth &&
            sourceSlice.mHeight == destinationSlice.mHeight &&
            sourceSlice.mDepth == destinationSlice.mDepth,
            "Texture copies require equally sized regions; resampling belongs in a shader pass" );

        mRecording.GetCommands().Copy( mRecording.GetTexture( source ), sourceSlice, mRecording.GetTexture( destination ), destinationSlice );
    }

    auto TransferContext::WriteVideoPicture( rhi::VideoSurfaceHandle picture, FGTextureHandle luma, FGTextureHandle chroma ) -> void {
        mRecording.GetCommands().WriteVideoPicture( picture.GetPtr(), mRecording.GetTexture( luma ), mRecording.GetTexture( chroma ) );
    }

    auto TransferContext::ReadVideoPicture( rhi::VideoEncoderHandle encoder, core::u32 slot ) -> void {
        mRecording.GetCommands().ReadVideoPicture( encoder.GetPtr(), slot );
    }

    auto TransferContext::Resolve( FGTextureHandle source, FGTextureHandle destination ) -> void {
        auto *src{ mRecording.GetTexture( source ) };
        auto *dst{ mRecording.GetTexture( destination ) };

        MKT_ASSERT( src->GetWidth() == dst->GetWidth() && src->GetHeight() == dst->GetHeight(), "Resolve extents must match" );

        const rhi::TextureSlice slice{
            .mWidth = core::as<core::u32>( src->GetWidth() ),
            .mHeight = core::as<core::u32>( src->GetHeight() ),
        };

        mRecording.GetCommands().Resolve( src, slice, dst, slice );
    }

    auto TransferContext::EnsureBufferCapacity( FGBufferHandle buffer, core::usize bytes ) -> bool {
        return mRecording.GetResources().GrowBuffer( buffer, bytes );
    }

    // =================================================
    // ShaderContext
    // =================================================

    auto ShaderContext::Bind( FGPipelineHandle pipeline ) -> void {
        auto &resource{ mRecording.GetResources().Get( pipeline.mHandle ) };
        mRecording.NotePipeline( pipeline );
        Bind( rhi::PipelineHandle{ resource.mResource } );
    }

    auto ShaderContext::Bind( rhi::PipelineHandle pipeline ) -> void {
        auto *native{ pipeline.GetPtr() };
        MKT_ASSERT( native, "Bind a pipeline that exists." );

        if ( !mRecording.IsBindless() ) {
            mRecording.GetCommands().BindPipeline( native );
            mRecording.SetExplicitPipeline( *native );
            return;
        }

        auto table{ mRecording.GetDescriptors().GetTable() };
        auto &commands{ mRecording.GetCommands() };

        // Graphics, compute and ray tracing keep separate binding state: bind the
        // graph's shared layout and table at the pipeline's own bind point.
        commands.BindPipelineResources( rhi::BindResourcesDescription{}
                .AddResourceSet( 0, table.GetPtr() )
                .SetPipelineLayout( &mRecording.GetLayout() )
                .SetBindPoint( native->GetPipelineType() ) );
        commands.BindPipeline( native );

        mRecording.InvalidateParameters();
    }

    auto ShaderContext::BindConstants( core::u32 slot, const void *data, core::usize bytes ) -> void {
        MKT_ASSERT( data && bytes > 0, "Constants require CPU data" );

        // Fresh upload storage: earlier draws keep reading their own bytes.
        auto buffer{ mRecording.GetDevice().CreateBuffer( rhi::BufferCreateDescription{}
                .SetHeapType( rhi::HeapType::eUpload )
                .SetCpuAccessType( rhi::AccessType::eWrite )
                .SetBufferUsage( rhi::BufferUsageFlagsBits::Constant | rhi::BufferUsageFlagsBits::CopyDest )
                .SetResourceType( rhi::ResourceType::eConstantBuffer )
                .SetByteSize( bytes ) ) };

        if ( !buffer ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot create a constant buffer for a fixed-slot binding." );
        }

        mRecording.GetCommands().Write( buffer.GetPtr(), data, bytes );
        mRecording.SetBinding( rhi::BindingTableItem::ConstantBuffer( slot, buffer.GetPtr() ) );
    }

    auto ShaderContext::BindTexture( core::u32 slot, FGTextureHandle texture ) -> void {
        mRecording.SetBinding( rhi::BindingTableItem::TextureSRV( slot, mRecording.GetTexture( texture ) ) );
    }

    auto ShaderContext::BindSampler( core::u32 slot, FGSamplerHandle sampler ) -> void {
        auto &resource{ mRecording.GetResources().Get( sampler.mHandle ) };
        mRecording.SetBinding( rhi::BindingTableItem::Sampler( slot, core::checked_cast<rhi::ISampler *>( resource.mResource.GetPtr() ) ) );
    }

    auto ShaderContext::BindBuffer( core::u32 slot, FGBufferHandle buffer ) -> void {
        mRecording.SetBinding( rhi::BindingTableItem::RawBufferSRV( slot, mRecording.GetBuffer( buffer ) ) );
    }

    auto ShaderContext::BindExternalTexture( core::u32 slot, const rhi::TextureHandle &texture ) -> void {
        if ( !texture ) {
            MKT_THROW_INVALID_ARGUMENT( "An external texture binding requires a texture." );
        }

        // The binding table holds a mutable pointer; the handle's reference keeps the texture alive.
        auto external{ texture };
        mRecording.SetBinding( rhi::BindingTableItem::TextureSRV( slot, external.GetPtr() ) );
    }

    // =================================================
    // ComputeContext
    // =================================================

    auto ComputeContext::Dispatch( core::u32 groupsX, core::u32 groupsY, core::u32 groupsZ ) -> void {
        mRecording.PrepareWork();
        mRecording.GetCommands().Dispatch( groupsX, groupsY, groupsZ );
    }

    auto ComputeContext::DispatchThreads( const core::u32 threads, const core::u32 groupSize ) -> void {
        Dispatch( core::DivideUp( threads, groupSize ), 1, 1 );
    }

    auto ComputeContext::DispatchThreads( const core::uint2 &threads, const core::u32 groupSize ) -> void {
        const auto groups{ core::DivideUp( threads, groupSize ) };
        Dispatch( groups.x, groups.y, 1 );
    }

    auto ComputeContext::DispatchThreads( const core::uint3 &threads, const core::u32 groupSize ) -> void {
        const auto groups{ core::DivideUp( threads, groupSize ) };
        Dispatch( groups.x, groups.y, groups.z );
    }

    auto ComputeContext::DispatchIndirect( FGBufferHandle arguments, core::u32 offset ) -> void {
        mRecording.PrepareWork();
        mRecording.GetCommands().DispatchIndirect( mRecording.GetBuffer( arguments ), offset );
    }

    auto ComputeContext::WaitForWrites( FGTextureHandle texture ) -> void {
        mRecording.GetCommands().SetBarrier( rhi::BarrierDescription{}.AddTexture( rhi::TextureBarrierDescription{}
            .SetTexture( mRecording.GetTexture( texture ) )
            .SetSubresourceSet( rhi::kAllSubResources )
            .SetBeforeStage( rhi::PipelineStageFlagsBits::ComputeShader )
            .SetBeforeAccess( rhi::BarrierAccessFlagsBits::ShaderStorageWrite )
            .SetBeforeLayout( rhi::TextureLayoutBits::UnorderedAccess )
            .SetAfterStage( rhi::PipelineStageFlagsBits::ComputeShader )
            .SetAfterAccess( rhi::BarrierAccessFlagsBits::ShaderStorageRead | rhi::BarrierAccessFlagsBits::ShaderStorageWrite )
            .SetAfterLayout( rhi::TextureLayoutBits::UnorderedAccess ) ) );
    }

    auto ComputeContext::WaitForBufferWrites() -> void {
        rhi::BarrierDescription barrier{};
        barrier.mMemory.push_back( rhi::MemoryBarrierDescription{
            .mStageBefore = rhi::PipelineStageFlagsBits::ComputeShader,
            .mAccessBefore = rhi::BarrierAccessFlagsBits::ShaderStorageWrite,
            .mStageAfter = rhi::PipelineStageFlagsBits::ComputeShader,
            .mAccessAfter = rhi::BarrierAccessFlagsBits::ShaderStorageRead | rhi::BarrierAccessFlagsBits::ShaderStorageWrite,
        } );
        mRecording.GetCommands().SetBarrier( barrier );
    }

    auto ComputeContext::WaitForArguments() -> void {
        rhi::BarrierDescription barrier{};
        barrier.mMemory.push_back( rhi::MemoryBarrierDescription{
            .mStageBefore = rhi::PipelineStageFlagsBits::ComputeShader,
            .mAccessBefore = rhi::BarrierAccessFlagsBits::ShaderStorageWrite,
            .mStageAfter = rhi::PipelineStageFlagsBits::DrawIndirect | rhi::PipelineStageFlagsBits::ComputeShader,
            .mAccessAfter = rhi::BarrierAccessFlagsBits::IndirectCommandRead | rhi::BarrierAccessFlagsBits::ShaderStorageRead | rhi::BarrierAccessFlagsBits::ShaderStorageWrite,
        } );
        mRecording.GetCommands().SetBarrier( barrier );
    }

    // The declared use each state of a texture in a compute task stands for.
    static auto GetComputeUsage( const bool sampled ) -> rhi::ResourceUsage {
        return GetResourceUsage( FGResourceType::eTexture, FGPipelineStage::eComputeShader, sampled ? FGResourceAccess::eRead : FGResourceAccess::eWrite );
    }

    auto ComputeContext::SetTextureSampled( const FGTextureHandle texture, const bool sampled ) -> void {
        SetTextureBarrier( mRecording.GetCommands(), mRecording.GetTexture( texture ), GetComputeUsage( !sampled ), GetComputeUsage( sampled ) );
    }

    // Compute work before the copy, and after it.
    static auto MakeCopyBarrier( bool before ) -> rhi::BarrierDescription {
        const auto shader{ rhi::BarrierAccessFlagsBits::ShaderStorageRead | rhi::BarrierAccessFlagsBits::ShaderStorageWrite };
        const auto copy{ rhi::BarrierAccessFlagsBits::TransferRead | rhi::BarrierAccessFlagsBits::TransferWrite };

        rhi::BarrierDescription barrier{};
        barrier.mMemory.push_back( rhi::MemoryBarrierDescription{
            .mStageBefore = before ? rhi::PipelineStageFlagsBits::ComputeShader : rhi::PipelineStageFlagsBits::Copy,
            .mAccessBefore = before ? shader : copy,
            .mStageAfter = before ? rhi::PipelineStageFlagsBits::Copy : rhi::PipelineStageFlagsBits::ComputeShader,
            .mAccessAfter = before ? copy : shader,
        } );

        return barrier;
    }

    auto ComputeContext::WriteBuffer( const FGBufferHandle buffer, const core::usize offset, const void *data, const core::usize bytes ) -> void {
        if ( !data || bytes == 0 ) {
            return;
        }

        auto &commands{ mRecording.GetCommands() };
        commands.SetBarrier( MakeCopyBarrier( true ) );
        commands.Write( mRecording.GetBuffer( buffer ), offset, data, bytes );
        commands.SetBarrier( MakeCopyBarrier( false ) );
    }

    auto ComputeContext::ReadBuffer( const FGBufferHandle buffer, rhi::BufferHandle destination ) -> void {
        auto &commands{ mRecording.GetCommands() };
        commands.SetBarrier( MakeCopyBarrier( true ) );
        commands.Copy( mRecording.GetBuffer( buffer ), destination.GetPtr() );
        commands.SetBarrier( MakeCopyBarrier( false ) );
    }

    auto ComputeContext::DispatchExternalCompute( const ExternalComputeDispatch &dispatch ) -> void {
        MKT_ASSERT( dispatch.mDevice && dispatch.mPipeline, "External compute requires a device and pipeline." );

        constexpr core::u32 kResourceSet{ 0 };
        constexpr core::u32 kConstantSet{ 1 };
        constexpr core::usize kMaxTransitions{ 64 };

        auto &commands{ mRecording.GetCommands() };

        BindingTableDescription resources{};
        BindingTableDescription constants{};
        BarrierDescription before{};
        BarrierDescription after{};
        eastl::fixed_hash_set<FGResourceHandle, kMaxTransitions> transitioned{};

        // The pass holds these as storage images. Sampled ones become shader resources for the
        // dispatch and storage images again after it.
        const auto storage{ GetComputeUsage( false ) };
        const auto sampled{ GetComputeUsage( true ) };

        for ( const auto &input: dispatch.mTextures ) {
            auto *texture{ mRecording.GetTexture( input.mTexture ) };

            resources.AddItem( input.mStorage ? BindingTableItem::TextureUAV( input.mSlot, texture ) : BindingTableItem::TextureSRV( input.mSlot, texture ) );

            if ( input.mInternal && transitioned.insert( input.mTexture.mHandle ).second ) {
                before.AddTexture( rhi::GetTextureBarrier( texture, storage, input.mStorage ? storage : sampled ) );

                if ( !input.mStorage ) {
                    after.AddTexture( rhi::GetTextureBarrier( texture, sampled, storage ) );
                }
            }
        }

        if ( !before.mTextures.empty() ) {
            commands.SetBarrier( before );
        }

        constants.AddItem( BindingTableItem::ConstantBuffer( dispatch.mConstantSlot, mRecording.GetBuffer( dispatch.mConstants ) ) );

        for ( core::u32 i{}; i < dispatch.mSamplers.size(); ++i ) {
            auto sampler{ dispatch.mSamplers[i] };
            constants.AddItem( BindingTableItem::Sampler( dispatch.mSamplerSlot + i, sampler.GetPtr() ) );
        }

        auto resourceTable{ dispatch.mDevice->CreateBindingTable( resources, dispatch.mResourceLayout ) };
        auto constantTable{ dispatch.mDevice->CreateBindingTable( constants, dispatch.mConstantLayout ) };
        auto pipeline{ dispatch.mPipeline };

        commands.BindPipeline( pipeline.GetPtr() );
        commands.BindPipelineResources( BindResourcesDescription{}
                .SetPipelineLayout( pipeline->GetPipelineLayout().GetPtr() )
                .SetBindPoint( PipelineType::eCompute )
                .AddResourceSet( kResourceSet, resourceTable.GetPtr() )
                .AddResourceSet( kConstantSet, constantTable.GetPtr() ) );
        commands.Dispatch( dispatch.mGroups.x, dispatch.mGroups.y, dispatch.mGroups.z );

        if ( !after.mTextures.empty() ) {
            commands.SetBarrier( after );
        }

        // The SDK pipeline used a layout of its own.
        mRecording.InvalidateParameters();
    }

    static auto GetNativeDenoiser( FGPassRecording &recording, FGDenoiserHandle denoiser ) -> rhi::DenoiserBase * {
        recording.NoteUse( denoiser.mHandle );
        return core::checked_cast<rhi::DenoiserBase *>( recording.GetResources().Get( denoiser.mHandle ).mResource.GetPtr() );
    }

    static auto ResolveDenoiserDispatch( FGPassRecording &recording, const FGDenoiserDispatch &dispatch ) -> rhi::DenoiserDispatch {
        const auto texture{ [&recording]( FGTextureHandle handle ) -> rhi::ITexture * {
            return handle.mHandle ? recording.GetTexture( handle ) : nullptr;
        } };

        return rhi::DenoiserDispatch{
            .mColor = texture( dispatch.mColor ),
            .mDiffuseAlbedo = texture( dispatch.mDiffuseAlbedo ),
            .mSpecularAlbedo = texture( dispatch.mSpecularAlbedo ),
            .mNormalRoughness = texture( dispatch.mNormalRoughness ),
            .mDepth = texture( dispatch.mDepth ),
            .mMotion = texture( dispatch.mMotion ),
            .mSpecularHitDistance = texture( dispatch.mSpecularHitDistance ),
            .mExposure = texture( dispatch.mExposure ),
            .mOutput = texture( dispatch.mOutput ),
            .mFrame = dispatch.mFrame,
        };
    }

    auto ComputeContext::InitializeDenoiser( FGDenoiserHandle denoiser ) -> bool {
        const bool initialized{ mRecording.GetCommands().InitializeDenoiser( GetNativeDenoiser( mRecording, denoiser ) ) };

        mRecording.InvalidateParameters();
        return initialized;
    }

    auto ComputeContext::DispatchDenoiser( FGDenoiserHandle denoiser, const FGDenoiserDispatch &dispatch ) -> rhi::DenoiserResult {
        const auto result{ mRecording.GetCommands().DispatchDenoiser( GetNativeDenoiser( mRecording, denoiser ), ResolveDenoiserDispatch( mRecording, dispatch ) ) };

        mRecording.InvalidateParameters();
        return result;
    }

    auto ComputeContext::GetDenoiserError( FGDenoiserHandle denoiser ) -> eastl::string {
        return GetNativeDenoiser( mRecording, denoiser )->GetError();
    }

    // =================================================
    // RayTracingContext
    // =================================================

    auto RayTracingContext::BindShaderTable( FGShaderTableHandle table ) -> void {
        rhi::ShaderTableHandle native{ mRecording.GetResources().Get( table.mHandle ).mResource };
        mRecording.GetCommands().BindShaderTable( native.GetPtr() );
    }

    auto RayTracingContext::DispatchRays( core::u32 width, core::u32 height ) -> void {
        mRecording.PrepareWork();
        mRecording.GetCommands().DispatchRays( { .mWidth = width, .mHeight = height } );
    }

    auto RayTracingContext::MeasureClusters( const eastl::span<const rhi::ClusterGeometry> clusters, const rhi::BufferHandle &sizes,
        const rhi::QueryPoolHandle &answered ) -> void {
        auto &commands{ mRecording.GetCommands() };
        auto readback{ sizes };
        auto time{ answered };
        auto measured{ commands.GetOwningDevice()->CreateBuffer( rhi::BufferCreateDescription{}
            .SetName( "Ray-Tracing Cluster Sizes" )
            .SetByteSize( readback->GetSizeBytes() )
            .SetResourceType( rhi::ResourceType::eRawBuffer_UAV )
            .SetBufferUsage( rhi::BufferUsageFlagsBits::AccelStructureStorage | rhi::BufferUsageFlagsBits::CopySource ) ) };

        commands.MeasureClusters( clusters, measured.GetPtr() );
        commands.Copy( measured.GetPtr(), readback.GetPtr() );
        commands.SetBarrier( rhi::BarrierDescription{}.AddBuffer( rhi::BufferBarrierDescription{}
            .SetBuffer( readback.GetPtr() )
            .SetBeforeStage( rhi::PipelineStageFlagsBits::Copy )
            .SetBeforeAccess( rhi::BarrierAccessFlagsBits::TransferWrite )
            .SetAfterStage( rhi::PipelineStageFlagsBits::Host )
            .SetAfterAccess( rhi::BarrierAccessFlagsBits::HostRead ) ) );
        commands.WriteTimestamp( time.GetPtr(), 0 );
    }

    auto RayTracingContext::BuildClusters( const eastl::span<const rhi::ClusterGeometry> clusters, const eastl::span<const rhi::AccelStructureHandle> bottomLevels ) -> void {
        const memory::AllocationScope memoryOwner{ "Renderer/Ray tracing" };
        auto &commands{ mRecording.GetCommands() };
        eastl::vector<rhi::AccelStructureBuild> builds{};
        builds.reserve( bottomLevels.size() );

        for ( auto structure: bottomLevels ) {
            builds.push_back( { .mStructure = structure.GetPtr() } );
        }

        commands.BuildClusters( clusters );
        commands.Build( builds );
    }

    // A bottom level reads its vertices and indices through device addresses, so a range past
    // its buffers is not caught by the driver: the GPU faults and the device is lost. Refuse it
    // here; the caller reports the error and skips tracing.
    static auto CheckAccelerationGeometry( const FGAccelerationGeometry &geometry, core::usize slot,
        const rhi::BufferHandle &vertices, const rhi::BufferHandle &indices ) -> void {
        constexpr core::usize kIndexBytes{ sizeof( core::u32 ) };

        if ( !vertices || !indices ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Acceleration geometry {} (source {}) has no {} buffer.",
                slot, geometry.mSource, vertices ? "index" : "vertex" ).c_str() );
        }

        const core::usize vertexEnd{ core::usize{ geometry.mVertexOffset } + core::usize{ geometry.mVertexCount } * geometry.mVertexStride };
        const core::usize indexEnd{ ( core::usize{ geometry.mFirstIndex } + geometry.mIndexCount ) * kIndexBytes };

        if ( vertexEnd > vertices->GetSizeBytes() || indexEnd > indices->GetSizeBytes() ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Acceleration geometry {} (source {}, revision {}) reads past its buffers: "
                "vertices end at byte {} of {}, indices at byte {} of {}.",
                slot, geometry.mSource, geometry.mRevision, vertexEnd, vertices->GetSizeBytes(), indexEnd, indices->GetSizeBytes() ).c_str() );
        }
    }

    // A structure whose boxes only follow is built anew after this many frames, at most twice as many.
    static constexpr core::u32 kRefitsBeforeRebuild{ 120 };
    static constexpr core::u32 kMaxRebuildsPerFrame{ 4 };
    static constexpr core::usize kMaxCompactionsPerBuild{ 65536 };

    // Replaces bottom levels by copies without the room a build has to leave. NVIDIA names savings of up to about half.
    static auto CompactBottomLevels( rhi::IGpuDevice &device, rhi::ICommandList &commands, FGSharedAccelerationStorage &storage ) -> void {
        eastl::hash_map<const rhi::IAccelerationStructure *, rhi::AccelStructureHandle> copies{};

        for ( auto pending{ storage.mCompactions.begin() }; pending != storage.mCompactions.end(); ) {
            eastl::vector<core::u64> sizes( pending->mStructures.size() );

            if ( !pending->mSizes->Read( 0, sizes ) ) {
                ++pending;
                continue;
            }

            // Most of them may be gone from the scene by now.
            for ( auto &entry: storage.mBottomLevels ) {
                const auto found{ eastl::find( pending->mStructures.begin(), pending->mStructures.end(), entry.mStructure ) };

                if ( found == pending->mStructures.end() || copies.find( entry.mStructure.GetPtr() ) != copies.end() ) {
                    continue;
                }

                auto copy{ device.CreateAccelStructure( rhi::AccelStructureCreateDescription{
                    .mType = rhi::AccelStructureType::eBottomLevel,
                    .mCompactedSize = core::as<core::usize>( sizes[found - pending->mStructures.begin()] ),
                } ) };
                commands.Compact( entry.mStructure.GetPtr(), copy.GetPtr() );
                copies.emplace( entry.mStructure.GetPtr(), eastl::move( copy ) );
            }

            pending = storage.mCompactions.erase( pending );
        }

        for ( auto &entry: storage.mBottomLevels ) {
            if ( const auto copy{ copies.find( entry.mStructure.GetPtr() ) }; copy != copies.end() ) {
                entry.mStructure = copy->second;
            }
        }
    }

    // What last build's structures hold, and which shapes they follow.
    struct KnownBottomLevels {
        eastl::hash_map<core::u64, FGCachedBottomLevel> mByRevision{};
        eastl::hash_map<core::u64, FGCachedBottomLevel> mByShape{};

        explicit KnownBottomLevels( const eastl::vector<FGCachedBottomLevel> &previous ) {
            for ( const auto &entry: previous ) {
                if ( entry.mRevision && entry.mStructure ) {
                    mByRevision.emplace( entry.mRevision, entry );
                }

                if ( entry.mShape && entry.mStructure ) {
                    mByShape.emplace( entry.mShape, entry );
                }
            }
        }

        /** The structure that holds the geometry as it is, or null. */
        MKT_NODISCARD auto FindSame( const FGAccelerationGeometry &geometry ) const -> const FGCachedBottomLevel * {
            const auto found{ geometry.mRevision ? mByRevision.find( geometry.mRevision ) : mByRevision.end() };
            return found != mByRevision.end() && found->second.CanReuse( geometry ) ? MKT_ADDRESSOF( found->second ) : nullptr;
        }

        /** The structure that can be built again for the geometry's new vertices, or null. */
        MKT_NODISCARD auto FindShape( const FGAccelerationGeometry &geometry, const rhi::BufferHandle &vertices, const rhi::BufferHandle &indices ) const
            -> const FGCachedBottomLevel * {
            const auto found{ geometry.mShape ? mByShape.find( geometry.mShape ) : mByShape.end() };
            return found != mByShape.end() && found->second.CanUpdate( geometry, vertices, indices ) ? MKT_ADDRESSOF( found->second ) : nullptr;
        }
    };

    static auto CreateBottomLevel( rhi::IGpuDevice &device, const FGAccelerationGeometry &geometry, const rhi::BufferHandle &vertices, const rhi::BufferHandle &indices )
        -> FGCachedBottomLevel {
        return FGCachedBottomLevel{
            .mRevision = geometry.mRevision,
            .mShape = geometry.mShape,
            .mVertices = vertices,
            .mIndices = indices,
            .mFirstIndex = geometry.mFirstIndex,
            .mIndexCount = geometry.mIndexCount,
            .mVertexOffset = geometry.mVertexOffset,
            .mVertexCount = geometry.mVertexCount,
            .mVertexStride = geometry.mVertexStride,
            .mOpacityMicromap = geometry.mOpacityMicromap,
            .mStructure = device.CreateAccelStructure( rhi::AccelStructureCreateDescription{
                .mType = rhi::AccelStructureType::eBottomLevel,
                .mVertices = vertices,
                .mIndices = indices,
                .mVertexCount = geometry.mVertexCount,
                .mVertexStride = geometry.mVertexStride,
                .mIndexCount = geometry.mIndexCount,
                .mIsTubes = geometry.mIsTubes,
                .mVertexOffset = geometry.mVertexOffset,
                .mIndexOffset = core::usize{ geometry.mFirstIndex } * sizeof( core::u32 ),
                .mOpacityMicromap = geometry.mOpacityMicromap,
                .mUpdate = geometry.mUpdate,
            } ),
        };
    }

    // Asks how small the structures could be ( CompactBottomLevels ).
    static auto MeasureBottomLevels( rhi::IGpuDevice &device, rhi::ICommandList &commands, FGSharedAccelerationStorage &storage,
        eastl::vector<rhi::AccelStructureHandle> structures ) -> void {
        if ( structures.empty() ) {
            return;
        }

        auto sizes{ device.CreateQueryPool( rhi::QueryPoolDescription{
            .mType = rhi::QueryType::eCompactedSize,
            .mCount = core::as<core::u32>( structures.size() ),
        } ) };

        if ( !sizes ) {
            return;
        }

        eastl::vector<rhi::IAccelerationStructure *> natives{};

        for ( auto &structure: structures ) {
            natives.push_back( structure.GetPtr() );
        }

        commands.WriteCompactedSizes( natives, sizes.GetPtr(), 0 );
        storage.mCompactions.push_back( FGPendingCompaction{ .mSizes = eastl::move( sizes ), .mStructures = eastl::move( structures ) } );
    }

    using GeometryBuffers = eastl::pair<rhi::BufferHandle, rhi::BufferHandle>;// vertices, indices

    /**
     * Gives each geometry its bottom level ( FGSharedAccelerationStorage::mBottomLevels ), and builds those that changed.
     *
     * Instances of the same shape share one: N copies of a rock are one build and one allocation, placed N times by the top
     * level. A shape keeps its own while instances are added, removed or reordered.
     */
    static auto BuildBottomLevels( rhi::IGpuDevice &device, rhi::ICommandList &commands, FGSharedAccelerationStorage &storage,
        eastl::span<const GeometryBuffers> buffers, eastl::span<const FGAccelerationGeometry> geometries ) -> eastl::vector<rhi::AccelStructureBuild> {
        KnownBottomLevels known{ storage.mBottomLevels };
        eastl::vector<rhi::AccelStructureBuild> builds{};
        eastl::vector<rhi::AccelStructureHandle> newOnes{};
        core::u32 rebuilds{};

        // Until the end: what the GPU Device may still trace must not go while this looks for it.
        const auto previous{ eastl::move( storage.mBottomLevels ) };
        storage.mBottomLevels.clear();
        storage.mBottomLevels.reserve( geometries.size() );

        for ( core::usize slot{}; slot < geometries.size(); ++slot ) {
            const auto &geometry{ geometries[slot] };
            auto &entry{ storage.mBottomLevels.emplace_back() };

            if ( geometry.mIsMadeElsewhere ) {
                entry.mStructure = geometry.mBottomLevel;
                continue;
            }

            if ( const auto *same{ known.FindSame( geometry ) } ) {
                entry = *same;
                continue;
            }

            MKT_ASSERT( geometry.mSource < buffers.size(), "Acceleration geometry names a missing source" );
            const auto &[vertices, indices]{ buffers[geometry.mSource] };

            if ( const auto *kept{ known.FindShape( geometry, vertices, indices ) } ) {
                entry = *kept;

                // Boxes that only follow grow loose over time. A few at most are built anew per frame, and
                // shapes that started together don't get there together.
                const bool mayRefit{ geometry.mUpdate == rhi::AccelStructureUpdate::eRefit };
                const auto limit{ kRefitsBeforeRebuild + core::as<core::u32>( geometry.mShape % kRefitsBeforeRebuild ) };
                const bool isRefit{ mayRefit && ( entry.mRefits < limit || rebuilds == kMaxRebuildsPerFrame ) };

                rebuilds += mayRefit && !isRefit ? 1 : 0;
                entry.mRefits = isRefit ? entry.mRefits + 1 : 0;
                entry.mRevision = geometry.mRevision;
                builds.push_back( { .mStructure = entry.mStructure.GetPtr(), .mIsRefit = isRefit } );
            }
            else {
                CheckAccelerationGeometry( geometry, slot, vertices, indices );
                entry = CreateBottomLevel( device, geometry, vertices, indices );
                builds.push_back( { .mStructure = entry.mStructure.GetPtr() } );

                // One that changes stays as large as it is.
                if ( !geometry.mShape && newOnes.size() < kMaxCompactionsPerBuild ) {
                    newOnes.push_back( entry.mStructure );
                }
            }

            if ( geometry.mRevision ) {
                known.mByRevision[geometry.mRevision] = entry;
            }
        }

        commands.Build( builds );
        MeasureBottomLevels( device, commands, storage, eastl::move( newOnes ) );

        return builds;
    }

    // The scene above: each geometry once more, as an instance of its bottom level.
    static auto BuildScene( rhi::IGpuDevice &device, rhi::ICommandList &commands, FGSharedAccelerationStorage &storage,
        eastl::span<const FGAccelerationGeometry> geometries, eastl::span<const rhi::AccelStructureBuild> builds, const bool usesPartitions ) -> rhi::AccelStructureHandle {
        rhi::AccelStructureCreateDescription scene{ .mType = rhi::AccelStructureType::eTopLevel };
        scene.mInstances.reserve( geometries.size() );

        for ( core::usize slot{}; slot < geometries.size(); ++slot ) {
            const auto &geometry{ geometries[slot] };

            scene.mInstances.push_back( rhi::RayTracingInstance{
                .mBottomLevel = storage.mBottomLevels[slot].mStructure,
                .mTransform = geometry.mTransform,
                .mInstanceID = geometry.mInstanceID,
                .mMask = geometry.mMask,
                .mIsDoubleSided = geometry.mIsDoubleSided,
                .mIsOpaque = geometry.mIsOpaque,
            } );
        }

        if ( usesPartitions && RayScenePartitions::IsSupported( device ) ) {
            eastl::vector<const rhi::IAccelerationStructure *> rebuilt{};

            for ( const auto &build: builds ) {
                rebuilt.push_back( build.mStructure );
            }

            if ( auto structure{ storage.mPartitions.Build( commands, scene.mInstances, rebuilt ) } ) {
                return structure;
            }
        }
        else {
            storage.mPartitions.Clear();
        }

        auto structure{ device.CreateAccelStructure( scene ) };
        const rhi::AccelStructureBuild build{ .mStructure = structure.GetPtr() };
        commands.Build( { &build, 1 } );

        return structure;
    }

    auto RayTracingContext::BuildAccelerationStructures(
        FGAccelerationStructureHandle handle,
        eastl::span<const FGAccelerationSource> sources,
        eastl::span<const FGAccelerationGeometry> geometries,
        const bool usesPartitions ) -> void {
        const memory::AllocationScope memoryOwner{ "Renderer/Ray tracing" };
        MKT_BEGIN_PROFILER();

        auto &commands{ mRecording.GetCommands() };
        auto &resources{ mRecording.GetResources() };
        auto &device{ *commands.GetOwningDevice() };

        // Resolve each source once; geometries only name the pair they read.
        eastl::vector<GeometryBuffers> buffers{};
        buffers.reserve( sources.size() );

        for ( const auto &source: sources ) {
            buffers.emplace_back( rhi::BufferHandle{ resources.Get( source.mVertices.mHandle ).mResource },
                rhi::BufferHandle{ resources.Get( source.mIndices.mHandle ).mResource } );
        }

        auto &resource{ resources.Get( handle.mHandle ) };

        // Graph-created structures keep their cache in storage of their own.
        if ( !resource.mSharedAcceleration ) {
            resource.mSharedAcceleration = eastl::make_shared<FGSharedAccelerationStorage>();
        }

        // All bottom levels side by side, then the scene of them.
        // https://developer.nvidia.com/blog/best-practices-for-using-nvidia-rtx-ray-tracing-updated/
        auto &storage{ *resource.mSharedAcceleration };
        CompactBottomLevels( device, commands, storage );
        const auto builds{ BuildBottomLevels( device, commands, storage, buffers, geometries ) };

        // Publishing the result keeps descriptor allocation lazy until its first shader use.
        resources.SetResource( handle.mHandle, BuildScene( device, commands, storage, geometries, builds, usesPartitions ) );
    }

    // =================================================
    // RasterContext
    // =================================================

    auto RasterContext::BeginRender( const RenderBeginDescription &description ) -> void {
        auto &resources{ mRecording.GetResources() };
        auto pass{ rhi::RenderPassDescription{}.SetRenderArea( description.mRenderArea ) };

        if ( description.mDepthTarget.mRenderTarget.mHandle != FGResources::kInvalidResourceHandle ) {
            mRecording.NoteUse( description.mDepthTarget.mRenderTarget.mHandle );
            pass.AddDepthTarget( resources.Get( description.mDepthTarget.mRenderTarget.mHandle ).mResource, description.mDepthTarget.mLoadOp );
        }

        for ( const auto &target: description.mCurrentRenderTargets ) {
            rhi::TextureHandle texture{ resources.Get( target.mRenderTarget.mHandle ).mResource };

            if ( texture.IsEmpty() ) {
                continue;
            }

            mRecording.NoteUse( target.mRenderTarget.mHandle );
            mRecording.SwitchTarget( target.mRenderTarget, FGTargetUse::eAttachment );

            // One mip and one array slice (a cube face) per attachment.
            pass.AddRenderTarget( texture, target.mClearColor, target.mLoadOp,
                rhi::TextureSubresourceSet{ target.mMipLevel, 1, target.mFaceIndex, 1 } );
        }

        mRecording.GetCommands().BeginRenderPass( pass );
    }

    auto RasterContext::MakeTargetReadable( const FGTextureHandle target ) -> void {
        mRecording.SwitchTarget( target, FGTargetUse::eSampled );
    }

    auto RasterContext::CopyTarget( const FGTextureHandle target, const rhi::TextureSlice &region, const rhi::TextureHandle &destination ) -> void {
        const rhi::TextureSlice corner{ .mWidth = region.mWidth, .mHeight = region.mHeight };
        rhi::TextureHandle owned{ destination };
        auto *texture{ owned.GetPtr() };
        auto &commands{ mRecording.GetCommands() };

        // Outside the graph, another pass may still be sampling it.
        constexpr rhi::ResourceUsage readable{
            .mStages = rhi::PipelineStageFlagsBits::AllCommands,
            .mAccess = rhi::BarrierAccessFlagsBits::ShaderSampledRead,
            .mLayout = rhi::TextureLayoutBits::ShaderResource,
        };
        constexpr rhi::ResourceUsage written{
            .mStages = rhi::PipelineStageFlagsBits::Copy,
            .mAccess = rhi::BarrierAccessFlagsBits::TransferWrite,
            .mLayout = rhi::TextureLayoutBits::CopyDest,
        };

        mRecording.SwitchTarget( target, FGTargetUse::eCopySource );
        SetTextureBarrier( commands, texture, readable, written );
        commands.Copy( mRecording.GetTexture( target ), region, texture, corner );
        SetTextureBarrier( commands, texture, written, readable );
    }

    auto RasterContext::EndRender() -> void {
        mRecording.GetCommands().EndRenderPass();
    }

    auto RasterContext::SetViewport( const rhi::ViewportState &viewport ) -> void {
        mRecording.GetCommands().SetViewportState( viewport );
    }

    auto RasterContext::SetLineWidth( core::f32 width ) -> void {
        mRecording.GetCommands().SetPolygonLineWidth( width );
    }

    auto RasterContext::Draw( core::u32 vertexCount, core::u32 instanceCount ) -> void {
        mRecording.PrepareWork();
        mRecording.GetCommands().Draw( rhi::DrawArguments{}
                .SetVertexCount( vertexCount )
                .SetInstanceCount( instanceCount ) );
    }

    auto RasterContext::BindVertexBuffer( const FGBufferHandle buffer, const core::u32 stride, const core::u32 slot, const core::u64 offset ) -> void {
        mRecording.GetCommands().BindVertexBuffer( rhi::VertexBufferBinding{
            .mBuffer = mRecording.GetBuffer( buffer ),
            .mSlot = slot,
            .mOffset = offset,
            .mElementStride = stride,
        } );
    }

    auto RasterContext::BindIndexBuffer( const FGBufferHandle buffer ) -> void {
        mRecording.GetCommands().BindIndexBuffer( mRecording.GetBuffer( buffer ) );
    }

    auto RasterContext::DrawIndexed( const core::u32 indexCount, const core::u32 instanceCount, const core::u32 firstIndex, const core::i32 vertexOffset ) -> void {
        mRecording.PrepareWork();
        mRecording.GetCommands().DrawIndexed( rhi::DrawArguments{}
                .SetIndexCount( indexCount )
                .SetInstanceCount( instanceCount )
                .SetFirstIndex( firstIndex )
                .SetVertexOffset( vertexOffset ) );
    }

    auto RasterContext::DrawIndirect( const DrawIndirectState &state ) -> void {
        if ( state.mInstanceCount == 0 ) {
            return;
        }

        auto &commands{ mRecording.GetCommands() };

        mRecording.PrepareWork();
        commands.BindIndirectBuffer( mRecording.GetBuffer( state.mIndirectBuffer ) );
        commands.DrawIndirect( state.mFirstDraw * sizeof( DrawIndirectCommand ), state.mInstanceCount );
    }

    auto RasterContext::DrawIndexedIndirect( const DrawIndexedIndirectState &state ) -> void {
        if ( state.mDrawCount == 0 ) {
            return;
        }

        auto &commands{ mRecording.GetCommands() };
        const auto offset{ state.mFirstDraw * sizeof( DrawIndexedIndirectCommand ) };

        mRecording.PrepareWork();
        commands.BindIndexBuffer( mRecording.GetBuffer( state.mIndexBuffer ) );
        commands.BindIndirectBuffer( mRecording.GetBuffer( state.mIndirectBuffer ) );

        if ( state.mCountBuffer.mHandle ) {
            commands.DrawIndexedIndirectCount( mRecording.GetBuffer( state.mCountBuffer ), offset, state.mCountOffset, state.mDrawCount );
        }
        else {
            commands.DrawIndexedIndirect( offset, state.mDrawCount );
        }
    }

    auto RasterContext::DispatchMesh( core::u32 groupsX, core::u32 groupsY, core::u32 groupsZ ) -> void {
        mRecording.PrepareWork();
        mRecording.GetCommands().DispatchMesh( groupsX, groupsY, groupsZ );
    }

    auto RasterContext::DispatchMeshIndirect( FGBufferHandle arguments, core::u32 offset ) -> void {
        mRecording.PrepareWork();
        mRecording.GetCommands().DispatchMeshIndirect( mRecording.GetBuffer( arguments ), offset );
    }

    // =================================================
    // VideoDecodeContext
    // =================================================

    VideoDecodeContext::VideoDecodeContext( FGPassRecording &recording )
        : mRecording{ recording } {
    }

    auto VideoDecodeContext::DecodeVideo( const rhi::VideoDecodeDescription &description ) -> void {
        mRecording.GetCommands().DecodeVideo( description );
    }

    // =================================================
    // VideoEncodeContext
    // =================================================

    VideoEncodeContext::VideoEncodeContext( FGPassRecording &recording )
        : mRecording{ recording } {
    }

    auto VideoEncodeContext::EncodeVideo( const rhi::VideoEncodeDescription &description ) -> void {
        mRecording.GetCommands().EncodeVideo( description );
    }

    // =================================================
    // BufferUploadBatch
    // =================================================

    auto BufferUploadBatch::Clear() -> void {
        mRecords.clear();
        mBytes.clear();
    }

    auto BufferUploadBatch::Upload( FGBufferHandle buffer, core::usize offset, const void *data, core::usize bytes ) -> void {
        if ( bytes == 0 ) {
            return;
        }

        MKT_ASSERT( data, "A nonempty upload requires CPU data" );

        const auto *source{ static_cast<const core::ubyte *>( data ) };

        mRecords.push_back( Record{
            .mBuffer = buffer,
            .mOffset = offset,
            .mFirstByte = mBytes.size(),
            .mByteCount = bytes,
        } );

        mBytes.insert( mBytes.end(), source, source + bytes );
    }

    auto BufferUploadBatch::Submit( TransferContext &context ) -> void {
        for ( const auto &record: mRecords ) {
            context.Upload( record.mBuffer, record.mOffset, mBytes.data() + record.mFirstByte, record.mByteCount );
        }

        Clear();
    }

    auto BufferUploadBatch::IsEmpty() const -> bool {
        return mRecords.empty();
    }
}// namespace mikoto::graphics
