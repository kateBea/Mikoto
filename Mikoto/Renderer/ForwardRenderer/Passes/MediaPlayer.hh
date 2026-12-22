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
     * The frame graph's side of the scene's videos: one consumer of mediaplayer::VideoPlayer, which
     * itself needs only the RHI. Declares each player's resources and runs its decode, conversion
     * and mip work as graph tasks.
     * https://github.com/turanszkij/mini_video
     */
    class MediaPlayer final {
    public:
        auto RegisterPasses( FrameGraph &graph ) -> void;
        auto RegisterMaterialConsumers( FrameGraph &graph ) -> void;

        /** Prepares every active video of @p scene; returns a hash of what the views show. */
        MKT_NODISCARD auto PrepareFrame( const scene::World *scene ) -> core::u64;

    private:
        // [Internal types]

        // The longest mip chain a frame gets ( VideoPlayer ); one graph task per level.
        static constexpr core::u32 kMaxMipLevels{ 10 };

        struct FrameSnapshot {
            mediaplayer::VideoPlayerHandle mPlayer{};
            core::Ref<mediaplayer::DecodedVideoFrame> mFrame{};

            rhi::TextureHandle mOutput{};
            eastl::vector<mediaplayer::VideoDecodeWork> mDecodes{};

            // Resources in the graph.
            FGTextureHandle mLuma{};
            FGTextureHandle mChroma{};
            FGTextureHandle mOutputImage{};
            eastl::fixed_vector<FGTextureHandle, kMaxMipLevels> mMips{};// scratch of levels 1.. ( index level - 1 )

            bool mNeedsConversion{};
        };

    private:
        // [Internal usage]
        auto Present( ComputeContext &context ) -> void;
        auto CopyMips( TransferContext &context ) -> void;
        auto RecordDecodeWork( VideoContext &context ) -> void;
        auto PrepareDecodeResources( FGNodeBuilder &builder ) -> void;
        auto PrepareMipCopyResources( FGNodeBuilder &builder ) -> void;
        auto BuildMip( ComputeContext &context, core::u32 level ) -> void;
        auto PreparePresentationResources( FGNodeBuilder &builder ) -> void;
        auto PrepareMipResources( FGNodeBuilder &builder, core::u32 level ) -> void;

    private:
        FGSamplerHandle mSampler{};
        FGPipelineHandle mPipeline{};
        FGPipelineHandle mMipPipeline{};

        eastl::vector<FrameSnapshot> mFrames{};
    };
}

#endif
