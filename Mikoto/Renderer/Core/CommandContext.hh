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
// Command contexts, one per task kind. The kind of an FGTask decides which context
// its execute callback receives, so a draw in a compute task, a ray dispatch outside a
// ray-tracing task or a dispatch in a transfer task does not compile:
//
//  graph.AddTask( FGTask::Compute( "Blur" )
//      .Reads( source )
//      .Writes( target )
//      .Executes( []( ComputeContext &ctx ) {
//          ctx.Bind( pipeline );
//          ctx.SetParameters( BlurParameters{ .mSource = ctx.GetSRV( source ), .mTarget = ctx.GetUAV( target ) } );
//          ctx.Dispatch( groupsX, groupsY, 1 );
//      } ) );
//
// Contexts only record. Barriers, queue handover and statistics belong to the batch
// recorder; resource sizing belongs to the preparation step.
// =================================================

#ifndef MIKOTO_RENDERER_CORE_COMMAND_CONTEXT_HH
#define MIKOTO_RENDERER_CORE_COMMAND_CONTEXT_HH

#include <cstring>
#include <type_traits>

#include <ankerl/unordered_dense.h>

#include <EASTL/array.h>
#include <EASTL/fixed_hash_map.h>
#include <EASTL/fixed_hash_set.h>
#include <EASTL/fixed_vector.h>
#include <EASTL/hash_map.h>
#include <EASTL/iterator.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/ReferenceCounted.hh>
#include <Core/Types.hh>

#include <Memory/Allocator.hh>
#include <Memory/BufferSpan.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/FrameGraphPassRecording.hh>
#include <Renderer/Core/FrameGraphTypes.hh>
#include <Renderer/Rhi/CommandList.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Types.hh>

namespace mikoto::renderer {

    /**
     * Matches non-indexed indirect commands on Vulkan and D3D12.
     * https://docs.vulkan.org/refpages/latest/refpages/source/VkDrawIndirectCommand.html
     */
    struct DrawIndirectCommand {
        core::u32 mVertexCount{};
        core::u32 mInstanceCount{};
        core::u32 mFirstVertex{};
        core::u32 mFirstInstance{};
    };

    // Matches indexed indirect commands on Vulkan and D3D12. Keeping the
    // mesh-local indices in the hardware index stream permits vertex reuse;
    // attributes still come from the existing BDA streams and shared layout.
    // https://docs.vulkan.org/refpages/latest/refpages/source/VkDrawIndexedIndirectCommand.html
    /** The arguments of one indexed draw as the graphics card reads them from a buffer. */
    struct DrawIndexedIndirectCommand {
        core::u32 mIndexCount{};
        core::u32 mInstanceCount{};
        core::u32 mFirstIndex{};
        core::i32 mVertexOffset{};
        core::u32 mFirstInstance{};
    };

    /** Indexed draws whose arguments, and maybe whose number, are in buffers. */
    struct DrawIndexedIndirectState {
        core::u32 mDrawCount{};
        core::u32 mFirstDraw{};
        FGBufferHandle mIndirectBuffer{};
        FGBufferHandle mIndexBuffer{};
        FGBufferHandle mCountBuffer{};
        core::u32 mCountOffset{};

        auto SetCountBuffer( FGBufferHandle handle ) -> DrawIndexedIndirectState &;
        auto SetCountOffset( core::u32 bytes ) -> DrawIndexedIndirectState &;
        auto SetBuffer( FGBufferHandle handle ) -> DrawIndexedIndirectState &;
        auto SetIndexBuffer( FGBufferHandle handle ) -> DrawIndexedIndirectState &;
        auto SetDrawCount( core::u32 count ) -> DrawIndexedIndirectState &;
        auto SetFirstDraw( core::u32 first ) -> DrawIndexedIndirectState &;
    };

    /** Draws whose arguments are in a buffer. */
    struct DrawIndirectState {
        core::u32 mInstanceCount{};
        core::u32 mFirstDraw{};
        FGBufferHandle mIndirectBuffer{};

        auto SetBuffer( FGBufferHandle handle ) -> DrawIndirectState &;
        auto SetDrawCount( core::u32 count ) -> DrawIndirectState &;
        auto SetFirstDraw( core::u32 first ) -> DrawIndirectState &;
    };

    /** What a pass draws into. */
    struct RenderBeginDescription {
        /** A color target and what happens to its contents first. */
        struct RenderTargetState {
            rhi::Color mClearColor{ rhi::kColorWhite };
            rhi::LoadOp mLoadOp{ rhi::LoadOp::eLoad };
            FGTextureHandle mRenderTarget{};

            core::u32 mFaceIndex{};
            core::u32 mMipLevel{};

            operator FGTextureHandle() const;
        };

        rhi::Rect mRenderArea{};
        RenderTargetState mDepthTarget{};
        eastl::fixed_vector<RenderTargetState, rhi::kMaxRenderTargets> mCurrentRenderTargets{};

        auto Clear() -> void;

        auto SetRenderArea( const rhi::Rect &rec ) -> RenderBeginDescription &;
        auto AddDepthTarget( FGTextureHandle target, rhi::LoadOp op = rhi::LoadOp::eClear ) -> RenderBeginDescription &;
        auto AddRenderTarget( FGTextureHandle target, const rhi::Color &c, rhi::LoadOp op = rhi::LoadOp::eClear, core::u32 faceIndex = 0, core::u32 mipLevel = 0 ) -> RenderBeginDescription &;
    };

    /**
     * External SDK compute dispatches use fixed bindings instead of the shared bindless table.
     * Internal textures enter/leave each dispatch in graph-declared UAV state. The context
     * owns the short-lived SRV transitions; callers still declare every graph dependency.
     */
    struct ExternalComputeTexture {
        FGTextureHandle mTexture{};
        core::u32 mSlot{};
        bool mStorage{};
        bool mInternal{};
    };

    /** A dispatch with an SDK's own shader and bindings. */
    struct ExternalComputeDispatch {
        rhi::IGpuDevice *mDevice{};
        rhi::PipelineHandle mPipeline{};

        // Layouts of the resources and the constants.
        rhi::BindingLayoutHandle mResourceLayout{};
        rhi::BindingLayoutHandle mConstantLayout{};

        FGBufferHandle mConstants{};
        core::u32 mConstantSlot{};

        // What the shader reads and writes.
        eastl::span<const ExternalComputeTexture> mTextures{};
        eastl::span<const rhi::SamplerHandle> mSamplers{};
        core::u32 mSamplerSlot{};

        core::uint3 mGroups{ 1, 1, 1 };
    };

    /** Lookups every context shares: the device addresses and descriptor indices a pass
     * writes into its parameters or into uploaded tables.
     */
    class PassContext {
    public:
        explicit PassContext( FGPassRecording &recording );

        /** A debug region inside the pass's own, so a capture shows what only the pass knows
         * ( a dispatch's size and sample count ). Close it with EndDebugLabel.
         */
        auto BeginDebugLabel( eastl::string_view name ) -> void;
        auto EndDebugLabel() -> void;

        MKT_NODISCARD auto GetAddress( FGBufferHandle buffer ) -> core::u64;

        MKT_NODISCARD auto GetSRV( FGBufferHandle buffer ) -> core::u32;
        MKT_NODISCARD auto GetSRV( FGTextureHandle texture ) -> core::u32;
        MKT_NODISCARD auto GetSRV( FGAccelerationStructureHandle structure ) -> core::u32;

        /** What shaders find a scene for rays by ( LoadRayScene in base/RayTracing_Bindings.slang ): its address on Vulkan, which
         * partitioned scenes have too, and its place among the descriptors on Direct3D 12. */
        MKT_NODISCARD auto GetRayScene( FGAccelerationStructureHandle structure ) -> core::u64;

        MKT_NODISCARD auto GetUAV( FGBufferHandle buffer ) -> core::u32;
        /** A shader writes one mip through one index. */
        MKT_NODISCARD auto GetUAV( FGTextureHandle texture, core::u32 mip = 0 ) -> core::u32;

        MKT_NODISCARD auto GetSampler( FGSamplerHandle sampler ) -> core::u32;

        /** Descriptor index of a texture sampled straight from its owner (asset, font or GUI
         * images), outside graph tracking. The owner keeps it shader-readable. The index stays the
         * same in every view until the owner lets go of the texture.
         */
        MKT_NODISCARD auto GetExternalSRV( rhi::TextureHandle texture ) -> core::u32;

    protected:
        FGPassRecording &mRecording;
    };

    /** Uploads and copies. Arguments are always source first, destination second. */
    class TransferContext final : public PassContext {
    public:
        static constexpr FGPassType kPassType{ FGPassType::eTransfer };

        using PassContext::PassContext;

        /** Copies the data now, so it may go away after the call. */
        auto Upload( FGBufferHandle buffer, core::usize offset, const void *data, core::usize bytes ) -> void;

        template<typename T>
            requires std::is_trivially_copyable_v<T>
        auto UploadValue( FGBufferHandle buffer, core::usize offset, const T &value ) -> void {
            Upload( buffer, offset, MKT_ADDRESSOF( value ), sizeof( T ) );
        }

        /** Uploads a contiguous range: a vector, array, span or fixed vector. */
        template<typename Range>
        auto UploadArray( FGBufferHandle buffer, core::usize offset, const Range &values ) -> void {
            using Element = std::remove_cvref_t<decltype( *eastl::data( values ) )>;
            MKT_STATIC_ASSERT( std::is_trivially_copyable_v<Element>, "Uploaded elements must be trivially copyable." );

            Upload( buffer, offset, eastl::data( values ), eastl::size( values ) * sizeof( Element ) );
        }

        auto UploadTexture( FGTextureHandle texture, const void *data, core::usize bytes ) -> void;

        auto CopyBuffer( FGBufferHandle source, FGBufferHandle destination ) -> void;
        auto CopyTextureToBuffer( FGTextureHandle source, FGBufferHandle destination ) -> void;

        /** An exact region copy between distinct textures of equally sized regions. */
        auto CopyTexture( FGTextureHandle source, const rhi::TextureSlice &sourceSlice, FGTextureHandle destination, const rhi::TextureSlice &destinationSlice ) -> void;

        /** Copies luma and chroma into a picture to encode; the pass writes the picture's image as eCopy. */
        auto WriteVideoPicture( rhi::VideoSurfaceHandle picture, FGTextureHandle luma, FGTextureHandle chroma ) -> void;

        /** Hands an encoded picture to the CPU; the pass comes after the one that encodes it. */
        auto ReadVideoPicture( rhi::VideoEncoderHandle encoder, core::u32 slot ) -> void;

        /** Resolves a multisampled texture into a single-sampled one of the same extent. */
        auto Resolve( FGTextureHandle source, FGTextureHandle destination ) -> void;

        /** Transitional, until sizing moves to the preparation step: grows a buffer this
         * pass writes before it uploads into it. Existing bytes are not copied.
         * @return True when the storage was replaced.
         */
        auto EnsureBufferCapacity( FGBufferHandle buffer, core::usize bytes ) -> bool;
    };

    /** Pipeline binding and parameters, shared by raster and compute work. */
    class ShaderContext : public PassContext {
    public:
        using PassContext::PassContext;

        auto Bind( FGPipelineHandle pipeline ) -> void;

        /** A pipeline the graph doesn't own, made with the device's shared layout ( DescriptorHeap::GetPipelineLayout ). */
        auto Bind( rhi::PipelineHandle pipeline ) -> void;

        /** Sets the parameter block (push constants) read by following draws or dispatches.
         * Exactly sizeof( T ) bytes are pushed, so T must match the shader's block.
         */
        template<typename T>
        auto SetParameters( const T &parameters ) -> void {
            MKT_STATIC_ASSERT( std::is_trivially_copyable_v<T>, "Parameters must be trivially copyable." );
            MKT_STATIC_ASSERT( sizeof( T ) <= rhi::kMaxPushConstantSize, "Parameters exceed the graph's push-constant block." );
            MKT_STATIC_ASSERT( sizeof( T ) % kParameterAlignment == 0, "Parameters must be a whole number of 32-bit values." );

            mRecording.SetParameters( MKT_ADDRESSOF( parameters ), sizeof( T ) );
        }

        // Fixed slots, for graphs without bindless tables (FrameGraph::IsBindless). Each
        // slot holds until it is rebound or another pipeline is bound, and the slots go
        // to the GPU as one table at the next draw or dispatch.

        /** Copies the bytes into a fresh constant buffer bound at the slot. */
        auto BindConstants( core::u32 slot, const void *data, core::usize bytes ) -> void;

        template<typename T>
        auto BindConstants( core::u32 slot, const T &constants ) -> void {
            MKT_STATIC_ASSERT( std::is_trivially_copyable_v<T>, "Constants must be trivially copyable." );

            BindConstants( slot, MKT_ADDRESSOF( constants ), sizeof( T ) );
        }

        auto BindBuffer( core::u32 slot, FGBufferHandle buffer ) -> void;
        auto BindTexture( core::u32 slot, FGTextureHandle texture ) -> void;
        auto BindSampler( core::u32 slot, FGSamplerHandle sampler ) -> void;

        /** A texture read straight from its owner (asset or material images), outside graph
         * tracking, like GetExternalSRV. The owner keeps it shader-readable.
         */
        auto BindExternalTexture( core::u32 slot, const rhi::TextureHandle &texture ) -> void;
    };

    /** Nothing to record: a general task only declares uses, e.g. to move an exported image
     * into the layout of consumers outside the graph. Lookups stay available. */
    class GeneralContext final : public PassContext {
    public:
        static constexpr FGPassType kPassType{ FGPassType::eGeneric };

        using PassContext::PassContext;
    };

    /** Dispatches, external compute and denoisers. Ray dispatches and structure builds
     * belong to RayTracingContext. */
    class ComputeContext final : public ShaderContext {
    public:
        static constexpr FGPassType kPassType{ FGPassType::eCompute };

        using ShaderContext::ShaderContext;

        auto DispatchExternalCompute( const ExternalComputeDispatch &dispatch ) -> void;

        /** Counts groups, not threads. */
        auto Dispatch( core::u32 groupsX, core::u32 groupsY, core::u32 groupsZ ) -> void;

        /** A dispatch whose three group counts an earlier task wrote; declare the buffer with
         * FGTask::IndirectArguments. */
        auto DispatchIndirect( FGBufferHandle arguments, core::u32 offset = 0 ) -> void;

        /** Lets the next dispatch of this pass read what the last ones wrote into a texture, such as the
         * mip above its own. The graph already does this between passes. */
        auto WaitForWrites( FGTextureHandle texture ) -> void;

        /** The same for every buffer that the last dispatches wrote. */
        auto WaitForBufferWrites() -> void;

        /** The same, for group counts that DispatchIndirect takes from a buffer. */
        auto WaitForArguments() -> void;

        /** Changes a texture between written, which the task declares, and sampled while it records. The task ends with every
         *  texture written again. */
        auto SetTextureSampled( FGTextureHandle texture, bool sampled ) -> void;

        // Copies between the dispatches of one task. The buffer is one the task declares as written, and earlier
        // dispatches are complete before the copy, and the copy before later ones.

        auto WriteBuffer( FGBufferHandle buffer, core::usize offset, const void *data, core::usize bytes ) -> void;
        auto ReadBuffer( FGBufferHandle buffer, rhi::BufferHandle destination ) -> void;

        /**
         * Denoiser state and images must be declared by the pass. These operations
         * record through the RHI and never submit work or expose native commands.
         */
        MKT_NODISCARD auto InitializeDenoiser( FGDenoiserHandle denoiser ) -> bool;
        MKT_NODISCARD auto GetDenoiserError( FGDenoiserHandle denoiser ) -> eastl::string;
        MKT_NODISCARD auto DispatchDenoiser( FGDenoiserHandle denoiser, const FGDenoiserDispatch &dispatch ) -> rhi::DenoiserResult;
    };

    /** Ray dispatches and acceleration-structure builds ( Daxa's RAY_TRACING tasks ). */
    class RayTracingContext final : public ShaderContext {
    public:
        static constexpr FGPassType kPassType{ FGPassType::eRayTracing };

        using ShaderContext::ShaderContext;

        auto BindShaderTable( FGShaderTableHandle table ) -> void;

        /** Starts one ray generation per pixel. */
        auto DispatchRays( core::u32 width, core::u32 height ) -> void;

        /** Asks how large clusters get: 32 bits each go into @p sizes, a readback buffer, and @p answered, a timestamp, is written behind them. */
        auto MeasureClusters( eastl::span<const rhi::ClusterGeometry> clusters, const rhi::BufferHandle &sizes, const rhi::QueryPoolHandle &answered ) -> void;

        /** Builds clusters, then bottom levels made of them and earlier ones. */
        auto BuildClusters( eastl::span<const rhi::ClusterGeometry> clusters, eastl::span<const rhi::AccelStructureHandle> bottomLevels ) -> void;

        /** Builds changed BLASes, reusing unchanged shapes, then the TLAS, and publishes it.
         * Shapes that move keep their structure: it follows them, and is built anew now and then. Shapes that
         * never change are made smaller once the graphics card knows by how much.
         * The BLAS cache lives with the acceleration structure's storage (shared by every
         * view importing it, or owned by the graph resource), so recompiling keeps it.
         *
         * @param sources Vertex/index buffers selected by each geometry's mSource.
         * @param usesPartitions Builds only the parts of the scene that changed ( RayScenePartitions ), where the device can.
         */
        auto BuildAccelerationStructures(
            FGAccelerationStructureHandle handle,
            eastl::span<const FGAccelerationSource> sources,
            eastl::span<const FGAccelerationGeometry> geometries,
            bool usesPartitions = false ) -> void;
    };

    /** Draws. Until raster attachments are declared on the task, the task begins and ends
     * its render scope and sets the viewport itself.
     */
    class RasterContext final : public ShaderContext {
    public:
        static constexpr FGPassType kPassType{ FGPassType::eGraphics };

        using ShaderContext::ShaderContext;

        auto EndRender() -> void;
        auto SetViewport( const rhi::ViewportState &viewport ) -> void;

        /** Starts drawing into the targets. Copies and dispatches have to wait until EndRender. */
        auto BeginRender( const RenderBeginDescription &description ) -> void;

        // Targets declared with FGTask::SwitchableTarget change use while the task records.
        // BeginRender makes one an attachment again; these two need every render scope closed.

        /** Makes a target readable by pixel shaders.
         * @return Its descriptor index. */
        MKT_NODISCARD auto SampleTarget( FGTextureHandle target ) -> core::u32;

        /** Copies a region of a target into the corner of a texture its owner keeps outside the
         * graph, shader-readable before and after ( GetExternalSRV ). */
        auto CopyTarget( FGTextureHandle target, const rhi::TextureSlice &region, const rhi::TextureHandle &destination ) -> void;

        /** Wide lines are optional hardware support (Vulkan only, device dependent). */
        auto SetLineWidth( core::f32 width ) -> void;

        auto Draw( core::u32 vertexCount, core::u32 instanceCount = 1 ) -> void;

        /** Conventional vertex input (declare the buffers with FGTask::VertexBuffer/IndexBuffer).
         * For pipelines with a vertex layout, such as the compatibility renderer's.
         */
        auto BindVertexBuffer( FGBufferHandle buffer, core::u32 stride, core::u32 slot = 0, core::u64 offset = 0 ) -> void;
        auto BindIndexBuffer( FGBufferHandle buffer ) -> void;

        auto DrawIndexed( core::u32 indexCount, core::u32 instanceCount = 1, core::u32 firstIndex = 0, core::i32 vertexOffset = 0 ) -> void;

        auto DrawIndirect( const DrawIndirectState &state ) -> void;
        auto DrawIndexedIndirect( const DrawIndexedIndirectState &state ) -> void;

        /** Mesh-shader work: requires a mesh pipeline and an active render scope. */
        auto DispatchMesh( core::u32 groupsX, core::u32 groupsY, core::u32 groupsZ ) -> void;
        auto DispatchMeshIndirect( FGBufferHandle arguments, core::u32 offset ) -> void;
    };

    /** Picture decoding, on the decode queue. */
    class VideoDecodeContext final {
    public:
        static constexpr FGPassType kPassType{ FGPassType::eVideoDecode };

        explicit VideoDecodeContext( FGPassRecording &recording );

        /** The pass declares its bitstream, output and reference images; the graph
         * transitions them and moves them between queues around the decode batch.
         */
        auto DecodeVideo( const rhi::VideoDecodeDescription &description ) -> void;

    private:
        FGPassRecording &mRecording;
    };

    /** Picture encoding, on the encode queue. */
    class VideoEncodeContext final {
    public:
        static constexpr FGPassType kPassType{ FGPassType::eVideoEncode };

        explicit VideoEncodeContext( FGPassRecording &recording );

        /** The pass declares the picture as eVideoEncodeSource. */
        auto EncodeVideo( const rhi::VideoEncodeDescription &description ) -> void;

    private:
        FGPassRecording &mRecording;
    };

    /** CPU bytes recorded by a preparation pass and uploaded by a later transfer pass.
     * Every upload shares one byte store. Submit() records only copies; resource
     * declarations supply every barrier.
     */
    class BufferUploadBatch final {
    public:
        auto Clear() -> void;

        auto Upload( FGBufferHandle buffer, core::usize offset, const void *data, core::usize bytes ) -> void;

        template<typename T>
            requires std::is_trivially_copyable_v<T>
        auto UploadValue( FGBufferHandle buffer, core::usize offset, const T &value ) -> void {
            Upload( buffer, offset, MKT_ADDRESSOF( value ), sizeof( T ) );
        }

        auto Submit( TransferContext &context ) -> void;

        MKT_NODISCARD auto IsEmpty() const -> bool;

    private:
        // [Internal types]
        struct Record {
            FGBufferHandle mBuffer{};
            core::usize mOffset{};
            core::usize mFirstByte{};
            core::usize mByteCount{};
        };

    private:
        eastl::vector<Record> mRecords{};
        eastl::vector<core::ubyte> mBytes{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CORE_COMMAND_CONTEXT_HH
