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

#ifndef MIKOTO_GRAPHICS_MODULES_MEDIA_PLAYER_HH
#define MIKOTO_GRAPHICS_MODULES_MEDIA_PLAYER_HH

#include <EASTL/fixed_vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <MediaPlayer/Video/VideoPlayer.hh>

#include <FrameGraph/FrameGraph.hh>

#include <Scene/World.hh>

namespace mikoto::graphics {

    /**
     * The frame graph's side of the scene's screens: one consumer of mediaplayer::VideoPlayer and
     * mediaplayer::ScreenPicture, which need only the RHI. Declares their resources, decodes the
     * videos, and composes every video frame and camera image into its screen's picture.
     * https://github.com/turanszkij/mini_video
     */
    class MediaPlayer final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Video" };

        auto RegisterPasses( FrameGraph &graph ) -> void;
        auto RegisterMaterialConsumers( FrameGraph &graph ) -> void;

        /** Prepares every active screen of @p scene; returns a hash of what the views show. */
        MKT_NODISCARD auto PrepareFrame( const scene::World *scene ) -> core::u64;

    private:
        // [Internal types]

        struct ScreenFrame {
            mediaplayer::ScreenPictureHandle mPicture{};
            rhi::TextureHandle mTexture{};

            // Only a video has these: its player, the decoded frame and the pictures still to decode.
            mediaplayer::VideoPlayerHandle mPlayer{};
            core::Ref<mediaplayer::DecodedVideoFrame> mDecoded{};
            eastl::vector<mediaplayer::VideoDecodeWork> mDecodes{};

            bool mNeedsComposing{};
        };

    private:
        // [Internal usage]
        auto Compose( ComputeContext &context ) -> void;
        auto RecordDecodeWork( VideoDecodeContext &context ) -> void;
        auto BuildMips( ComputeContext &context ) -> void;

        // What the passes of a frame use, asked right before it: another view may have decoded or composed something by then.
        MKT_NODISCARD auto GetBitstreams() -> eastl::vector<FGFrameBuffer>;
        MKT_NODISCARD auto GetDecodeImages( FGPipelineStage stage, FGResourceAccess access ) const -> eastl::vector<FGFrameTexture>;
        MKT_NODISCARD auto GetFrames() -> eastl::vector<FGFrameTexture>;
        MKT_NODISCARD auto GetPictures( core::u32 leastMipCount ) const -> eastl::vector<FGFrameTexture>;
        MKT_NODISCARD auto GetShownPictures() const -> eastl::vector<FGFrameTexture>;

        /** Whether the frame is there: a video's still has to be decoded first. */
        MKT_NODISCARD static auto IsReady( const ScreenFrame &screen ) -> bool;

    private:
        FGSamplerHandle mSampler{};
        FGPipelineHandle mPipeline{};
        FGPipelineHandle mMipPipeline{};

        eastl::vector<ScreenFrame> mScreens{};
    };
}

#endif
