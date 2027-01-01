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

#ifndef MIKOTO_RENDERER_COMPATIBILITY_RENDERER_HH
#define MIKOTO_RENDERER_COMPATIBILITY_RENDERER_HH

#include <EASTL/unique_ptr.h>

#include <Renderer/Rhi/GpuDevice.hh>

#include <Renderer/Core/SceneRenderer.hh>
#include <Renderer/CompatibilityRenderer/CompatibilityPassResources.hh>
#include <Renderer/Postprocess/Bloom.hh>

#include <Scene/PostProcessVolume.hh>

namespace mikoto::renderer {
    class FrameGraph;

    /** Renders the scene with conventional vertex input and fixed resource slots, for
     * backends without bindless tables ( D3D11, OpenGL ). It records into a frame graph in
     * fixed-slot mode ( FrameGraph::IsBindless ):
     *
     *   Fallback, BrdfLut ( once ) -> EnvironmentBake ( when the sky changes )
     *   -> Shadows -> Scene ( sky, opaque, blended, project shaders, features, text ) -> project effects
     *   -> Bloom -> ToneMap -> ChromaticAberration -> project effects
     *   -> Canvas ( sprites, pixel art, interfaces ) -> Selection IDs -> Outline -> Output
     *
     * The graph's shape depends on the resolution, the shadow quality and which effects and
     * overlays are on; a change rebuilds it.
     */
    class CompatibilityRenderer final : public ISceneRenderer, public IScenePicking, public ISceneDiagnostics, public IGraphInspection {
    public:
        /** What the frame graph calls its passes, by what they do. */
        static constexpr core::cstr kPassGroup{ "Shading" };
        static constexpr core::cstr kOutputPassGroup{ "Output" };

        explicit CompatibilityRenderer( const SceneRendererCreateInfo& createInfo );

        auto Render() -> void override;
        auto Shutdown() -> void override;
        auto Initialize() -> void override;
        auto PrepareView( const ViewInputs &inputs ) -> void override;

        /** Remembered only: the graph is small enough to have everything in any case. */
        auto SetFlags( SceneRendererFlags flags ) -> void override;
        auto SetQuality( const QualityDescription &quality ) -> void override;
        auto ApplySettings( SceneRenderSettings settings ) -> void override;

        auto ResetPathAccumulation() -> void override;
        auto InvalidateSceneOutput() -> void override;

        auto CancelPick() -> void override;

        MKT_NODISCARD auto GetType() const -> SceneRendererType override { return SceneRendererType::eCompatibility; }

        MKT_NODISCARD auto GetFlags() const -> SceneRendererFlags override;
        MKT_NODISCARD auto GetQuality() const -> QualityDescription override;
        MKT_NODISCARD auto GetSettings() const -> SceneRenderSettings override;

        MKT_NODISCARD auto IsPreparing() const -> bool override;
        MKT_NODISCARD auto IsRenderAvailable() const -> bool override;
        MKT_NODISCARD auto GetFinalImage() -> rhi::TextureHandle override;
        MKT_NODISCARD auto GetRenderResolution() const -> rhi::RenderResolution override;

        MKT_NODISCARD auto GetPicking() -> IScenePicking * override { return this; }
        MKT_NODISCARD auto GetDiagnostics() const -> const ISceneDiagnostics * override { return this; }
        MKT_NODISCARD auto GetGraphInspection() const -> const IGraphInspection * override { return this; }

        /** IScenePicking */
        MKT_NODISCARD auto RequestPick( const ReadPixelViewportInfo& viewport, eastl::span<const core::u64> behind ) -> bool override;
        MKT_NODISCARD auto GetPickResult() -> eastl::optional<core::u32> override;
        MKT_NODISCARD auto ReadSelectionRectangle(
            const ReadPixelViewportInfo& first,
            const ReadPixelViewportInfo& last ) const -> eastl::vector<core::u32> override;

        /** ISceneDiagnostics: no path tracer, denoiser or physics overlay here. */
        MKT_NODISCARD auto GetStatistics() const -> FrameGraphStatistics override;
        MKT_NODISCARD auto GetShadowDiagnostics() const -> const ShadowDiagnostics& override;
        MKT_NODISCARD auto GetSharedMaterialCount() const -> core::usize override { return {}; }
        MKT_NODISCARD auto GetPhysicsDebugLineCount() const -> core::u32 override { return {}; }
        MKT_NODISCARD auto GetDroppedPhysicsDebugLineCount() const -> core::usize override { return {}; }
        MKT_NODISCARD auto GetPathSampleCount() const -> core::u32 override { return {}; }
        MKT_NODISCARD auto IsDenoiserActive() const -> bool override { return false; }
        MKT_NODISCARD auto GetPathShaderState() const -> PathShaderState override { return PathShaderState::eUniversal; }
        MKT_NODISCARD auto GetRayTracingError() const -> const eastl::string& override;
        MKT_NODISCARD auto GetRenderStateError() const -> const eastl::string& override { return GetRayTracingError(); }
        MKT_NODISCARD auto GetTraceDimensions() const -> core::uint2 override;

        /** IGraphInspection */
        MKT_NODISCARD auto GetNodeControl() const -> const FGNodeControl& override;
        MKT_NODISCARD auto GetPassStatistics() const
            -> const ankerl::unordered_dense::map<eastl::string, FGNodeStatistics>& override;
        MKT_NODISCARD auto GetGpuView() const -> core::u32 override;

        ~CompatibilityRenderer() override;

    private:
        // [Internal types]

        // What the graph's shape depends on.
        struct GraphKey {
            core::uint2 mSize{};
            core::u32 mShadowResolution{};
            bool mSmaa{};
            bool mBloom{};
            bool mAberration{};
            bool mEffects{}; // of the project's shaders
            bool mGameUiLayers{}; // For filters, once a document is open ( GameUiModule ).

            auto operator==( const GraphKey & ) const -> bool = default;
        };

        // What the scene pass draws this frame.
        struct SceneView {
            bool mDrawSky{};
            bool mDrawGeometry{};
            bool mShadowed{};
        };

        struct Passes;

    private:
        // [Internal usage]
        auto PrepareFrame() -> bool;
        auto RegisterOutput() -> void;
        auto RegisterScenePass() -> void;
        auto BuildGraph( const GraphKey &key ) -> void;

        MKT_NODISCARD auto GetGraphKey() const -> GraphKey;

        /** The scene's bloom, or the project's. */
        MKT_NODISCARD auto GetBloom() -> BloomSettings;

    private:
        rhi::IGpuDevice *mDevice{};
        core::u32 mGpuView{};
        SceneRendererFlags mFlags{};
        eastl::unique_ptr<Passes> mPasses{};

        // The graph, what it draws into and the key it was built for.
        eastl::unique_ptr<FrameGraph> mGraph{};
        CompatibilityTargets mTargets{};
        GraphKey mGraphKey{};
        eastl::optional<GraphKey> mFailedKey{};// Not retried every frame.

        SceneView mSceneView{};
        FGTextureHandle mFinalTarget{};

        // A completed target can still hold the outgoing world's last image.
        ViewInputs mInputs{};
        SceneEnvironment mEnvironment{};
        eastl::vector<scene::PostProcessVolumeContribution> mVolumes{};
        bool mHasSceneOutput{};
        bool mViewPrepared{};

        SceneRenderSettings mSettings{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_COMPATIBILITY_RENDERER_HH
