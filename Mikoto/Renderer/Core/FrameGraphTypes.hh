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

#ifndef MIKOTO_RENDERER_FRAME_GRAPH_TYPES_HH
#define MIKOTO_RENDERER_FRAME_GRAPH_TYPES_HH

#include <ankerl/unordered_dense.h>

#include <EASTL/shared_ptr.h>
#include <EASTL/fixed_hash_map.h>
#include <EASTL/fixed_vector.h>
#include <EASTL/functional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/unordered_map.h>
#include <EASTL/vector.h>

#include <taskflow/taskflow.hpp>

#include <Assets/AssetRegistryService.hh>

#include <Core/Blackboard.hh>
#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Resource.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Memory/Allocator.hh>
#include <Memory/FreeListAllocator.hh>
#include <Memory/MemoryArena.hh>

#include <Renderer/Core/GpuQueryProfiler.hh>
#include <Renderer/Rhi/Descriptor.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Pipeline.hh>
#include <Renderer/Rhi/Types.hh>

#include <Shaders/ShaderCompiler.hh>

namespace mikoto::renderer {

    // Shader define
    typedef core::u64 SPointer;
    typedef core::u64 SArraySize;

    // Represents the handle for any resource
    using FGResourceHandle = core::u32;

    struct FGTextureHandle {
        FGResourceHandle mHandle{};
    };
    struct FGBufferHandle {
        FGResourceHandle mHandle{};
    };
    struct FGDenoiserHandle {
        FGResourceHandle mHandle{};
    };
    struct FGSamplerHandle {
        FGResourceHandle mHandle{};
    };
    struct FGPipelineHandle {
        FGResourceHandle mHandle{};
    };

    struct FGShaderTableHandle {
        FGResourceHandle mHandle{};
    };
    struct FGAccelerationStructureHandle {
        FGResourceHandle mHandle{};
    };

    enum class FGStageType {
        eVertex,
        eHull,
        eDomain,
        eGeometry,
        ePixel,

        eTask,
        eMesh,

        eTransfer,

        eCompute,

        eRayGen,
        eIntersection,
        eAnyHit,
        eClosestHit,
        eMiss,
        eCount,
    };

    // These should represent pipeline stageFGPipelineStage::eUnorderedAccess
    enum class FGPipelineStage {
        eUnknown,
        eConstantBuffer,
        eVertexBuffer,
        eIndexBuffer,
        eIndirectArgument,

        eVertexShader,
        eTaskShader,
        eMeshShader,
        ePixelShader,
        eHullShader,
        eDomainShader,
        eGeometryShader,
        eComputeShader,
        eRayTracingShader,

        eRenderTarget,
        eDepthTarget,
        eCopy,
        eResolve,
        ePresent,

        eVideoDecodeSource,
        eVideoDecodeOutput,
        eVideoDecodeReference,

        eAccelStructRead,
        eAccelStructWrite,
        eAccelStructBuildInput,
        eAccelStructBuildBlas,
    };

    // This will represent resource access
    enum class FGResourceAccess {
        eNone,
        eRead,
        // Read-only shader storage access (GENERAL), still a dependency reader.
        eReadStorage,
        eWrite,
        // A write that may overlap the other concurrent writes of the same resource next to it,
        // in any order and without a barrier between them: atomic accumulation ( adds, ors ) or
        // writes to disjoint parts. Like a read group, the run shares one barrier from what came
        // before, and whatever comes after waits for every writer of the run.
        eWriteConcurrent,
    };

    /** Whether an access writes: plain or concurrent. */
    MKT_NODISCARD constexpr auto IsWriteAccess( FGResourceAccess access ) -> bool {
        return access == FGResourceAccess::eWrite || access == FGResourceAccess::eWriteConcurrent;
    }

    enum class FGExecutionPolicy {
        ePerFrame,
        eOnWake,
        eOnce,
    };

    enum class FGResourceType {
        eInvalid = -1,
        eTexture,
        eBuffer,
        eSampler,
        ePipeline,
        eAccelerationStructure,
        eShaderTable,
        eDenoiser,
    };

    /** What a pass records. Each kind may only declare the stages its commands touch
     * ( IsStageAllowed ), following Daxa's task types:
     * https://github.com/Ipotrick/Daxa/blob/master/include/daxa/utils/task_graph_types.hpp */
    enum class FGPassType {
        eGraphics,  // draws
        eCompute,   // dispatches, external compute and denoisers
        eRayTracing,// ray dispatches and acceleration-structure builds
        eTransfer,  // uploads, copies and resolves
        eVideo,     // decode work on the video queue
        eGeneric,   // records nothing; declares uses of any stage, e.g. layout transitions
    };

    /** Kinds a compute queue can run: dispatches, ray dispatches and copies. */
    MKT_NODISCARD constexpr auto IsComputeQueuePass( FGPassType type ) -> bool {
        return type == FGPassType::eCompute || type == FGPassType::eRayTracing || type == FGPassType::eTransfer;
    }

    /** The kind of work a pass records on its queue. Changing kind on one queue is a subchannel
     * switch: the GPU waits for the queue to go idle first ( NVIDIA, "Advanced API Performance:
     * Async Compute and Overlap" ), so the frame order keeps each kind together where it can. */
    enum class FGWorkload : core::u8 {
        eNone,    // nothing recorded, or no GPU work ( generic passes )
        eGraphics,// draws
        eCompute, // dispatches and ray dispatches
        eCopy,    // copies and uploads
        eCount
    };

    struct ResourceVersion {
        eastl::string mWriterPass{};                 // Each Read() links to the current version's writer -> automatic dependency edge.
        eastl::vector<eastl::string> mReaderPasses{};// Each Write() to a resource creates a new version.

        // A version written by a run of concurrent writers instead of one writer: the writers,
        // and the passes the run starts after, which every writer of the run depends on.
        eastl::vector<eastl::string> mConcurrentWriters{};
        eastl::vector<eastl::string> mRunPredecessors{};

        MKT_NODISCARD auto HasWriter() const -> bool;
    };

    struct FGNodeResource {
        eastl::string mName{};
        eastl::any mDescription{};
        eastl::vector<ResourceVersion> mVersions{};// version 0, 1, 2...
        bool mIsImported{ false };                 // imported = externally owned (e.g. swapchain)

        // Rebuilds must reload or replace initializer data released after upload.
        bool mInitializersReleased{};
        filesystem::Path mSourcePath{};

        // Storage is placed by the transient allocator, aliasing other transients.
        bool mIsTransient{};
    };

    struct FGResourceTrack {
        // Keep each declared stage; a Vulkan barrier combines their stage masks.
        eastl::fixed_vector<FGPipelineStage, 2> mStages{};
        FGResourceAccess mAccess{};
    };

    struct FGDenoiserDescription : rhi::DenoiserDescription {
        eastl::string mName{};

        auto SetName( eastl::string_view name ) -> FGDenoiserDescription &;
        auto SetType( rhi::ImageDenoiserType type ) -> FGDenoiserDescription &;
        auto SetQuality( rhi::ImageDenoiserQuality quality ) -> FGDenoiserDescription &;
        auto SetPreset( rhi::RayReconstructionPreset preset ) -> FGDenoiserDescription &;
        auto SetInputSize( core::uint2 size ) -> FGDenoiserDescription &;
        auto SetOutputSize( core::uint2 size ) -> FGDenoiserDescription &;
    };

    struct FGDenoiserDispatch {
        // Noisy colour.
        FGTextureHandle mColor{};

        // Guides.
        FGTextureHandle mDiffuseAlbedo{};
        FGTextureHandle mSpecularAlbedo{};
        FGTextureHandle mNormalRoughness{};
        FGTextureHandle mDepth{};
        FGTextureHandle mMotion{};

        FGTextureHandle mOutput{};
        rhi::DenoiserFrameParameters mFrame{};
    };

    struct FGSamplerDescription {
        eastl::string mName{};

        float mMipLevels{ 1.0f };
        float mMaxAnisotropy{ 1.0f };

        renderer::rhi::SamplerFilter mMinFilter{ renderer::rhi::SamplerFilter::eNearest };
        renderer::rhi::SamplerFilter mMagFilter{ renderer::rhi::SamplerFilter::eNearest };
        renderer::rhi::SamplerWrapMode mWrapU{ renderer::rhi::SamplerWrapMode::eRepeat };
        renderer::rhi::SamplerWrapMode mWrapV{ renderer::rhi::SamplerWrapMode::eRepeat };
        renderer::rhi::SamplerWrapMode mWrapW{ renderer::rhi::SamplerWrapMode::eRepeat };

        renderer::rhi::Color mBorderColor{ 0.0f, 0.0f, 0.0f, 1.0f };

        auto SetMipLevels( float mipLevels ) -> FGSamplerDescription &;
        auto SetMaxAnisotropy( float anisotropy ) -> FGSamplerDescription &;

        auto SetBorderColor( const renderer::rhi::Color &color ) -> FGSamplerDescription &;

        auto SetName( eastl::string_view name ) -> FGSamplerDescription &;
        auto SetFilter( renderer::rhi::SamplerFilter filter ) -> FGSamplerDescription &;
        auto SetMinFilter( renderer::rhi::SamplerFilter filter ) -> FGSamplerDescription &;
        auto SetMagFilter( renderer::rhi::SamplerFilter filter ) -> FGSamplerDescription &;

        auto SetWrap( renderer::rhi::SamplerWrapMode wrap ) -> FGSamplerDescription &;
        auto SetWrapU( renderer::rhi::SamplerWrapMode wrap ) -> FGSamplerDescription &;
        auto SetWrapV( renderer::rhi::SamplerWrapMode wrap ) -> FGSamplerDescription &;
        auto SetWrapW( renderer::rhi::SamplerWrapMode wrap ) -> FGSamplerDescription &;
    };

    struct FGPipelineDescription {
        eastl::string mName{};

        rhi::Multisampling mMultisampling{ rhi::Multisampling::eMsaaX1 };
        renderer::rhi::PrimitiveTopology mTopology{ renderer::rhi::PrimitiveTopology::eTriangleList };
        renderer::rhi::PipelineType mPipelineType{ renderer::rhi::PipelineType::eInvalid };

        eastl::fixed_hash_map<FGStageType, filesystem::Path,
            core::as<core::u32>( FGStageType::eCount )>
            mShaders{};

        renderer::rhi::PolygonMode mPolygonMode{ renderer::rhi::PolygonMode::eFill };
        renderer::rhi::CullMode mCullMode{ renderer::rhi::CullMode::eNone };

        renderer::rhi::Format mDepthFormat{};
        eastl::fixed_vector<renderer::rhi::Format, rhi::kMaxColorFormats> mColorFormats{};

        core::u32 mRayPayloadBytes{ 32 };
        core::u32 mRayRecursionDepth{ 1 };
        eastl::fixed_hash_map<FGStageType, eastl::string, core::as<core::u32>( FGStageType::eCount )> mEntryPoints{};

        // Preprocessor macros for every stage, after the device's own ( ShaderLibrary ).
        eastl::vector<shaders::ShaderMacro> mMacros{};

        bool mEnableDepthTest{ true };
        bool mEnableDepthWrite{ true };
        rhi::BlendState mAlphaBlendState{};

        // Fixed resource slots and vertex input, for graphs without bindless tables
        // (FrameGraph::IsBindless). Bindless graphs reject them.
        eastl::vector<rhi::BindingLayoutItem> mBindings{};
        rhi::ShaderFlags mBindingVisibility{ rhi::ShaderFlagsBits::All };
        eastl::vector<rhi::VertexBindingDescription> mVertexStreams{};
        eastl::vector<rhi::VertexAttributeDescription> mVertexAttributes{};

        auto SetCullMode( renderer::rhi::CullMode mode ) -> FGPipelineDescription &;
        auto SetPolygonMode( renderer::rhi::PolygonMode mode ) -> FGPipelineDescription &;

        auto SetMultisampling( renderer::rhi::Multisampling msaa ) -> FGPipelineDescription &;

        auto SetDepthTest( bool value ) -> FGPipelineDescription &;
        auto SetDepthWrite( bool value ) -> FGPipelineDescription &;
        auto SetDepthFormat( renderer::rhi::Format format ) -> FGPipelineDescription &;

        auto SetAlphaBlendState( const rhi::BlendState &state ) -> FGPipelineDescription &;
        auto SetBlendEnable( bool value ) -> FGPipelineDescription &;

        auto AddColorFormat( renderer::rhi::Format format ) -> FGPipelineDescription &;
        auto SetName( eastl::string_view name ) -> FGPipelineDescription &;
        auto SetPipelineType( renderer::rhi::PipelineType type ) -> FGPipelineDescription &;
        auto PushShader( const filesystem::Path &path, FGStageType stage, eastl::string_view entryPoint = "main" ) -> FGPipelineDescription &;
        auto AddMacro( eastl::string_view name, eastl::string_view value = "1" ) -> FGPipelineDescription &;
        auto SetTopology( renderer::rhi::PrimitiveTopology ) -> FGPipelineDescription &;

        auto AddBinding( const rhi::BindingLayoutItem &item ) -> FGPipelineDescription &;
        auto SetBindingVisibility( rhi::ShaderFlags visibility ) -> FGPipelineDescription &;
        auto AddVertexStream( const rhi::VertexBindingDescription &stream ) -> FGPipelineDescription &;
        auto AddVertexAttribute( const rhi::VertexAttributeDescription &attribute ) -> FGPipelineDescription &;
    };

    struct FGBufferDescription {
        eastl::string mName{};
        rhi::Format mFormat{ rhi::Format::eUnknown };

        core::u32 mElementCount{};
        core::u32 mElementSizeBytes{};// If we do not know the size of individual elements this is equal to the whole range

        rhi::HeapType mHeapType{ rhi::HeapType::eDeviceLocal };
        rhi::BufferUsageFlags mBufferUsageFlags{ renderer::rhi::BufferUsageFlagsBits::Structured };

        memory::BufferSpanHandle mInitialContents{};

        auto SetName( eastl::string_view name ) -> FGBufferDescription &;
        auto SetInitialData( memory::BufferSpanHandle data ) -> FGBufferDescription &;
        auto SetUsage( rhi::BufferUsageFlags flags ) -> FGBufferDescription &;
        auto SetFormat( rhi::Format format ) -> FGBufferDescription &;
        auto SetSizeBytes( core::usize byteSize ) -> FGBufferDescription &;
        auto SetElementsSize( core::u32 elementCount, core::usize elementSizeBytes ) -> FGBufferDescription &;
        auto SetHeapType( rhi::HeapType heap ) -> FGBufferDescription &;
    };

    struct FGAccelerationStructureDescription {
        eastl::string mName{};
    };

    struct FGShaderTableDescription {
        eastl::string mName{};
        FGPipelineHandle mPipeline{};
    };

    // A vertex/index buffer pair that bottom-level builds read positions and indices from.
    struct FGAccelerationSource {
        FGBufferHandle mVertices{};
        FGBufferHandle mIndices{};
    };

    // One mesh range in a build source and its TLAS instance transform. Indices are
    // relative to the range's first vertex, found at mVertexOffset bytes into the source.
    struct FGAccelerationGeometry {
        core::u32 mSource{};// Index into the sources passed to the build.

        // Range of indices and vertices.
        core::u32 mFirstIndex{};
        core::u32 mIndexCount{};
        core::u32 mVertexOffset{};
        core::u32 mVertexCount{};
        core::u32 mVertexStride{ 12 };

        // Instance.
        eastl::array<float, 12> mTransform{ 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 };
        core::u32 mInstanceID{};
        core::u8 mMask{ 0xFF };

        core::u64 mRevision{};// Nonzero local-shape identity permits reuse of an unchanged BLAS.
        // Optional per-triangle opacity, part of the shape's identity: the revision covers it.
        rhi::OpacityMicromapHandle mOpacityMicromap{};
    };

    struct FGTextureDescription {
        eastl::string mName{};

        core::u32 mWidth{};
        core::u32 mHeight{};
        core::u32 mDepth{ 1 };
        core::u32 mMipCount{ 1 };

        rhi::Multisampling mMultisampling{ rhi::Multisampling::eMsaaX1 };
        rhi::TextureDimension mDimension{ rhi::TextureDimension::eTexture2D };
        rhi::TextureUsageFlags mUsage{ rhi::TextureUsageFlagsBits::ShaderResource };

        rhi::Format mFormat{ rhi::Format::eRGBA8_SNORM };
        rhi::HeapType mHeapType{ rhi::HeapType::eDeviceLocal };

        auto SetName( eastl::string_view name ) -> FGTextureDescription &;
        auto SetWidth( core::u32 width ) -> FGTextureDescription &;
        auto SetHeight( core::u32 height ) -> FGTextureDescription &;
        auto SetDepth( core::u32 depth ) -> FGTextureDescription &;
        auto SetMipCount( core::u32 count ) -> FGTextureDescription &;

        auto SetHeapType( rhi::HeapType heapType ) -> FGTextureDescription &;
        auto SetMultisampling( rhi::Multisampling sampleCount ) -> FGTextureDescription &;

        auto SetDimensions( rhi::TextureDimension dimensions ) -> FGTextureDescription &;

        auto SetFormat( rhi::Format usage ) -> FGTextureDescription &;
        auto SetUsage( rhi::TextureUsageFlags usage ) -> FGTextureDescription &;
    };

    /** Access scopes recorded by graph passes and command-context helpers. */
    struct FGBarrierHistory {
        rhi::PipelineStageFlags mStages{ rhi::PipelineStageFlagsBits::None };
        rhi::BarrierAccessFlags mAccess{ rhi::BarrierAccessFlagsBits::None };
        rhi::TextureLayoutFlags mLayout{ rhi::TextureLayoutBits::Unknown };
        bool mIsValid{};

        // The scope is a run of concurrent writes ( FGResourceAccess::eWriteConcurrent ).
        bool mConcurrentWrite{};

        // Graph-owned history survives command buffers; it advances only when
        // the corresponding barrier is recorded, never during pass registration.
        MKT_NODISCARD auto Next( rhi::TextureLayoutFlags layout,
            rhi::PipelineStageFlags stages, rhi::BarrierAccessFlags accesses, bool concurrentWrite = false ) const -> FGBarrierHistory;
    };

    /** Retained local-shape BLAS metadata, independent of any camera. A built structure
     * owns its geometry, so the revision identifies it even after its inputs move.
     */
    struct FGCachedBottomLevel {
        core::u64 mRevision{};
        core::u32 mIndexCount{};
        core::u32 mVertexCount{};
        core::u32 mVertexStride{};

        rhi::AccelStructureHandle mStructure{};

        MKT_NODISCARD auto CanReuse( const FGAccelerationGeometry &geometry ) const -> bool;
    };

    /** World-owned acceleration data; graph handles/descriptors remain local. */
    struct FGSharedAccelerationStorage {
        rhi::AccelStructureHandle mStructure{};
        eastl::vector<FGCachedBottomLevel> mBottomLevels{};
    };

    /** Backing allocation and recorded access scopes shared by sequential view graphs.
     * All readers/writers use the graphics queue; concurrent queue ownership requires
     * an explicit submission dependency before using this binding.
     */
    struct FGSharedBufferStorage {
        // Creation metadata follows the world-owned allocation, not any view graph.
        rhi::BufferCreateDescription mDescription{};
        rhi::BufferHandle mBuffer{};
        FGBarrierHistory mBarrierHistory{};
    };

    using FGBufferImportSource = eastl::function<eastl::shared_ptr<FGSharedBufferStorage>()>;
    using FGAccelerationImportSource = eastl::function<eastl::shared_ptr<FGSharedAccelerationStorage>()>;

    struct FGResource {
        core::Ref<core::Resource> mResource{};
        FGResourceHandle mResourceID{};
        FGResourceType mType{ FGResourceType::eInvalid };

        FGBarrierHistory mBarrierHistory{};
        bool mIsDeferredImport{};

        // Storage shared between graphs.
        eastl::shared_ptr<FGSharedBufferStorage> mSharedBuffer{};
        eastl::shared_ptr<FGSharedAccelerationStorage> mSharedAcceleration{};

        MKT_NODISCARD auto GetBarrierHistory() -> FGBarrierHistory &;
        MKT_NODISCARD auto GetBarrierHistory() const -> const FGBarrierHistory &;

        // Registration allocates only this slot; compilation creates its GPU object.
        bool mNeedsRebuild{ true };

        // Contents are undefined at the first use of every frame (aliased memory).
        bool mIsTransient{};
    };

    /** Resolves the layout for a graph-declared sampled/storage/attachment use. */
    MKT_NODISCARD auto GetTextureLayout( FGPipelineStage stage, FGResourceAccess access ) -> rhi::TextureLayoutFlags;

    /** The usage a texture must be created with for one declared access. */
    MKT_NODISCARD auto GetTextureUsage( FGPipelineStage stage, FGResourceAccess access ) -> rhi::TextureUsageFlags;

    /** Whether a pass of this kind may declare a use at the stage. */
    MKT_NODISCARD auto IsStageAllowed( FGPassType type, FGPipelineStage stage ) -> bool;

    MKT_NODISCARD auto GetPassTypeName( FGPassType type ) -> core::cstr;
    MKT_NODISCARD auto GetPipelineStageName( FGPipelineStage stage ) -> core::cstr;

}// namespace mikoto::renderer

#endif//MIKOTO_RENDERER_FRAME_GRAPH_TYPES_HH
