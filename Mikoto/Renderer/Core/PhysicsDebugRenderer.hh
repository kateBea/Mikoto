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


// Jolt needs to be included before

#ifndef MIKOTO_RENDERER_CORE_PHYSICS_DEBUG_RENDERER_HH
#define MIKOTO_RENDERER_CORE_PHYSICS_DEBUG_RENDERER_HH

#include <Jolt/Jolt.h>

#include <Core/Profiler.hh>

#if defined( JPH_DEBUG_RENDERER )
#include <Jolt/Renderer/DebugRenderer.h>
#include <Jolt/Renderer/DebugRendererSimple.h>

#endif

#include <EASTL/unique_ptr.h>
#include <EASTL/string_view.h>

#include <Renderer/Core/ShaderLibrary.hh>

#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Core/Renderer.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/ForwardRenderer/Passes/DebugOverlayModule.hh>

#include <Scene/World.hh>

namespace mikoto::renderer {

#if defined( JPH_DEBUG_RENDERER )

    // https://jrouwe.github.io/JoltPhysics/index.html

    struct PhysicsDebugRendererCreateInfo {
        rhi::IGpuDevice* mDevice{};
        eastl::string_view mName{};
        eastl::string_view mShaderBasePath{};

        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };

        auto SetName( eastl::string_view name ) -> PhysicsDebugRendererCreateInfo&;
        auto SetDevice( rhi::IGpuDevice* device ) -> PhysicsDebugRendererCreateInfo&;
        auto SetShaderBasePath( eastl::string_view path ) -> PhysicsDebugRendererCreateInfo&;
        auto SetRenderResolution( rhi::RenderResolution resolution ) -> PhysicsDebugRendererCreateInfo&;
    };

    class PhysicsDebugRenderer final : public IRenderer, public JPH::DebugRenderer  {
    public:
        explicit PhysicsDebugRenderer( const PhysicsDebugRendererCreateInfo& spec );

        auto Initialize() -> void override;
        auto Shutdown() -> void override;

        auto Render() -> void;

        auto SetCameraPos(JPH::RVec3Arg inCameraPos) -> void;

        auto DrawLine(
            JPH::RVec3Arg inFrom,
            JPH::RVec3Arg inTo,
            JPH::ColorArg inColor ) -> void override;

        auto DrawTriangle(
            JPH::RVec3Arg inV1,
            JPH::RVec3Arg inV2,
            JPH::RVec3Arg inV3,
            JPH::ColorArg inColor,
            ECastShadow inCastShadow ) -> void override;

        auto CreateTriangleBatch(
            const Triangle* inTriangles,
            int inTriangleCount ) -> Batch override;

        auto CreateTriangleBatch(
            const Vertex* inVertices,
            int inVertexCount,
            const JPH::uint32* inIndices,
            int inIndexCount ) -> Batch override;

        auto DrawGeometry(
            JPH::RMat44Arg inModelMatrix,
            const JPH::AABox& inWorldSpaceBounds,
            float inLODScaleSq,
            JPH::ColorArg inModelColor,
            const GeometryRef& inGeometry,
            ECullMode inCullMode,
            ECastShadow inCastShadow,
            EDrawMode inDrawMode ) -> void override;

        auto DrawText3D(
            JPH::RVec3Arg inPosition,
            const std::string_view& inString,
            JPH::ColorArg inColor, float inHeight ) -> void override;

        MKT_NODISCARD static auto Create( const PhysicsDebugRendererCreateInfo& spec ) -> eastl::unique_ptr<PhysicsDebugRenderer>;

    private:
        // [Internal usage]
        auto InitPasses() -> void;

    private:
        rhi::IGpuDevice* mDevice{};

        JPH::RVec3 mCameraPos{};

        eastl::unique_ptr<FrameGraph> mFrameGraph{};
    };


    // Simplified physics debug renderer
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

    struct DebugTriangle {
        DebugVertex mV1{};
        DebugVertex mV2{};
        DebugVertex mV3{};
    };

    struct DebugText {
        core::float4 mPosition{};
        core::float4 mColor{};
        core::f32 mHeight{};
        eastl::string mText{};
    };

    class PhysicsDebugRendererSimple final : public IRenderer, public JPH::DebugRendererSimple  {
    public:
        static constexpr core::usize kMaxLines{ 64'000 };

        explicit PhysicsDebugRendererSimple( const PhysicsDebugRendererSimpleCreateInfo& spec );

        auto Initialize() -> void override;
        auto Shutdown() -> void override;

        auto Render() -> void;

        auto SetCamera( const scene::Camera* camera ) -> void;

        /** Jolt draws absolute positions; lines are kept relative to the world's origin, like
         * the cameras that draw them ( phase 30b ).
         */
        auto SetOrigin( const core::double3& origin ) -> void;

        auto BeginFrame() -> void;
        auto GetLines() const -> const eastl::vector<DebugLine>&;
        auto GetDroppedLineCount() const -> core::usize;

        auto DrawLine(
            JPH::RVec3Arg inFrom,
            JPH::RVec3Arg inTo,
            JPH::ColorArg inColor ) -> void override;

        auto DrawText3D(
            JPH::RVec3Arg inPosition,
            const std::string_view& inString,
            JPH::ColorArg inColor, float inHeight ) -> void override;

        auto DrawTriangle(
            JPH::RVec3Arg inV1,
            JPH::RVec3Arg inV2,
            JPH::RVec3Arg inV3,
            JPH::ColorArg inColor,
            ECastShadow inCastShadow ) -> void override;

        auto DisplayImGuiWindowLines( bool& open ) -> void;
        auto DisplayImGuiWindowTriangles( bool& open ) -> void;

        MKT_NODISCARD static auto Create( const PhysicsDebugRendererSimpleCreateInfo& spec ) -> eastl::unique_ptr<PhysicsDebugRendererSimple>;

    private:
        // [Internal usage]
        auto InitSimpleDrawPasses() -> void;

        auto RenderLines( RasterContext& context ) -> void;
        auto RenderTexts() -> void;
        auto RenderTriangles( RasterContext& context ) -> void;

    private:
        static constexpr core::usize kMaxVerticesLines{ kMaxLines };
        static constexpr core::usize kMaxVerticesTriangles{ 64'000 };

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
        FGBufferHandle mLinesBuffer{};
        FGBufferHandle mTrianglesBuffer{};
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

#else

    // Physics debug drawing is deliberately compiled out of non-debug Jolt builds.
    // These no-op interfaces preserve the editor/service ABI without pulling the
    // optional Jolt renderer implementation into release targets.
    class PhysicsDebugRenderer final {
    public:
        auto Init() -> void {}
        auto Shutdown() -> void {}
        auto Render() -> void {}

        template<typename Position>
        auto SetCameraPos( Position&& ) -> void {}
    };

    class PhysicsDebugRendererSimple final {
    public:
        auto Init() -> void {}
        auto Shutdown() -> void {}
        auto Render() -> void {}
        auto SetCamera( const scene::Camera* ) -> void {}
        auto SetOrigin( const core::double3& ) -> void {}
        auto DisplayImGuiWindowLines( bool& ) -> void {}
        auto DisplayImGuiWindowTriangles( bool& ) -> void {}

        template<typename Position>
        auto SetCameraPos( Position&& ) -> void {}
    };

#endif // JPH_DEBUG_RENDERER
}// namespace Mikoto

#endif// MIKOTO_RENDERER_CORE_PHYSICS_DEBUG_RENDERER_HH

