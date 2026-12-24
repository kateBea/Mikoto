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

#ifndef MIKOTO_MEDIAPLAYER_VIDEO_VIDEO_RECORDER_HH
#define MIKOTO_MEDIAPLAYER_VIDEO_VIDEO_RECORDER_HH

#include <EASTL/deque.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <MediaPlayer/Video/VideoFileWriter.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/VideoEncoder.hh>

namespace mikoto::mediaplayer {

    /** How much detail a recording keeps; the file grows with it. */
    enum class RecordQuality : core::u32 {
        eLow,
        eMedium,
        eHigh,
        eCount,
    };

    /** Where to record to, and in what quality. */
    struct VideoRecordDescription {
        /** The MP4 file. */
        filesystem::Path mFile{};

        /** Rounded down to even numbers. */
        core::uint2 mSize{};
        core::u32 mFrameRate{ 60 };
        RecordQuality mQuality{ RecordQuality::eHigh };

        /** Without a sample rate the file has no sound. Stereo. */
        core::u32 mSampleRate{};
    };

    /**
     * Records images to an MP4 file with the GPU's video encoder: H.264, and AAC sound.
     * Images are converted and encoded on the GPU while the application goes on; a later
     * Submit writes them to the file. When the disk or the encoder fails, the recorder stops
     * and GetError says why.
     */
    class VideoRecorder final : public core::INonCopyable {
    public:
        /** @throws core::RuntimeException Without an encoder for this size on the GPU, or when the
         * file cannot be created. */
        VideoRecorder( renderer::rhi::IGpuDevice &device, const VideoRecordDescription &description );

        /** Records the image that shows from @p time, in seconds since the start. Images that come
         * faster than the frame rate are skipped.
         * @param image Ready to be sampled, with sRGB-encoded colour, as views leave theirs. */
        auto Submit( renderer::rhi::TextureHandle image, core::f64 time ) -> void;

        /** Adds interleaved stereo samples after the ones before. */
        auto SubmitSound( eastl::span<const core::f32> samples ) -> void;

        /** Waits for the last images and completes the file. @param time When the last one ends. */
        auto Finish( core::f64 time ) -> void;

        /** Whether recording is supported at all: the device was made with an encode queue. */
        MKT_NODISCARD static auto IsSupported( renderer::rhi::IGpuDevice &device ) -> bool;

        MKT_NODISCARD auto GetFile() const -> const filesystem::Path &;

        /** Why recording stopped; empty while it works. */
        MKT_NODISCARD auto GetError() const -> const eastl::string &;

        ~VideoRecorder();

    private:
        // [Internal types]

        // An image on its way through the GPU.
        struct Slot {
            renderer::rhi::VideoSurfaceHandle mPicture{};
            core::f64 mTime{};
            bool mIsEncoded{};
        };

    private:
        // [Internal usage]
        auto BuildGraph() -> void;
        auto Convert( renderer::ComputeContext &context ) -> void;

        /** Writes the slots the GPU is done with, in the order they came. */
        auto WriteEncoded() -> void;
        auto WaitForEncoder() -> void;

        /** Runs @p work and keeps the message of what it throws. */
        template<typename Work>
        auto Attempt( Work &&work ) -> void;

    private:
        renderer::rhi::IGpuDevice *mDevice{};
        VideoRecordDescription mDescription{};

        renderer::rhi::VideoEncoderHandle mEncoder{};
        eastl::unique_ptr<VideoFileWriter> mWriter{};
        eastl::unique_ptr<renderer::FrameGraph> mGraph{};

        renderer::FGPipelineHandle mPipeline{};
        renderer::FGSamplerHandle mSampler{};
        renderer::FGTextureHandle mLuma{};
        renderer::FGTextureHandle mChroma{};

        eastl::vector<Slot> mSlots{};
        eastl::deque<core::u32> mFreeSlots{};
        eastl::deque<core::u32> mBusySlots{};// oldest first

        // The image being recorded, and what stands for it in the graph.
        renderer::rhi::TextureHandle mImage{};
        renderer::FGTextureHandle mImport{};
        core::u32 mSlot{};

        core::i64 mLastFrame{ -1 };
        eastl::string mError{};
    };
}// namespace mikoto::mediaplayer

#endif// MIKOTO_MEDIAPLAYER_VIDEO_VIDEO_RECORDER_HH
