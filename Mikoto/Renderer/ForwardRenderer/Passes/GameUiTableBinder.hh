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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_GAME_UI_TABLE_BINDER_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_GAME_UI_TABLE_BINDER_HH

#include <Renderer/ForwardRenderer/Passes/GameUiBinder.hh>

namespace mikoto::renderer {

    /** Shaders find everything by addresses and descriptor indices. */
    class GameUiTableBinder final : public GameUiBinder {
    public:
        auto CreateBuffers( FrameGraph &graph ) -> void override;
        auto DeclareUpload( FGTask &task ) const -> void override;
        auto DeclareReads( FGTask &task ) const -> void override;

        auto Upload( TransferContext &context, const GameUiFrame &frame ) -> void override;
        auto DrawTriangles( RasterContext &context, GameUiPipeline pipeline, core::u32 record, FGTextureHandle clipMask ) -> void override;
        auto DrawFilter( RasterContext &context, GameUiPipeline pipeline, GameUiFilterParameters parameters, FGTextureHandle source, FGTextureHandle second ) -> void override;

    private:
        // [Internal usage]
        auto Describe( FGPipelineDescription &description, ShaderKind kind ) const -> void override;

    private:
        const GameUiFrame *mFrame{};
        eastl::vector<GameUiDrawRecord> mRecords{};// with the indices of descriptors

        FGBufferHandle mDraws{};
        FGBufferHandle mGradients{};
        FGBufferHandle mFilters{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_GAME_UI_TABLE_BINDER_HH
