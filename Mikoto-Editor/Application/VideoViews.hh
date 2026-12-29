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

#ifndef MIKOTO_EDITOR_APPLICATION_VIDEO_VIEWS_HH
#define MIKOTO_EDITOR_APPLICATION_VIDEO_VIEWS_HH

#include <atomic>
#include <mutex>

#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>

#include <imgui.h>

#include <Assets/AssetVideo.hh>
#include <Assets/Image.hh>

#include <Audio/Waveform.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Material/VideoMaterial.hh>

#include <MediaPlayer/Types.hh>
#include <MediaPlayer/Video/VideoPlayback.hh>

#include <Renderer/Rhi/GpuDevice.hh>

// What the Video Viewer and the Inspector's video part have in common.

namespace mikoto::editor {

    /** The timeline of a video: pictures from all over it, with its sound below them. */
    class VideoStrip final : public core::INonCopyable {
    public:
        /**
         * Pictures and sound are read on workers, and appear once they are there. Pressing it goes to that place.
         * @param track Which of the sound tracks shows.
         */
        auto Draw( core::cstr id, renderer::rhi::IGpuDevice &device, mediaplayer::VideoPlaybackHandle playback, core::u32 track, const ImVec2 &size ) -> void;

        /** Forgets the video, and stops reading it. */
        auto Reset() -> void;

        /** Null until the pictures are there. */
        MKT_NODISCARD auto GetPictures() const -> const renderer::rhi::TextureHandle &;

        /** The part of the pictures that one of them takes up, from its left upper corner to the right lower one. */
        struct Part {
            ImVec2 mMinimum{};
            ImVec2 mMaximum{ 1.0f, 1.0f };
        };

        /** @param share Where it is in the video, from 0 to 1. */
        MKT_NODISCARD static auto GetPicturePart( core::f32 share ) -> Part;

        ~VideoStrip();

    private:
        // [Internal types]

        /** Shared with the workers, which may come back after another video was asked for. */
        struct Load {
            std::atomic<bool> mIsWanted{ true };
            std::mutex mMutex{};
            asset::ImageHandle mPictures{};
            audio::Waveform mSound{};
            bool mHasPictures{};
            bool mHasSound{};
        };

    private:
        // [Internal usage]
        auto RequestSound() -> void;
        auto RequestPictures() -> void;
        auto TakeResults( renderer::rhi::IGpuDevice &device ) -> void;

    private:
        core::Ref<asset::VideoClip> mClip{};
        core::u32 mTrack{};

        eastl::shared_ptr<Load> mPictureLoad{};
        eastl::shared_ptr<Load> mSoundLoad{};
        renderer::rhi::TextureHandle mPictures{};
        audio::Waveform mSound{};
    };

    /** What is wrong, playing, paused and so on. */
    MKT_NODISCARD auto GetPlaybackStateKey( mediaplayer::PlaybackState state ) -> core::cstr;

    /** "01:04.250", to the millisecond. */
    MKT_NODISCARD auto FormatTimecode( core::f64 seconds ) -> eastl::string;

    /** "1920 x 1080, 24 fps, 24.0 s". */
    MKT_NODISCARD auto DescribeVideo( const asset::VideoClip &clip ) -> eastl::string;

    /** Of its pictures; 0 for an empty video. */
    MKT_NODISCARD auto GetFrameRate( const asset::VideoClip &clip ) -> core::f64;

    /** A list of the sound tracks with their languages, as wide as the next item. */
    auto DrawSoundTracks( core::cstr id, const asset::VideoClip &clip, core::u32 &track ) -> bool;

    /**
     * The kinds of screens a video can be on, as small pictures.
     * @param pictures From a VideoStrip; without them the screens stay gray.
     * @returns The pressed one, or eCount.
     */
    auto DrawScreenKinds( const material::VideoMaterialDescription &current, const renderer::rhi::TextureHandle &pictures ) -> material::VideoMaterialPreset;

    /** A screen of that kind with the shape of another one. */
    MKT_NODISCARD auto MakeScreenKind( material::VideoMaterialPreset preset, core::f32 aspect ) -> material::VideoMaterialDescription;

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_VIDEO_VIEWS_HH
