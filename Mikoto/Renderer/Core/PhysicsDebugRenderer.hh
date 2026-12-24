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


#ifndef MIKOTO_RENDERER_CORE_PHYSICS_DEBUG_RENDERER_HH
#define MIKOTO_RENDERER_CORE_PHYSICS_DEBUG_RENDERER_HH

#include <Core/Profiler.hh>

#include <EASTL/unique_ptr.h>
#include <EASTL/string_view.h>

#include <Renderer/Core/ShaderLibrary.hh>

#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Core/Renderer.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/ForwardRenderer/Passes/DebugOverlayModule.hh>

#include <Physics/PhysicsDebugRenderer.hh>

#include <Scene/World.hh>

namespace mikoto::renderer {

    /** Simplified physics debug renderer */
    struct PhysicsDebugRendererSimpleCreateInfo {
        rhi::IGpuDevice* mDevice{};
        eastl::string_view mName{};
        eastl::string_view mShaderBasePath{};

        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };

        auto SetName( eastl::string_view name ) -> PhysicsDebugRendererSimpleCreateInfo&;
        auto SetDevice( rhi::IGpuDevice* device ) -> PhysicsDebugRendererSimpleCreateInfo&;
        auto SetShaderBasePath( eastl::string_view path ) -> PhysicsDebugRendererSimpleCreateInfo&;
        auto SetRenderResolution( rhi::RenderResolution resolution ) -> PhysicsDebugRendererSimpleCreateInfo&;
    };

    /** A triangle of the physics view, in the world. */
    struct DebugTriangle {
        DebugVertex mV1{};
        DebugVertex mV2{};
        DebugVertex mV3{};
    };

    /** A text of the physics view, in the world. */
    struct DebugText {
        core::float4 mPosition{};
        core::float4 mColor{};
        core::f32 mHeight{};
        eastl::string mText{};
    };

    /** Draws the physics world's debug view ( lines, triangles, text ) for the editor overlay. */
    class PhysicsDebugRendererSimple final : public IRenderer, public physics::IPhysicsDebugRenderer {
    public:
        static constexpr core::usize kMaxLines{ 64'000 };

        explicit PhysicsDebugRendererSimple( const PhysicsDebugRendererSimpleCreateInfo& spec );

        auto Shutdown() -> void override;
        auto Initialize() -> void override;

        auto Render() -> void;

        auto SetCamera( const scene::Camera* camera ) -> void;

        /** Physics draws absolute positions; lines are kept relative to the world's origin, like
         * the cameras that draw them.
         */
        auto SetOrigin( const core::double3& origin ) -> void;

        auto BeginFrame() -> void;
        auto GetDroppedLineCount() const -> core::usize;
        auto GetLines() const -> const eastl::vector<DebugLine>&;

        auto DrawLine( const core::double3& from, const core::double3& to, const core::float4& color ) -> void override;
        auto DrawTriangle( const core::double3& a, const core::double3& b, const core::double3& c, const core::float4& color ) -> void override;
        auto DrawText3D( const core::double3& position, eastl::string_view text, const core::float4& color, core::f32 height ) -> void override;

        auto DisplayImGuiWindowLines( bool& open ) -> void;
        auto DisplayImGuiWindowTriangles( bool& open ) -> void;

        MKT_NODISCARD static auto Create( const PhysicsDebugRendererSimpleCreateInfo& spec ) -> eastl::unique_ptr<PhysicsDebugRendererSimple>;

    private:
        // [Internal constants]
        static constexpr core::usize kMaxVerticesLines{ kMaxLines };
        static constexpr core::usize kMaxVerticesTriangles{ 64'000 };

    private:
        // [Internal usage]
        auto InitSimpleDrawPasses() -> void;

        auto RenderTexts() -> void;
        auto RenderLines( RasterContext& context ) -> void;
        auto RenderTriangles( RasterContext& context ) -> void;

    private:
        rhi::IGpuDevice* mDevice{};
        core::u32 mRenderWidth{ 1920 };
        core::u32 mRenderHeight{ 1080 };
        bool mIsSupported{};

        const scene::Camera* mCamera{};
        core::double3 mOrigin{};

        eastl::vector<DebugLine> mLines{};
        core::usize mDroppedLines{};
        eastl::vector<DebugText> mTexts{};
        eastl::vector<DebugTriangle> mTriangles{};

        bool mIsImguiWindowActiveLines{};
        bool mIsImguiWindowActiveTriangles{};

        eastl::unique_ptr<FrameGraph> mGraph{};

        // Vertices.
        FGBufferHandle mLinesBuffer{};
        FGBufferHandle mTrianglesBuffer{};

        // Targets.
        FGTextureHandle mLinesColorTarget{};
        FGTextureHandle mTrianglesColorTarget{};
        FGTextureHandle mLinesDepthTarget{};
        FGTextureHandle mTrianglesDepthTarget{};

        FGPipelineHandle mPipelineLines{};
        FGPipelineHandle mPipelineTriangles{};

        renderer::rhi::TextureHandle mColorImageTriangles{};
        renderer::rhi::TextureHandle mColorImageLines{};
    };


    // Debug renderer playback

}// namespace Mikoto

#endif// MIKOTO_RENDERER_CORE_PHYSICS_DEBUG_RENDERER_HH

