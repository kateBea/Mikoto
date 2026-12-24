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

#include <chrono>

#include <EASTL/array.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <Assets/AssetModel.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Math/Math.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Gui/CanvasStream.hh>

#include <Text/TextLayout.hh>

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

    /** Resources of the view that colors meshlets. */
    struct MeshletDebugViewData {
        FGTextureHandle mColorImage{};
        FGTextureHandle mDepthImage{};
        FGPipelineHandle mIndexedPipeline{};
        FGPipelineHandle mMeshPipeline{};
    };

    /** Corner of the render target the info overlay is pinned to. */
    enum class InfoOverlayCorner : core::u8 {
        eTopLeft,
        eTopRight,
        eBottomLeft,
        eBottomRight,
    };

    /** How one info overlay row is drawn: its font, size and colour. */
    enum class InfoOverlayRowStyle : core::u8 {
        eTitle,
        eSubtitle,
        eHeading,
        eRow,    /**< Label left, value right. */
        eNote,
        eRule,   /**< A separator line. */
    };

    /** An optional highlight for a row's value: drawn bold, in its own colour. */
    enum class InfoOverlayAccent : core::u8 {
        eNone,
        eCpuBound,   /**< Blue. */
        eGpuBound,   /**< Green. */
    };

    /** The accents' colours, light enough for the overlay's dark panel and the editor's. */
    inline constexpr core::float4 kInfoCpuBoundColor{ .45f, .68f, 1.0f, 1.0f };// Light blue.
    inline constexpr core::float4 kInfoGpuBoundColor{ .42f, .9f, .55f, 1.0f };// Light green.

    /** A line of the overlay in the viewport's corner. */
    struct InfoOverlayRow {
        InfoOverlayRowStyle mStyle{};
        eastl::string mLabel{};
        eastl::string mValue{};
        InfoOverlayAccent mAccent{ InfoOverlayAccent::eNone };
    };

    /** The viewport's debugging views and its information overlay. */
    class DebugModule {
    public:
        explicit DebugModule( renderer::rhi::RenderResolution resolution );

        auto SetMultisampling( rhi::Multisampling multisampling ) -> void;

        auto SetOverdrawDebugViewEnabled( bool enabled ) -> void;
        auto RegisterMeshletDebugView( FrameGraph &graph ) -> void;
        auto SetMeshletDebugViewEnabled( bool enabled, bool useMeshShader ) -> void;

        /** Camera-space mesh coverage: hidden surfaces contribute because depth testing is off. */
        auto RegisterOverdrawDebugView( FrameGraph& graph ) -> void;

        auto SetScene( const scene::World* scene ) -> void;
        auto SetArmatureMode( ArmatureDebugMode mode ) -> void;
        auto RegisterArmaturePass( FrameGraph& graph ) -> void;

        auto RegisterTexturePass( FrameGraph& graph ) -> void;
        auto RegisterTrianglePass( FrameGraph& graph ) -> void;
        auto RegisterSimpleComputePass( FrameGraph& graph ) -> void;

        auto SetInfoOverlayEnabled( bool enabled ) -> void;
        auto SetInfoOverlayCorner( InfoOverlayCorner corner ) -> void;

        /** Width over height of the viewport the image is shown in, which may differ from the
         * render target's: the overlay lays out in that shape so it is not stretched. */
        auto SetDisplayAspect( core::f32 aspect ) -> void;
        auto RegisterInfoOverlayPass( FrameGraph& graph ) -> void;

        /** The info overlay's rows for @p graph's last frame. */
        MKT_NODISCARD auto BuildInfoOverlay( FrameGraph& graph ) const -> eastl::vector<InfoOverlayRow>;

    private:
        // [Internal types]
        struct ArmatureModel {
            asset::ModelHandle mModel{};
            eastl::vector<eastl::vector<core::i32>> mBoneParents{};
            bool mUsedThisFrame{};
        };

        static constexpr core::usize kMaxInfoOverlayQuads{ 4096 };

        enum class InfoOverlayFont : core::u8 {
            eBody,
            eHeading,
            eCount,
        };

        // Indexed by InfoOverlayFont.
        static constexpr core::cstr kInfoOverlayFonts[]{
            "Resources/Fonts/JetBrains_Mono/static/JetBrainsMono-Light.ttf",
            "Resources/Fonts/JetBrains_Mono/static/JetBrainsMono-SemiBold.ttf",
        };

        // One run of the overlay's text, at a row-relative origin ( x 0, y the row's top ).
        struct InfoOverlayRun {
            text::TextLayout mLayout{};
            InfoOverlayFont mFont{};
            core::float2 mOrigin{};
            core::float4 mColor{};
            core::f32 mSize{};
        };

        // The overlay's text as last laid out ( LayoutInfoOverlay ).
        struct InfoOverlayLayout {
            // Text and lines.
            eastl::vector<InfoOverlayRun> mLabels{};
            eastl::vector<InfoOverlayRun> mValues{};
            eastl::vector<core::f32> mRules{};// Row tops of the rules.

            core::float2 mContentSize{};
            core::f32 mScale{};

            std::chrono::steady_clock::time_point mTime{};
            bool mLaidOut{};
        };

        static constexpr core::usize kMaxArmatureBones{ 32'768 };

    private:
        // [Internal usage]
        auto GatherArmatures() -> void;
        auto LayoutInfoOverlay( FrameGraph& graph, core::f32 scale ) -> void;
        auto GatherInfoOverlay( TransferContext& ctx, FrameGraph& graph ) -> void;

        // Builds topology on first use and retains its immutable model until the
        // diagnostic is disabled, the scene changes, or the model leaves the view.
        MKT_NODISCARD auto GetArmatureBoneParents( const asset::ModelHandle &model ) -> const eastl::vector<eastl::vector<core::i32>> &;

    private:
        bool mOverdrawDebugViewEnabled{};
        bool mMeshletDebugViewEnabled{};
        bool mUseMeshShaderDebugView{};

        bool mInfoOverlayEnabled{};
        InfoOverlayCorner mInfoOverlayCorner{ InfoOverlayCorner::eBottomRight };

        core::f32 mDisplayAspect{};// Zero: the render target's own.

        // What the overlay draws.
        eastl::array<FontHandle, eastl::size( kInfoOverlayFonts )> mInfoFonts{};
        CanvasStream mInfoStream{ kMaxInfoOverlayQuads };

        InfoOverlayLayout mInfoLayout{};
        FGTextureHandle mInfoBackdrop{};// The tone-mapped scene the frosted panel blurs.

        const scene::World* mScene{};

        eastl::vector<ArmatureBone> mArmatureBones{};
        ankerl::unordered_dense::map<const asset::Model *, ArmatureModel> mArmatureModels{};
        ArmatureDebugMode mArmatureMode{ ArmatureDebugMode::eDisabled };

        renderer::rhi::RenderResolution mResolution{ renderer::rhi::RenderResolution::e1080P };
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_DEBUG_MODULE_HH
