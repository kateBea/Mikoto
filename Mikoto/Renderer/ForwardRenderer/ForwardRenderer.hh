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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_HH

#include <future>

#include <EASTL/array.h>
#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/Renderer.hh>
#include <Renderer/Core/SceneRenderer.hh>
#include <Renderer/Core/WorldViewState.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Types.hh>

// Frame analysis reference: https://www.adriancourreges.com/blog/
namespace mikoto::renderer {

    class ForwardRenderer final : public ISceneRenderer {
    public:
        explicit ForwardRenderer( const SceneRendererCreateInfo &createInfo );

        auto Initialize() -> void override;
        auto Shutdown() -> void override;

        auto PrepareWorld( const scene::World *world ) -> void override;
        auto Render( core::f32 timeStep ) -> void override;

        auto SetMainCamera( const scene::SceneCamera *camera ) -> void override;
        auto SetCullingDebugCamera( const scene::Camera *camera ) -> void override;
        auto SetEditorOverlaysEnabled( bool enabled ) -> void override;
        auto SetInfoOverlayEnabled( bool enabled ) -> void override;
        auto SetOutputForPreview( bool preview ) -> void override;
        auto SetClearColor( const rhi::Color &color ) -> void override;

        auto SetTonemapType( ToneMapper type ) -> void override;

        auto SetGamma( core::f32 gamma ) -> void override;
        auto SetExposure( core::f32 exposure ) -> void override;

        auto SetEnableSsao( bool enabled ) -> void override;
        auto SetSsaoIntensity( core::f32 intensity ) -> void;

        auto SetSkyboxBlur( core::f32 blur ) -> void override;
        auto SetAmbientScale( core::f32 ambient ) -> void override;

        auto SetShadowMappDistance( core::f32 distance = 200 ) -> void;

        auto SetEnablePolygonComplexity( bool value ) -> void override;

        auto SetSkyboxMaterial( material::MaterialHandle material ) -> void override;
        auto SetEnvironmentLightingEnabled( bool enabled ) -> void override;

        auto SetRenderBackground( SceneBackgroundType bg ) -> void override;

        auto SetMultisampling( rhi::Multisampling multisampling ) -> void;
        auto SetRenderResolution( rhi::RenderResolution resolution ) -> void;

        auto SetEnableInfiniteGrid( bool value ) -> void override;

        auto SetArmatureDebugMode( ArmatureDebugMode mode ) -> void override;
        auto SetOutlineStyle( const core::float4 &color, core::f32 width ) -> void;
        auto SetTextureDropHover( core::u32 id ) -> void override;

        auto ResetPathAccumulation() -> void override;
        auto InvalidateSceneOutput() -> void override;
        auto ApplySettings( SceneRenderSettings settings ) -> void override;

        auto DisablePass( eastl::string_view passName ) -> void;
        auto EnablePass( eastl::string_view passName ) -> void;

        auto CancelPick() -> void override;

        MKT_NODISCARD auto GetStatistics() const -> FrameGraphStatistics override;
        MKT_NODISCARD auto GetBloomSettings() -> BloomSettings & override;

        MKT_NODISCARD auto GetPhysicsDebugSettings() -> physics::PhysicsDebugDrawSettings & override;
        MKT_NODISCARD auto GetSceneVolumeSettings() -> SceneVolumeSettings & override;

        MKT_NODISCARD auto GetSettings() const -> SceneRenderSettings override;
        MKT_NODISCARD auto GetPathSampleCount() const -> core::u32 override;
        MKT_NODISCARD auto IsDenoiserActive() const -> bool override;
        MKT_NODISCARD auto IsPreparing() const -> bool override;
        MKT_NODISCARD auto GetRayTracingError() const -> const eastl::string & override;

        MKT_NODISCARD auto IsSsaoEnabled() const -> bool;
        MKT_NODISCARD auto GetSsaoIntensity() const -> core::f32;

        MKT_NODISCARD auto GetFinalImage( FinalImageType type ) -> rhi::TextureHandle override;
        MKT_NODISCARD auto GetFinalImage() -> rhi::TextureHandle override;

        MKT_NODISCARD auto RequestPick( const ReadPixelViewportInfo &viewport ) -> bool override;

        MKT_NODISCARD auto GetRenderResolution() const -> rhi::RenderResolution override;
        MKT_NODISCARD auto GetTraceDimensions() const -> core::uint2 override;
        MKT_NODISCARD auto GetFinalImageType() const -> FinalImageType override;

        MKT_NODISCARD auto GetPickResult() -> eastl::optional<core::u32> override;
        MKT_NODISCARD auto ReadSelectionRectangle( const ReadPixelViewportInfo &first, const ReadPixelViewportInfo &last ) const -> eastl::vector<core::u32> override;

        MKT_NODISCARD auto GetPhysicsDebugLineCount() const -> core::u32 override;
        MKT_NODISCARD auto GetDroppedPhysicsDebugLineCount() const -> core::usize override;

        MKT_NODISCARD auto GetInstanceUploadStatistics() const -> const SceneUploadStatistics & override;
        MKT_NODISCARD auto GetMaterialUploadStatistics() const -> const SceneUploadStatistics & override;
        MKT_NODISCARD auto GetSharedMaterialCount() const -> core::usize override;

        MKT_NODISCARD auto GetShadowDiagnostics() const -> const ShadowDiagnostics & override;

        MKT_NODISCARD auto ReadPixel( core::u32 x, core::u32 y ) const -> core::u32;

        MKT_NODISCARD auto ReadPixel( const ReadPixelViewportInfo &ínfo ) const -> core::u32;

        MKT_NODISCARD auto GetNodeControl() const -> const FGNodeControl & override;
        MKT_NODISCARD auto HasFrameGraph() const -> bool override;
        MKT_NODISCARD auto IsRenderAvailable() const -> bool override;

        MKT_NODISCARD auto GetPassList() const -> const ankerl::unordered_dense::map<eastl::string, FrameGraphPass> &;
        MKT_NODISCARD auto GetPassStatistics() const -> const ankerl::unordered_dense::map<eastl::string, FGNodeStatistics> & override;
        MKT_NODISCARD auto GetGpuProfiler() const -> GpuQueryProfiler * override;

    private:
        // Graph construction: configure modules, register one rendering path, then bind resources.
        auto ConfigureRenderState() -> void;
        auto RegisterRenderState() -> void;
        auto CompleteRenderState() -> void;
        auto RestoreRenderStateSettings() -> void;

        auto RegisterPathTracingPasses() -> void;
        auto RegisterRasterPasses() -> void;

        auto BindGeometryManagers() -> void;

        auto ConfigureSharedExecutionPolicies() -> void;
        auto ClearMaterialRequirementCache() -> void;

        auto UpdateRenderRequirements( const scene::World *scene ) -> void;
        auto BindSceneToPasses( const scene::World *scene ) -> bool;
        auto PreparePathTracingFrame( const scene::World *scene, const rhi::TextureHandle &environment, core::f32 environmentScale ) -> bool;
        auto PrepareRasterFrame( const scene::World *scene, const rhi::TextureHandle &environment, core::f32 environmentScale ) -> void;

        // Settings that can change without rebuilding graph resources.
        auto ApplyFrameSettings() -> void;
        auto PrepareSurfaceEnvironmentFrame( const scene::World *scene, bool atmosphereChanged ) -> void;

        // Refreshes binding membership, then queries each unique material only
        // when its existing RevisionTracked revision changes.
        MKT_NODISCARD auto GetSubsurfaceRequirement( const scene::World *scene ) -> bool;
        MKT_NODISCARD auto GetEnvironmentFaces() const -> eastl::array<rhi::TextureHandle, 6>;
        MKT_NODISCARD auto RebuildRenderState() -> bool;

        // A missing size means NGX is still warming/busy; retain the current
        // image and retry without blocking the render thread.
        MKT_NODISCARD auto GetRequestedTraceDimensions() -> eastl::optional<core::uint2>;

    private:
        // Graph compilation and denoiser initialization run on the worker. Scene access
        // and publication stay on the render thread; the active graph is untouched.
        struct PendingRenderState {
            eastl::shared_ptr<WorldViewState> mState{};
            SceneRenderSettings mSettings{};
            bool mEnvironmentAllocated{};
            bool mSubsurfaceAllocated{};
            bool mFogAllocated{};
            core::u32 mCloudVolumeCapacity{};
            core::u32 mWaterRefractionCapacity{};
            bool mGpuParticlesAllocated{};
            std::future<void> mCompilation{};
        };


        struct MaterialRequirementBinding {
            entt::entity mEntity{ entt::null };
            const material::IMaterial *mSource{};
            core::u64 mLastSeen{};
        };

        struct MaterialRequirement {
            material::MaterialHandle mSource{};
            core::RevisionTracked::Revision mRevision{};
            core::usize mBindings{};
            bool mNeedsSubsurface{};
        };

    private:
        rhi::IGpuDevice *mDevice{};

        const scene::World *mRequestedScene{};
        const scene::World *mRequirementScene{};
        const scene::World *mLastRenderedScene{};

        const scene::SceneCamera* mMainCamera{};
        const scene::Camera *mCullingDebugCamera{};

        core::u64 mVideoRevision{};
        asset::ShaderLibrary *mShaderLibrary{};

        rhi::RenderResolution mTargetResolution{ rhi::RenderResolution::e1080P };
        rhi::ViewportConvention mViewportConvention{ rhi::ViewportConvention::eRightHanded_OriginBottomLeft };

        rhi::Color mClearColor{ rhi::kColorBlue };
        
        core::u64 mRequirementFrame{};
        core::usize mRequirementBindingCount{};
        core::RevisionTracked::Revision mRequirementChangesRevision{};
        eastl::vector<MaterialRequirementBinding> mRequirementBindings{};
        ankerl::unordered_dense::map<const material::IMaterial*, MaterialRequirement> mMaterialRequirements{};

        SceneRenderSettings mSettings{};

        eastl::shared_ptr<WorldViewState> mState{};
        eastl::shared_ptr<SceneGeometryCache> mRequirementCache{};
        eastl::unique_ptr<PendingRenderState> mPendingRenderState{};

        core::f32 mGamma{ 1.0f };
        core::f32 mExposure{ 1.0f };
        core::f32 mSkyboxBlur{ 0.05f };
        core::f32 mAmbientScale{ 1.0f };

        core::u32 mCloudVolumeCapacity{};
        core::u32 mWaterRefractionCapacity{};

        bool mWorldPrepared{ false };
        bool mHasSceneOutput{ false };

        bool mInfiniteGrid{ false };
        bool mFogAllocated{ false };
        bool mRebuildPending{ false };
        bool mOverlaysEnabled{ true };
        bool mPolygonComplexity{ false };
        bool mEnvironmentEnabled{ true };
        bool mInfoOverlayEnabled{ false };
        bool mSubsurfaceAllocated{ false };
        bool mEnvironmentAllocated{ false };

        bool mGpuParticlesAllocated{ false };

        ToneMapper mToneMapping{ ToneMapper::eAces };
        SceneBackgroundType mBackground{ SceneBackgroundType::eSkybox };
        FinalImageType mFinalImageType{ FinalImageType::eTonemap_Output };
        ArmatureDebugMode mArmatureDebugMode{ ArmatureDebugMode::eDisabled };
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_HH
