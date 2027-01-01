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

#ifndef MIKOTO_RENDERER_COMPATIBILITY_RENDERER_USER_SHADER_MODULE_HH
#define MIKOTO_RENDERER_COMPATIBILITY_RENDERER_USER_SHADER_MODULE_HH

#include <EASTL/array.h>
#include <EASTL/vector.h>

#include <Core/Types.hh>

#include <Material/PostProcessMaterial.hh>

#include <Renderer/Core/FrameGraphTypes.hh>
#include <Renderer/Rhi/Pipeline.hh>
#include <Renderer/UserShaders/ScreenEffects.hh>
#include <Renderer/UserShaders/UserShaderWorld.hh>
#include <Renderer/UserShaders/UserSlots.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}// namespace mikoto::scene

namespace mikoto::renderer {
    class FGTask;
    class FrameGraph;
    class RasterContext;
    struct CompatibilityTargets;

    /** The draws and screen effects of a project's shaders. What computes needs the forward renderer. */
    class CompatibilityUserShaderModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Project shaders" };

        /** The upload; before the scene. */
        auto Register( FrameGraph &graph ) -> void;

        /** The effects of a stage, on its picture. */
        auto RegisterEffects( FrameGraph &graph, const CompatibilityTargets &targets, material::PostProcessStage stage, FGTextureHandle color, rhi::Format format ) -> void;

        /** What DrawScene reads, for the scene pass. */
        auto DeclareReads( FGTask &task ) const -> void;

        /** Gathers the frame's work. */
        auto Prepare( FrameGraph &graph, const scene::World *world, const scene::Camera *camera, core::uint2 size, core::f32 exposure ) -> void;

        /** What scripts draw, over the scene's meshes and against their depth. */
        auto DrawScene( RasterContext &context, const CompatibilityTargets &targets ) const -> void;

    private:
        // [Internal types]
        struct Item {
            rhi::PipelineHandle mPipeline{};
            UserSlotCall mCall{};
            eastl::array<rhi::TextureHandle, kUserTextureSlots> mImages{};
            core::u32 mVertexCount{};
            core::u32 mInstanceCount{ 1 };
        };

        // A buffer that is among this frame's words.
        struct PlacedBuffer {
            const UserBuffer *mBuffer{};
            core::u32 mFirst{};
        };

        struct Stage {
            eastl::vector<Item> mEffects{};
            FGTextureHandle mOther{}; // effects draw from one picture into the other, back and forth
            FGPipelineHandle mCopyPipeline{};
            rhi::Format mFormat{};
        };

    private:
        // [Internal usage]
        auto GatherDraws( const UserShaderWorld &world, const scene::Camera &camera ) -> void;
        auto GatherEffects( const scene::World &world, const scene::Camera &camera, material::PostProcessStage stage ) -> void;

        // Puts the parameters and the buffers they name among the words, and the images into slots from a first one on. False when there are
        // more than slots.
        MKT_NODISCARD auto Place( const UserCallMemory &memory, const UserCallParameters &parameters, core::u32 firstTexture, Item &item ) -> bool;
        MKT_NODISCARD auto PlaceBuffer( const UserBuffer &buffer ) -> core::u32;
        MKT_NODISCARD auto PlaceBytes( eastl::span<const core::ubyte> bytes ) -> core::u32;

        auto RunEffects( RasterContext &context, const CompatibilityTargets &targets, const Stage &stage, FGTextureHandle color ) const -> void;
        auto Bind( RasterContext &context, const CompatibilityTargets &targets, const Item &item ) const -> void;

    private:
        eastl::vector<Item> mDraws{};
        eastl::array<Stage, 2> mStages{};// by PostProcessStage
        UserSlotCall mFrame{};// what every call of the frame shares

        // The texture of whole numbers.
        FGTextureHandle mWords{};
        eastl::vector<core::ubyte> mBytes{};
        eastl::vector<PlacedBuffer> mPlaced{};
        core::u32 mRows{ 1 };

        UserCallMemory mEffectMemory{};
        ScreenEffects mScreenEffects{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_COMPATIBILITY_RENDERER_USER_SHADER_MODULE_HH
