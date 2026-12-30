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

#ifndef MIKOTO_ASSETS_TEXTURE_UPLOADER_HH
#define MIKOTO_ASSETS_TEXTURE_UPLOADER_HH

#include <EASTL/deque.h>
#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/CommandList.hh>
#include <Renderer/Rhi/GpuDevice.hh>

namespace mikoto::asset {
    struct Image;

    /** How a texture is left after its upload: any stage on the graphics queue may sample it. */
    inline constexpr renderer::rhi::ResourceUsage kUploadedUsage{
        .mStages = renderer::rhi::PipelineStageFlagsBits::AllCommands,
        .mAccess = renderer::rhi::BarrierAccessFlagsBits::ShaderSampledRead,
        .mLayout = renderer::rhi::TextureLayoutBits::ShaderResource,
    };

    /** A moment on the graphics queue, for somebody who outlives the uploader. */
    struct UploadPoint {
        renderer::rhi::FenceHandle mFence{};
        core::u64 mValue{};

        /** Whether the GPU Device got there. */
        MKT_NODISCARD auto IsReached() const -> bool;
    };

    /**
     * Fills new textures on the graphics queue, many with one submission. It has its own staging memory, and
     * no more than kBytesInFlight of it at once: past that, writing waits for the GPU Device.
     *
     * What is submitted before a frame can be sampled in that frame's graphics work. A texture that compute
     * may read is handed out once IsFinished() says so, or after Finish().
     *
     * D3D11 and OpenGL keep upload memory of their own and have one queue: there a texture can be read by
     * whatever is submitted next, and nothing here waits.
     *
     * One thread at a time. It can be destroyed while uploads are on their way.
     */
    class TextureUploader final : public core::INonCopyable {
    public:
        /** What one submission holds; a larger texture gets one of its own. */
        static constexpr core::usize kBatchBytes{ MKT_MIBIBYTES( 64 ) };
        static constexpr core::usize kBytesInFlight{ 2 * kBatchBytes };

    public:
        explicit TextureUploader( renderer::rhi::IGpuDevice &device );

        /**
         * Copies the texels now and uploads them with the next submission. Afterward the texture is in kUploadedUsage.
         * @param texture A new one with CopyDest usage; what it had is lost. An empty handle is left alone.
         * @param data For each layer all its mips, the largest first, in rows without gaps.
         * @throws std::invalid_argument When the bytes don't fill whole mips.
         */
        auto Write( renderer::rhi::TextureHandle texture, const void *data, core::usize size ) -> void;
        auto Write( renderer::rhi::TextureHandle texture, const Image &image ) -> void;

        /** Hands what was written to the queue, without waiting for it. Does nothing when there is nothing. */
        auto Submit() -> void;

        /** Submits what is left and waits until the GPU Device has all of it. */
        auto Finish() -> void;

        /** Whether the GPU Device has everything that was submitted. */
        MKT_NODISCARD auto IsFinished() const -> bool;

        /** Where the newest submission ends. */
        MKT_NODISCARD auto GetLastSubmission() const -> UploadPoint;

        ~TextureUploader() = default;

    private:
        // [Internal types]

        /** Mapped memory that textures are copied from, filled front to back. */
        struct StagingBuffer {
            renderer::rhi::BufferHandle mBuffer{};
            core::ubyte *mMemory{};
            core::usize mUsed{};
        };

        /** One submission. */
        struct Batch {
            renderer::rhi::CommandListHandle mCommands{};
            eastl::vector<StagingBuffer> mStaging{};
            core::usize mBytes{};
            core::u64 mSubmission{}; /**< what the fence reaches with it */
        };

    private:
        // [Internal usage]

        /** The open batch, with room for this many bytes more. */
        auto PrepareBatch( core::usize size ) -> Batch &;
        auto OpenBatch( core::usize size ) -> void;
        auto CollectFinished() -> void;
        auto Wait( core::u64 submission ) -> void;

        /** Lays the mips out the way the device wants them and records their copy. */
        auto CopyThroughStaging( Batch &batch, renderer::rhi::ITexture &texture, const void *data, eastl::span<const renderer::rhi::TextureUploadRegion> regions ) -> void;

        /** @param size In bytes. @return The buffer with that much room behind mUsed. */
        auto FindStaging( Batch &batch, core::usize size ) -> StagingBuffer &;

        MKT_NODISCARD auto GetBytesInFlight() const -> core::usize;

        /** Whether the copies come from buffers made here, which have to rest until the GPU Device is done. */
        MKT_NODISCARD auto HasOwnStaging() const -> bool;

    private:
        renderer::rhi::IGpuDevice *mDevice{};
        renderer::rhi::CopyAlignment mAlignment{};

        renderer::rhi::FenceHandle mFence{}; /**< only with staging of its own */
        core::u64 mSubmitted{}; /**< What the fence reaches with the newest batch. */

        eastl::optional<Batch> mRecording{};
        eastl::deque<Batch> mInFlight{};  /**< the oldest first */
        eastl::vector<Batch> mIdle{};     /**< to be used again: making a command list takes a while */
    };

    /**
     * A texture with an image in it, for a graphics pass of the next frame. It makes a submission of its own:
     * whoever has several pictures keeps a TextureUploader.
     * @return Empty when the device can't make one.
     */
    MKT_NODISCARD auto CreateImageTexture( renderer::rhi::IGpuDevice &device, const Image &image, eastl::string_view name ) -> renderer::rhi::TextureHandle;
}

#endif// MIKOTO_ASSETS_TEXTURE_UPLOADER_HH
