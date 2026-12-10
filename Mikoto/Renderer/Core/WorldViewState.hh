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

#ifndef MIKOTO_RENDERER_WORLD_VIEW_STATE_HH
#define MIKOTO_RENDERER_WORLD_VIEW_STATE_HH

#include <Core/Core.hh>
#include <Core/ReferenceCounted.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/Renderer.hh>
#include <Renderer/Core/SceneRenderer.hh>
#include <Renderer/ForwardRenderer/Passes/AtmosphereModule.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/CloudsModule.hh>
#include <Renderer/ForwardRenderer/Passes/CpuPathTraceModule.hh>
#include <Renderer/ForwardRenderer/Passes/DebugModule.hh>
#include <Renderer/ForwardRenderer/Passes/DebugOverlayModule.hh>
#include <Renderer/ForwardRenderer/Passes/DenoiserModule.hh>
#include <Renderer/ForwardRenderer/Passes/DisplayEffectsModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryCullModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/GuiModule.hh>
#include <Renderer/ForwardRenderer/Passes/HelperModule.hh>
#include <Renderer/ForwardRenderer/Passes/IndirectLightingModule.hh>
#include <Renderer/ForwardRenderer/Passes/MaterialModule.hh>
#include <Renderer/ForwardRenderer/Passes/MousePickingModule.hh>
#include <Renderer/ForwardRenderer/Passes/OutlineModule.hh>
#include <Renderer/ForwardRenderer/Passes/ParticleSimulationModule.hh>
#include <Renderer/ForwardRenderer/Passes/PathTracingModule.hh>
#include <Renderer/ForwardRenderer/Passes/PostProcessModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/PresentationModule.hh>
#include <Renderer/ForwardRenderer/Passes/RayTracingModule.hh>
#include <Renderer/ForwardRenderer/Passes/ShaderToyModule.hh>
#include <Renderer/ForwardRenderer/Passes/ShadowMappingModule.hh>
#include <Renderer/ForwardRenderer/Passes/SubsurfaceScatteringModule.hh>
#include <Renderer/ForwardRenderer/Passes/TerrainGenerationModule.hh>
#include <Renderer/ForwardRenderer/Passes/TextRenderModule.hh>
#include <Renderer/ForwardRenderer/Passes/TonemapModule.hh>
#include <Renderer/ForwardRenderer/Passes/VideoModule.hh>
#include <Renderer/ForwardRenderer/Passes/VolumeModule.hh>
#include <Renderer/ForwardRenderer/Passes/WaterSimulationModule.hh>
#include <Renderer/ForwardRenderer/Passes/WeatherModule.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Types.hh>

namespace mikoto::renderer {

    class WorldRenderState;

    /** One independently configured view. Owns camera-dependent culling, binding
     * records, targets and temporal histories; persistent geometry belongs to its world.
     */
    class WorldViewState final : public core::INonCopyable, public core::INonMoveable {
    public:
        explicit WorldViewState( rhi::RenderResolution resolution );
        WorldViewState( rhi::RenderResolution viewportResolution, core::uint2 traceDimensions );

        rhi::RenderResolution mTargetResolution;
        // Only transport and its denoiser use the SDK-selected input size.
        // Picking, overlays, prepass and presentation keep viewport dimensions.
        core::uint2 mTraceDimensions;
        rhi::Multisampling mMultisampling{ rhi::Multisampling::eMsaaX1 };
        ShadowMapQuality mShadowQuality{ ShadowMapQuality::eMedium };
        bool mCascadedShadowsEnabled{ true };
        DenoiserSettings mDenoiserSettings{};

        // Scene prepass
        GeometryCullModule mGeometryManagement{};
        CameraModule mCameraPass{ mTargetResolution };
        PrepassModule mRenderPrepass{ mTargetResolution };
        ShadowMappingModule mShadowMapping{};
        TerrainGenerationModule mTerrainGenerationModule{ mTargetResolution };
        MousePickingModule mMousePickingModule{ mTargetResolution };
        OutlineModule mOutlineModule{ mTargetResolution };
        IndirectLightingModule mIndirectIlluminationModule{ mTargetResolution };
        DenoiserModule mDenoiserModule{ mTraceDimensions, rhi::GetRenderDimensions( mTargetResolution ) };

        // Simulations
        WeatherModule mWeatherModule{ mTargetResolution };
        WaterSimulationModule mWaterSimulation{ mTargetResolution };
        ParticleSimulationModule mParticleSimulation{ mTargetResolution };

        // Scene shading
        AtmosphereModule mAtmosModule{ mTargetResolution };
        VolumeModule mVolumeModule{ mTargetResolution };
        CloudsModule mCloudsModule{ mTargetResolution };
        VideoModule mVideoModule{};
        GeometryShadingModule mGeometryShading{ mTargetResolution };
        SubsurfaceScatteringModule mSubsurfaceScattering{};
        material::MaterialHandle mSkyboxMaterial{};
        eastl::array<rhi::TextureHandle, 6> mSkyboxTextures;
        material::SkyboxType mSkyboxType{ material::SkyboxType::eEquirectangular };
        bool mSkyboxStateInitialized{};
        core::u64 mSkyboxGraphRevision{};

        // Special effects
        GuiModule mGuiModule{ mTargetResolution };
        TonemapModule mTonemapModule{ mTargetResolution };
        TextRenderModule mTextRendering{ mTargetResolution };
        PostEffectsPass mPostEffectsPasses{ mTargetResolution };
        GtaoSettings mGtaoGraphSettings{};
        bool mSsaoGraphEnabled{ true };
        ShaderToyModule mShaderToyModule{ mTargetResolution };
        DisplayEffectsModule mDisplayEffectsModule{ mTargetResolution };

        HelperModule mHelperModule{};
        PresentationModule mPresentationModule{ mTargetResolution };

        // Raytracing
        bool mPathMode{};
        PathTracingModule mPathTracing{ mTraceDimensions };
        RayTracingModule mRayTracingPass{ mTargetResolution };
        CpuPathTraceModule mCpuPathTraceModule{ rhi::RenderResolution::e720P };// For now, it uses its own resolution this is very expensive

        // Debug Passes
        bool mArmatureMeshesHidden{};
        eastl::array<bool, 4> mArmatureHiddenPasses{};
        DebugModule mDebugPasses{ mTargetResolution };
        MaterialModule mMaterialModule{ mTargetResolution };
        DebugOverlayModule mDebugOverlayModule{ mTargetResolution };

        eastl::unique_ptr<FrameGraph> mFrameGraph{};

        ~WorldViewState();

        auto SetWorldState( core::Ref<WorldRenderState> worldState ) -> void;
        auto SetCamera( const scene::Camera *camera ) -> void;

        /** Retains the persistent render data associated with this view.
         *
         * @return Owning reference, or an empty reference when no world is bound.
         */
        MKT_NODISCARD auto GetWorldState() const -> core::Ref<WorldRenderState>;
        MKT_NODISCARD auto GetCamera() const -> const scene::Camera *;
        MKT_NODISCARD auto GetRenderResolution() const -> rhi::RenderResolution;

    private:
        core::Ref<WorldRenderState> mWorldState{};
        const scene::Camera *mCamera{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_WORLD_VIEW_STATE_HH
