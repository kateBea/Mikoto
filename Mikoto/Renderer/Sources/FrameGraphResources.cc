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

// =================================================
// Frame graph resources: descriptions registered by the graph's API, GPU objects
// created when the graph compiles, transients placed every frame, history swaps
// and the fence-based retirement of replaced storage.
// =================================================


#include <EASTL/algorithm.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Assets/ImageProcessing.hh>
#include <Renderer/Core/ShaderLibrary.hh>
#include <Assets/Utility.hh>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Logging/Assert.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/FrameGraphTypes.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;
    using namespace mikoto::renderer::rhi;

    MKT_NODISCARD static constexpr auto GetShaderFlagsFromStage( FGStageType type ) -> renderer::rhi::ShaderType {
        switch ( type ) {
            case FGStageType::eVertex:
                return renderer::rhi::ShaderType::eVertex;
            case FGStageType::ePixel:
                return renderer::rhi::ShaderType::ePixel;
            case FGStageType::eTask:
                return rhi::ShaderType::eTask;
            case FGStageType::eMesh:
                return rhi::ShaderType::eMesh;
            case FGStageType::eCompute:
                return renderer::rhi::ShaderType::eCompute;
            default:;
        }

        return renderer::rhi::ShaderType::eInvalid;
    }

    auto FrameGraph::CreateShaderTable( FGPipelineHandle pipeline ) -> FGShaderTableHandle {
        MKT_BEGIN_PROFILER();
        const auto &pipelineDescription{ mNodeControl->mResources.at( pipeline.mHandle ) };
        auto &resource{ mResourceManager->Allocate( FGResourceType::eShaderTable ) };
        const auto name{ string::Format( "{} Shader Table", pipelineDescription.mName ) };
        mNodeControl->mResources[resource.mResourceID] = FGNodeResource{
            .mName = name,
            .mDescription = FGShaderTableDescription{ name, pipeline },
            .mVersions = { ResourceVersion{} }
        };
        return { resource.mResourceID };
    }

    auto FrameGraph::Create( const FGDenoiserDescription &desc ) -> FGDenoiserHandle {
        auto &resource{ mResourceManager->Allocate( FGResourceType::eDenoiser ) };
        mNodeControl->mResources[resource.mResourceID] = FGNodeResource{
            .mName = desc.mName,
            .mDescription = static_cast<const rhi::DenoiserDescription &>( desc ),
            .mVersions = { ResourceVersion{} },
        };
        return { resource.mResourceID };
    }

    auto FrameGraph::Create( const FGPipelineDescription &desc ) -> FGPipelineHandle {
        MKT_BEGIN_PROFILER();
        auto &resource{ mResourceManager->Allocate( FGResourceType::ePipeline ) };
        mNodeControl->mResources[resource.mResourceID] = FGNodeResource{
            .mName = desc.mName,
            .mDescription = desc,
            .mVersions = { ResourceVersion{} }
        };
        return { resource.mResourceID };
    }

    auto FrameGraph::Create( const FGAccelerationStructureDescription &desc ) -> FGAccelerationStructureHandle {
        MKT_BEGIN_PROFILER();
        auto &resource{ mResourceManager->Allocate( FGResourceType::eAccelerationStructure ) };
        mNodeControl->mResources[resource.mResourceID] = FGNodeResource{
            .mName = desc.mName,
            .mDescription = desc,
            .mVersions = { ResourceVersion{} }
        };
        return { resource.mResourceID };
    }

    auto FrameGraph::Create( const FGBufferDescription &desc ) -> FGBufferHandle {
        MKT_BEGIN_PROFILER();
        auto &resource{ mResourceManager->Allocate( FGResourceType::eBuffer ) };
        auto bufferDesc{ renderer::rhi::BufferCreateDescription{}
            .SetBufferUsage( desc.mBufferUsageFlags )
            .SetFormat( desc.mFormat )
            .SetName( desc.mName )
            .ForElement( desc.mElementSizeBytes, desc.mElementCount )
            .SetHeapType( desc.mHeapType )
            .SetCpuAccessType( desc.mHeapType == renderer::rhi::HeapType::eUpload ? renderer::rhi::AccessType::eWrite : renderer::rhi::AccessType::eRead )
            .SetByteSize( desc.mElementSizeBytes ) };

        if ( desc.mInitialContents ) {
            bufferDesc.SetBufferUsage( rhi::BufferUsageFlagsBits::CopyDest )
                .SetByteSize( desc.mInitialContents->GetSize() );
        }

        mNodeControl->mResources[resource.mResourceID] = FGNodeResource{
            .mName{ desc.mName },
            .mDescription = bufferDesc,
            .mVersions{ ResourceVersion{
                .mWriterPass{},  // No writers
                .mReaderPasses{},// No readers
            } },
            .mIsImported = false,
            .mContents = desc.mInitialContents,
        };

        return FGBufferHandle{ .mHandle = resource.mResourceID };
    }

    auto FrameGraph::ImportBuffer( eastl::string_view name, FGBufferImportSource source ) -> FGBufferHandle {
        const auto handle{ mResourceManager->ImportBuffer( eastl::move( source ) ) };
        mNodeControl->mResources.emplace( handle.mHandle, FGNodeResource{
            .mName = eastl::string{ name.data(), name.size() },
            .mVersions = { ResourceVersion{} },
            .mIsImported = true,
        } );
        return handle;
    }

    auto FrameGraph::ImportAccelerationStructure( eastl::string_view name,
        FGAccelerationImportSource source ) -> FGAccelerationStructureHandle {
        const auto handle{ mResourceManager->ImportAccelerationStructure( eastl::move( source ) ) };
        mNodeControl->mResources.emplace( handle.mHandle, FGNodeResource{
            .mName = eastl::string{ name.data(), name.size() },
            .mVersions = { ResourceVersion{} },
            .mIsImported = true,
        } );
        return handle;
    }

    auto FrameGraph::ImportTexture( const filesystem::Path &path ) -> FGTextureHandle {
        MKT_BEGIN_PROFILER();
        asset::ImageHandle image{ asset::ProcessImage2D( path ) };
        auto textureDesc{ asset::DescribeTexture( *image )
                .SetName( path.GetPath() )
                .SetUsage( renderer::rhi::TextureUsageFlagsBits::ShaderResource ) };

        auto &resource{ mResourceManager->Allocate( FGResourceType::eTexture ) };

        mNodeControl->mResources[resource.mResourceID] = FGNodeResource{
            .mName{ string::Format( "FG Loaded Texture {}", path.GetC_Str() ) },
            .mDescription = textureDesc,
            .mVersions{ ResourceVersion{
                .mWriterPass{},  // No writers
                .mReaderPasses{},// No readers
            } },
            .mIsImported = false,
            .mContents = image->mBufferSpan,
            .mSourcePath = path
        };

        return FGTextureHandle{ .mHandle = resource.mResourceID };
    }

    auto FrameGraph::ImportTexture( renderer::rhi::TextureHandle handle, const rhi::ResourceUsage &initialUsage ) -> FGTextureHandle {
        MKT_BEGIN_PROFILER();

        if ( handle.IsEmpty() ) {
            return {};
        }

        auto &resource{ mResourceManager->Allocate( FGResourceType::eTexture, handle.GetPtr() ) };
        resource.mResource = handle;

        mNodeControl->mResources.try_emplace( resource.mResourceID, FGNodeResource{
            .mName{ string::Format( "FG External Texture {}", handle->GetDebugName() ) },
            .mVersions{ ResourceVersion{
                .mWriterPass{},  // No writers
                .mReaderPasses{},// No readers
            } },
            .mIsImported = true
        } );

        resource.SetFirstUsage( initialUsage );

        return FGTextureHandle{ .mHandle = resource.mResourceID };
    }

    auto FrameGraph::ImportBuffer( renderer::rhi::BufferHandle handle ) -> FGBufferHandle {
        MKT_BEGIN_PROFILER();

        if ( !handle ) {
            return {};
        }

        auto &resource{ mResourceManager->Allocate( FGResourceType::eBuffer, handle.GetPtr() ) };
        resource.mResource = handle;
        // Shared mesh storage can be imported repeatedly without discarding
        // the read/write dependencies already declared for this graph handle.
        mNodeControl->mResources.try_emplace( resource.mResourceID, FGNodeResource{
                                                                        .mName = string::Format( "FG External Buffer {}", handle->GetDebugName() ),
                                                                        .mVersions = { ResourceVersion{} },
                                                                        .mIsImported = true } );
        return FGBufferHandle{ .mHandle = resource.mResourceID };
    }

    auto FrameGraph::Create( const FGTextureDescription &desc ) -> FGTextureHandle {
        MKT_BEGIN_PROFILER();
        auto &resource{ mResourceManager->Allocate( FGResourceType::eTexture ) };
        auto textureDesc{ renderer::rhi::TextureCreateDescription{}
            .SetName( desc.mName )
            .SetWidth( desc.mWidth )
            .SetHeight( desc.mHeight )
            .SetDepth( desc.mDepth )
            .SetMipCount( desc.mMipCount )
            .SetDimensions( desc.mDimension )
            .SetHeapType( desc.mHeapType )
            .SetMultisampling( desc.mMultisampling )
            .SetUsage( desc.mUsage )
            .SetFormat( desc.mFormat ) };

        mNodeControl->mResources[resource.mResourceID] = FGNodeResource{
            .mName{ desc.mName },
            .mDescription = textureDesc,
            .mVersions{ ResourceVersion{
                .mWriterPass{},  // No writers
                .mReaderPasses{},// No readers
            } },
            .mIsImported = false
        };

        return FGTextureHandle{ .mHandle = resource.mResourceID };
    }

    auto FrameGraph::CreateTransient( const FGTextureDescription &desc ) -> FGTextureHandle {
        MKT_BEGIN_PROFILER();
        const auto handle{ Create( desc ) };

        auto &node{ mNodeControl->mResources.at( handle.mHandle ) };
        node.mIsTransient = true;

        // The compiler never builds it; the transient allocator places it before execution.
        auto &resource{ mResourceManager->Get( handle.mHandle ) };
        resource.mIsTransient = true;
        resource.mNeedsRebuild = false;

        mTransients->Register( handle.mHandle, eastl::any_cast<const rhi::TextureCreateDescription &>( node.mDescription ) );
        mTransientHandles.push_back( handle.mHandle );

        return handle;
    }

    auto FrameGraph::SwapTexturesAfterPass( eastl::string_view passName, FGTextureHandle first, FGTextureHandle second ) -> void {
        if ( first.mHandle == second.mHandle || mTransients->IsTransient( first.mHandle ) || mTransients->IsTransient( second.mHandle ) ) {
            MKT_THROW_INVALID_ARGUMENT( "History swaps need two distinct persistent textures." );
        }

        mTextureSwaps.push_back( TextureSwap{
            .mPass = eastl::string{ passName.data(), passName.size() },
            .mFirst = first,
            .mSecond = second,
        } );
    }

    auto FrameGraph::ApplyTextureSwaps() -> void {
        for ( const auto &swap: mTextureSwaps ) {
            const auto pass{ mNodeControl->mNodes.find( swap.mPass ) };

            // A skipped pass wrote nothing, so the history stays where it is.
            if ( pass == mNodeControl->mNodes.end() || !pass->second.mHasRecorded ) {
                continue;
            }

            mResourceManager->SwapResourceStorage( swap.mFirst.mHandle, swap.mSecond.mHandle );
        }
    }

    auto FrameGraph::SetTransientAliasingEnabled( bool enabled ) -> void {
        mTransients->SetAliasingEnabled( enabled );
    }

    auto FrameGraph::GetTransientStatistics() const -> const FGTransientStatistics & {
        return mTransients->GetStatistics();
    }

    auto FrameGraph::UpdateTransientResources() -> void {
        MKT_BEGIN_PROFILER();

        if ( mTransients->IsEmpty() ) {
            return;
        }

        // Lifetimes span every pass in the frame order that declares or binds the
        // texture, executed or not, so enabling or culling a pass rarely re-places.
        ankerl::unordered_dense::map<FGResourceHandle, FGTransientLifetime> lifetimes{};

        // A use starts at the first pass of its barrier group, where the group's barriers are
        // recorded. The first barrier of a transient discards its memory, and the texture
        // that held that memory before must be done with it by then.
        const auto note{ [this, &lifetimes]( FGResourceHandle handle, core::u32 passIndex ) {
            if ( mTransients->IsTransient( handle ) ) {
                lifetimes[handle].Include( mBarrierGroups[passIndex].mFirst );
                lifetimes[handle].Include( passIndex );
            }
        } };

        for ( core::u32 passIndex{}; passIndex < mFramePassOrder.size(); ++passIndex ) {
            const auto &pass{ *mFramePasses[passIndex] };

            for ( const auto &[handle, usage]: pass.mResourceUsages ) {
                note( handle, passIndex );
            }

            for ( const auto &[handle, usage]: pass.mFrameResourceUsages ) {
                note( handle, passIndex );
            }

            for ( const auto handle: pass.mUndeclaredUses ) {
                note( handle, passIndex );
            }
        }

        // A batch on another queue may run anywhere between its two cuts of the frame order.
        for ( auto index{ mSchedule.mGraphicsBatchCount }; index < mSchedule.mBatches.size(); ++index ) {
            const auto &batch{ mSchedule.mBatches[index] };

            for ( const auto handle: batch.mResources ) {
                if ( mTransients->IsTransient( handle ) ) {
                    lifetimes[handle].Include( batch.mBegin > 0 ? batch.mBegin - 1 : 0 );
                    lifetimes[handle].Include( batch.mEnd );
                }
            }
        }

        auto placed{ mTransients->Update( lifetimes, mFrameOrderVersion ) };

        for ( auto &[handle, texture]: placed ) {
            // SetResource retires the old storage by fence.
            mResourceManager->SetResource( handle, eastl::move( texture ) );
        }
    }

    auto FrameGraph::ResetTransientHistories() -> void {
        for ( const auto handle: mTransientHandles ) {
            // Invalid history makes the first use of this frame a discard from Unknown.
            mResourceManager->Get( handle ).GetBarrierHistory() = {};
        }
    }

    auto FrameGraph::Create( const FGSamplerDescription &desc ) -> FGSamplerHandle {
        MKT_BEGIN_PROFILER();
        auto &resource{ mResourceManager->Allocate( FGResourceType::eSampler ) };
        auto samplerDesc{ renderer::rhi::SamplerCreateDescription{}
            .SetBorderColor( desc.mBorderColor )
            .SetMagFilter( desc.mMagFilter )
            .SetMinFilter( desc.mMinFilter )
            .SetMipLevels( desc.mMipLevels )
            .SetMaxAnisotropy( desc.mMaxAnisotropy )
            .SetMipBias( desc.mMipBias )
            .SetWrapU( desc.mWrapU )
            .SetWrapV( desc.mWrapV )
            .SetWrapW( desc.mWrapW ) };

        mNodeControl->mResources[resource.mResourceID] = FGNodeResource{
            .mName{ desc.mName },
            .mDescription = samplerDesc,
            .mVersions{ ResourceVersion{
                .mWriterPass{},  // No writers
                .mReaderPasses{},// No readers
            } },
            .mIsImported = false
        };

        return FGSamplerHandle{ .mHandle = resource.mResourceID };
    }

    auto FrameGraph::CreateResource( FGResourceType type, FGNodeResource &node, rhi::PipelineHandle pipeline ) -> core::Ref<core::Resource> {

        MKT_BEGIN_PROFILER();
        const auto &description{ node.mDescription };
        core::Ref<core::Resource> resource{};

        switch ( type ) {
            case FGResourceType::eDenoiser: {
                resource = mDevice->CreateDenoiser( eastl::any_cast<const rhi::DenoiserDescription &>( description ) );
                break;
            }
            case FGResourceType::eBuffer: {
                if ( node.mIsContentsReleased && !node.mContents ) {
                    MKT_THROW_RUNTIME_ERROR( string::Format(
                        "Supply fresh initializer data before rebuilding buffer '{}'.", node.mName ) );
                }

                resource = mDevice->CreateBuffer( eastl::any_cast<const rhi::BufferCreateDescription &>( description ) );
                break;
            }

            case FGResourceType::eTexture: {
                const auto &texture{ eastl::any_cast<const rhi::TextureCreateDescription &>( description ) };

                if ( !node.mContents ) {
                    const auto &source{ node.mSourcePath };

                    if ( !source.IsEmpty() ) {
                        auto image{ asset::ProcessImage2D( source ) };

                        if ( !image || image->mWidth != texture.mWidth || image->mHeight != texture.mHeight ||
                             image->mMipCount != texture.mMipCount || asset::GetTextureFormat( image->mFormat ) != texture.mFormat ) {
                            MKT_THROW_RUNTIME_ERROR( string::Format(
                                "Cannot reload texture '{}': source is unavailable or its dimensions, format or mip count changed. Reimport the texture.",
                                source.GetPath() ) );
                        }

                        node.mContents = image->mBufferSpan;
                    }
                    else if ( node.mIsContentsReleased ) {
                        MKT_THROW_RUNTIME_ERROR( string::Format(
                            "Supply fresh initializer data before rebuilding texture '{}'.", node.mName ) );
                    }
                }

                resource = mDevice->CreateTexture( texture );
                break;
            }

            case FGResourceType::eSampler:
                resource = mDevice->CreateSampler( eastl::any_cast<const rhi::SamplerCreateDescription &>( description ) );
                break;
            case FGResourceType::ePipeline:
                resource = CreatePipeline( eastl::any_cast<const FGPipelineDescription &>( description ) );
                break;
            case FGResourceType::eShaderTable:
                if ( !pipeline || pipeline->GetPipelineType() != rhi::PipelineType::eRayTracing ) {
                    MKT_THROW_INVALID_ARGUMENT( "A graph shader table requires a compiled ray-tracing pipeline." );
                }

                resource = mDevice->CreateShaderTable( rhi::ShaderTableDescription{}.SetPipeline( pipeline.GetPtr() ) );
                break;
            default:
                MKT_THROW_INVALID_ARGUMENT( "Cannot build this frame graph resource type." );
        }

        if ( !resource ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Failed to create frame graph resource '{}'.", node.mName ).c_str() );
        }

        if ( mFlags.Has( FrameGraphFlagsBits::EnableDebugNames ) ) {
            core::checked_cast<rhi::DeviceObject *>( resource.GetPtr() )->SetDebugName( node.mName );
        }

        return resource;
    }

    auto FrameGraph::CreatePipeline( const FGPipelineDescription &desc ) -> rhi::PipelineHandle {
        if ( !mShaderLibrary ) {
            MKT_THROW_INVALID_ARGUMENT( "Frame graph pipeline creation requires a shader library." );
        }

        const auto loadShader{ [this, &desc]( const filesystem::Path &path, rhi::ShaderType stage, eastl::string_view entry ) {
            return mShaderLibrary->LoadShader( path.GetPath(), stage, entry, desc.mMacros );
        } };

        const auto entryPoint{ [&]( FGStageType stage ) -> eastl::string_view {
            const auto found{ desc.mEntryPoints.find( stage ) };
            return found != desc.mEntryPoints.end() ? eastl::string_view{ found->second } : eastl::string_view{ "main" };
        } };

        const bool explicitBindings{ !desc.mBindings.empty() || !desc.mVertexStreams.empty() };

        if ( mBindless && explicitBindings ) {
            MKT_THROW_INVALID_ARGUMENT( string::Format( "Pipeline '{}' declares fixed slots or vertex input, but this graph is bindless.", desc.mName ) );
        }

        const auto layout{ mBindless ? mPipelineLayout : CreateExplicitLayout( desc ) };

        rhi::PipelineHandle pipeline{};
        if ( desc.mPipelineType == renderer::rhi::PipelineType::eGraphics ) {
            MKT_ASSERT( !desc.mShaders.empty(), "Creating graphics pipeline without shaders." );
            auto graphicsPipelineDesc{ renderer::rhi::GraphicsPipelineDescription{}
                .SetPipelineLayout( layout )
                .SetTopology( desc.mTopology )
                .SetCullMode( desc.mCullMode )
                .SetMultisampling( desc.mMultisampling )
                .SetAlphaToCoverage( desc.mAlphaToCoverage )
                .SetPolygonMode( desc.mPolygonMode )
                .SetAlphaBlendState( desc.mAlphaBlendState )
                .SetDepthTest( desc.mEnableDepthTest )
                .SetDepthWrite( desc.mEnableDepthWrite )
                .SetDepthClamp( desc.mEnableDepthClamp )
                .SetDepthFormat( desc.mDepthFormat ) };

            // Color formats
            for ( const auto &format: desc.mColorFormats ) {
                graphicsPipelineDesc.AddColorFormat( format );
            }

            // Shaders
            for ( const auto &shader: desc.mShaders ) {
                auto module{ loadShader( shader.second, GetShaderFlagsFromStage( shader.first ), entryPoint( shader.first ) ) };

                if ( shader.first == FGStageType::eVertex && !desc.mVertexStreams.empty() ) {
                    graphicsPipelineDesc.SetInputLayout( CreateInputLayout( desc, module ) );
                }

                graphicsPipelineDesc.AddShader( eastl::move( module ) );
            }

            pipeline = mDevice->CreatePipeline( graphicsPipelineDesc );
        }
        else if ( desc.mPipelineType == renderer::rhi::PipelineType::eCompute ) {
            MKT_ASSERT( desc.mShaders.contains( FGStageType::eCompute ), "Creating compute pipeline without compute shader." );
            auto computePipelineDesc{ renderer::rhi::ComputePipelineDescription{}
                .SetPipelineLayout( layout )
                .SetComputeStage( loadShader( desc.mShaders.at( FGStageType::eCompute ),
                        renderer::rhi::ShaderType::eCompute, entryPoint( FGStageType::eCompute ) ) ) };

            pipeline = mDevice->CreatePipeline( computePipelineDesc );
        }
        else if ( desc.mPipelineType == rhi::PipelineType::eRayTracing ) {
            if ( !desc.mShaders.contains( FGStageType::eRayGen ) || !desc.mShaders.contains( FGStageType::eMiss ) ||
                 !desc.mShaders.contains( FGStageType::eClosestHit ) ) {
                MKT_THROW_RUNTIME_ERROR( "Ray-tracing graph pipelines require ray-generation, miss and closest-hit shaders." );
            }

            rhi::RayTracingPipelineDescription rayDescription{};
            rayDescription.mPipelineLayout = layout;
            rayDescription.mPayloadBytes = desc.mRayPayloadBytes;
            rayDescription.mRecursionDepth = desc.mRayRecursionDepth;
            rayDescription.mRayGenerationEntry = entryPoint( FGStageType::eRayGen );
            rayDescription.mMissEntry = entryPoint( FGStageType::eMiss );
            rayDescription.mClosestHitEntry = entryPoint( FGStageType::eClosestHit );
            rayDescription.mRayGeneration = loadShader( desc.mShaders.at( FGStageType::eRayGen ),
                rhi::ShaderType::eRayGeneration, rayDescription.mRayGenerationEntry );
            rayDescription.mMiss = loadShader( desc.mShaders.at( FGStageType::eMiss ),
                rhi::ShaderType::eMiss, rayDescription.mMissEntry );
            rayDescription.mClosestHit = loadShader( desc.mShaders.at( FGStageType::eClosestHit ),
                rhi::ShaderType::eClosestHit, rayDescription.mClosestHitEntry );
            try {
                pipeline = mDevice->CreatePipeline( rayDescription );
            } catch ( const std::exception &error ) {
                // Startup prepares several graph pipelines concurrently. Preserve
                // the graph/shader identity when a backend rejects one program;
                // a native error code alone does not identify the failing variant.
                MKT_THROW_RUNTIME_ERROR( string::Format( "Cannot create ray-tracing pipeline '{}' with ray-generation shader '{}': {}",
                    desc.mName, desc.mShaders.at( FGStageType::eRayGen ).GetPath(), error.what() ) );
            }
        }

        if ( !pipeline ) {
            MKT_THROW_RUNTIME_ERROR( "Failed to create framegraph pipeline." );
        }

        return pipeline;
    }

    auto FrameGraph::CreateExplicitLayout( const FGPipelineDescription &desc ) -> rhi::PipelineLayoutHandle {
        rhi::PipelineLayoutCreateDescription layout{};

        // Fixed-slot backends have no push constants: parameters travel in constant buffers.
        layout.SetPushConstantSize( 0 );

        if ( !desc.mBindings.empty() ) {
            auto bindings{ rhi::BindingLayoutDescription{}
                .SetRegisterSpace( 0 )
                .SetShaderVisibility( desc.mBindingVisibility ) };

            for ( const auto &item: desc.mBindings ) {
                bindings.AddItem( item );
            }

            layout.AddBindingLayout( mDevice->CreateBindingLayout( bindings ) );
        }

        auto result{ mDevice->CreatePipelineLayout( layout ) };

        if ( !result ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Cannot create the binding layout of pipeline '{}'.", desc.mName ) );
        }

        return result;
    }

    auto FrameGraph::CreateInputLayout( const FGPipelineDescription &desc, const rhi::ShaderModuleHandle &vertex ) -> rhi::InputLayoutHandle {
        auto input{ mDevice->CreateInputLayout( rhi::InputLayoutCreateDescription{}
            .SetBindings( desc.mVertexStreams )
            .SetAttributes( desc.mVertexAttributes )
            .SetShader( vertex ) ) };

        if ( !input ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Cannot create the vertex input of pipeline '{}'.", desc.mName ) );
        }

        return input;
    }
}// namespace mikoto::renderer
