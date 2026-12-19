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

#ifndef MIKOTO_MEDIAPLAYER_VIDEO_BITSTREAM_HH
#define MIKOTO_MEDIAPLAYER_VIDEO_BITSTREAM_HH

#include <ankerl/unordered_dense.h>

#include <EASTL/vector.h>

#include <Assets/AssetVideo.hh>

#include <Renderer/Rhi/Buffer.hh>
#include <Renderer/Rhi/VideoDecoder.hh>

namespace mikoto::mediaplayer {

    /** A clip's whole compressed video stream in one GPU buffer, laid out for one decoder.
     * @details Packed once per clip; decode commands point at a picture's range, so nothing
     * compressed is uploaded per frame. Shared by every player showing the same clip.
     */
    struct VideoBitstream final : public core::ReferenceCounted<VideoBitstream> {
        core::Ref<asset::VideoClip> mClip{};
        renderer::rhi::BufferHandle mBuffer{};
        eastl::vector<renderer::rhi::BufferRange> mPictures{};

        /** @throws core::RuntimeException If a picture cannot be parsed or exceeds the decode range. */
        MKT_NODISCARD static auto Create( const core::Ref<asset::VideoClip> &clip, renderer::rhi::IVideoDecoder *decoder ) -> core::Ref<VideoBitstream>;
    };

    /** Shares one bitstream per clip between players. Its owner keeps it ( the renderer keeps one )
     * and purges it once a frame; a standalone player without a cache packs its own.
     */
    class VideoBitstreamCache final {
    public:
        MKT_NODISCARD auto Acquire( const core::Ref<asset::VideoClip> &clip, renderer::rhi::IVideoDecoder *decoder ) -> core::Ref<VideoBitstream>;
        /** Releases bitstreams no player holds. Submitted command lists keep their buffers alive. */
        auto Purge() -> void;
        auto Clear() -> void;

    private:
        ankerl::unordered_dense::map<const asset::VideoClip *, core::Ref<VideoBitstream>> mBitstreams{};
    };
}// namespace mikoto::mediaplayer

#endif
