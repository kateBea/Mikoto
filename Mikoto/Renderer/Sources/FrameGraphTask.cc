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

#include <EASTL/utility.h>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/String.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraphTask.hh>

namespace mikoto::renderer {

    FGTask::FGTask( eastl::string_view name, eastl::string_view group, FGPassType type, FGPipelineStage defaultStage )
        : mName{ name },
          mGroup{ group },
          mPassType{ type },
          mDefaultStage{ defaultStage },
          mQueue{ GetDefaultQueue( type ) } {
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

    auto FGTask::Use( FGResourceHandle handle, FGResourceType type, FGPipelineStage stage, FGResourceAccess access ) -> FGTask & {
        mUses.push_back( FGTaskUse{
            .mHandle = handle,
            .mType = type,
            .mStage = stage,
            .mAccess = access,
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

    auto FGTask::Denoises( FGDenoiserHandle denoiser ) -> FGTask & {
        return Use( denoiser.mHandle, FGResourceType::eDenoiser, FGPipelineStage::eComputeShader, FGResourceAccess::eWrite );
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

    auto FGTask::UsesQueue( rhi::QueueType queue ) -> FGTask & {
        mQueue = queue;
        return *this;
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

    auto FGTask::GetQueue() const -> rhi::QueueType {
        return mQueue;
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
}// namespace mikoto::renderer
