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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_DEBUG_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_DEBUG_MODULE_HH

#include <EASTL/array.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <Assets/AssetModel.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Math/Math.hh>

#include <Renderer/Core/FrameGraph.hh>

namespace mikoto::scene {
    class World;
}

namespace mikoto::renderer {

    /** Whether bones are drawn, and the mesh with them. */
    enum class ArmatureDebugMode : core::u8 {
        eDisabled,
        eArmatureAndMesh,
        eArmatureOnly
    };

    /** A bone of the armature view. */
    struct ArmatureBone {
        core::float4 mAxisX{};
        core::float4 mAxisY{};
        core::float4 mAxisZ{};
        core::float4 mOrigin{};
        core::float4 mColor{};
    };

    /** Resources of the pass that shows a texture. */
    struct TexturePassData {
        FGSamplerHandle mSampler{};

        FGTextureHandle mColorTarget{};
        FGTextureHandle mDepthTarget{};
        FGTextureHandle mImportedTexture{};
        FGBufferHandle mReadBackBuffer{};

        FGPipelineHandle mPipeline{};
    };

    /** Resources of the pass that shows a model. */
    struct RenderModelPass {
        struct {
            core::float4x4 mModel{ math::constants::Identity<core::float4x4>() };
            core::float4x4 mView{};
            core::float4x4 mProjection{};
        } mCameraInfo{};

        FGTextureHandle mColorTarget{};
        FGTextureHandle mDepthTarget{};

        FGSamplerHandle mSampler{};

        FGBufferHandle mParameters{};

        FGPipelineHandle mPipeline{};
    };

    /** Resources of the test triangle. */
    struct TrianglePassData {
        FGTextureHandle mColorTarget{};
        FGTextureHandle mDepthTarget{};

        FGPipelineHandle mPipeline{};
    };

    /** Resources of the view that counts how often pixels were drawn. */
    struct OverdrawDebugViewData {
        FGTextureHandle mCountImage{};
        FGTextureHandle mColorImage{};
        FGPipelineHandle mCountPipeline{};
        FGPipelineHandle mResolvePipeline{};
    };

    /** What the view that colors meshes by their parts shows. */
    enum class MeshletDebugMode : core::u8 {
        eOff,
        eMeshlets,        /**< drawn by mesh shaders */
        eMeshletsIndexed, /**< drawn by the vertex path, for comparison */
        eLevelsOfDetail,  /**< the level each instance is drawn at */
    };

    /** Resources of the view that colors meshlets. */
    struct MeshletDebugViewData {
        FGTextureHandle mColorImage{};
        FGTextureHandle mDepthImage{};
        FGPipelineHandle mIndexedPipeline{};
        FGPipelineHandle mMeshPipeline{};
    };

    /** The viewport's debugging views. */
    class DebugModule {
    public:
        /** What the frame graph calls its passes, by what they do. */
        static constexpr core::cstr kPassGroup{ "Debug views" };
        static constexpr core::cstr kTestPassGroup{ "Tests" };

        explicit DebugModule( renderer::rhi::RenderResolution resolution );

        auto SetMultisampling( rhi::Multisampling multisampling ) -> void;

        auto SetOverdrawDebugViewEnabled( bool enabled ) -> void;
        auto RegisterMeshletDebugView( FrameGraph &graph ) -> void;
        auto SetMeshletDebugMode( MeshletDebugMode mode ) -> void;

        /** Camera-space mesh coverage: hidden surfaces contribute because depth testing is off. */
        auto RegisterOverdrawDebugView( FrameGraph& graph ) -> void;

        auto SetScene( const scene::World* scene ) -> void;
        auto SetArmatureMode( ArmatureDebugMode mode ) -> void;
        auto RegisterArmaturePass( FrameGraph& graph ) -> void;

        auto RegisterTexturePass( FrameGraph& graph ) -> void;
        auto RegisterTrianglePass( FrameGraph& graph ) -> void;
        auto RegisterSimpleComputePass( FrameGraph& graph ) -> void;

    private:
        // [Internal types]
        struct ArmatureModel {
            asset::ModelHandle mModel{};
            eastl::vector<eastl::vector<core::i32>> mBoneParents{};
            bool mUsedThisFrame{};
        };

        static constexpr core::usize kMaxArmatureBones{ 32'768 };

    private:
        // [Internal usage]
        auto GatherArmatures() -> void;

        // Builds topology on first use and retains its immutable model until the
        // diagnostic is disabled, the scene changes, or the model leaves the view.
        MKT_NODISCARD auto GetArmatureBoneParents( const asset::ModelHandle &model ) -> const eastl::vector<eastl::vector<core::i32>> &;

    private:
        bool mOverdrawDebugViewEnabled{};
        MeshletDebugMode mMeshletDebugMode{};

        const scene::World* mScene{};

        eastl::vector<ArmatureBone> mArmatureBones{};
        ankerl::unordered_dense::map<const asset::Model *, ArmatureModel> mArmatureModels{};
        ArmatureDebugMode mArmatureMode{ ArmatureDebugMode::eDisabled };

        renderer::rhi::RenderResolution mResolution{ renderer::rhi::RenderResolution::e1080P };
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_DEBUG_MODULE_HH
