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

#include <Core/Platform.hh>

#include <Logging/Logger.hh>

#include <Renderer/Core/FrameGraphTypes.hh>

namespace mikoto::renderer {

    auto FGCachedBottomLevel::CanReuse( const FGAccelerationGeometry &geometry ) const -> bool {
        return geometry.mRevision && mRevision == geometry.mRevision && mShape == geometry.mShape && mStructure &&
               mIndexCount == geometry.mIndexCount && mVertexCount == geometry.mVertexCount &&
               mVertexStride == geometry.mVertexStride;
    }

    auto FGCachedBottomLevel::CanUpdate( const FGAccelerationGeometry &geometry, const rhi::BufferHandle &vertices, const rhi::BufferHandle &indices ) const -> bool {
        return mStructure && mShape != 0 && mShape == geometry.mShape && mVertices == vertices && mIndices == indices && mFirstIndex == geometry.mFirstIndex &&
               mIndexCount == geometry.mIndexCount && mVertexOffset == geometry.mVertexOffset && mVertexCount == geometry.mVertexCount &&
               mVertexStride == geometry.mVertexStride && mOpacityMicromap == geometry.mOpacityMicromap;
    }

    auto FGSharedAccelerationStorage::HasCompactedSizes() const -> bool {
        for ( const auto &pending: mCompactions ) {
            eastl::vector<core::u64> sizes( pending.mStructures.size() );

            if ( pending.mSizes->Read( 0, sizes ) ) {
                return true;
            }
        }

        return false;
    }

    auto FGResource::GetBarrierHistory() -> FGBarrierHistory & {
        return const_cast<FGBarrierHistory &>( eastl::as_const( *this ).GetBarrierHistory() );
    }

    auto FGResource::GetBarrierHistory() const -> const FGBarrierHistory & {
        if ( mSharedTexture ) {
            return mSharedTexture->mBarrierHistory;
        }

        return mSharedBuffer ? mSharedBuffer->mBarrierHistory : mBarrierHistory;
    }

    auto FGResource::SetFirstUsage( const rhi::ResourceUsage &usage ) -> void {
        auto &history{ GetBarrierHistory() };

        if ( history.mIsValid ) {
            return;
        }

        if ( usage.mLayout == rhi::TextureLayoutBits::Unknown ) {
#if MIKOTO_DEBUG
            if ( auto *texture{ core::checked_cast<rhi::ITexture *>( mResource.GetPtr() ) }; texture->IsCopied() ) {
                MKT_CORE_LOGGER_ERROR( "The texture '{}' has contents, but was brought into a graph without the usage it is in: they may be lost.",
                    texture->GetDebugName() );
            }
#endif

            return;
        }

        history = {
            .mStages = usage.mStages,
            .mAccess = usage.mAccess,
            .mLayout = usage.mLayout,
            .mIsValid = true,
        };
    }


    auto GetTextureUsage( const FGPipelineStage stage, const FGResourceAccess access ) -> renderer::rhi::TextureUsageFlags {
        using Usage = renderer::rhi::TextureUsageFlagsBits;
        const bool write{ IsWriteAccess( access ) };

        switch ( stage ) {
            case FGPipelineStage::eTaskShader:
            case FGPipelineStage::eMeshShader:
            case FGPipelineStage::eVertexShader:
            case FGPipelineStage::eHullShader:
            case FGPipelineStage::eDomainShader:
            case FGPipelineStage::eGeometryShader:
            case FGPipelineStage::eComputeShader:
            case FGPipelineStage::eRayTracingShader:
            case FGPipelineStage::ePixelShader:
                return write || access == FGResourceAccess::eReadStorage ? Usage::UnorderedAccess : Usage::ShaderResource;
            case FGPipelineStage::eRenderTarget:
                return Usage::RenderTarget;
            case FGPipelineStage::eDepthTarget:
                return Usage::DepthTarget;
            case FGPipelineStage::eCopy:
            case FGPipelineStage::eResolve:
                return write ? Usage::CopyDest : Usage::CopySource;
            default:
                return Usage::None;
        }
    }

    static bool gGeneralTextureLayout{};

    auto SetGeneralTextureLayout( bool enabled ) -> void {
        gGeneralTextureLayout = enabled;
    }

    // Uses with a layout of their own even where textures otherwise keep one.
    static auto HasOwnLayout( FGPipelineStage stage ) -> bool {
        return stage == FGPipelineStage::eUnknown || stage == FGPipelineStage::ePresent || stage == FGPipelineStage::eVideoDecodeOutput ||
               stage == FGPipelineStage::eVideoDecodeReference || stage == FGPipelineStage::eVideoEncodeSource;
    }

    auto GetTextureLayout( const FGPipelineStage state, const FGResourceAccess access ) -> renderer::rhi::TextureLayoutFlags {
        if ( gGeneralTextureLayout && !HasOwnLayout( state ) ) {
            return rhi::TextureLayoutBits::General;
        }

        switch ( state ) {
            case FGPipelineStage::eUnknown:
                return renderer::rhi::TextureLayoutBits::Unknown;
            case FGPipelineStage::eTaskShader:
            case FGPipelineStage::eMeshShader:
            case FGPipelineStage::eVertexShader:
            case FGPipelineStage::eHullShader:
            case FGPipelineStage::eDomainShader:
            case FGPipelineStage::eGeometryShader:
            case FGPipelineStage::eComputeShader:
            case FGPipelineStage::eRayTracingShader:
            case FGPipelineStage::ePixelShader:
                return IsWriteAccess( access ) || access == FGResourceAccess::eReadStorage ? renderer::rhi::TextureLayoutBits::UnorderedAccess : renderer::rhi::TextureLayoutBits::ShaderResource;
            case FGPipelineStage::eRenderTarget:
                return renderer::rhi::TextureLayoutBits::RenderTarget;
            case FGPipelineStage::eDepthTarget:
                return IsWriteAccess( access ) ? rhi::TextureLayoutBits::DepthStencil : rhi::TextureLayoutBits::DepthStencilReadOnly;
            case FGPipelineStage::eCopy:
                return IsWriteAccess( access ) ? renderer::rhi::TextureLayoutBits::CopyDest : renderer::rhi::TextureLayoutBits::CopySource;
            case FGPipelineStage::eResolve:
                return IsWriteAccess( access ) ? renderer::rhi::TextureLayoutBits::ResolveDest : renderer::rhi::TextureLayoutBits::ResolveSource;
            case FGPipelineStage::ePresent:
                return renderer::rhi::TextureLayoutBits::Present;
            case FGPipelineStage::eVideoDecodeOutput:
                return rhi::TextureLayoutBits::VideoDecodeOutput;
            case FGPipelineStage::eVideoDecodeReference:
                return rhi::TextureLayoutBits::VideoDecodeReference;
            case FGPipelineStage::eVideoEncodeSource:
                return rhi::TextureLayoutBits::VideoEncodeSource;
            default:
                return renderer::rhi::TextureLayoutBits::General;
        }
    }

    auto FGBarrierHistory::Next(
        rhi::TextureLayoutFlags layout,
        renderer::rhi::PipelineStageFlags stages,
        renderer::rhi::BarrierAccessFlags accesses, bool concurrentWrite ) const -> FGBarrierHistory {
        MKT_BEGIN_PROFILER();
        FGBarrierHistory next{
            .mStages = stages,
            .mAccess = accesses,
            .mLayout = layout,
            .mIsValid = true,
            .mConcurrentWrite = concurrentWrite,
        };

        // A run of concurrent writes keeps every writer's scope, as reads do.
        if ( mIsValid && mLayout == layout && mConcurrentWrite && concurrentWrite ) {
            next.mStages |= mStages;
            next.mAccess |= mAccess;
            return next;
        }

        if ( mIsValid && mLayout == layout &&
             !( mAccess & renderer::rhi::BarrierAccessFlagsBits::Writes ) && !( accesses & renderer::rhi::BarrierAccessFlagsBits::Writes ) ) {
            next.mStages |= mStages;
            next.mAccess |= mAccess;
        }

        return next;
    }

    auto FGSamplerDescription::SetMaxAnisotropy( float anisotropy ) -> FGSamplerDescription & {
        mMaxAnisotropy = glm::clamp( anisotropy, 1.0f, 16.0f );
        return *this;
    }

    auto FGSamplerDescription::SetMipBias( float mips ) -> FGSamplerDescription & {
        mMipBias = mips;
        return *this;
    }

    auto FGSamplerDescription::SetMipLevels( float mipLevels ) -> FGSamplerDescription & {
        MKT_BEGIN_PROFILER();
        mMipLevels = mipLevels;
        return *this;
    }

    auto FGSamplerDescription::SetBorderColor( const renderer::rhi::Color &color ) -> FGSamplerDescription & {
        MKT_BEGIN_PROFILER();
        mBorderColor = color;
        return *this;
    }

    auto FGSamplerDescription::SetName( eastl::string_view name ) -> FGSamplerDescription & {
        MKT_BEGIN_PROFILER();
        mName = name;
        return *this;
    }

    auto FGSamplerDescription::SetFilter( renderer::rhi::SamplerFilter filter ) -> FGSamplerDescription & {
        MKT_BEGIN_PROFILER();
        mMinFilter = filter;
        mMagFilter = filter;
        return *this;
    }

    auto FGSamplerDescription::SetMinFilter( renderer::rhi::SamplerFilter filter ) -> FGSamplerDescription & {
        MKT_BEGIN_PROFILER();
        mMinFilter = filter;
        return *this;
    }

    auto FGSamplerDescription::SetMagFilter( renderer::rhi::SamplerFilter filter ) -> FGSamplerDescription & {
        MKT_BEGIN_PROFILER();
        mMagFilter = filter;
        return *this;
    }

    auto FGSamplerDescription::SetWrap( renderer::rhi::SamplerWrapMode wrap ) -> FGSamplerDescription & {
        MKT_BEGIN_PROFILER();
        mWrapU = wrap;
        mWrapV = wrap;
        mWrapW = wrap;
        return *this;
    }

    auto FGSamplerDescription::SetWrapU( renderer::rhi::SamplerWrapMode wrap ) -> FGSamplerDescription & {
        MKT_BEGIN_PROFILER();
        mWrapU = wrap;
        return *this;
    }

    auto FGSamplerDescription::SetWrapV( renderer::rhi::SamplerWrapMode wrap ) -> FGSamplerDescription & {
        MKT_BEGIN_PROFILER();
        mWrapV = wrap;
        return *this;
    }

    auto FGSamplerDescription::SetWrapW( renderer::rhi::SamplerWrapMode wrap ) -> FGSamplerDescription & {
        MKT_BEGIN_PROFILER();
        mWrapW = wrap;
        return *this;
    }

    auto FGPipelineDescription::SetCullMode( renderer::rhi::CullMode mode ) -> FGPipelineDescription & {
        MKT_BEGIN_PROFILER();
        mCullMode = mode;
        return *this;
    }

    auto FGPipelineDescription::SetPolygonMode( renderer::rhi::PolygonMode mode ) -> FGPipelineDescription & {
        MKT_BEGIN_PROFILER();
        mPolygonMode = mode;
        return *this;
    }

    auto FGPipelineDescription::SetAlphaToCoverage( bool enabled ) -> FGPipelineDescription & {
        mAlphaToCoverage = enabled;
        return *this;
    }

    auto FGPipelineDescription::SetMultisampling( renderer::rhi::Multisampling msaa ) -> FGPipelineDescription & {
        MKT_BEGIN_PROFILER();
        mMultisampling = msaa;
        return *this;
    }

    auto FGPipelineDescription::SetDepthTest( bool value ) -> FGPipelineDescription & {
        MKT_BEGIN_PROFILER();
        mEnableDepthTest = value;
        return *this;
    }

    auto FGPipelineDescription::SetDepthWrite( bool value ) -> FGPipelineDescription & {
        MKT_BEGIN_PROFILER();
        mEnableDepthWrite = value;
        return *this;
    }

    auto FGPipelineDescription::SetDepthClamp( bool value ) -> FGPipelineDescription & {
        MKT_BEGIN_PROFILER();
        mEnableDepthClamp = value;
        return *this;
    }

    auto FGPipelineDescription::SetDepthFormat( renderer::rhi::Format format ) -> FGPipelineDescription & {
        MKT_BEGIN_PROFILER();
        mDepthFormat = format;
        return *this;
    }

    auto FGPipelineDescription::SetAlphaBlendState( const rhi::BlendState &state ) -> FGPipelineDescription & {
        MKT_BEGIN_PROFILER();
        mAlphaBlendState = state;
        return *this;
    }

    auto FGPipelineDescription::SetBlendEnable( bool value ) -> FGPipelineDescription & {
        MKT_BEGIN_PROFILER();
        mAlphaBlendState.SetEnabled( value );
        return *this;
    }

    auto FGPipelineDescription::AddColorFormat( renderer::rhi::Format format ) -> FGPipelineDescription & {
        MKT_BEGIN_PROFILER();
        mColorFormats.push_back( format );
        return *this;
    }

    auto FGPipelineDescription::AddBinding( const rhi::BindingLayoutItem &item ) -> FGPipelineDescription & {
        mBindings.push_back( item );
        return *this;
    }

    auto FGPipelineDescription::SetBindingVisibility( rhi::ShaderFlags visibility ) -> FGPipelineDescription & {
        mBindingVisibility = visibility;
        return *this;
    }

    auto FGPipelineDescription::AddVertexStream( const rhi::VertexBindingDescription &stream ) -> FGPipelineDescription & {
        mVertexStreams.push_back( stream );
        return *this;
    }

    auto FGPipelineDescription::AddVertexAttribute( const rhi::VertexAttributeDescription &attribute ) -> FGPipelineDescription & {
        mVertexAttributes.push_back( attribute );
        return *this;
    }

    auto FGPipelineDescription::SetName( eastl::string_view name ) -> FGPipelineDescription & {
        MKT_BEGIN_PROFILER();
        mName = name;
        return *this;
    }

    auto FGPipelineDescription::SetPipelineType( renderer::rhi::PipelineType type ) -> FGPipelineDescription & {
        MKT_BEGIN_PROFILER();
        mPipelineType = type;
        return *this;
    }

    auto FGPipelineDescription::PushShader( const filesystem::Path &path, FGStageType stage, eastl::string_view entryPoint ) -> FGPipelineDescription & {
        MKT_BEGIN_PROFILER();
        mShaders[stage] = path;
        mEntryPoints[stage] = entryPoint;
        return *this;
    }

    auto FGPipelineDescription::AddMacro( eastl::string_view name, eastl::string_view value ) -> FGPipelineDescription & {
        mMacros.push_back( shaders::ShaderMacro{ .mName = eastl::string{ name }, .mValue = eastl::string{ value } } );
        return *this;
    }

    auto FGPipelineDescription::SetTopology( renderer::rhi::PrimitiveTopology topology ) -> FGPipelineDescription & {
        MKT_BEGIN_PROFILER();
        mTopology = topology;
        return *this;
    }

    auto FGBufferDescription::SetName( eastl::string_view name ) -> FGBufferDescription & {
        MKT_BEGIN_PROFILER();
        mName = name;
        return *this;
    }

    auto FGBufferDescription::SetInitialData( memory::BufferSpanHandle data ) -> FGBufferDescription & {
        MKT_BEGIN_PROFILER();
        mInitialContents = data;
        mElementSizeBytes = data->GetSize();

        // If you specify initial data it means you to copy it to this
        // resource which means it must support being a copy Dest resource
        mBufferUsageFlags |= renderer::rhi::BufferUsageFlagsBits::CopyDest;

        return *this;
    }

    auto FGBufferDescription::SetUsage( renderer::rhi::BufferUsageFlags flags ) -> FGBufferDescription & {
        MKT_BEGIN_PROFILER();
        mBufferUsageFlags = flags;
        return *this;
    }

    auto FGBufferDescription::SetFormat( rhi::Format format ) -> FGBufferDescription & {
        mFormat = format;
        return *this;
    }

    auto FGBufferDescription::SetSizeBytes( core::usize byteSize ) -> FGBufferDescription & {
        MKT_BEGIN_PROFILER();
        mElementSizeBytes = byteSize;
        return *this;
    }

    auto FGBufferDescription::SetElementsSize( core::u32 elementCount, core::usize elementSizeBytes ) -> FGBufferDescription & {
        MKT_BEGIN_PROFILER();
        mElementCount = elementCount;
        mElementSizeBytes = elementSizeBytes;
        return *this;
    }

    auto FGBufferDescription::SetHeapType( renderer::rhi::HeapType heap ) -> FGBufferDescription & {
        MKT_BEGIN_PROFILER();
        mHeapType = heap;
        return *this;
    }

    auto FGTextureDescription::SetName( eastl::string_view name ) -> FGTextureDescription & {
        MKT_BEGIN_PROFILER();
        mName = name;
        return *this;
    }

    auto FGTextureDescription::SetWidth( core::u32 width ) -> FGTextureDescription & {
        MKT_BEGIN_PROFILER();
        mWidth = width;
        return *this;
    }

    auto FGTextureDescription::SetHeight( core::u32 height ) -> FGTextureDescription & {
        MKT_BEGIN_PROFILER();
        mHeight = height;
        return *this;
    }

    auto FGTextureDescription::SetDepth( core::u32 depth ) -> FGTextureDescription & {
        mDepth = depth;
        return *this;
    }

    auto FGTextureDescription::SetMipCount( core::u32 count ) -> FGTextureDescription & {
        MKT_BEGIN_PROFILER();
        mMipCount = count;
        return *this;
    }

    auto FGTextureDescription::SetHeapType( renderer::rhi::HeapType heapType ) -> FGTextureDescription & {
        MKT_BEGIN_PROFILER();
        mHeapType = heapType;
        return *this;
    }

    auto FGTextureDescription::SetMultisampling( renderer::rhi::Multisampling sampleCount ) -> FGTextureDescription & {
        MKT_BEGIN_PROFILER();
        mMultisampling = sampleCount;
        return *this;
    }

    auto FGTextureDescription::SetDimensions( renderer::rhi::TextureDimension dimensions ) -> FGTextureDescription & {
        MKT_BEGIN_PROFILER();
        mDimension = dimensions;
        return *this;
    }

    auto FGTextureDescription::SetFormat( renderer::rhi::Format format ) -> FGTextureDescription & {
        MKT_BEGIN_PROFILER();
        mFormat = format;
        return *this;
    }

    auto FGTextureDescription::SetUsage( renderer::rhi::TextureUsageFlags usage ) -> FGTextureDescription & {
        MKT_BEGIN_PROFILER();
        mUsage = usage;
        return *this;
    }

    auto ResourceVersion::HasWriter() const -> bool {
        MKT_BEGIN_PROFILER();
        return !mWriterPass.empty();
    }

    auto FGDenoiserDescription::SetName( eastl::string_view value ) -> FGDenoiserDescription & {
        mName = value;
        return *this;
    }

    auto FGDenoiserDescription::SetType( rhi::ImageDenoiserType value ) -> FGDenoiserDescription & {
        mType = value;
        return *this;
    }

    auto FGDenoiserDescription::SetQuality( rhi::ImageDenoiserQuality value ) -> FGDenoiserDescription & {
        mQuality = value;
        return *this;
    }

    auto FGDenoiserDescription::SetPreset( rhi::RayReconstructionPreset preset ) -> FGDenoiserDescription & {
        mPreset = preset;
        return *this;
    }

    auto FGDenoiserDescription::SetInputSize( core::uint2 value ) -> FGDenoiserDescription & {
        mInputSize = value;
        return *this;
    }

    auto FGDenoiserDescription::SetOutputSize( core::uint2 value ) -> FGDenoiserDescription & {
        mOutputSize = value;
        return *this;
    }

    auto FGDenoiserDescription::SetGuides( bool provided ) -> FGDenoiserDescription & {
        mHasGuides = provided;
        return *this;
    }

    // Per-kind stage sets, after Daxa's validate_attachment_stages:
    // https://github.com/Ipotrick/Daxa/blob/master/src/utils/impl_task_graph.cpp
    // Acceleration-structure reads are allowed wherever shaders run, for inline ray queries.
    auto IsStageAllowed( FGPassType type, FGPipelineStage stage ) -> bool {
        using Stage = FGPipelineStage;

        switch ( type ) {
            case FGPassType::eGraphics:
                switch ( stage ) {
                    case Stage::eConstantBuffer:
                    case Stage::eVertexBuffer:
                    case Stage::eIndexBuffer:
                    case Stage::eIndirectArgument:
                    case Stage::eVertexShader:
                    case Stage::eTaskShader:
                    case Stage::eMeshShader:
                    case Stage::ePixelShader:
                    case Stage::eHullShader:
                    case Stage::eDomainShader:
                    case Stage::eGeometryShader:
                    case Stage::eRenderTarget:
                    case Stage::eDepthTarget:
                    case Stage::eResolve:
                    case Stage::eAccelStructRead:
                        return true;
                    default:
                        return false;
                }

            // Vendor denoisers and upscalers record their own copies inside the dispatch work.
            case FGPassType::eCompute:
                switch ( stage ) {
                    case Stage::eConstantBuffer:
                    case Stage::eIndirectArgument:
                    case Stage::eComputeShader:
                    case Stage::eCopy:
                    case Stage::eAccelStructRead:
                        return true;
                    default:
                        return false;
                }

            case FGPassType::eRayTracing:
                switch ( stage ) {
                    case Stage::eConstantBuffer:
                    case Stage::eIndirectArgument:
                    case Stage::eRayTracingShader:
                    case Stage::eAccelStructRead:
                    case Stage::eAccelStructWrite:
                    case Stage::eAccelStructBuildInput:
                    case Stage::eAccelStructBuildBlas:
                        return true;
                    default:
                        return false;
                }

            // Uploads may write descriptors of a structure built earlier, so they can order after its build.
            case FGPassType::eTransfer:
                switch ( stage ) {
                    case Stage::eCopy:
                    case Stage::eResolve:
                    case Stage::eAccelStructRead:
                        return true;
                    default:
                        return false;
                }

            case FGPassType::eVideoDecode:
                switch ( stage ) {
                    case Stage::eVideoDecodeSource:
                    case Stage::eVideoDecodeOutput:
                    case Stage::eVideoDecodeReference:
                        return true;
                    default:
                        return false;
                }

            case FGPassType::eVideoEncode:
                return stage == Stage::eVideoEncodeSource;

            case FGPassType::eGeneric:
                return true;
        }

        return false;
    }

    auto GetPassTypeName( FGPassType type ) -> core::cstr {
        switch ( type ) {
            case FGPassType::eGraphics:
                return "Raster";
            case FGPassType::eCompute:
                return "Compute";
            case FGPassType::eRayTracing:
                return "RayTracing";
            case FGPassType::eTransfer:
                return "Transfer";
            case FGPassType::eVideoDecode:
                return "VideoDecode";
            case FGPassType::eVideoEncode:
                return "VideoEncode";
            case FGPassType::eGeneric:
                return "General";
        }

        return "Unknown";
    }

    auto GetDefaultQueue( FGPassType type ) -> rhi::QueueType {
        switch ( type ) {
            case FGPassType::eVideoDecode:
                return rhi::QueueType::eVideoDecode;
            case FGPassType::eVideoEncode:
                return rhi::QueueType::eVideoEncode;
            default:
                return rhi::QueueType::eGraphics;
        }
    }

    auto GetPipelineStageName( FGPipelineStage stage ) -> core::cstr {
        switch ( stage ) {
            case FGPipelineStage::eUnknown:
                return "Unknown";
            case FGPipelineStage::eConstantBuffer:
                return "ConstantBuffer";
            case FGPipelineStage::eVertexBuffer:
                return "VertexBuffer";
            case FGPipelineStage::eIndexBuffer:
                return "IndexBuffer";
            case FGPipelineStage::eIndirectArgument:
                return "IndirectArgument";
            case FGPipelineStage::eVertexShader:
                return "VertexShader";
            case FGPipelineStage::eTaskShader:
                return "TaskShader";
            case FGPipelineStage::eMeshShader:
                return "MeshShader";
            case FGPipelineStage::ePixelShader:
                return "PixelShader";
            case FGPipelineStage::eHullShader:
                return "HullShader";
            case FGPipelineStage::eDomainShader:
                return "DomainShader";
            case FGPipelineStage::eGeometryShader:
                return "GeometryShader";
            case FGPipelineStage::eComputeShader:
                return "ComputeShader";
            case FGPipelineStage::eRayTracingShader:
                return "RayTracingShader";
            case FGPipelineStage::eRenderTarget:
                return "RenderTarget";
            case FGPipelineStage::eDepthTarget:
                return "DepthTarget";
            case FGPipelineStage::eCopy:
                return "Copy";
            case FGPipelineStage::eResolve:
                return "Resolve";
            case FGPipelineStage::ePresent:
                return "Present";
            case FGPipelineStage::eVideoDecodeSource:
                return "VideoDecodeSource";
            case FGPipelineStage::eVideoDecodeOutput:
                return "VideoDecodeOutput";
            case FGPipelineStage::eVideoDecodeReference:
                return "VideoDecodeReference";
            case FGPipelineStage::eVideoEncodeSource:
                return "VideoEncodeSource";
            case FGPipelineStage::eAccelStructRead:
                return "AccelStructRead";
            case FGPipelineStage::eAccelStructWrite:
                return "AccelStructWrite";
            case FGPipelineStage::eAccelStructBuildInput:
                return "AccelStructBuildInput";
            case FGPipelineStage::eAccelStructBuildBlas:
                return "AccelStructBuildBlas";
        }

        return "Unknown";
    }
}// namespace mikoto::renderer
