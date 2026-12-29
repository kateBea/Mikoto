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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_TEXT_RENDER_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_TEXT_RENDER_MODULE_HH

#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/MaterialGraphPayload.hh>
#include <Renderer/Gui/CanvasStream.hh>
#include <Renderer/Text/SceneTexts.hh>

namespace mikoto::scene {
    class Camera;
    class TextComponent;
    class World;
}// namespace mikoto::scene

namespace mikoto::renderer {

    class WaterSimulationModule;

    /**
     * The scene's text components. Flat text in the world is drawn over the lit scene and its water,
     * behind what is in front of it, and into the copy of the scene the water shows; screen text after presentation, so exposure and effects leave it alone. Text with
     * depth is made of meshes instead ( scene::TextMeshSystem ).
     */
    class TextRenderModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Text" };

        explicit TextRenderModule( rhi::RenderResolution resolution );

        auto SetScene( const scene::World *scene ) -> void;
        auto SetCamera( const scene::Camera *camera ) -> void;
        /** Text in the world moves on the film with it ( TemporalModule::GetFilmShiftMatrix ). */
        auto SetFilmShift( const core::float4x4 &shift ) -> void;

        /** Uploads the frame's text; before every pass that draws it. */
        auto RegisterUpload( FrameGraph &graph ) -> void;
        /** Text in the world, over the lit scene; after the water, which has depth. */
        auto RegisterWorldText( FrameGraph &graph ) -> void;
        /** The same text in the water's copy of the scene, so that it shows through the surface from below;
         * between WaterSimulationModule::RegisterSceneCopy and RegisterSurface. */
        auto RegisterTextBehindWater( FrameGraph &graph, const WaterSimulationModule &water ) -> void;
        auto RegisterScreenText( FrameGraph &graph ) -> void;

    private:
        // [Internal constants]
        static constexpr core::usize kMaxQuads{ 65536 };
        static constexpr core::usize kMaxGraphTexts{ 1024 };

    private:
        // [Internal usage]
        MKT_NODISCARD auto HasText() const -> bool;

        auto Upload( TransferContext &context ) -> void;
        auto DrawWorldText( RasterContext &context, core::Blackboard &blackboard, FGTextureHandle color, FGTextureHandle depth ) const -> void;

        auto AddWorldText( TransferContext &context, const SceneText &item ) -> void;
        auto AddScreenText( TransferContext &context, const SceneText &item, const core::float4x4 &projection, bool isCard ) -> void;

        /** The text's record when its material has a graph. @return 1 + its index, or 0. */
        MKT_NODISCARD auto AddRecord( TransferContext &context, const scene::TextComponent &text, const core::float4x4 &clipToWorld ) -> core::u32;

        auto Draw( RasterContext &context, FGPipelineHandle pipeline, FGSamplerHandle sampler, core::u32 first, core::u32 count, bool isEncoded, core::u64 camera = 0 ) const -> void;

    private:
        const scene::World *mScene{};
        const scene::Camera *mCamera{};
        core::float4x4 mFilmShift{ 1.0f };

        // The frame's texts; world ones come first in the stream.
        SceneTexts mTexts{};
        CanvasStream mStream{ kMaxQuads };
        core::u32 mWorldQuads{};

        // Texts whose material has a graph, with the graphs' programs behind them.
        eastl::vector<CanvasTextRecord> mRecords{};
        MaterialGraphPayload mGraphPayload{};
        FGBufferHandle mRecordBuffer{};
        FGPipelineHandle mWorldPipeline{};

        bool mHasReportedCapacity{};

        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_TEXT_RENDER_MODULE_HH
