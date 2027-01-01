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

#ifndef MIKOTO_GRAPHICS_DEBUG_MODULE_HH
#define MIKOTO_GRAPHICS_DEBUG_MODULE_HH

#include <ankerl/unordered_dense.h>

#include <EASTL/array.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Assets/AssetModel.hh>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <FrameGraph/FrameGraph.hh>

#include <Math/Math.hh>

#include <Physics/PhysicsDebugRenderer.hh>

#include <Rhi/Types.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}// namespace mikoto::scene

namespace mikoto::graphics {

    struct RenderGraphKey;
    struct ViewFrame;

    // =================================================
    // Lines
    // =================================================

    /** An end of a line. */
    struct DebugVertex {
        /** In the world; w is the line's width, in line widths of the view. */
        core::float4 mPosition{ 0.0f, 0.0f, 0.0f, 1.0f };
        core::float4 mColor{};
    };

    /** A line in the world. */
    struct DebugLine {
        DebugVertex mFrom{};
        DebugVertex mTo{};
    };

    /** What is drawn of the wind. */
    enum class WindDebugView : core::u8 {
        eDisabled,
        eBounds,
        eBoundsAndVelocity
    };

    /** Which helpers the viewport draws, such as bounds, light ranges and camera frustums. */
    struct SceneVolumeSettings {
        bool mShowBounds{};
        WindDebugView mWindDebugView{ WindDebugView::eDisabled };

        // Cameras and lights.
        bool mShowCameraFrustums{};
        bool mShowPointLightRanges{};
        bool mShowSpotLightRanges{};

        /** Every audio listener; the selected actor's shows without it. */
        bool mShowAudioListeners{};

        /** Where can be walked, and everybody's way; those of the selected actor show without it. */
        bool mShowNavigation{};

        bool mSelectedOnly{ true };
        core::u64 mSelectedEntity{};

        core::float2 mGameViewport{};
        float mLineWidth{ 2.0f };
    };

    /** Draws lines and shapes over the scene: volumes, the physics view, and what scripts draw with Debug. */
    class DebugOverlayModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Debug views" };

        explicit DebugOverlayModule( rhi::RenderResolution resolution );

        auto SetMultisampling( rhi::Multisampling multisampling ) -> void;

        auto Prepare( const ViewFrame &frame ) -> void;

        auto RegisterSceneVolumes( FrameGraph &graph ) -> void;
        auto RegisterPhysicsDebugger( FrameGraph &graph ) -> void;

        MKT_NODISCARD auto GetPhysicsLineCount() const -> core::u32;
        MKT_NODISCARD auto GetDroppedPhysicsLineCount() const -> core::usize;

    private:
        // [Internal constants]
        static constexpr core::usize kMaxVolumeLines{ 64'000 };
        static constexpr core::u32 kLineVertices{ 6 };

    private:
        // [Internal usage]
        MKT_NODISCARD auto IsPhysicsDrawn() const -> bool;

    private:
        // [Internal usage]
        /** The width is in line widths of the view. */
        auto AddLine( const core::float3 &from, const core::float3 &to, const core::float4 &color, core::f32 width = 1.0f ) -> void;
        /** The edges of a box around the middle of @p world. */
        auto AddBox( const core::float3 &halfExtents, const core::float4x4 &world, const core::float4 &color ) -> void;
        /** A line with a head at its end; nothing for a vector without length. */
        auto AddArrow( const core::float3 &from, const core::float3 &vector, const core::float4 &color, core::f32 width = 1.0f ) -> void;

        auto GatherWindAreas() -> void;
        /** Where listeners face, how they move, and the sounds each one hears. */
        auto GatherAudioListeners() -> void;

        /** The edges of the surfaces near the camera, and where who walks is going. */
        auto GatherNavigation() -> void;

        /** The setting, or a surface on the selected actor. */
        MKT_NODISCARD auto ShowsSurfaces() const -> bool;
        /** The setting, or somebody selected who walks. */
        MKT_NODISCARD auto ShowsPaths() const -> bool;

        /** The setting, or a listener on the selected actor. */
        MKT_NODISCARD auto ShowsAudioListeners() const -> bool;
        /** The overlay's own shapes, as its settings ask. */
        MKT_NODISCARD auto ShowsSceneVolumes() const -> bool;
        /** The overlay's shapes or the lines scripts draw. */
        MKT_NODISCARD auto HasVolumeLines() const -> bool;
        auto GatherSceneVolumes() -> void;

    private:
        bool mPostProcessVolumeDebugEnabled{};
        const scene::World *mScene{};
        const scene::Camera *mCamera{};

        SceneVolumeSettings mSceneVolumeSettings{};
        eastl::vector<DebugLine> mVolumeLines{};
        FGBufferHandle mVolumeLinesBuffer{};

        FGBufferHandle mPhysicsLines{};
        core::u32 mPhysicsLineCount{};
        core::u32 mVehicleLineCount{}; /**< behind the others in the same buffer */
        core::usize mDroppedPhysicsLines{};

        physics::PhysicsDebugDrawSettings mPhysicsSettings{};

        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };
    };

    // =================================================
    // Views to look at
    // =================================================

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

        explicit DebugModule( rhi::RenderResolution resolution );

        auto SetMultisampling( rhi::Multisampling multisampling ) -> void;

        auto Prepare( const ViewFrame &frame ) -> void;

        auto RegisterMeshletDebugView( FrameGraph &graph ) -> void;

        /** What stays for the graph's life; before the passes are registered. */
        auto Configure( const RenderGraphKey &key ) -> void;

        /** Camera-space mesh coverage: hidden surfaces contribute because depth testing is off. */
        auto RegisterOverdrawDebugView( FrameGraph& graph ) -> void;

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

        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };
    };

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_DEBUG_MODULE_HH
