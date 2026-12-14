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

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/MediaPlayer/Video.hh>
#include <Renderer/Core/FrameGraph.hh>

#include <Scene/World.hh>

namespace mikoto::renderer {

    // https://github.com/turanszkij/mini_video
    class MediaPlayer final {
    public:
        auto RegisterPasses( FrameGraph& graph ) -> void;
        auto RegisterMaterialConsumers( FrameGraph &graph ) -> void;

        MKT_NODISCARD auto PrepareFrame( const scene::World* scene ) -> core::u64;

    private:
        struct FrameSnapshot {
            VideoRenderDataHandle mPlayback{};
            core::Ref<DecodedVideoFrame> mFrame{};
            rhi::TextureHandle mOutput{};
            eastl::vector<VideoDecodeWork> mDecodes{};
            FGTextureHandle mLuma{};
            FGTextureHandle mChroma{};
            FGTextureHandle mOutputImage{};
            bool mNeedsConversion{};
        };

    private:
        auto Present( ComputeContext &context ) -> void;
        auto RecordDecodeWork( VideoContext &context ) -> void;
        auto PrepareDecodeResources( FGNodeBuilder &builder ) -> void;
        auto PreparePresentationResources( FGNodeBuilder &builder ) -> void;

    private:
        FGSamplerHandle mSampler{};
        FGPipelineHandle mPipeline{};
        
        eastl::vector<FrameSnapshot> mFrames{};
    };
}

#endif
