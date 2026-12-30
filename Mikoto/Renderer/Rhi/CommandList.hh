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

#ifndef MIKOTO_RENDERER_RHI_COMMAND_LIST_HH
#define MIKOTO_RENDERER_RHI_COMMAND_LIST_HH

#include <source_location>

#include <EASTL/fixed_vector.h>
#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Resource.hh>
#include <Core/Types.hh>

#include <Memory/BufferSpan.hh>

#include <Renderer/Rhi/Buffer.hh>
#include <Renderer/Rhi/Denoiser.hh>
#include <Renderer/Rhi/DeviceObject.hh>
#include <Renderer/Rhi/Pipeline.hh>
#include <Renderer/Rhi/ShaderTable.hh>
#include <Renderer/Rhi/Texture.hh>
#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/Utility.hh>

namespace mikoto::renderer::rhi {
    class IVideoEncoder;
    class IVideoSurface;

    struct VideoDecodeDescription;
    struct VideoEncodeDescription;

    // Forward declaration
    class IQueue;

    /**
     * Where the bytes of one mip are in a buffer, and where they go.
     */
    struct BufferTextureRegion {
        core::usize mBufferOffset{};
        core::usize mRowPitch{}; /**< Bytes from one row of texels or blocks to the next; zero for rows without gaps. */
        core::u32 mMip{};
        core::u32 mLayer{};
    };

    /**
     * A three-dimensional subregion of a texture mip level and array layer.
     */
    struct TextureSlice {
        core::u32 x{};
        core::u32 y{};
        core::u32 z{};

        core::u32 mWidth{ 4 };
        core::u32 mHeight{ 4 };
        core::u32 mDepth{ 1 };
        core::u32 mMipLevel{};

        core::u32 mArrayLayer{}; /**< Cube face, for example. */
    };

    /**
     * Viewport and scissor state to apply while recording commands.
     */
    struct ViewportState {
        // note: you can only set each of these either in the PSO or per draw call in DrawArguments
        // it is not legal to have the same state set in both the PSO and DrawArguments
        // leaving these vectors empty means no state is set
        eastl::fixed_vector<Viewport, kMaxViewports> mViewports{};
        eastl::fixed_vector<Rect, kMaxViewports> mScissorRects{};

        auto AddViewport( const Viewport& v ) -> ViewportState&;

        auto AddScissorRect( const Rect& r ) -> ViewportState&;

        /** Cuts off at the viewport's own edges. */
        auto AddViewportAndScissorRect( const Viewport& v ) -> ViewportState&;
    };

    /**
     * Parameters for direct indexed or non-indexed draw calls.
     */
    struct DrawArguments {
        core::u32 mVertexCount{ 0 };
        core::u32 mIndexCount{ 0 };

        core::u32 mInstanceCount{ 1 };
        core::u32 mFirstVertex{ 0 };
        core::u32 mFirstInstance{ 0 };

        core::u32 mFirstIndex{ 0 };
        core::i32 mVertexOffset{ 0 };

        constexpr auto SetVertexCount( core::u32 value ) -> DrawArguments& { mVertexCount = value; return *this; }

        constexpr auto SetIndexCount(core::u32 value) -> DrawArguments& { mIndexCount = value; return *this; }

        constexpr auto SetInstanceCount(core::u32 value) -> DrawArguments& { mInstanceCount = value; return *this; }

        constexpr auto SetFirstVertex(core::u32 value) -> DrawArguments& { mFirstVertex = value; return *this; }

        constexpr auto SetFirstInstance(core::u32 value) -> DrawArguments& { mFirstInstance = value; return *this; }

        constexpr auto SetFirstIndex(core::u32 value) -> DrawArguments& { mFirstIndex = value; return *this; }

        constexpr auto SetVertexOffset( core::i32 value ) -> DrawArguments& { mVertexOffset = value; return *this; }
    };

    /**
     * GPU-written parameter layout for a non-indexed indirect draw.
     */
    struct DrawIndirectArguments {
        core::u32 mVertexCount{ 0 };
        core::u32 mInstanceCount{ 1 };
        core::u32 mStartVertexLocation{ 0 };
        core::u32 mStartInstanceLocation{ 0 };

        constexpr auto SetVertexCount(core::u32 value) -> DrawIndirectArguments& { mVertexCount = value; return *this; }

        constexpr auto SetInstanceCount(core::u32 value) -> DrawIndirectArguments& { mInstanceCount = value; return *this; }

        constexpr auto SetStartVertexLocation(core::u32 value) -> DrawIndirectArguments& { mStartVertexLocation = value; return *this; }

        constexpr auto SetStartInstanceLocation(core::u32 value) -> DrawIndirectArguments& { mStartInstanceLocation = value; return *this; }
    };

    /** Invocation dimensions for the currently bound ray-tracing pipeline.
     *
     * Bind the pipeline, resources and constants explicitly before dispatch.
     * The caller owns resource transitions and bindless resource lifetimes.
     */
    struct RayTracingDispatchDescription {
        /** The number of ray generation shader invocations in the X dimension. */
        core::u32 mWidth{};

        /** The number of ray generation shader invocations in the Y dimension. */
        core::u32 mHeight{};

        /** The number of ray generation shader invocations in the Z dimension. Defaults to 1. */
        core::u32 mDepth{ 1 };
    };

    /**
     * GPU-written parameter layout for an indexed indirect draw.
     */
    struct DrawIndexedIndirectArguments {
        core::u32 mIndexCount{ 0 };
        core::u32 mInstanceCount{ 1 };
        core::u32 mStartIndexLocation{ 0 };
        core::i32 mBaseVertexLocation{ 0 };
        core::u32 mStartInstanceLocation{ 0 };

        constexpr auto SetIndexCount(core::u32 value) -> DrawIndexedIndirectArguments& { mIndexCount = value; return *this; }

        constexpr auto SetInstanceCount(core::u32 value) -> DrawIndexedIndirectArguments& { mInstanceCount = value; return *this; }

        constexpr auto SetStartIndexLocation(core::u32 value) -> DrawIndexedIndirectArguments& { mStartIndexLocation = value; return *this; }

        constexpr auto SetBaseVertexLocation(core::i32 value) -> DrawIndexedIndirectArguments& { mBaseVertexLocation = value; return *this; }

        constexpr auto SetStartInstanceLocation(core::u32 value) -> DrawIndexedIndirectArguments& { mStartInstanceLocation = value; return *this; }
    };

    /**
     * Associates a vertex buffer with an input-layout binding slot.
     */
    struct VertexBufferBinding {
        IBuffer* mBuffer{};
        core::u32 mSlot{};
        core::u64 mOffset{};
        core::u64 mElementStride{};

        /**
         * Performs the operation represented by operator.
         */
        auto operator==( const VertexBufferBinding& b ) const -> bool;

        /**
         * Performs the operation represented by operator.
         */
        auto operator!=( const VertexBufferBinding& b ) const -> bool;

        auto SetBuffer( IBuffer* value ) -> VertexBufferBinding&;

        auto SetBufferBinding( core::u32 value ) -> VertexBufferBinding&;

        auto SetOffset( core::u64 value ) -> VertexBufferBinding&;

        auto SetElementStride( core::u64 value ) -> VertexBufferBinding&;
    };

    /**
     * Associates an index buffer, format and byte offset.
     */
    struct IndexBufferBinding {
        IBuffer* mBuffer{};
        Format mFormat{};
        core::u32 mOffset{};

        /**
         * Performs the operation represented by operator.
         */
        auto operator==( const IndexBufferBinding& b ) const -> bool;

        /**
         * Performs the operation represented by operator.
         */
        auto operator!=( const IndexBufferBinding& b ) const -> bool;

        auto SetBuffer( IBuffer* value ) -> IndexBufferBinding&;

        auto SetFormat( Format value ) -> IndexBufferBinding&;

        auto SetOffset( core::u32 value ) -> IndexBufferBinding&;
    };

    /**
     * Render-pass-like state, including render targets, clears and render area.
     */
    struct RenderPassDescription {
        /** A color target and what happens to its contents first. */
        struct RenderTargetState {
            Color mClearColor{ kColorWhite };
            LoadOp mLoadOp{ LoadOp::eLoad };
            TextureHandle mRenderTarget{};
            TextureSubresourceSet mSubresourceSet{};
        };

        eastl::string mName{};

        Rect mRenderArea{};
        RenderTargetState mDepthTarget{};
        eastl::fixed_vector<RenderTargetState, kMaxRenderTargets> mCurrentRenderTargets{};

        auto SetScopeName( eastl::string_view name ) -> RenderPassDescription&;

        auto SetRenderArea( const Rect& rec ) -> RenderPassDescription&;

        auto AddDepthTarget( TextureHandle target, LoadOp op = LoadOp::eClear ) -> RenderPassDescription&;

        /** The color only counts with LoadOp::eClear. */
        auto AddRenderTarget( TextureHandle target, const Color& c, LoadOp op = LoadOp::eClear, TextureSubresourceSet set = kAllSubResources ) -> RenderPassDescription&;
    };

    /** Describes synchronization and access requirements for one buffer. */
    struct BufferBarrierDescription {
        IBuffer* mBuffer{};
        BufferRange mRange{};
        PipelineStageFlags mStageBefore{ PipelineStageFlagsBits::None };
        BarrierAccessFlags mAccessBefore{ BarrierAccessFlagsBits::None };
        PipelineStageFlags mStageAfter{ PipelineStageFlagsBits::None };
        BarrierAccessFlags mAccessAfter{ BarrierAccessFlagsBits::None };

        auto SetBuffer( IBuffer* buffer ) -> BufferBarrierDescription&;
        auto SetRange( BufferRange range ) -> BufferBarrierDescription&;
        auto SetBeforeStage( PipelineStageFlags stage ) -> BufferBarrierDescription&;

        /**
         * Sets the source memory-access scope.
         * @param access Combined barrier access flags; None requests no memory availability operation.
         * @returns This description for chained configuration.
         */
        auto SetBeforeAccess( BarrierAccessFlags access ) -> BufferBarrierDescription&;

        /**
         * Sets the execution stage after which the barrier takes effect.
         * @param stage Combined pipeline stage flags specifying when subsequent operations can proceed.
         * @returns This description for chained configuration.
         */
        auto SetAfterStage( PipelineStageFlags stage ) -> BufferBarrierDescription&;

        /**
         * Sets the destination memory-access scope.
         * @param access Combined barrier access flags; None requests no memory visibility operation.
         * @returns This description for chained configuration.
         */
        auto SetAfterAccess( BarrierAccessFlags access ) -> BufferBarrierDescription&;
    };

    /** Describes synchronization, access, and layout requirements for one texture. */
    struct TextureBarrierDescription {
        ITexture* mTexture{};
        TextureSubresourceSet mSubresourceSet{ kAllSubResources };

        // From.
        TextureLayoutFlags mLayoutBefore{ TextureLayoutBits::Unknown };
        PipelineStageFlags mStageBefore{ PipelineStageFlagsBits::None };
        BarrierAccessFlags mAccessBefore{ BarrierAccessFlagsBits::None };

        // To.
        TextureLayoutFlags mLayoutAfter{ TextureLayoutBits::Unknown };
        PipelineStageFlags mStageAfter{ PipelineStageFlagsBits::None };
        BarrierAccessFlags mAccessAfter{ BarrierAccessFlagsBits::None };

        auto SetTexture( ITexture* texture ) -> TextureBarrierDescription&;
        auto SetSubresourceSet( TextureSubresourceSet subresources ) -> TextureBarrierDescription&;
        auto SetBeforeLayout( TextureLayoutFlags layout ) -> TextureBarrierDescription&;
        auto SetBeforeStage( PipelineStageFlags stage ) -> TextureBarrierDescription&;

        /**
         * Sets the source memory-access scope independently of the source layout.
         * @param access Combined barrier access flags.
         * @returns This description for chained configuration.
         */
        auto SetBeforeAccess( BarrierAccessFlags access ) -> TextureBarrierDescription&;
        auto SetAfterLayout( TextureLayoutFlags layout ) -> TextureBarrierDescription&;
        auto SetAfterStage( PipelineStageFlags stage ) -> TextureBarrierDescription&;

        /**
         * Sets the destination memory-access scope independently of the destination layout.
         * @param access Combined barrier access flags.
         * @returns This description for chained configuration.
         */
        auto SetAfterAccess( BarrierAccessFlags access ) -> TextureBarrierDescription&;
    };

    /**
     * Global visibility for opaque resource allocations, such as SDK-owned
     * weights and history. A buffer barrier cannot cover these hidden objects.
     */
    struct MemoryBarrierDescription {
        PipelineStageFlags mStageBefore{ PipelineStageFlagsBits::None };
        BarrierAccessFlags mAccessBefore{ BarrierAccessFlagsBits::None };
        PipelineStageFlags mStageAfter{ PipelineStageFlagsBits::None };
        BarrierAccessFlags mAccessAfter{ BarrierAccessFlagsBits::None };
    };

    /** Groups all enhanced barriers recorded by one SetBarrier call. */
    struct BarrierDescription {
        eastl::fixed_vector<MemoryBarrierDescription, 4> mMemory{};
        eastl::fixed_vector<BufferBarrierDescription, 10> mBuffers{};
        eastl::fixed_vector<TextureBarrierDescription, 10> mTextures{};

        auto AddBuffer( const BufferBarrierDescription& description ) -> BarrierDescription&;
        auto AddBuffer( BufferBarrierDescription&& description ) -> BarrierDescription&;
        auto AddTexture( const TextureBarrierDescription& description ) -> BarrierDescription&;
        auto AddTexture( TextureBarrierDescription&& description ) -> BarrierDescription&;
    };

    /**
     * Resources and push constants bound to a pipeline before drawing or dispatching.
     */
    struct BindResourcesDescription {
        core::usize mPushConstantSize{ 0 };
        ShaderFlags mPushConstantVisibility{};
        eastl::fixed_vector<core::ubyte, kMaxPushConstantSize> mPushConstants{};

        static constexpr core::u32 kMaxResourceSets{ 32 };

        /** key = binding index (set index) */
        eastl::fixed_hash_map<core::u32, IBindingTable*, kMaxResourceSets> mResourceSets{};

        IPipelineLayout* mPipelineLayout{};
        PipelineType mBindPoint{};

        auto SetPipelineLayout( IPipelineLayout* layout ) -> BindResourcesDescription&;

        auto SetBindPoint( PipelineType bindPoint ) -> BindResourcesDescription&;

        auto SetPushConstants( const void* ptr, core::usize sizeBytes, ShaderFlags stage ) -> BindResourcesDescription&;

        auto AddResourceSet( core::u32 bindingIndex, IBindingTable* set ) -> BindResourcesDescription&;
    };

    /**
     * Per-recording metadata supplied when a command list begins.
     */
    struct CommandListBeginDescription {
        eastl::string mScopeName{};

        auto SetScopeName( eastl::string_view name ) -> CommandListBeginDescription;
    };

    /**
     * Allocation and queue configuration for a command list.
     */
    struct CommandListCreateDescription {
        eastl::string mName{};
        QueueType mQueueType{ QueueType::eInvalid };
        QueueOpSupportFlags mQueueOpSupportFlags{ };

        /**
         * If different to 0 the command buffer pre-allocates
         * this amount of backend specific command buffers
         * and recycles them on every usage
         */
        core::u32 mSelfManagedCommandListCount{ 3 };
    };

    /** How many commands a list recorded. */
    struct CommandListStatistics {
        /**
         * Count submitted native barriers,
         * Counts reflect explicit native buffer, texture and global barriers.
         */
        struct BarrierStatistics {
            core::u64 mImageCount{};
            core::u64 mBufferCount{};
            core::u64 mMemoryCount{};
            core::u64 mCallCount{};
        };

        /** Count recorded API calls; an indirect batch is one draw submission. */
        core::u64 mDrawCallCount{};
        core::u64 mIndirectDrawCallCount{};
        core::u64 mDispatchCallCount{};
        core::u64 mRayDispatchCallCount{};
        core::u64 mPipelineBindCount{};

        BarrierStatistics mBarriers{};
    };

    class IQueryPool;
    class IAccelerationStructure;
    struct AccelStructureBuild;
    struct ClusterGeometry;
    struct PartitionedInstance;

    /**
     * Records GPU work for later execution by an @ref IQueue.
     *
     * Command lists are not thread-safe: one thread may record to a given list at a time.
     * Resource use is explicit: record SetBarrier before the operation it protects.
     * The recording remembers these uses; it does not infer layouts from binding a resource.
     * It holds no references: an object may be let go of as soon as it was recorded, and is
     * destroyed when no recording needs it any more ( ResourceLifetimes ).
     * The queue keeps a submitted command list until the GPU Device is done with it,
     * so the caller may let go of it right after submitting.
     */
    class ICommandList : public DeviceObject {
    public:
        using DeviceObject::Initialize;

        /**
         * Records the decoding of one H.264 picture.
         * 
         * @param description Decoder, parsed picture, output and reconstruction surfaces,
         * reference pictures with their DPB slots, and optional session-reset request.
         * 
         * @throws core::RuntimeException If decoding is unsupported, the recording scope
         * is invalid, or the picture and resources fail backend validation.
         */
        virtual auto DecodeVideo( const VideoDecodeDescription& description ) -> void = 0;

        /** Copies full-resolution luma ( R8 ) and half-resolution chroma ( RG8 ) into a picture to
         * encode, on a queue that copies. All three have to be in their copy layouts. */
        virtual auto WriteVideoPicture( IVideoSurface* picture, ITexture* luma, ITexture* chroma ) -> void = 0;

        /** Encodes the next picture of the encoder's stream, on the encode queue. The picture has to
         * be in the VideoEncodeSource layout. */
        virtual auto EncodeVideo( const VideoEncodeDescription& description ) -> void = 0;

        /** Makes a slot's encoded picture readable for the CPU once this list is done, on a queue
         * that copies and after the encode queue is. */
        virtual auto ReadVideoPicture( IVideoEncoder* encoder, core::u32 slot ) -> void = 0;

        /**
         * Opens a new recording scope using @p desc.
         */
        virtual auto Open( const CommandListBeginDescription& desc ) -> void = 0;

        /**
         * Closes the current recording scope.
         */
        virtual auto Close() -> void = 0;

        /**
         * Gives back the memory that finished recordings copied from. Opening does it too; this is for
         * a list that rests for a while.
         */
        virtual auto ReleaseCompletedResources() -> void = 0;

        /**
         * Records explicit synchronization barriers immediately.
         * @param description Resource ranges, access masks and synchronization scopes.
         * @pre This command list is recording.
         */
        virtual auto SetBarrier( const BarrierDescription& description ) -> void = 0;

        /**
         * Sets the clear color used for a render target.
         *
         * @param renderTarget Render target to configure.
         * @param color Clear color.
         */
        virtual auto SetClearColor( ITexture* renderTarget, Color color ) -> void = 0;

        /**
         * Copies parts of a buffer to whole mips of a texture.
         * The regions keep to IGpuDevice::GetCopyAlignment; D3D11 has no such copy and throws.
         *
         * @param src Source buffer.
         * @param dest Destination texture, in the CopyDest layout.
         * @param regions Where each mip is in the buffer.
         */
        virtual auto Copy( IBuffer* src, ITexture* dest, eastl::span<const BufferTextureRegion> regions ) -> void = 0;

        /**
         * Uploads raw data to a texture.
         *
         * @param target Destination texture.
         * @param data Source data.
         * @param byteSize Number of source bytes.
         */
        virtual auto Write( ITexture* target, const void* data, core::usize byteSize ) -> void = 0;

        /**
         * Copies a texture region.
         *
         * @param src Source texture.
         * @param srcSlice Source texture region.
         * @param dest Destination texture.
         * @param destSlice Destination texture region.
         */
        virtual auto Copy( ITexture* src, const TextureSlice& srcSlice, ITexture* dest, const TextureSlice& destSlice ) -> void = 0;

        /**
         * Resolves multisampled texture data into a destination texture.
         *
         * @param src Source multisampled texture.
         * @param srcSlice Source texture region.
         * @param dest Destination texture.
         * @param destSlice Destination texture region.
         */
        virtual auto Resolve( ITexture* src, const TextureSlice& srcSlice, ITexture* dest, const TextureSlice& destSlice ) -> void = 0;

        /**
         * Uploads raw data to the beginning of a buffer.
         * Vulkan/D3D12 upload heaps are written immediately and do not require
         * Open/Close or submission. The caller must avoid in-flight GPU reads
         * of that range. Device-local uploads require an open command list.
         *
         * @param target Destination buffer.
         * @param data Source data.
         * @param byteSize Number of source bytes.
         */
        virtual auto Write( IBuffer* target, const void* data, core::usize byteSize ) -> void = 0;

        /**
         * Uploads raw data to a buffer at an offset.
         * Has the same upload-heap and recording requirements as the zero-offset overload.
         *
         * @param target Destination buffer.
         * @param destOffset Destination byte offset.
         * @param data Source data.
         * @param byteSize Number of source bytes.
         */
        virtual auto Write( IBuffer* target, core::usize destOffset, const void* data, core::usize byteSize ) -> void = 0;

        /**
         * Copies an entire buffer.
         *
         * @param src Source buffer.
         * @param dest Destination buffer.
         */
        virtual auto Copy( IBuffer* src, IBuffer* dest ) -> void = 0;

        /**
         * Copies a part of a buffer.
         *
         * @param src Source buffer.
         * @param srcOffset Source byte offset.
         * @param dest Destination buffer.
         * @param destOffset Destination byte offset.
         * @param byteSize Number of bytes.
         */
        virtual auto Copy( IBuffer* src, core::usize srcOffset, IBuffer* dest, core::usize destOffset, core::usize byteSize ) -> void = 0;

        /**
         * Copies a texture into a buffer.
         *
         * @param dest Destination buffer.
         * @param src Source texture.
         */
        virtual auto Copy( IBuffer* dest, ITexture* src ) -> void = 0;

        /**
         * Copies a texture region into a buffer.
         *
         * @param dest Destination buffer.
         * @param src Source texture.
         * @param srcSlice Source texture region.
         */
        virtual auto Copy( IBuffer* dest, ITexture* src, const TextureSlice& srcSlice ) -> void = 0;

        /**
         * Begins a rendering scope.
         *
         * @param state Render targets, clears, and render area.
         */
        virtual auto BeginRenderPass( RenderPassDescription& state ) -> void = 0;

        /**
         * Ends the current rendering scope.
         */
        virtual auto EndRenderPass() -> void = 0;

        /**
         * Binds a graphics, compute, or ray-tracing pipeline.
         *
         * @param pipeline Pipeline to bind.
         */
        virtual auto BindPipeline( IPipeline* pipeline ) -> void = 0;

        /**
         * Applies viewport and scissor state.
         *
         * @param vs Viewport and scissor state.
         */
        virtual auto SetViewportState( const ViewportState& vs ) -> void = 0;

        /**
         * Sets active viewports.
         *
         * @param viewports Viewports to set.
         */
        virtual auto SetViewport( eastl::span<const Viewport> viewports ) -> void = 0;

        /**
         * Sets active scissor rectangles.
         *
         * @param scissorRects Scissor rectangles to set.
         */
        virtual auto SetScissors( eastl::span<const Rect> scissorRects ) -> void = 0;

        /**
         * Sets rasterized line width.
         *
         * @param width Line width in pixels.
         */
        virtual auto SetPolygonLineWidth( core::f32 width ) -> void = 0;

        /**
         * Binds an index buffer.
         *
         * @param buffer Index buffer to bind.
         */
        virtual auto BindIndexBuffer( IBuffer* buffer ) -> void = 0;

        /**
         * Binds an indirect-argument buffer.
         *
         * @param buffer Indirect-argument buffer to bind.
         */
        virtual auto BindIndirectBuffer( IBuffer* buffer ) -> void = 0;

        /**
         * Binds one vertex buffer.
         *
         * @param binding Vertex-buffer binding.
         */
        virtual auto BindVertexBuffer( const VertexBufferBinding& binding ) -> void = 0;

        /**
         * Binds multiple vertex buffers.
         *
         * @param binding Vertex-buffer bindings.
         */
        virtual auto BindVertexBuffers( eastl::span<const VertexBufferBinding> binding ) -> void = 0;

        /**
         * Binds descriptor tables and push constants for the active pipeline.
         *
         * @param desc Pipeline-resource binding description.
         */
        virtual auto BindPipelineResources( const BindResourcesDescription& desc ) -> void = 0;

        /**
         * Records a non-indexed draw.
         *
         * @param args Draw arguments.
         */
        virtual auto Draw( const DrawArguments& args ) -> void = 0;

        /**
         * Records an indexed draw.
         *
         * @param args Draw arguments.
         */
        virtual auto DrawIndexed( const DrawArguments& args ) -> void = 0;

        /**
         * Records draws from the bound indirect buffer.
         *
         * @param offset Byte offset of the first indirect argument.
         * @param drawCount Number of draw arguments to execute.
         */
        virtual auto DrawIndirect( core::u32 offset, core::u32 drawCount ) -> void = 0;

        /**
         * Records indexed draws from the bound indirect buffer.
         *
         * @param offset Byte offset of the first indirect argument.
         * @param drawCount Number of draw arguments to execute.
         */
        virtual auto DrawIndexedIndirect( core::u32 offset, core::u32 drawCount ) -> void = 0;

        /**
         * Records indexed indirect draws with a GPU-provided draw count.
         *
         * At execution, reads one unsigned 32-bit count from countBuffer and
         * executes min(count, maxDrawCount) records from the bound indirect buffer.
         * Records are tightly packed in indexCount, instanceCount, firstIndex,
         * signed vertexOffset, firstInstance order; each field occupies 32 bits.
         *
         * @param countBuffer Buffer from this device containing the draw count.
         * @param offset Byte offset of the first record in the bound indirect buffer.
         * @param countOffset Byte offset of the unsigned 32-bit count in countBuffer.
         * @param maxDrawCount Upper bound on executed records. A zero bound skips
         *       the draw on supported backends; the argument buffer must fit this many records.
         * @pre This graphics command list is recording inside a render scope, with
         *      a compatible graphics pipeline, index buffer and indirect buffer bound.
         *      DrawIndirectCount is supported and requested on the owning device.
         * @pre Both buffers have IndirectDraw usage; both offsets are multiples of
         *      four bytes. countOffset addresses a complete count value, and the
         *      record range and maxDrawCount satisfy the device's indirect-draw limits.
         * @note The caller supplies barriers making producer writes visible to
         *       indirect-command reads. This call does not read the count on the CPU,
         *       insert synchronization, or submit the recording.
         * @throws core::RuntimeException On D3D11/OpenGL, which do not implement
         *         this operation. Select DrawIndexedIndirect() for a fixed-count fallback.
         * @see BindIndirectBuffer(), BindIndexBuffer(), DrawIndexedIndirect()
         */
        virtual auto DrawIndexedIndirectCount( IBuffer *countBuffer, core::u32 offset, core::u32 countOffset, core::u32 maxDrawCount ) -> void = 0;

        /**
         * Records graphics work through the bound mesh-shader pipeline.
         *
         * The dimensions launch workgroups of the first active geometry stage:
         * the task/amplification shader when present, otherwise the mesh shader.
         * They specify workgroup counts, not individual shader invocations.
         * Geometry is fetched and emitted by these stages using their bound resources.
         *
         * @param groupsX Workgroup count along X.
         * @param groupsY Workgroup count along Y.
         * @param groupsZ Workgroup count along Z.
         * @pre This graphics command list is recording inside a render scope. Bind
         *      a mesh pipeline, its resources/constants and viewport/scissor state first.
         *      MeshShaders is supported and requested on the owning device; an optional
         *      task stage also requires support for that stage.
         * @pre Per-axis counts and their product satisfy the device/backend limits
         *      for the first active stage. Resource writes are synchronized before use.
         * @note This is a graphics draw, not a compute Dispatch(). It neither binds
         *       resources nor inserts barriers or submits the recording.
         * @throws core::RuntimeException On D3D11/OpenGL, which do not implement mesh shaders.
         * @see BindPipeline(), BindPipelineResources(), SetViewportState()
         */
        virtual auto DispatchMesh( core::u32 groupsX, core::u32 groupsY, core::u32 groupsZ ) -> void = 0;

        /**
         * Records one indirect mesh/task dispatch using GPU-written group counts.
         *
         * Requires the enabled MeshShaders feature, a mesh pipeline and an active
         * render scope. The caller declares storage-write -> indirect-read synchronization.
         *
         * @param arguments Buffer containing three consecutive uint32 counts (X, Y, Z).
         * @param offset Byte offset of X, aligned to uint32. All three counts must fit.
         */
        virtual auto DispatchMeshIndirect( IBuffer *arguments, core::u32 offset ) -> void = 0;

        /**
         * Records a compute dispatch.
         *
         * @param groupsX Work-group count along X.
         * @param groupsY Work-group count along Y.
         * @param groupsZ Work-group count along Z.
         */
        virtual auto Dispatch( core::u32 groupsX, core::u32 groupsY, core::u32 groupsZ ) -> void = 0;

        /**
         * Records a compute dispatch whose size the GPU wrote.
         *
         * @param arguments Buffer containing three consecutive uint32 counts (X, Y, Z), created for
         * indirect draws and transitioned to indirect arguments.
         * @param offset Byte offset of X, aligned to uint32. All three counts must fit.
         */
        virtual auto DispatchIndirect( IBuffer *arguments, core::u32 offset ) -> void = 0;

        /**
         * Dispatches rays using the currently bound pipeline and resources.
         *
         * Requires a recording graphics command list outside a render pass.
         * Bind pipeline, tables and constants separately and transition resources
         * before dispatch.
         *
         * @param desc Ray-generation invocation dimensions.
         * @throws core::RuntimeException If no ray pipeline is bound or dimensions are invalid.
         */
        virtual auto DispatchRays( const RayTracingDispatchDescription& desc ) -> void = 0;

        /** Binds a built shader table for subsequent ray dispatches.
         *
         * @param table Table from this device, associated with the ray pipeline.
         * @throws core::RuntimeException If the table is unbuilt or incompatible.
         */
        virtual auto BindShaderTable( IShaderTable* table ) -> void = 0;

        /**
         * Sets pipeline push constants.
         *
         * @param pipelineLayout Pipeline layout declaring the constants.
         * @param data Constant data.
         * @param byteSize Number of constant bytes.
         * @param stageVisibility Shader stages that consume the constants.
         */
        virtual auto SetPushConstants( IPipelineLayout* pipelineLayout, const void* data, core::usize byteSize, ShaderFlags stageVisibility ) -> void = 0;

        /**
         * Starts a labeled region in GPU debugging tools.
         *
         * @param name Label text.
         * @param color Label color.
         */
        virtual auto BeginDebugLabel( eastl::string_view name, Color color ) -> void = 0;

        /**
         * Closes the innermost region opened with BeginDebugLabel().
         *
         * @pre This command list is recording. Every opened label must be closed
         *      on the same command list in reverse nesting order.
         * @note Debug labels annotate graphics-debugger captures independently of
         *       GPU timing zones. Backends without a label implementation ignore this call.
         * @see BeginDebugLabel(), BeginGpuProfileZone(), EndGpuProfileZone()
         */
        virtual auto EndDebugLabel() -> void = 0;

        /**
         * Collects completed Tracy GPU timings and prepares this recording's profiler context.
         *
         * Publishes available timestamps from earlier recordings to Tracy and
         * associates the queue's profiling context with the current recording.
         * Call after Open(), before the first BeginGpuProfileZone() of the batch.
         *
         * @pre This graphics command list is recording outside a render pass,
         *      with no GPU profiling zone active.
         * @note Normal collection polls ready results without waiting for unfinished
         *       timings. First use or a Tracy reconnection may initialize/calibrate
         *       the queue context and synchronize with the GPU, notably on Vulkan.
         * @note This call returns no timing values. It can record query-maintenance
         *       commands, but does not submit the current command list. It is a no-op
         *       when Tracy is compiled out, disconnected, or unavailable for this backend/queue.
         * @see BeginGpuProfileZone(), EndGpuProfileZone()
         */
        virtual auto CollectGpuProfile() -> void = 0;

        /**
         * Begins a named Tracy timing zone in the current GPU recording.
         *
         * Records the start timestamp; pair with EndGpuProfileZone() after the
         * commands to measure. A zone may span barriers and one or more render passes.
         *
         * @param name Zone label. Tracy copies the text when a zone is recorded;
         *       the string view's backing storage need only remain valid during this call.
         * @param source Source file, function and line attributed to the zone.
         *       Pass std::source_location::current() at the call site, or forward
         *       the original pass-declaration location through wrapper functions.
         * @pre This graphics command list is recording outside a render pass.
         *      CollectGpuProfile() has prepared its profiling context for this batch.
         *      Only one profiling zone may be active per command list; zones cannot nest.
         * @note Profiling is optional: this is a no-op without an available context
         *       or connected Tracy client. Debug-label regions are managed separately.
         * @see CollectGpuProfile(), EndGpuProfileZone(), BeginDebugLabel()
         */
        virtual auto BeginGpuProfileZone( eastl::string_view name, std::source_location source ) -> void = 0;

        /**
         * Ends the active Tracy GPU timing zone on this command list.
         *
         * Records the end timestamp and any backend-required timestamp resolve.
         * End the zone before beginning another; there is no nested-zone stack.
         *
         * @pre This command list is recording outside a render pass, allowing
         *      timestamp-resolve commands required by the backend.
         * @note An inactive zone is harmless. Results become available through
         *       subsequent CollectGpuProfile() calls after the GPU executes the recording;
         *       ending a zone neither waits for completion nor returns its duration.
         * @note Close() also cleans up an outstanding zone on profiling backends.
         *       Prefer an explicit matching end so its measurement boundary is intentional.
         * @see BeginGpuProfileZone(), CollectGpuProfile()
         */
        virtual auto EndGpuProfileZone() -> void = 0;

        /**
         * Begins a range query at the specified pool slot.
         *
         * @param pool Non-timestamp pool of this device and queue.
         * @param index Slot to write, reset since it was last used.
         * @pre This command list is recording, and no other query of the pool's type is active.
         * @note Match with EndQuery() on this same command list and slot, both outside
         *       a render pass or both inside the same one.
         * @see WriteTimestamp()
         */
        virtual auto BeginQuery( IQueryPool* pool, core::u32 index ) -> void = 0;

        /**
         * Ends the active range query at the specified pool slot.
         *
         * @param pool Pool passed to the matching BeginQuery().
         * @param index Slot passed to the matching BeginQuery().
         * @note IQueryPool::Read() has the values once the submission is done.
         */
        virtual auto EndQuery( IQueryPool* pool, core::u32 index ) -> void = 0;

        /**
         * Records when the GPU Device is done with everything before.
         *
         * @param pool Timestamp pool of this device and queue.
         * @param index Slot to write, reset since it was last used.
         * @note IQueryPool::Read() has the value once the submission is done, in ticks of the
         *       queue's clock; IQueue::GetTimestampCalibration() turns them into time.
         */
        virtual auto WriteTimestamp( IQueryPool* pool, core::u32 index ) -> void = 0;

        /**
         * Builds acceleration structures, or moves their boxes to changed vertices. All of one call run side
         * by side, so none may refer to another: the top level goes into a call after its bottom levels.
         *
         * A structure may be built again in place. Its address stays, and traces recorded before still see
         * the old one.
         *
         * @pre Ray tracing is supported and this graphics command list is recording outside a render pass.
         *      Vertices, indices and instances are ready. A refit keeps the indices and all counts.
         */
        virtual auto Build( eastl::span<const AccelStructureBuild> builds ) -> void = 0;

        /**
         * Asks how small built bottom levels can get, into consecutive queries of an eCompactedSize pool.
         * Only for structures that never change ( AccelStructureUpdate::eNever ).
         */
        virtual auto WriteCompactedSizes( eastl::span<IAccelerationStructure* const> structures, IQueryPool* pool, core::u32 first ) -> void = 0;

        /** Copies a bottom level into one made with the size it asked for ( AccelStructureCreateDescription::mCompactedSize ). */
        virtual auto Compact( IAccelerationStructure* source, IAccelerationStructure* destination ) -> void = 0;

        /**
         * Asks how many bytes clusters take once built, 32 bits each, into the start of @p sizes, a buffer with
         * AccelStructureStorage usage. Their mTarget doesn't matter yet.
         * @pre As for Build, with GpuFeatureSupportFlagsBits::ClusterStructures.
         */
        virtual auto MeasureClusters( eastl::span<const ClusterGeometry> clusters, IBuffer* sizes ) -> void = 0;

        /** Builds clusters where mTarget says. Bottom levels made of them go into a later call of Build. */
        virtual auto BuildClusters( eastl::span<const ClusterGeometry> clusters ) -> void = 0;

        /**
         * Changes places of a partitioned scene and builds the partitions they are in. The first call has to write
         * every place that the scene has room for. Traces recorded before still see the old scene.
         * @pre As for Build, with GpuFeatureSupportFlagsBits::PartitionedTopLevels.
         */
        virtual auto WriteInstances( IAccelerationStructure* scene, eastl::span<const PartitionedInstance> instances ) -> void = 0;

        /**
         * Acquires a buffer range from another queue on the receiving command list.
         *
         * Pair with ReleaseResource() on sourceQueue using the same description.
         * Record before the receiving queue's first access to the range. The caller
         * must order the submissions with a queue signal/wait; this call does not
         * submit work or wait for the releasing queue.
         *
         * @param description Buffer range and producer/consumer stage and access scopes.
         *       D3D12 enhanced barriers currently synchronize the whole buffer.
         *       Upload/readback heaps and acceleration-structure storage keep their
         *       fixed heap access rules; acceleration structures cannot transfer to copy queues.
         * @param sourceQueue Queue releasing the buffer, belonging to the same device.
         * @pre This command list is recording outside a render pass.
         * @note Vulkan emits a barrier only between different queue families. D3D12
         *       transitions through COMMON only between different queue types.
         *       D3D11/OpenGL do nothing. Same-family/type calls do not replace ordinary
         *       barriers or submission dependencies. Supply explicit stage/access/layout barriers when using queue handoffs.
         *       Vulkan resources must use exclusive sharing; submission signal/wait
         *       scopes must cover the release/acquire barriers (ALL_COMMANDS is safe).
         */
        virtual auto AcquireResource( const BufferBarrierDescription& description, IQueue* sourceQueue ) -> void = 0;

        /**
         * Releases a buffer range to another queue on the producing command list.
         *
         * Record after the producing queue's last access to the range. Pair with
         * AcquireResource() on destQueue using the same description. The caller
         * must order the submissions with a queue signal/wait; this call does not
         * submit work or signal the receiving queue.
         *
         * @param description Buffer range and producer/consumer stage and access scopes.
         *       D3D12 enhanced barriers currently synchronize the whole buffer.
         *       Upload/readback heaps and acceleration-structure storage keep their
         *       fixed heap access rules; acceleration structures cannot transfer to copy queues.
         * @param destQueue Queue acquiring the buffer, belonging to the same device.
         * @pre This command list is recording outside a render pass.
         * @note Vulkan emits a barrier only between different queue families. D3D12
         *       transitions through COMMON only between different queue types.
         *       D3D11/OpenGL do nothing. Same-family/type calls do not replace ordinary
         *       barriers or submission dependencies. Supply explicit stage/access/layout barriers when using queue handoffs.
         *       Vulkan resources must use exclusive sharing; submission signal/wait
         *       scopes must cover the release/acquire barriers (ALL_COMMANDS is safe).
         */
        virtual auto ReleaseResource( const BufferBarrierDescription& description, IQueue* destQueue ) -> void = 0;

        /**
         * Acquires texture subresources from another queue on the receiving command list.
         *
         * Pair with ReleaseResource() on sourceQueue using the same description,
         * including explicit (non-Unknown) before/after layouts. Record before the
         * receiving queue's first access. The caller must order the submissions
         * with a queue signal/wait; this call does not submit work or wait.
         *
         * @param description Texture subresources, layouts, and producer/consumer access scopes.
         * @param sourceQueue Queue releasing the texture, belonging to the same device.
         * @pre This command list is recording outside a render pass.
         * @note Vulkan emits a barrier only between different queue families. D3D12
         *       transitions through COMMON only between different queue types.
         *       D3D11/OpenGL do nothing. Same-family/type calls do not replace ordinary
         *       barriers or submission dependencies. Supply explicit stage/access/layout barriers when using queue handoffs.
         *       Vulkan resources must use exclusive sharing; submission signal/wait
         *       scopes must cover the release/acquire barriers (ALL_COMMANDS is safe).
         */
        virtual auto AcquireResource( const TextureBarrierDescription& description, IQueue* sourceQueue ) -> void = 0;

        /**
         * Releases texture subresources to another queue on the producing command list.
         *
         * Record after the producing queue's last access to these subresources.
         * Pair with AcquireResource() on destQueue using the same description,
         * including explicit (non-Unknown) before/after layouts. The caller must
         * order submissions with a queue signal/wait; this call does not submit
         * work or signal a queue.
         *
         * @param description Texture subresources, layouts, and producer/consumer access scopes.
         * @param destQueue Queue acquiring the texture, belonging to the same device.
         * @pre This command list is recording outside a render pass.
         * @note Vulkan emits a barrier only between different queue families. D3D12
         *       transitions through COMMON only between different queue types.
         *       D3D11/OpenGL do nothing. Same-family/type calls do not replace ordinary
         *       barriers or submission dependencies. Supply explicit stage/access/layout barriers when using queue handoffs.
         *       Vulkan resources must use exclusive sharing; submission signal/wait
         *       scopes must cover the release/acquire barriers (ALL_COMMANDS is safe).
         */
        virtual auto ReleaseResource( const TextureBarrierDescription& description, IQueue* destQueue ) -> void = 0;

        /**
         * Retrieves the counters for the current command-list recording.
         * @returns Borrowed counters owned by this command list, initially zero.
         */
        MKT_NODISCARD virtual auto GetStatistics() const -> const CommandListStatistics& = 0;

        /**
         * Returns the synchronization usage tracked by this command-buffer recording.
         *
         * @param resource Resource owned by the same device as this command list.
         * @returns A copy of the recorded stage/access scopes, including the layout
         *          for a texture. Returns no value when usage is unknown, the resource
         *          is only named, or a texture has no single covering whole-texture use.
         * @note Usage comes from barriers recorded here, including combined scopes
         *       for outstanding readers. Texture queries use GetTextureUsage() with
         *       kAllSubResources; buffer usage is a resource-wide scope summary.
         * @note This is local recording metadata, not global state or proof of GPU
         *       completion. It neither examines other command lists nor queries the GPU,
         *       records a barrier or transfers ownership. No value does not mean unused:
         *       the caller must supply the source usage from graph/import history.
         * @see SetBarrier(), GetTextureUsage()
         */
        MKT_NODISCARD virtual auto GetResourceUsage( const DeviceObject* resource ) const -> eastl::optional<ResourceUsage> = 0;

        /**
         * Returns a recorded texture usage covering the requested subresources.
         *
         * @param texture Texture owned by the same device as this command list.
         * @param range Mip levels and array slices to query; defaults to all subresources.
         * @returns The newest overlapping recorded usage if it covers the entire range.
         *          Returns no value when no usage is known or that overlap covers only
         *          part of the range, even if an older whole-texture record exists.
         * @note Separate partial records are not combined into a whole-range answer.
         *       Query narrower ranges when subresources have independent usages.
         * @note Reads only this command-buffer recording's barrier metadata. It does
         *       not change layouts, emit synchronization or wait for GPU completion.
         *       An unknown result requires an explicit source scope from the caller.
         * @see GetResourceUsage(), SetBarrier()
         */
        MKT_NODISCARD virtual auto GetTextureUsage( const ITexture* texture, const TextureSubresourceSet& range = kAllSubResources ) const -> eastl::optional<ResourceUsage> = 0;

        /**
         * Records a denoiser's prepared one-time uploads and SDK feature creation.
         *
         * Expensive CPU preparation belongs to device-side denoiser creation. This
         * call appends its pending GPU initialization commands to the current recording;
         * subsequent calls for the same initialized feature record no further setup.
         *
         * @param denoiser Non-null denoiser created by this command list's device.
         * @returns True when the feature is ready and initialization has been recorded,
         *          including an earlier call. False when unavailable or not ready.
         *          Success describes recording, not completion of the GPU initialization.
         * @pre This graphics command list is recording outside a render pass.
         * @note Submit the recording containing the one-time setup before evaluations
         *       execute. Setup is consumed at recording time; abandoning that recording
         *       requires recreating the denoiser rather than retrying this call.
         * @note The caller owns submission and synchronization from setup writes to evaluation
         *       reads/writes. This call does not submit or wait.
         * @note Currently implemented on Vulkan; D3D11, D3D12 and OpenGL return false.
         *       DenoiserBase::GetError() provides preparation diagnostics when available.
         * @see IGpuDevice::CreateDenoiser(), DispatchDenoiser()
         */
        MKT_NODISCARD virtual auto InitializeDenoiser( DenoiserBase *denoiser ) -> bool = 0;

        /**
         * Records one denoiser evaluation using the supplied images and view data.
         *
         * @param denoiser Non-null, initialized feature belonging to this device/view.
         * @param dispatch Input/output textures and frame parameters matching the
         *        feature's configured dimensions and required formats. OIDN requires
         *        color and output; DLSS Ray Reconstruction requires all guide textures.
         * @returns eSuccess when evaluation commands were recorded; eBusy when the SDK
         *          is temporarily occupied and evaluation was skipped; eUnavailable when
         *          unsupported, unready or still awaiting initialization recording;
         *          eFailed on SDK failure, with diagnostics in DenoiserBase::GetError().
         * @pre This graphics command list is recording outside a render pass.
         *      Initialization commands are ordered before evaluation. All required
         *      images are valid storage images in unordered-access layout, with producer
         *      writes made visible to compute reads and output writes ordered correctly.
         * @note The caller supplies barriers for the feature's persistent state/history,
         *       its images and subsequent consumers. Temporal reset decisions are passed
         *       through dispatch.mFrame; recording does not choose renderer reset policy.
         * @note This call does not submit or wait; success does not make the output immediately
         *       readable.
         * @note SDK recording may replace pipeline/descriptor bindings. Rebind the
         *       resources and pipeline needed by subsequent ordinary RHI commands.
         * @note Currently implemented on Vulkan; D3D11, D3D12 and OpenGL return eUnavailable.
         * @see InitializeDenoiser(), DenoiserDispatch, DenoiserFrameParameters
         */
        MKT_NODISCARD virtual auto DispatchDenoiser( DenoiserBase *denoiser, const DenoiserDispatch &dispatch ) -> DenoiserResult = 0;

        /**
         * Returns the queue type that executes this command list.
         *
         * @returns The queue type.
         */
        MKT_NODISCARD virtual auto GetQueueType() const -> QueueType = 0;

        /**
         * Destroys the command list.
         */
        ~ICommandList() override = default;
    };

    MKT_NODISCARD auto operator+=( CommandListStatistics &total, const CommandListStatistics &statistics )->CommandListStatistics &;
    MKT_NODISCARD auto operator-( const CommandListStatistics& current, const CommandListStatistics& previous ) -> CommandListStatistics;

    using CommandListHandle = core::Ref<ICommandList>;
}

#endif// MIKOTO_RENDERER_RHI_COMMAND_LIST_HH
