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

#ifndef MIKOTO_MEDIAPLAYER_VIDEO_VIDEO_PREVIEW_HH
#define MIKOTO_MEDIAPLAYER_VIDEO_VIDEO_PREVIEW_HH

#include <EASTL/functional.h>

#include <Assets/AssetVideo.hh>
#include <Assets/Image.hh>

#include <Audio/Waveform.hh>

#include <Filesystem/Path.hh>

namespace mikoto::mediaplayer {

    /**
     * Decodes a representative video frame into owned, top-down RGBA8 pixels.
     * @param path Local media file supported by the platform decoder.
     * @returns An image near the beginning of the clip, without starting playback or audio.
     * @throws core::RuntimeException If decoding is unavailable, fails, or exceeds the 8192-pixel axis limit.
     * CPU-only and worker-safe. The Windows implementation owns its COM/Media Foundation
     * lifetime, so it does not depend on the Video service, scene, graphics API or render thread.
     */
    MKT_NODISCARD auto DecodeVideoPreview( const filesystem::Path& path ) -> asset::ImageHandle;

    /**
     * Pictures from all over a clip, side by side in one image from its start to its end. The same rules as above.
     * @param count How many pictures; all of them are as wide.
     * @param height Of the image, in pixels.
     */
    MKT_NODISCARD auto DecodeVideoStrip( const asset::VideoClip &clip, core::u32 count, core::u32 height ) -> asset::ImageHandle;

    /**
     * What one of a clip's sound tracks looks like. It decodes the whole track, so it belongs on a worker.
     * @param pieces At most as many ranges.
     * @param isWanted Asked from time to time; once it says no, what was read so far comes back.
     * @throws core::RuntimeException If the clip has no such track or its sound can't be decoded.
     */
    MKT_NODISCARD auto ReadVideoWaveform( const asset::VideoClip &clip, core::u32 track, core::u32 pieces, const eastl::function<bool()> &isWanted ) -> audio::Waveform;

}// namespace mikoto::mediaplayer

#endif// MIKOTO_MEDIAPLAYER_VIDEO_VIDEO_PREVIEW_HH
