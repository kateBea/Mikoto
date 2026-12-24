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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_MEDIA_PLAYER_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_MEDIA_PLAYER_HH

#include <EASTL/fixed_vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <MediaPlayer/Video/VideoPlayer.hh>

#include <Renderer/Core/FrameGraph.hh>

#include <Scene/World.hh>

namespace mikoto::renderer {

    /**
     * The frame graph's side of the scene's screens: one consumer of mediaplayer::VideoPlayer and
     * mediaplayer::ScreenPicture, which need only the RHI. Declares their resources, decodes the
     * videos, and composes every video frame and camera image into its screen's picture.
     * https://github.com/turanszkij/mini_video
     */
    class MediaPlayer final {
    public:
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

            // Resources in the graph.
            FGTextureHandle mColor{};
            FGTextureHandle mChroma{};
            FGTextureHandle mOutput{};
            eastl::fixed_vector<FGTextureHandle, mediaplayer::ScreenPicture::kMaxMipCount> mMips{};// scratch of levels 1.. ( index level - 1 )

            bool mNeedsComposing{};
        };

    private:
        // [Internal usage]
        auto Compose( ComputeContext &context ) -> void;
        auto CopyMips( TransferContext &context ) -> void;
        auto RecordDecodeWork( VideoDecodeContext &context ) -> void;
        auto PrepareDecodeResources( FGNodeBuilder &builder ) -> void;
        auto PrepareMipCopyResources( FGNodeBuilder &builder ) -> void;
        auto BuildMip( ComputeContext &context, core::u32 level ) -> void;
        auto PrepareComposeResources( FGNodeBuilder &builder ) -> void;
        auto PrepareMipResources( FGNodeBuilder &builder, core::u32 level ) -> void;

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
