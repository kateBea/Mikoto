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
#include <EASTL/utility.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <FrameGraph/FGTask.hh>

namespace mikoto::graphics {

    // =================================================
    // What a module declares
    // =================================================

    FGTask::FGTask( eastl::string_view name, eastl::string_view group, FGPassType type, FGPipelineStage defaultStage )
        : mName{ name },
          mGroup{ group },
          mPassType{ type },
          mDefaultStage{ defaultStage } {
    }

    auto FGTask::Raster( eastl::string_view name, eastl::string_view group ) -> FGTask {
        return FGTask{ name, group, FGPassType::eGraphics, FGPipelineStage::ePixelShader };
    }

    auto FGTask::Compute( eastl::string_view name, eastl::string_view group ) -> FGTask {
        return FGTask{ name, group, FGPassType::eCompute, FGPipelineStage::eComputeShader };
    }

    auto FGTask::RayTracing( eastl::string_view name, eastl::string_view group ) -> FGTask {
        return FGTask{ name, group, FGPassType::eRayTracing, FGPipelineStage::eRayTracingShader };
    }

    auto FGTask::Transfer( eastl::string_view name, eastl::string_view group ) -> FGTask {
        return FGTask{ name, group, FGPassType::eTransfer, FGPipelineStage::eCopy };
    }

    auto FGTask::VideoDecode( eastl::string_view name, eastl::string_view group ) -> FGTask {
        return FGTask{ name, group, FGPassType::eVideoDecode, FGPipelineStage::eVideoDecodeOutput };
    }

    auto FGTask::VideoEncode( eastl::string_view name, eastl::string_view group ) -> FGTask {
        return FGTask{ name, group, FGPassType::eVideoEncode, FGPipelineStage::eVideoEncodeSource };
    }

    auto FGTask::General( eastl::string_view name, eastl::string_view group ) -> FGTask {
        return FGTask{ name, group, FGPassType::eGeneric, FGPipelineStage::eUnknown };
    }

    auto FGTask::Use( FGResourceHandle handle, FGResourceType type, FGPipelineStage stage, FGResourceAccess access, const bool isList ) -> FGTask & {
        mUses.push_back( FGTaskUse{
            .mHandle = handle,
            .mType = type,
            .mStage = stage,
            .mAccess = access,
            .mIsList = isList,
        } );

        return *this;
    }

    auto FGTask::Reads( FGTextureHandle texture ) -> FGTask & {
        return Use( texture.mHandle, FGResourceType::eTexture, mDefaultStage, FGResourceAccess::eRead );
    }

    auto FGTask::Reads( FGBufferHandle buffer ) -> FGTask & {
        return Use( buffer.mHandle, FGResourceType::eBuffer, mDefaultStage, FGResourceAccess::eRead );
    }

    auto FGTask::Reads( FGPipelineStage stage, FGTextureHandle texture ) -> FGTask & {
        return Use( texture.mHandle, FGResourceType::eTexture, stage, FGResourceAccess::eRead );
    }

    auto FGTask::Reads( FGPipelineStage stage, FGBufferHandle buffer ) -> FGTask & {
        return Use( buffer.mHandle, FGResourceType::eBuffer, stage, FGResourceAccess::eRead );
    }

    auto FGTask::Samples( FGTextureHandle texture ) -> FGTask & {
        return Reads( texture );
    }

    auto FGTask::Samples( FGPipelineStage stage, FGTextureHandle texture ) -> FGTask & {
        return Reads( stage, texture );
    }

    auto FGTask::ReadsStorage( FGTextureHandle texture ) -> FGTask & {
        return Use( texture.mHandle, FGResourceType::eTexture, mDefaultStage, FGResourceAccess::eReadStorage );
    }

    auto FGTask::ReadsStorage( FGPipelineStage stage, FGTextureHandle texture ) -> FGTask & {
        return Use( texture.mHandle, FGResourceType::eTexture, stage, FGResourceAccess::eReadStorage );
    }

    auto FGTask::ReadsStorage( FGPipelineStage stage, FGBufferHandle buffer ) -> FGTask & {
        return Use( buffer.mHandle, FGResourceType::eBuffer, stage, FGResourceAccess::eReadStorage );
    }

    auto FGTask::Writes( FGTextureHandle texture ) -> FGTask & {
        return Use( texture.mHandle, FGResourceType::eTexture, mDefaultStage, FGResourceAccess::eWrite );
    }

    auto FGTask::Writes( FGBufferHandle buffer ) -> FGTask & {
        return Use( buffer.mHandle, FGResourceType::eBuffer, mDefaultStage, FGResourceAccess::eWrite );
    }

    auto FGTask::Writes( FGPipelineStage stage, FGTextureHandle texture ) -> FGTask & {
        return Use( texture.mHandle, FGResourceType::eTexture, stage, FGResourceAccess::eWrite );
    }

    auto FGTask::Writes( FGPipelineStage stage, FGBufferHandle buffer ) -> FGTask & {
        return Use( buffer.mHandle, FGResourceType::eBuffer, stage, FGResourceAccess::eWrite );
    }

    auto FGTask::WritesConcurrent( FGPipelineStage stage, FGTextureHandle texture ) -> FGTask & {
        return Use( texture.mHandle, FGResourceType::eTexture, stage, FGResourceAccess::eWriteConcurrent );
    }

    auto FGTask::WritesConcurrent( FGPipelineStage stage, FGBufferHandle buffer ) -> FGTask & {
        return Use( buffer.mHandle, FGResourceType::eBuffer, stage, FGResourceAccess::eWriteConcurrent );
    }

    auto FGTask::ReadsWrites( FGTextureHandle texture ) -> FGTask & {
        // A graph write already depends on the previous writer (write-after-write),
        // so the earlier contents are complete before the task reads them.
        return Writes( texture );
    }

    auto FGTask::ReadsWrites( FGBufferHandle buffer ) -> FGTask & {
        return Writes( buffer );
    }

    auto FGTask::ColorAttachment( FGTextureHandle texture ) -> FGTask & {
        return Use( texture.mHandle, FGResourceType::eTexture, FGPipelineStage::eRenderTarget, FGResourceAccess::eWrite );
    }

    auto FGTask::SwitchableTarget( FGTextureHandle texture ) -> FGTask & {
        ColorAttachment( texture );
        mUses.back().mSwitches = true;

        return *this;
    }

    auto FGTask::DepthAttachment( FGTextureHandle texture, FGResourceAccess access ) -> FGTask & {
        return Use( texture.mHandle, FGResourceType::eTexture, FGPipelineStage::eDepthTarget, access );
    }

    auto FGTask::IndirectArguments( FGBufferHandle buffer ) -> FGTask & {
        return Use( buffer.mHandle, FGResourceType::eBuffer, FGPipelineStage::eIndirectArgument, FGResourceAccess::eRead );
    }

    auto FGTask::IndexBuffer( FGBufferHandle buffer ) -> FGTask & {
        return Use( buffer.mHandle, FGResourceType::eBuffer, FGPipelineStage::eIndexBuffer, FGResourceAccess::eRead );
    }

    auto FGTask::VertexBuffer( FGBufferHandle buffer ) -> FGTask & {
        return Use( buffer.mHandle, FGResourceType::eBuffer, FGPipelineStage::eVertexBuffer, FGResourceAccess::eRead );
    }

    auto FGTask::Reads( FGPipelineStage stage, FGAccelerationStructureHandle structure ) -> FGTask & {
        return Use( structure.mHandle, FGResourceType::eAccelerationStructure, stage, FGResourceAccess::eRead );
    }

    auto FGTask::Builds( FGAccelerationStructureHandle structure ) -> FGTask & {
        return Use( structure.mHandle, FGResourceType::eAccelerationStructure, FGPipelineStage::eAccelStructWrite, FGResourceAccess::eWrite );
    }

    auto FGTask::Uses( FGPipelineStage stage, FGTextureHandle texture, FGResourceAccess access ) -> FGTask & {
        return Use( texture.mHandle, FGResourceType::eTexture, stage, access );
    }

    auto FGTask::Uses( FGPipelineStage stage, FGBufferHandle buffer, FGResourceAccess access ) -> FGTask & {
        return Use( buffer.mHandle, FGResourceType::eBuffer, stage, access );
    }

    auto FGTask::Uses( FGPipelineStage stage, FGAccelerationStructureHandle structure, FGResourceAccess access ) -> FGTask & {
        return Use( structure.mHandle, FGResourceType::eAccelerationStructure, stage, access );
    }

    auto FGTask::Uses( FGPipelineStage stage, FGDenoiserHandle denoiser, FGResourceAccess access ) -> FGTask & {
        return Use( denoiser.mHandle, FGResourceType::eDenoiser, stage, access );
    }

    auto FGTask::CopySource( FGTextureHandle texture ) -> FGTask & {
        return Use( texture.mHandle, FGResourceType::eTexture, FGPipelineStage::eCopy, FGResourceAccess::eRead );
    }

    auto FGTask::CopySource( FGBufferHandle buffer ) -> FGTask & {
        return Use( buffer.mHandle, FGResourceType::eBuffer, FGPipelineStage::eCopy, FGResourceAccess::eRead );
    }

    auto FGTask::CopyDestination( FGTextureHandle texture ) -> FGTask & {
        return Use( texture.mHandle, FGResourceType::eTexture, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
    }

    auto FGTask::CopyDestination( FGBufferHandle buffer ) -> FGTask & {
        return Use( buffer.mHandle, FGResourceType::eBuffer, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
    }

    auto FGTask::Uses( const FGPipelineStage stage, const FGTextureListHandle textures, const FGResourceAccess access ) -> FGTask & {
        return Use( textures.mHandle, FGResourceType::eTexture, stage, access, true );
    }

    auto FGTask::Uses( const FGPipelineStage stage, const FGBufferListHandle buffers, const FGResourceAccess access ) -> FGTask & {
        return Use( buffers.mHandle, FGResourceType::eBuffer, stage, access, true );
    }

    auto FGTask::Reads( const FGTextureListHandle textures ) -> FGTask & {
        return Uses( mDefaultStage, textures, FGResourceAccess::eRead );
    }

    auto FGTask::Reads( const FGPipelineStage stage, const FGTextureListHandle textures ) -> FGTask & {
        return Uses( stage, textures, FGResourceAccess::eRead );
    }

    auto FGTask::Writes( const FGTextureListHandle textures ) -> FGTask & {
        return Uses( mDefaultStage, textures, FGResourceAccess::eWrite );
    }

    auto FGTask::ColorAttachment( const FGTextureListHandle textures ) -> FGTask & {
        return Uses( FGPipelineStage::eRenderTarget, textures, FGResourceAccess::eWrite );
    }

    auto FGTask::CopySource( const FGTextureListHandle textures ) -> FGTask & {
        return Uses( FGPipelineStage::eCopy, textures, FGResourceAccess::eRead );
    }

    auto FGTask::CopyDestination( const FGTextureListHandle textures ) -> FGTask & {
        return Uses( FGPipelineStage::eCopy, textures, FGResourceAccess::eWrite );
    }

    auto FGTask::KeepAlive( bool keepAlive ) -> FGTask & {
        mKeepAlive = keepAlive;
        return *this;
    }

    auto FGTask::RunsWhen( WorkCondition condition ) -> FGTask & {
        mRunsWhen = eastl::move( condition );
        return *this;
    }

    auto FGTask::RunsOnce() -> FGTask & {
        mExecutionPolicy = FGExecutionPolicy::eOnce;
        return *this;
    }

    auto FGTask::RunsWhenWoken() -> FGTask & {
        mExecutionPolicy = FGExecutionPolicy::eOnWake;
        return *this;
    }

    auto FGTask::RequirePassType( FGPassType contextType ) const -> void {
        if ( contextType != mPassType ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Task '{}' executes with a context that does not match its kind.", mName.c_str() ) );
        }
    }

    auto FGTask::GetName() const -> eastl::string_view {
        return mName;
    }

    auto FGTask::GetGroup() const -> eastl::string_view {
        return mGroup;
    }

    auto FGTask::GetPassType() const -> FGPassType {
        return mPassType;
    }

    auto FGTask::GetUses() const -> const eastl::fixed_vector<FGTaskUse, kMaxUses> & {
        return mUses;
    }

    auto FGTask::GetCallback() const -> const ExecuteCallback & {
        return mCallback;
    }

    auto FGTask::GetWorkCondition() const -> const WorkCondition & {
        return mRunsWhen;
    }

    auto FGTask::GetExecutionPolicy() const -> FGExecutionPolicy {
        return mExecutionPolicy;
    }

    auto FGTask::IsKeptAlive() const -> bool {
        return mKeepAlive;
    }

    // =================================================
    // What the graph keeps
    // =================================================

    auto FGPassList::Add( FGPass pass ) -> FGPass & {
        const auto [entry, isNew]{ mNames.try_emplace( pass.mName, GetCount() ) };

        if ( !isNew ) {
            MKT_THROW_INVALID_ARGUMENT( string::Format( "A frame graph has one pass of each name, and there is a '{}' already.", pass.mName.c_str() ) );
        }

        return *mPasses.emplace_back( eastl::make_unique<FGPass>( eastl::move( pass ) ) );
    }

    auto FGPassList::GetCount() const -> core::u32 {
        return static_cast<core::u32>( mPasses.size() );
    }

    auto FGPassList::Get( const FGPassIndex index ) const -> FGPass & {
        return *mPasses[index];
    }

    auto FGPassList::Find( const eastl::string_view name ) const -> FGPass * {
        const auto found{ mNames.find( eastl::string{ name } ) };
        return found != mNames.end() ? mPasses[found->second].get() : nullptr;
    }

    auto IsPassExecutable( const FGPass &pass ) -> bool {
        if ( !pass.mIsAlive || pass.mIsCulled || !pass.mHasWork ) {
            return false;
        }

        // A video pass declares its decode work every frame; without any, it has nothing to record.
        return !IsVideoPass( pass.mType ) || !pass.mUses.empty() || !pass.mFrameUses.empty();
    }

    auto GetPassOutputSize( const FGPass &pass, const FGResources &resources ) -> core::uint2 {
        core::uint2 largest{};

        ForEachPassUse( pass, [&]( const FGResourceHandle handle, const FGResourceTrack &use ) {
            const auto &resource{ resources.Get( handle ) };

            if ( !IsWriteAccess( use.mAccess ) || resource.mType != FGResourceType::eTexture || !resource.mResource ) {
                return;
            }

            const auto &texture{ *core::checked_cast<const rhi::ITexture *>( resource.mResource.GetPtr() ) };

            if ( core::u64{ texture.GetWidth() } * texture.GetHeight() > core::u64{ largest.x } * largest.y ) {
                largest = { texture.GetWidth(), texture.GetHeight() };
            }
        } );

        return largest;
    }

    auto AddPassUse( const FGPass &pass, FGResourceUses &uses, const FGResource &storage, const FGPipelineStage stage, const FGResourceAccess access ) -> void {
        MKT_BEGIN_PROFILER();

        if ( access == FGResourceAccess::eNone || stage == FGPipelineStage::eUnknown ) {
            MKT_THROW_RUNTIME_ERROR( "A graph resource use needs a pipeline stage and access." );
        }

        // A stage the pass's commands never reach would place barriers for work it cannot record.
        if ( !IsStageAllowed( pass.mType, stage ) ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Frame graph pass '{}' ( {} ) declares a {} use; that stage belongs to another kind of pass.",
                pass.mName.c_str(), GetPassTypeName( pass.mType ), GetPipelineStageName( stage ) ) );
        }

        // Only shader storage writes may overlap without a barrier: attachments, copies and
        // resolves are fixed-function writes that the API orders only through barriers.
        const bool isShaderStage{ stage >= FGPipelineStage::eVertexShader && stage <= FGPipelineStage::eRayTracingShader };

        if ( access == FGResourceAccess::eWriteConcurrent && !isShaderStage ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Frame graph pass '{}' declares a concurrent write outside a shader stage.", pass.mName.c_str() ) );
        }

        const auto [entry, isNew]{ uses.try_emplace( storage.mResourceID, FGResourceTrack{ .mStages = { stage }, .mAccess = access } ) };

        if ( isNew ) {
            return;
        }

        // A barrier in front of the pass can't stand for two layouts, nor order a read and a
        // write inside of it.
        auto &use{ entry->second };
        const bool isTexture{ storage.mType == FGResourceType::eTexture };

        if ( use.mAccess != access || ( isTexture && GetTextureLayout( use.mStages.front(), access ) != GetTextureLayout( stage, access ) ) ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Frame graph pass '{}' uses '{}' in two ways that don't go together; split it into two passes.",
                pass.mName.c_str(), storage.mName.c_str() ) );
        }

        if ( eastl::find( use.mStages.begin(), use.mStages.end(), stage ) == use.mStages.end() ) {
            use.mStages.push_back( stage );
        }
    }

}// namespace mikoto::graphics
