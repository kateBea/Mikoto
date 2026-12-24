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

#ifndef MIKOTO_RENDERER_RHI_VIDEO_TYPES_HH
#define MIKOTO_RENDERER_RHI_VIDEO_TYPES_HH

#include <EASTL/vector.h>

#include <h264.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Resource.hh>

namespace mikoto::renderer::rhi {

    /** The video formats. */
    enum class VideoCodec {
        eH264,
    };

    /** What the headers of one coded H.264 picture say: all a decoder needs beside the coded bytes.
     * A recorded decode keeps it alive until the GPU is done. */
    struct H264Picture final : public core::ReferenceCounted<H264Picture> {
        h264::SPS mSps{};
        h264::PPS mPps{};

        eastl::vector<h264::SliceHeader> mSlices{};

        /** Each slice's start in the packed bytes, which have a 4-byte start code before every slice. */
        eastl::vector<core::u32> mSliceOffsets{};

        bool mIsIdr{};
        bool mIsReference{};
    };

    using H264PictureHandle = core::Ref<H264Picture>;
}// namespace mikoto::renderer::rhi

#endif// MIKOTO_RENDERER_RHI_VIDEO_TYPES_HH
