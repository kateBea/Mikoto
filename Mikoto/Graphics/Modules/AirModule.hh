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

#ifndef MIKOTO_GRAPHICS_AIR_MODULE_HH
#define MIKOTO_GRAPHICS_AIR_MODULE_HH

#include <EASTL/array.h>
#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <FrameGraph/FrameGraph.hh>

#include <Graphics/Core/Light.hh>
#include <Graphics/Core/MeshRenderData.hh>

#include <Material/ColorGradient.hh>
#include <Material/VolumeMaterial.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}// namespace mikoto::scene

namespace mikoto::graphics {

    class SmokeWorld;
    class TransferContext;
    struct ViewFrame;
    class VolumeModule;

    // =================================================
    // The atmosphere
    // =================================================

    // Earth-like participating media. Distances inside the solver are kilometers;
    // mWorldUnitsPerKilometer explicitly defines the scene-to-atmosphere scale.
    /** The planet's size and what its air is made of. */
    struct AtmosphereSettings {
        // The planet.
        core::f32 mPlanetRadius{ 6360.0f };
        core::f32 mAtmosphereHeight{ 100.0f };
        core::f32 mWorldUnitsPerKilometer{ 1000.0f };
        core::f32 mGroundHeight{};

        // How much each part of the air scatters.
        core::f32 mRayleighScale{ 1.0f };
        core::f32 mMieScale{ 1.0f };
        core::f32 mOzoneScale{ 1.0f };
        core::f32 mMieAnisotropy{ 0.8f };

        core::f32 mGroundAlbedo{ 0.1f };

        core::f32 mSunElevation{ 35.0f };
        core::f32 mSunAzimuth{ 135.0f };
        /** The sun's illuminance in lux when no directional light is the sun ( mUseDirectionalLight ). */
        core::f32 mSunIlluminance{ kDefaultSunIlluminance };
        core::f32 mSunAngularRadius{ 0.266f };
        core::f32 mAerialDistance{ 128.0f };

        /**
         * The actor whose directional light is the sun, or 0 for automatic: the brightest
         * active directional light ( World::FindSunLight ).
         */
        core::u32 mSunActor{};

        bool mUseDirectionalLight{ true };
        bool mAerialPerspective{ true };

        auto Sanitize() -> void;
        auto operator==( const AtmosphereSettings & ) const -> bool = default;
    };

    /** The atmosphere's resources in the graph. */
    struct AtmosphereModuleInfo {
        FGBufferHandle mParameters{};
        FGSamplerHandle mSampler{};

        // Lookup tables.
        FGTextureHandle mTransmittance{};
        FGTextureHandle mMultipleScattering{};
        FGTextureHandle mSkyView{};
        FGTextureHandle mEnvironmentCube{};

        // Air between the camera and the scene.
        FGTextureHandle mHazeRadiance{};
        FGTextureHandle mHazeTransmittance{};
        FGTextureHandle mSceneCopy{};

        FGPipelineHandle mLutPipeline{};
        FGPipelineHandle mCompositePipeline{};
        FGPipelineHandle mSunPipeline{};

        eastl::optional<core::u32> mSunLight{};
    };

    /**
     * Matches AtmosphereData in Atmosphere_Common.slang. Vector-sized fields
     * keep the buffer ABI explicit across C++ and Slang.
     */
    struct AtmosphereData {
        // The planet and its air.
        core::float4 mRadii{};
        core::float4 mRayleigh{};
        core::float4 mMie{};
        core::float4 mOzone{};
        core::float4 mGround{};

        // The sun and the view.
        core::float4 mSunDirection{};
        core::float4 mSunIlluminance{};
        core::float4 mView{};
    };

    /** Draws the sky, and the air in front of distant things. */
    class AtmosphereModule {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Atmosphere" };

        explicit AtmosphereModule( rhi::RenderResolution resolution );

        auto RegisterTransmittance( FrameGraph& graph ) -> void;
        auto RegisterParameterUpload( FrameGraph& graph ) -> void;

        auto RegisterSkyView( FrameGraph& graph ) -> void;
        auto RegisterMultipleScattering( FrameGraph& graph ) -> void;

        auto RegisterEnvironment( FrameGraph& graph ) -> void;
        auto RegisterAerialPerspective( FrameGraph& graph ) -> void;

        auto RegisterSun( FrameGraph& graph ) -> void;
        auto RegisterSceneCopy( FrameGraph& graph ) -> void;
        auto RegisterComposite( FrameGraph& graph ) -> void;

        /**
         * Returns true when the environment cube map changes and IBL must be
         * regenerated. Camera motion only updates the view-dependent LUTs.
         */
        MKT_NODISCARD auto Prepare( const ViewFrame &frame, FrameGraph &graph ) -> bool;

        MKT_NODISCARD auto IsEnabled() const -> bool;
        MKT_NODISCARD auto GetData() const -> const AtmosphereData&;

    private:
        // [Internal usage]
        auto RegisterCompositePass( FrameGraph& graph, core::u32 stage ) -> void;
        auto RegisterLookupTablePass( FrameGraph& graph, core::cstr name, FGTextureHandle output, core::u32 stage ) -> void;

        auto Draw( RasterContext& ctx, core::Blackboard& blackboard, core::u32 stage, core::u32 face = 0 ) -> void;

    private:
        AtmosphereData mData{};
        AtmosphereSettings mSettings{};

        const scene::Camera* mCamera{};

        rhi::RenderResolution mResolution{};

        bool mInitialized{ false };
        bool mConfigured{ false };
        bool mEnabled{ false };
        bool mSkyVisible{ true };
    };

    // =================================================
    // Volumes
    // =================================================

    /** Shared medium coefficients and analytic boundaries for both render paths. */
    struct VolumeRecord {
        core::float4x4 mWorldToLocal{ 1.0f };
        core::float4 mAbsorptionDensity{};
        core::float4 mScatteringPhase{};
        core::float4 mDimensionsHeight{};
        core::float4 mNoise{};

        core::uint4 mFlags{}; /**< sphere, density model, cast shadows, receive shadows */
        core::float4 mWindOctaves{};
        core::uint4 mGrid{};               /**< dimensions, byte offset */
        core::float4 mExtinctionMajorant{}; /**< Base RGB/density bounds; height varies per ray segment. */
        core::uint4 mMajorantGrid{};       /**< Coarse density bounds XYZ and byte offset. */

        /** Seeded procedural clouds share their rounded formation geometry with raster. */
        core::uint4 mCloudPattern{}; /**< Formation count, seed, reserved. */
        core::float4 mCloudProfile{}; /**< Form, profile depth, formation scale, variation. */
        core::float4 mCloudWeather{}; /**< Frequency, coverage/type/height variation. */
        material::ColorGradientSettings mColorGradient{};
        material::MaterialGraphBinding mGraph{};
        core::uint4 mGraphOptions{};
    };

    /** VolumeRecord::mFlags.y of smoke, whose voxels lie in the buffer of SmokeWorld; above every VolumeDensityModel. */
    inline constexpr core::u32 kVolumeSmoke{ 5 };
    inline constexpr core::u32 kVolumeWeather{ 6 };

    /** The volumes' data in the graph. */
    struct VolumeModuleInfo {
        FGBufferHandle mData{};
        FGBufferHandle mSmoke{}; /**< the voxels of all smoke; next to nothing without any */
        FGSamplerHandle mGraphSampler{};
    };

    /** Declares that a task's shaders look into the volumes ( Volume_Helpers.slang ). */
    auto ReadVolumes( FGTask &task, const FrameGraph &graph, FGPipelineStage stage ) -> FGTask &;
    /** The same at the stage where the task's kind usually reads. */
    auto ReadVolumes( FGTask &task, const FrameGraph &graph ) -> FGTask &;

    /** The scene's participating media on the GPU Device, for raster and path tracing alike. */
    class VolumeModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Fog" };

        VolumeModule();

        /** Moves the world's smoke on; the first view of a frame does it for all. */
        auto PrepareWorldGraph( const scene::World *scene, core::u64 frame ) -> void;
        auto ExecuteWorldGraph( core::u64 frame ) -> void;

        auto RegisterUpload( FrameGraph &graph ) -> void;

        /** Returns true if density, shape or wind changed, which invalidates path accumulation. */
        auto Prepare( const ViewFrame &frame ) -> bool;

        /** Whether that was more than smoke that moved. */
        MKT_NODISCARD auto HasFogChanged() const -> bool {
            return mHasFogChanged;
        }

        /** Whether any volume that casts shadows has to be marched, because its density has no closed form. */
        MKT_NODISCARD auto HasSampledShadowCasters() const -> bool {
            return mHasSampledShadowCasters;
        }

        /** A number for which volumes there are, whatever they look like. */
        MKT_NODISCARD auto GetVolumeSet() const -> core::u64 {
            return mVolumeSet;
        }

        MKT_NODISCARD auto GetCount() const -> core::u32 {
            return mCount;
        }

        MKT_NODISCARD auto GetSmokeCount() const -> core::u32 {
            return mSmokeCount;
        }

        MKT_NODISCARD auto GetData() const -> const eastl::vector<core::ubyte> &;

    private:
        /** The buffer can be another one in every frame. */
        auto AddSmokeAddress( core::u64 address ) -> void;

        MKT_NODISCARD auto NeedsUpload() const -> bool;

    private:
        eastl::vector<core::ubyte> mData{};
        eastl::vector<VolumeRecord> mWeatherRecords{};
        eastl::vector<VolumeRecord> mSmokeRecords{};

        eastl::shared_ptr<FGSharedBufferStorage> mNoSmoke{};
        SmokeWorld *mSmoke{};

        eastl::vector<material::VolumeMaterialHandle> mMaterials{};
        MaterialGraphPayload mGraphPayload{};
        eastl::vector<material::MaterialGraphBinding> mResolvedGraphBindings{};

        eastl::vector<core::u32> mGridOffsets{};
        eastl::vector<core::uint4> mMajorantLayouts{};

        core::u64 mPayloadHash{};
        core::u64 mHash{};
        core::u64 mVolumeSet{};
        core::u64 mFogHash{};
        core::u64 mSmokeAddress{};
        core::u32 mCount{};
        core::u32 mSmokeCount{};

        bool mUploadDirty{ true };
        bool mPayloadDirty{ true };
        bool mHasSampledShadowCasters{};
        bool mHasFogChanged{};
    };

    // =================================================
    // Haze and fog
    // =================================================

    /** How fine the fog's grid is and how far it reaches; more shows sharper light shafts and costs time and memory. */
    enum class FogQuality : core::u8 {
        eLow,
        eMedium,
        eHigh,
        eEpic,
    };

    /** What lies between the camera and things, for everyone who asks ( base/AirLight.slang ). */
    struct AirFrame {
        core::uint4 mGrid{};  /**< cells across, down and in depth; how many of those lie in the near part */
        core::float4 mRange{}; /**< where the near part ends, and the whole grid, in metres */

        core::u64 mAtmosphere{}; /**< 0 without haze */
        core::u32 mHazeRadiance{};
        core::u32 mHazeTransmittance{};
        core::u32 mHazeSampler{};

        core::u32 mFogRadiance{};
        core::u32 mFogTransmittance{};
        core::u32 mSampler{};
        core::u32 mHasFog{};
        core::u32 mShafts{};
        core::u32 mSmoke{};
        core::u32 mSmokeRange{};
    };

    /** The fog's own passes also need the last frame, to find what a cell held then ( Fog_Common.slang ). */
    struct FogFrame {
        AirFrame mAir{};

        core::float4x4 mPreviousViewProjection{ 1.0f };
        core::float4 mPreviousCamera{};  /**< w: 1 for orthographic cameras */
        core::float4 mPreviousForward{}; /**< w: where its grid ended */

        core::f32 mHistoryWeight{};
        core::u32 mFrameIndex{};
        core::u32 mAnimatesNoise{};
        core::u32 mPadding{};
    };

    inline constexpr core::usize kFogShadowCascades{ 3 };

    /** The boxes along the sunlight that hold how much fog and smoke stands in its way ( base/FogShadow.slang ). */
    struct FogShadowFrame {
        eastl::array<core::float4, kFogShadowCascades> mCascades{}; /**< xyz: centre; w: half width in metres */
        core::float4 mRight{};
        core::float4 mUp{};
        core::float4 mToSun{};

        core::u32 mOpticalDepth{};
        core::u32 mOutput{};
        core::u32 mSampler{};
        core::u32 mIsEnabled{};
    };

    /** The air in the graph. Handles of fog and of smoke are empty without them in the scene. */
    struct AirInfo {
        FGBufferHandle mFrame{};       /**< FogFrame; CameraData::mAir points at it */
        FGBufferHandle mShadowFrame{}; /**< FogShadowFrame; CameraData::mFogShadow points at it */
        FGTextureHandle mShadowDepth{};

        // The grid, and the last frame's.
        FGTextureHandle mLighting{};
        FGTextureHandle mExtinction{};
        FGTextureHandle mSun{}; /**< with sharp shafts */
        FGTextureHandle mLightingHistory{};
        FGTextureHandle mExtinctionHistory{};
        FGTextureHandle mSunHistory{};

        // Summed up along the view, haze included.
        FGTextureHandle mRadiance{};
        FGTextureHandle mTransmittance{};

        FGTextureHandle mShafts{};

        // Smoke at half resolution: what it sends to the camera and lets through, and where it stands.
        FGTextureHandle mSmoke{};
        FGTextureHandle mSmokeRange{};
        bool mIsDrawingSmoke{}; /**< while the pass that draws it is registered */

        FGTextureHandle mSceneCopy{};
        FGSamplerHandle mSampler{};
    };

    /** Declares that a task draws something behind the air ( GetAirLight ). */
    auto ReadAirLight( FGTask &task, const FrameGraph &graph ) -> FGTask &;

    /** The same for the passes that lay the air over the finished picture, which add the sharp shafts. */
    auto ReadLightShafts( FGTask &task, const FrameGraph &graph ) -> FGTask &;

    /** Declares that a task lights something through clouds, fog and smoke ( GetSunTransmittance, GetFogTransmittance ). */
    auto ReadAirShadow( FGTask &task, const FrameGraph &graph ) -> FGTask &;

    /** A frame's air. */
    struct AirInputs {
        const scene::World *mWorld{};
        const scene::Camera *mCamera{};
        const VolumeModule *mVolumes{};

        eastl::optional<core::float3> mToSun{};
        core::f32 mAmbientScale{};
        bool mHasHaze{};         /**< an atmosphere with aerial perspective */
        bool mIsAtmosphere{};    /**< an atmosphere draws the sky, and with it the air */
        bool mAveragesFrames{};  /**< temporal anti-aliasing follows */
    };

    /**
     * The air between the camera and things: the atmosphere's haze, fog, smoke and rain in one result.
     *
     *   Fog_Shadow      marches the sun through uneven volumes, once for everything it lights
     *   Fog_Lighting    adds all volumes up in a grid along the view, and lights the sum
     *   Fog_Integration sums the cells up from the camera on, together with the haze
     *   Smoke_Render    marches through smoke, which is too fine for the grid, up to what is behind it
     *   Fog_Shafts      sharpens the sun's shafts from its shadow map
     *
     * Without fog only the haze is there. Whoever draws something asks GetAirLight.
     */
    class AirModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Fog" };

        AirModule( rhi::RenderResolution resolution, FogQuality quality );

        /** Forgets the last frame's fog ( the world's origin moved ). */
        auto ResetHistory() -> void;

        auto Prepare( const ViewFrame &frame, const AtmosphereModule &atmosphere, const VolumeModule &volumes ) -> void;

        /** The records. Before the camera, which hands them to every shader. */
        auto RegisterResources( FrameGraph &graph, bool hasFog, bool hasSmoke ) -> void;

        /** The sun's way through uneven volumes; before anything is lit. */
        auto RegisterShadow( FrameGraph &graph ) -> void;

        /** The fog's grid. Needs shadow maps, the haze and the light of the place. */
        auto RegisterGrid( FrameGraph &graph ) -> void;

        /** Smoke, once the depth of everything opaque is there. */
        auto RegisterSmoke( FrameGraph &graph ) -> void;

        /** Once the depth of everything opaque is there. */
        auto RegisterShafts( FrameGraph &graph ) -> void;

        /** Lays the air over the picture where no atmosphere does it. */
        auto RegisterComposite( FrameGraph &graph ) -> void;

        /** Fills every sample with the finished picture, for glass that is blended with all of them afterwards. */
        auto RegisterMultisample( FrameGraph &graph, rhi::Multisampling samples ) -> void;

    private:
        auto Upload( TransferContext &context, const core::Blackboard &blackboard ) -> void;
        auto UploadShadow( TransferContext &context, const AirInfo &info ) const -> void;

        auto RegisterLighting( FrameGraph &graph ) -> void;
        auto RegisterIntegration( FrameGraph &graph ) -> void;

        MKT_NODISCARD auto HasFog() const -> bool;
        MKT_NODISCARD auto HasSmoke() const -> bool;
        MKT_NODISCARD auto HasSharpShafts() const -> bool;
        MKT_NODISCARD auto NeedsShadow() const -> bool;

    private:
        rhi::RenderResolution mResolution{};
        FogQuality mQuality{};
        AirInputs mInputs{};
        FogFrame mFrame{};

        core::u64 mVolumeSet{}; /**< which volumes the last frame had */
        bool mIsHistoryValid{};
    };

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_AIR_MODULE_HH
