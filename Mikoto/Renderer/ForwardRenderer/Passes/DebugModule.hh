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

#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <Assets/AssetModel.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Math/Math.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Gui/Canvas.hh>

namespace mikoto::scene {
    class World;
}

namespace mikoto::renderer {

    enum class ArmatureDebugMode : core::u8 {
        eDisabled,
        eArmatureAndMesh,
        eArmatureOnly
    };

    struct ArmatureBone {
        core::float4 mAxisX{};
        core::float4 mAxisY{};
        core::float4 mAxisZ{};
        core::float4 mOrigin{};
        core::float4 mColor{};
    };

    struct TexturePassData {
        FGSamplerHandle mSampler{};

        FGTextureHandle mColorTarget{};
        FGTextureHandle mDepthTarget{};
        FGTextureHandle mImportedTexture{};
        FGBufferHandle mReadBackBuffer{};

        FGPipelineHandle mPipeline{};
    };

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

    struct TrianglePassData {
        FGTextureHandle mColorTarget{};
        FGTextureHandle mDepthTarget{};

        FGPipelineHandle mPipeline{};
    };

    struct OverdrawDebugViewData {
        FGTextureHandle mCountImage{};
        FGTextureHandle mColorImage{};
        FGPipelineHandle mCountPipeline{};
        FGPipelineHandle mResolvePipeline{};
    };

    struct MeshletDebugViewData {
        FGTextureHandle mColorImage{};
        FGTextureHandle mDepthImage{};
        FGPipelineHandle mIndexedPipeline{};
        FGPipelineHandle mMeshPipeline{};
    };

    class DebugModule {
    public:
        explicit DebugModule( renderer::rhi::RenderResolution resolution );

        auto SetMultisampling( rhi::Multisampling multisampling ) -> void;

        auto SetOverdrawDebugViewEnabled( bool enabled ) -> void;
        auto SetMeshletDebugViewEnabled( bool enabled, bool useMeshShader ) -> void;
        auto RegisterMeshletDebugView( FrameGraph &graph ) -> void;

        // Camera-space mesh coverage: hidden surfaces contribute because depth testing is off.
        auto RegisterOverdrawDebugView( FrameGraph& graph ) -> void;

        auto SetScene( const scene::World* scene ) -> void;
        auto SetArmatureMode( ArmatureDebugMode mode ) -> void;
        auto RegisterArmaturePass( FrameGraph& graph ) -> void;

        auto RegisterTrianglePass( FrameGraph& graph ) -> void;
        auto RegisterTexturePass( FrameGraph& graph ) -> void;
        auto RegisterSimpleComputePass( FrameGraph& graph ) -> void;

        auto SetInfoOverlayEnabled( bool enabled ) -> void;
        auto RegisterInfoOverlayPass( FrameGraph& graph ) -> void;

        /** The info overlay's text for @p graph's last frame, also shown in the editor's Renderer panel. */
        MKT_NODISCARD auto FormatInfoOverlay( FrameGraph& graph ) const -> eastl::string;

    private:
        struct ArmatureModel {
            asset::ModelHandle mModel{};
            eastl::vector<eastl::vector<core::i32>> mBoneParents{};
            bool mUsedThisFrame{};
        };

        // Builds topology on first use and retains its immutable model until the
        // diagnostic is disabled, the scene changes, or the model leaves the view.
        MKT_NODISCARD auto GetArmatureBoneParents( const asset::ModelHandle &model ) -> const eastl::vector<eastl::vector<core::i32>> &;
        auto GatherArmatures() -> void;
        auto GatherInfoOverlay( TransferContext& ctx, FrameGraph& graph ) -> void;

    private:
        static constexpr core::usize kMaxInfoOverlayQuads{ 4096 };
        static constexpr core::cstr kInfoOverlayFont{ "Resources/Fonts/Fira_Sans,JetBrains_Mono,Lexend,Noto_Sans_JP,Source_Code_Pro/Fira_Sans/FiraSans-Light.ttf" };

        bool mOverdrawDebugViewEnabled{};
        bool mMeshletDebugViewEnabled{};
        bool mUseMeshShaderDebugView{};

        bool mInfoOverlayEnabled{};
        FontHandle mInfoFont{};
        FGBufferHandle mInfoBuffer{};
        eastl::vector<CanvasQuad> mInfoQuads{};

        static constexpr core::usize kMaxArmatureBones{ 32'768 };
        
        const scene::World* mScene{};
        
        eastl::vector<ArmatureBone> mArmatureBones{};
        ankerl::unordered_dense::map<const asset::Model *, ArmatureModel> mArmatureModels{};
        ArmatureDebugMode mArmatureMode{ ArmatureDebugMode::eDisabled };
        
        renderer::rhi::RenderResolution mResolution{ renderer::rhi::RenderResolution::e1080P };
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_DEBUG_MODULE_HH
