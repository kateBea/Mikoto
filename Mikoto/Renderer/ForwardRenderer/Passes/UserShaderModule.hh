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


// A project's own shaders in one view: what scripts draw, screen effects of post-process materials, and passes.
// The world's side, with its dispatches, is UserShaderWorld.

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_USER_SHADER_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_USER_SHADER_MODULE_HH

#include <EASTL/array.h>
#include <EASTL/hash_map.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/vector.h>

#include <Assets/AssetTexture.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Material/PostProcessMaterial.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Rhi/Types.hh>
#include <Renderer/UserShaders/UserShader.hh>
#include <Renderer/UserShaders/UserShaderResources.hh>
#include <Renderer/UserShaders/UserShaderWorld.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}// namespace mikoto::scene

namespace mikoto::renderer {

    class RayTracingModule;

    /** What a view needs of a project's shaders: part of its graph's key, so that a scene without any costs nothing. */
    struct UserShaderRequirements {
        bool mDraws{};
        bool mEffects{};
        core::u64 mPasses{}; /**< UserShaderWorld::GetPassRevision */
        bool mNeedsRays{};   /**< a pass traces the scene */

        MKT_NODISCARD auto IsAny() const -> bool { return mDraws || mEffects || mPasses != 0; }
        MKT_NODISCARD auto operator==( const UserShaderRequirements & ) const -> bool = default;
    };

    /** The draws, effects and passes of a project's shaders in a view. */
    class UserShaderModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Project shaders" };

        explicit UserShaderModule( rhi::RenderResolution resolution );

        auto SetScene( const scene::World *scene ) -> void;
        auto SetCamera( const scene::Camera *camera ) -> void;

        /** Collects the frame's work, before the graph asks which passes have some. */
        auto PrepareFrame() -> void;

        /** The parameters' upload; before the others. */
        auto RegisterUpload( FrameGraph &graph, const UserShaderRequirements &requirements ) -> void;

        /** With the lit scene, against its depth. */
        auto RegisterDraws( FrameGraph &graph ) -> void;

        /** The effects of a stage, on its picture. */
        auto RegisterEffects( FrameGraph &graph, material::PostProcessStage stage, FGTextureHandle color ) -> void;

        /** The passes of a stage. @p color is empty before there is a picture, @p rays is what a scene for tracing comes from. */
        auto RegisterPasses( FrameGraph &graph, UserPassStage stage, FGTextureHandle color, const RayTracingModule *rays ) -> void;

        /** Whether a pass traces rays, for which the scene has to be built. */
        MKT_NODISCARD auto NeedsRays() const -> bool;

        MKT_NODISCARD static auto GetRequirements( const scene::World *scene ) -> UserShaderRequirements;

    private:
        // [Internal types]

        // One effect of one material, ready to run.
        struct Effect {
            rhi::PipelineHandle mPipeline{};
            UserCallParameters mParameters{};
            core::f32 mWeight{ 1.0f };
        };

        struct Draw {
            const UserDraw *mDraw{};
            rhi::PipelineHandle mPipeline{};
            UserCallParameters mParameters{};
            FGBufferHandle mArguments{};
        };

        // The resources of a pass in this view's graph.
        struct PassInstance {
            eastl::shared_ptr<UserPass> mPass{};
            eastl::vector<FGTextureHandle> mTextures{};
            eastl::vector<FGBufferHandle> mBuffers{};

            // Of each task: its parameters in this frame's upload, and the script's texture it draws into.
            eastl::vector<core::usize> mFirstBytes{};
            eastl::vector<FGTextureHandle> mOwnTargets{};

            FGTextureHandle mColor{};
            FGTextureHandle mDepth{};
            FGTextureHandle mNormals{};
            FGTextureHandle mMotion{};
            FGAccelerationStructureHandle mScene{};
        };

    private:
        // [Internal usage]
        auto CollectDraws() -> void;
        auto CollectEffects( material::PostProcessStage stage ) -> void;
        auto AddEffect( const material::PostProcessMaterial &material, core::f32 weight, eastl::vector<Effect> &effects ) -> void;
        auto ReportOnce( const eastl::string &message ) -> void;

        auto Upload( TransferContext &context, core::Blackboard &blackboard ) -> void;
        auto RunDraws( RasterContext &context, core::Blackboard &blackboard ) -> void;
        auto RunEffects( RasterContext &context, core::Blackboard &blackboard, material::PostProcessStage stage, FGTextureHandle color, FGTextureHandle other ) -> void;

        auto RegisterTask( FrameGraph &graph, core::usize pass, core::usize task ) -> void;
        auto RunCompute( ComputeContext &context, const PassInstance &pass, core::usize task ) -> void;
        auto RunRaster( RasterContext &context, const PassInstance &pass, core::usize task ) -> void;

        // Puts the numbers of the pass's own resources into the parameters of its commands.
        auto PatchTask( TransferContext &context, const PassInstance &pass, core::usize task ) -> void;

        MKT_NODISCARD auto LoadTexture( const filesystem::Path &path ) -> rhi::TextureHandle;
        MKT_NODISCARD auto MakeCall( PassContext &context, core::usize firstByte, core::u32 images ) const -> UserShaderCall;
        MKT_NODISCARD auto FindTexture( const PassInstance &pass, UserPassResource resource ) const -> FGTextureHandle;
        MKT_NODISCARD auto GetTextureSize( const PassInstance &pass, UserPassResource resource ) const -> core::uint2;
        MKT_NODISCARD auto GetTextureFormat( const PassInstance &pass, UserPassResource resource ) const -> rhi::Format;

    private:
        core::uint2 mViewSize{};
        const scene::World *mScene{};
        const scene::Camera *mCamera{};
        UserShaderWorld *mWorld{};

        // This frame: the parameters of draws and effects, then those of the passes.
        UserCallMemory mMemory{};
        eastl::vector<Draw> mDraws{};
        eastl::array<eastl::vector<Effect>, 2> mEffects{};// by PostProcessStage

        FGBufferHandle mParameters{};
        UserSamplers mSamplers{};
        FGPipelineHandle mCopyPipeline{};
        rhi::Format mPictureFormat{ rhi::Format::eRGBA16_FLOAT };
        eastl::vector<PassInstance> mPasses{};
        eastl::vector<eastl::string> mReported{};// problems, once each
        eastl::hash_map<eastl::string, asset::AssetHandle<asset::Texture>> mTextures{};// that effects use, by file
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_USER_SHADER_MODULE_HH
