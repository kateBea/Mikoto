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

#ifndef MIKOTO_EDITOR_DIAGNOSTICS_FRAME_GRAPH_PICTURES_HH
#define MIKOTO_EDITOR_DIAGNOSTICS_FRAME_GRAPH_PICTURES_HH

#include <chrono>
#include <future>

#include <EASTL/array.h>
#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraphSnapshot.hh>
#include <Renderer/Rhi/Buffer.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Pipeline.hh>
#include <Renderer/Rhi/Texture.hh>

namespace mikoto::editor {

    /** Where a picture is: a part of an image, from 0 to 1. */
    struct FrameGraphPicture {
        renderer::rhi::TextureHandle mImage{};
        core::float2 mStart{};
        core::float2 mEnd{ 1.0f };
        core::f32 mAspect{ 1.0f }; /**< width by height */

        // The same part in pixels.
        core::uint2 mOffset{};
        core::uint2 mSize{};
    };

    /** What to show of the large picture. */
    struct FrameGraphPictureOptions {
        static constexpr core::u32 kAllChannels{ 15 };

        core::u32 mChannels{ kAllChannels };  /**< bits, red first; one alone shows in gray */
        eastl::optional<core::f32> mStops{}; /**< the brightness; without one, it is found for each frame */
        core::i32 mLayer{ -1 };              /**< below zero for all, side by side */
        core::u32 mMip{};
        core::float2 mPoint{}; /**< from 0 to 1; its value is in FrameGraphFindings */

        auto operator==( const FrameGraphPictureOptions & ) const -> bool = default;
    };

    /** What the graphics card found out about the image in the large picture, a few frames ago. */
    struct FrameGraphFindings {
        core::float4 mValue{}; /**< for whole numbers only their bits */
        core::f32 mLeast{};
        core::f32 mMost{};
        core::u32 mLayerCount{ 1 };
    };

    /**
     * Pictures of what the passes of one graph write.
     *
     * Images of a frame share their memory, so each picture is taken right after its pass. The small ones are taken
     * several times a second, a few in each frame and the oldest first; the large one is taken in every frame.
     *
     * Where shaders can't index resources ( Direct3D 11, OpenGL ) nothing shares memory, and the images show as they are.
     */
    class FrameGraphPictures final : public renderer::IFrameGraphObserver {
    public:
        static constexpr core::u32 kSheetSide{ 2048 };      /**< Of the image with all small pictures. */
        static constexpr core::usize kSheetPictures{ 112 }; /**< As many fit into it. */

        FrameGraphPictures();
        ~FrameGraphPictures() override;

        /** Before anything is asked for, in every frame. A held graph keeps the pictures it has. */
        auto Begin( const renderer::FrameGraph *graph, bool isHeld ) -> void;

        /** Both have to be asked for in every frame that shows them, and are empty until they were taken once. */
        MKT_NODISCARD auto GetSmall( eastl::string_view pass, const renderer::FGSnapshotResource &texture ) -> eastl::optional<FrameGraphPicture>;
        MKT_NODISCARD auto GetLarge( eastl::string_view pass, const renderer::FGSnapshotResource &texture, const FrameGraphPictureOptions &options )
            -> eastl::optional<FrameGraphPicture>;

        /** Gives up the small pictures, so that there is room for as many others. */
        auto Forget() -> void;

        MKT_NODISCARD auto GetFindings() const -> const FrameGraphFindings &;

        /** False where images show as they are. */
        MKT_NODISCARD auto HasSheet() const -> bool;

        /** Copies the image with all small pictures for the processor as soon as one of their passes runs again. */
        auto RequestSheet() -> void;

        /** The RGBA8 pixels of that copy once they have arrived, and nothing before. */
        MKT_NODISCARD auto TakeSheet() -> eastl::vector<core::u8>;

        MKT_NODISCARD auto Wants( eastl::string_view pass, renderer::FGResourceHandle texture ) const -> bool override;
        auto OnWritten( renderer::rhi::ICommandList *commands, eastl::string_view pass, renderer::FGResourceHandle texture,
            const renderer::rhi::TextureHandle &image ) -> void override;

    private:
        // [Internal types]

        /** An image as one pass left it: several may write the same one. */
        struct Picture {
            eastl::string mPass{};
            renderer::FGResourceHandle mTexture{};

            core::u64 mWanted{}; /**< The last frame that asked for it. */
            core::u64 mTaken{};  /**< Zero before the first time. */
            std::chrono::steady_clock::time_point mTime{}; /**< of the last time */
            bool mIsDue{};

            core::uint2 mSize{};                 /**< In the image that holds it. */
            renderer::rhi::TextureHandle mWhole{}; /**< Where images show as they are. */
        };

        // Bytes that the graphics card writes, and the same for the processor, once for each frame that may be on its way.
        struct Findings {
            renderer::rhi::BufferHandle mBuffer{};
            renderer::rhi::BufferHandle mReadback{};
            core::u64 mCount{};
        };

        // The image with all small pictures on its way to the processor.
        struct Sheet {
            renderer::rhi::BufferHandle mReadback{};
            bool mIsWanted{};
            core::u64 mCopied{}; /**< The frame of the copy, or zero without one. */
        };

    private:
        // [Internal usage]
        auto CreateResources() -> void;
        auto ReadFindings() -> void;

        /** Draws @p image into a part of @p target. */
        auto Take( renderer::rhi::ICommandList *commands, renderer::rhi::ITexture &image, renderer::rhi::ITexture &target, core::uint2 offset, core::uint2 size,
            const FrameGraphPictureOptions &options, bool hasFindings ) -> void;

        auto CopySheet( renderer::rhi::ICommandList *commands ) -> void;

        MKT_NODISCARD auto GetOffset( const Picture &picture ) const -> core::uint2;

    private:
        renderer::rhi::IGpuDevice *mDevice{};
        const renderer::FrameGraph *mGraph{};
        core::u64 mFrame{ 1 };
        bool mIsHeld{};
        bool mIsDirect{};

        // The shader is compiled aside, the first time.
        std::future<renderer::rhi::PipelineHandle> mCompiling{};
        renderer::rhi::PipelineHandle mPipeline{};
        renderer::rhi::SamplerHandle mSampler{};

        renderer::rhi::TextureHandle mSmallImage{};
        renderer::rhi::TextureHandle mLargeImage{};
        eastl::vector<Picture> mSmall{}; /**< By their place in the image. */
        Picture mLarge{};
        FrameGraphPictureOptions mOptions{};
        FrameGraphPictureOptions mTakenOptions{};

        Findings mFindingsMemory{};
        FrameGraphFindings mFindings{};
        Sheet mSheet{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_DIAGNOSTICS_FRAME_GRAPH_PICTURES_HH
