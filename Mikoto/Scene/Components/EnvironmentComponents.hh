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

#ifndef MIKOTO_SCENE_COMPONENTS_ENVIRONMENT_COMPONENTS_HH
#define MIKOTO_SCENE_COMPONENTS_ENVIRONMENT_COMPONENTS_HH

#include <array>
#include <string>

#include <EASTL/optional.h>
#include <EASTL/array.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/compatibility.hpp>
#include <glm/gtx/quaternion.hpp>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Material/Material.hh>
#include <Material/SurfaceMaterial.hh>
#include <Material/TerrainMaterial.hh>
#include <Material/VolumeMaterial.hh>

#include <Renderer/Core/TerrainGeneration.hh>
#include <Renderer/Terrain/TerrainLayers.hh>

#include <Scene/Wind.hh>

namespace mikoto::scene {
    class World;

    /** Where the clouds are. */
    enum class CloudShape : core::u32 { eSkyLayer,
        eBox,
        eSphere };
    /** Where the fog is. */
    enum class FogShape : core::u32 { eGlobal,
        eBox,
        eSphere };

    // Shapes delimit a medium without adding a visible/refractive surface.
    // Density and optical properties belong to the shared VolumeMaterial asset.
    /** Attach to any moving entity to displace raster-cloud density around it. */
    /**
     * Up to 64 active sphere/box/capsule masks displace raster cloud density and light
     * paths without editing the source grid. Moving/removing the mask restores density
     * and refreshes light/history. This is reversible displacement, not a persistent
     * convex-hull destruction trail.
     */
    class CloudInteractionComponent final {
    public:
        auto SetEnabled( bool enabled ) -> void;
        auto SetFeather( core::f32 feather ) -> void;
        auto SetStrength( core::f32 strength ) -> void;
        auto SetDimensions( const core::float3 &dimensions ) -> void;
        auto SetShape( renderer::CloudInteractionShape shape ) -> void;

        MKT_NODISCARD auto IsEnabled() const -> bool;
        MKT_NODISCARD auto GetFeather() const -> core::f32;
        MKT_NODISCARD auto GetStrength() const -> core::f32;
        MKT_NODISCARD auto GetDimensions() const -> const core::float3 &;
        MKT_NODISCARD auto GetShape() const -> renderer::CloudInteractionShape;

    private:
        renderer::CloudInteractionShape mShape{ renderer::CloudInteractionShape::eSphere };
        core::float3 mDimensions{ 10 };
        core::f32 mStrength{ 1 }, mFeather{ .2f };
        bool mEnabled{ true };
    };

    /** Clouds: a layer over the whole sky, or a volume. */
    class CloudComponent {
    public:
        CloudComponent();

        CloudComponent( const CloudComponent &other ) = default;
        CloudComponent( CloudComponent &&other ) = default;

        auto operator=( const CloudComponent &other ) -> CloudComponent & = default;
        auto operator=( CloudComponent &&other ) -> CloudComponent & = default;

        auto SetShape( CloudShape shape ) -> void;
        auto SetBottomAltitude( core::f32 altitude ) -> void;
        auto SetLayerThickness( core::f32 thickness ) -> void;
        auto SetDimensions( const core::float3 &dimensions ) -> void;

        auto SetHorizonRadius( core::f32 radius ) -> void;
        auto SetDensityMultiplier( core::f32 multiplier ) -> void;
        auto SetMaterial( material::VolumeMaterialHandle material ) -> void;

        auto SetWindSpeed( core::f32 speed ) -> void;
        auto SetWindDirection( const core::float2 &direction ) -> void;

        auto SetCastShadows( bool value ) -> void;
        auto SetReceiveShadows( bool value ) -> void;

        /** Clouds along a path: points relative to the entity, in metres. With two or more
         * points, density fades out beyond the path width from the polyline, measured across the
         * ground plane. An empty path leaves the cloud unmasked.
         */
        auto SetPath( const eastl::vector<core::float3> &points ) -> void;
        auto SetPathWidth( core::f32 width ) -> void;

        auto TriggerLightning( core::f64 time ) -> void;
        auto SetLightning( const renderer::CloudLightningSettings &settings ) -> void;

        MKT_NODISCARD auto GetLightning() const -> const renderer::CloudLightningSettings &;
        MKT_NODISCARD auto GetLightningState( core::f64 time, const core::float4x4 &world ) const -> renderer::CloudLightningState;

        MKT_NODISCARD auto GetShape() const -> CloudShape;
        MKT_NODISCARD auto IsShadowCaster() const -> bool;
        MKT_NODISCARD auto IsShadowReceiver() const -> bool;
        MKT_NODISCARD auto GetWindSpeed() const -> core::f32;
        MKT_NODISCARD auto GetPathWidth() const -> core::f32;
        MKT_NODISCARD auto GetHorizonRadius() const -> core::f32;
        MKT_NODISCARD auto GetBottomAltitude() const -> core::f32;
        MKT_NODISCARD auto GetLayerThickness() const -> core::f32;
        MKT_NODISCARD auto GetDensityMultiplier() const -> core::f32;
        MKT_NODISCARD auto GetDimensions() const -> const core::float3 &;
        MKT_NODISCARD auto GetWindDirection() const -> const core::float2 &;
        MKT_NODISCARD auto GetMaterial() const -> material::VolumeMaterialHandle;
        MKT_NODISCARD auto GetPath() const -> const eastl::vector<core::float3> &;

        ~CloudComponent() = default;

    private:
        CloudShape mShape{ CloudShape::eSkyLayer };

        // Size.
        core::f32 mBottomAltitude{ 1500.0f };
        core::f32 mLayerThickness{ 4000.0f };
        core::float3 mDimensions{ 1000.0f };
        core::f32 mHorizonRadius{ 100000.0f };

        material::VolumeMaterialHandle mMaterial{};
        core::f32 mDensityMultiplier{ 1.0f };

        // Wind.
        core::float2 mWindDirection{ 1.0f, 0.0f };
        core::f32 mWindSpeed{ 10.0f };

        bool mCastShadows{ true };
        bool mReceiveShadows{ true };

        eastl::vector<core::float3> mPath{};
        core::f32 mPathWidth{ 1500.0f };

        renderer::CloudLightningSettings mLightning{};
        core::f64 mLightningTriggerTime{ -1.0 };
    };

    /** Fog in a volume. */
    class FogComponent {
    public:
        FogComponent();

        FogComponent( const FogComponent &other ) = default;
        FogComponent( FogComponent &&other ) = default;

        auto operator=( const FogComponent &other ) -> FogComponent & = default;
        auto operator=( FogComponent &&other ) -> FogComponent & = default;

        auto SetShape( FogShape shape ) -> void;
        auto SetCastShadows( bool value ) -> void;
        auto SetReceiveShadows( bool value ) -> void;
        auto SetHorizonRadius( core::f32 radius ) -> void;
        auto SetDensityMultiplier( core::f32 multiplier ) -> void;
        auto SetDimensions( const core::float3 &dimensions ) -> void;
        auto SetMaterial( material::VolumeMaterialHandle material ) -> void;

        MKT_NODISCARD auto GetShape() const -> FogShape;
        MKT_NODISCARD auto IsShadowCaster() const -> bool;
        MKT_NODISCARD auto IsShadowReceiver() const -> bool;
        MKT_NODISCARD auto GetHorizonRadius() const -> core::f32;
        MKT_NODISCARD auto GetDensityMultiplier() const -> core::f32;
        MKT_NODISCARD auto GetDimensions() const -> const core::float3 &;
        MKT_NODISCARD auto GetMaterial() const -> material::VolumeMaterialHandle;

        ~FogComponent() = default;

    private:
        FogShape mShape{ FogShape::eGlobal };
        core::float3 mDimensions{ 100.0f };

        // A finite world-space sphere bounds
        // global haze and infinite-light connections.
        core::f32 mHorizonRadius{ 100000.0f };
        core::f32 mDensityMultiplier{ 1.0f };

        material::VolumeMaterialHandle mMaterial{};

        bool mCastShadows{ true };
        bool mReceiveShadows{ true };
    };

    /** What the water covers. */
    enum class WaterShape {
        ePlane,
        eCustom,
        eRiver, /**< along the actor's spline ( RiverComponent ) */
    };

    /** Optional spherical contact: radius is world metres, offset is actor-local. */
    struct WaterInteractorComponent {
        core::float3 mOffset{ 0.0f, .5f, 0.0f };
        core::f32 mRadius{ .75f };
        core::f32 mStrength{ 1.0f };
        core::f32 mFoamAmount{ .65f };
        bool mEnabled{ true };
    };

    /** Coastal appearance and homogeneous water medium; distances are metres. */
    struct WaterAppearanceSettings {
        bool mInfiniteOcean{};
        bool mAdaptiveGeometry{ true };
        /** Distance-based patches ( CDLOD ) instead of one grid; replaces the adaptive grid. */
        bool mQuadtreeGeometry{};
        core::f32 mGeometryFocusRadius{ 20.0f }; /**< World metres around the camera projection; the finest quadtree range. */

        // Reflection and refraction.
        bool mDepthBasedRefractionEnabled{ true };
        bool mScreenSpaceReflectionsEnabled{ true };
        bool mScreenSpaceRefractionEnabled{ true };
        core::f32 mScreenTraceDistance{ 100.0f };
        core::f32 mScreenTraceThickness{ .2f };

        bool mShoreFoamEnabled{ true };
        bool mUnderwaterScatteringEnabled{ true };
        bool mCausticsEnabled{ true };

        // Shore waves and foam.
        core::f32 mShoreFoamDepth{ 1.2f };
        core::f32 mShoreFoamAmount{ .65f };
        core::f32 mShoreWaveSpeed{ .45f };
        core::f32 mFoamLifetime{ 4.0f };
        core::f32 mFoamTextureTiling{ .2f }; /**< Cycles per world metre. */
        core::f32 mFoamTextureStrength{ 1.0f };
        core::f32 mFoamTextureContrast{ 1.0f };

        core::f32 mDetailNormalTiling{ .5f };
        core::f32 mDetailNormalStrength{ .3f };
        core::float2 mTextureScroll{ .05f, .025f }; /**< World metres per second. */

        core::f32 mFoamSpread{ .2f }; /**< Square metres per second. */
        core::f32 mFoamWaveAdvection{ .5f };

        // Ripples from objects.
        bool mInteractionsEnabled{ true };
        core::f32 mRippleSpeed{ 4.0f }; /**< Metres per second, bounded by the local solver's CFL step. */
        core::f32 mRippleDamping{ .8f }; /**< Inverse seconds. */

        bool mDistantReflectionFiltering{ true };

        // Colour under the surface.
        core::f32 mWaveDepth{ 5.0f };
        core::float3 mScattering{ .025f, .045f, .055f }; /**< Inverse metres. */
        core::f32 mAnisotropy{ .65f };
        core::f32 mMaximumDepth{ 100.0f };

        // Caustics.
        core::f32 mCausticsStrength{ .4f };
        core::f32 mCausticsScale{ .45f }; /**< Cycles per metre. */
        core::f32 mCausticsDepth{ 12.0f };
        /** Light gathered by the water's own waves instead of a pattern ( FFT water ). */
        bool mWaveCausticsEnabled{};

        core::f32 mCrestLight{}; /**< Sunlight shining through thin crests towards the viewer. */

        /** Metres from the water's edge over which its underwater look mixes with another water's. */
        core::f32 mUnderwaterBlend{ 4.0f };
    };

    /** What the surface shows instead of its shading. */
    enum class WaterDebugView : core::u32 {
        eNone,
        eHeight,
        eSlope,
        eFoam,
        eCascades,
        eCount
    };

    /** How is water rendered */
    class WaterRenderComponent : public core::RevisionTracked {
    public:
        explicit WaterRenderComponent();

        WaterRenderComponent( const WaterRenderComponent & ) = default;
        WaterRenderComponent( WaterRenderComponent && ) = default;

        auto operator=( const WaterRenderComponent & ) -> WaterRenderComponent & = default;
        auto operator=( WaterRenderComponent && ) -> WaterRenderComponent & = default;

        auto SetShape( WaterShape shape ) -> void;
        auto SetMaterial( material::MaterialHandle waterMaterial ) -> void;
        auto SetAppearance( const WaterAppearanceSettings &settings ) -> void;

        /** Streams an optional R-channel foam mask.
         * @param texture Image reference; an empty reference clears the mask.
         */
        auto SetFoamTexture( const asset::AssetRef<asset::Texture> &texture ) -> void;
        /** Streams optional tangent-space RGB normal detail.
         * @param texture Image reference; empty restores simulation-only normals.
         */
        auto SetDetailNormalTexture( const asset::AssetRef<asset::Texture> &texture ) -> void;

        auto SetFoamAmount( float amount ) -> void;

        auto SetPlaneResolution( core::float2 resolution ) -> void;
        auto SetPlaneDimensions( core::float2 dimensions ) -> void;

        auto SetShowGrid( bool show ) -> void;
        auto SetShowVertices( bool show ) -> void;
        auto SetDebugView( WaterDebugView view ) -> void;

        /** Shared tint for the grid and vertex debug overlays. */
        auto SetDebugPreviewColor( core::float3 color ) -> void;

        /** Reset appearance without changing the plane's dimensions or transform. */
        auto ApplyOceanPreset() -> void;

        MKT_NODISCARD auto GetMaterial() const -> core::Ref<material::SurfaceMaterial>;

        MKT_NODISCARD auto GetAppearance() const -> const WaterAppearanceSettings &;
        /** Retrieves the optional streamed foam mask.
         * @return Borrowed asset handle, empty when procedural foam is used.
         */
        MKT_NODISCARD auto GetFoamTexture() const -> const asset::AssetHandle<asset::Texture> &;
        /** Retrieves optional normal detail layered over simulated waves.
         * @return Borrowed asset handle, empty when no detail map is assigned.
         */
        MKT_NODISCARD auto GetDetailNormalTexture() const -> const asset::AssetHandle<asset::Texture> &;
        MKT_NODISCARD auto GetFoamAmount() const -> float;
        MKT_NODISCARD auto GetDebugPreviewColor() const -> core::float3;
        MKT_NODISCARD auto GetDebugView() const -> WaterDebugView;

        MKT_NODISCARD auto IsGridVisible() const -> bool;
        MKT_NODISCARD auto AreVerticesVisible() const -> bool;

        MKT_NODISCARD auto GetShape() const -> WaterShape;
        MKT_NODISCARD auto GetPlaneDimensions() const -> core::float2;
        MKT_NODISCARD auto GetPlaneResolution() const -> core::float2;

        ~WaterRenderComponent() = default;

    private:
        asset::AssetHandle<asset::Texture> mFoamTexture{};
        asset::AssetHandle<asset::Texture> mDetailNormalTexture{};
        WaterShape mShape{ WaterShape::ePlane };

        // Physical width/depth, independent of the number of grid cells.
        core::float2 mDimensions{ 100.0f, 100.0f };
        // Integral cell counts along X and Z.
        core::float2 mResolution{ 256, 256 };
        bool mShowGrid{ false };
        bool mShowVertices{ false };
        WaterDebugView mDebugView{ WaterDebugView::eNone };// Not saved.
        core::float3 mDebugPreviewColor{ 1.0f, 1.0f, 1.0f };
        float mFoamAmount{ 0.65f };
        WaterAppearanceSettings mAppearance{};

        // TODO: Add mesh asset handle for eCustom.
        material::MaterialHandle mWaterMaterial{};
    };

    /** How waves are made. */
    enum class WaterSimulationType : core::u32 {
        eSumOfSines,
        eGerstner,
        eFastFourierTransform,
    };

    /** Which measured sea the waves follow. TMA is for shallow water. */
    enum class WaterSpectrumType : core::u32 {
        ePhillips,
        eJonswap,
        eTma,
    };

    /** How the wind's waves fan out around its direction. */
    enum class WaterSpreading : core::u32 {
        eCosinePower,
        /** Long waves run in parallel, short ones in every direction ( Horvath 2015 ). */
        eDonelanBanner,
        eCount
    };

    struct SeaState;

    /** How the surface of a water moves: waves set by hand, or a simulated sea. */
    class WaterSimulationComponent {
    public:
        static constexpr core::usize kMaxWaves{ 64 };

        /** The sea: wind, wave height and the patches it is simulated on. */
        struct FftSettings {
            static constexpr core::f32 kMinPatchLength{ 8.0f };
            static constexpr core::f32 kMaxPatchLength{ 4096.0f };
            static constexpr core::f32 kMaxWindSpeed{ 50.0f };
            static constexpr core::f32 kMaxAmplitude{ 5.0f };
            static constexpr core::f32 kMaxChoppiness{ 2.0f };

            // The patch and the wind over it.
            core::f32 mPatchLength{ 128.0f };
            core::f32 mWindSpeed{ 12.0f };
            core::f32 mWindDirection{ 0.0f }; /**< Degrees from local +X toward +Z. */

            core::f32 mAmplitude{ 1.0f };
            core::f32 mChoppiness{ 1.0f };
            core::u32 mSeed{ 1 };

            // Spectrum.
            WaterSpectrumType mSpectrum{ WaterSpectrumType::eJonswap };
            core::u32 mCascadeCount{ 3 };
            core::f32 mWindFetch{ 100000.0f }; /**< Metres travelled by the wind over water. */
            core::f32 mPeakEnhancement{ 3.3f };
            core::f32 mDirectionalSpread{ 8.0f }; /**< Cosine-power concentration; higher is narrower. */

            core::f32 mWaterDepth{ 100.0f }; /**< Representative depth for TMA, not a local bathymetry solver. */

            // Swell from far away.
            core::f32 mSwellHeight{ .75f }; /**< Significant wave height, before the amplitude multiplier. */
            core::f32 mSwellPeriod{ 10.0f }; /**< Seconds. */
            core::f32 mSwellDirection{ 30.0f };

            WaterSpreading mSpreading{ WaterSpreading::eCosinePower };
            core::f32 mSwellElongation{}; /**< 0 to 1: longer crests, as swell has ( Donelan-Banner only ). */

            /**
             * Foam that lasts: it grows where crests fold and fades over time. No growth: only the
             * crests folding right now are white.
             */
            core::f32 mFoamThreshold{ .8f }; /**< Folding starts where the surface is squeezed to this share. */
            core::f32 mFoamGrowth{};        /**< Per second. */
            core::f32 mFoamDecay{ .3f };    /**< Per second. */

            core::f32 mSpray{ 1.0f }; /**< Multiplies what particle effects throw off this water's crests. */

            /** Wind speed and direction follow the world's prevailing wind at the water instead. */
            bool mUseWorldWind{};

            auto operator==( const FftSettings & ) const -> bool = default;
        };

        /** One wave set by hand. Lengths are in meters. */
        struct WaterWave {
            core::float2 mDirection{ 1.0f, 0.0f };

            float mAmplitude{ 0.5f };
            float mWavelength{ 10.0f };
            float mSpeed{ 1.0f };
            float mPhaseOffset{ 0.0f };
        };

        /** A change to other settings under way: what is seen is mShare of the way there. */
        struct Blend {
            FftSettings mTarget{};
            core::f32 mSeconds{};
            core::f32 mElapsed{};

            MKT_NODISCARD auto GetShare() const -> core::f32;
        };

    public:
        explicit WaterSimulationComponent();

        WaterSimulationComponent( const WaterSimulationComponent & ) = default;
        WaterSimulationComponent( WaterSimulationComponent && ) = default;

        auto operator=( const WaterSimulationComponent & ) -> WaterSimulationComponent & = default;
        auto operator=( WaterSimulationComponent && ) -> WaterSimulationComponent & = default;

        auto ClearWaves() -> void;
        auto ApplyOceanPreset() -> void;
        auto RemoveWave( core::usize index ) -> bool;
        auto SetTimeScale( float timeScale ) -> void;
        auto SetSteepness( float steepness ) -> void;
        auto AddWave( const WaterWave &wave ) -> void;
        auto SetType( WaterSimulationType type ) -> void;
        auto SetWaves( eastl::vector<WaterWave> waves ) -> void;
        auto SetFftSettings( const FftSettings &settings ) -> void;

        /** Changes to a sea state at once. Its directions are kept relative to the wind here. */
        auto SetSeaState( const SeaState &state ) -> void;
        /** Changes to a sea state over some seconds, without a break in the waves. */
        auto BlendTo( const SeaState &state, core::f32 seconds ) -> void;

        /** Scene update advances time once, independently of camera/render count. */
        auto Update( core::f32 timeStep ) -> void;
        auto ResetTime() -> void;

        MKT_NODISCARD auto GetTime() const -> core::f64;
        MKT_NODISCARD auto GetTimeScale() const -> float;
        MKT_NODISCARD auto GetSteepness() const -> float;
        MKT_NODISCARD auto GetWaveCount() const -> core::usize;
        MKT_NODISCARD auto GetType() const -> WaterSimulationType;
        MKT_NODISCARD auto GetFftSettings() const -> const FftSettings &;
        /** The settings as they are seen now, a blend included. */
        MKT_NODISCARD auto GetCurrentSettings() const -> FftSettings;
        MKT_NODISCARD auto GetBlend() const -> const eastl::optional<Blend> &;
        /** About how far the highest waves reach over still water, in metres. */
        MKT_NODISCARD auto GetWaveHeight() const -> core::f32;
        MKT_NODISCARD auto GetWaves() const -> const eastl::vector<WaterWave> &;

    private:
        // [Internal constants]
        static constexpr WaterSimulationType kDefaultType{ WaterSimulationType::eFastFourierTransform };

    private:
        // [Internal usage]
        MKT_NODISCARD static auto ClampSettings( const FftSettings &settings ) -> FftSettings;

    private:
        core::f32 mTimeScale{ 1.0f };
        core::f32 mSteepness{ 0.5f };
        core::f64 mTime{};

        eastl::vector<WaterWave> mWaves{};
        FftSettings mFftSettings{};
        eastl::optional<Blend> mBlend{};
        WaterSimulationType mType{ kDefaultType };
    };

    /** The brushes there are. */
    enum class LandscapeBrushType {
        eDefault,
    };

    /** A terrain's size, resolution and place. */
    class LandscapeComponent : public core::RevisionTracked {
    public:
        explicit LandscapeComponent() = default;

        LandscapeComponent( const LandscapeComponent &other ) = default;
        LandscapeComponent( LandscapeComponent &&other ) = default;

        auto operator=( const LandscapeComponent &other ) -> LandscapeComponent & = default;
        auto operator=( LandscapeComponent &&other ) -> LandscapeComponent & = default;

        auto SetOrigin( core::float2 origin ) -> void;
        auto SetHeightScale( core::f32 scale ) -> void;

        auto SetLowColor( core::float3 color ) -> void;
        auto SetHighColor( core::float3 color ) -> void;
        auto SetMiddleColor( core::float3 color ) -> void;

        auto SetTerrainSection( core::u32 quads ) -> void;

        auto SetVertexSpacing( core::f32 spacing ) -> void;
        auto SetBaseElevation( core::f32 elevation ) -> void;
        auto SetSectionsPerComponent( core::u32 sections ) -> void;
        auto SetComponentCount( core::u32 x, core::u32 y ) -> void;

        auto SetGeneratedNoise( const renderer::TerrainNoiseSettings &settings ) -> void;

        auto SetShowGrid( bool show ) -> void;
        auto SetShowVertices( bool show ) -> void;

        auto ClearHeightmap() -> void;
        auto SetHeightmap( const asset::AssetRef<asset::Texture> &reference ) -> void;

        /** Sets the optional appearance graph; painted layers remain landscape data. */
        auto SetMaterial( core::Ref<material::TerrainMaterial> material ) -> void;

        auto SetSurfaceSettings( const renderer::TerrainSurfaceSettings &settings ) -> void;
        auto SetHeightPrecision( asset::HeightPrecision precision ) -> void;

        /** The terrain as sculpted and painted: what is drawn and stood on. */
        auto SetMaps( const renderer::TerrainMaps &maps ) -> void;

        /** Puts @p layers over the terrain as it is without layers; none folds them into it.
         * ComposeLayers then shows them. */
        auto SetEditLayers( eastl::vector<renderer::TerrainEditLayer> layers ) -> void;

        /** Applies the layers over the terrain below them. */
        auto ComposeLayers( const eastl::function<renderer::TerrainPath( core::u64 spline )> &getPath ) -> void;

        /** From a scene file: what is below the layers. */
        auto SetMapsBelowLayers( const renderer::TerrainMaps &maps ) -> void;

        MKT_NODISCARD auto GetMaterial() const -> core::Ref<material::TerrainMaterial>;

        MKT_NODISCARD auto GetSurfaceSettings() const -> const renderer::TerrainSurfaceSettings &;
        MKT_NODISCARD auto GetSculptedHeightmap() const -> asset::HeightmapHandle;
        MKT_NODISCARD auto GetPaintMap() const -> renderer::TerrainPaintMapHandle;
        MKT_NODISCARD auto GetHoleMap() const -> renderer::TerrainHoleMapHandle;

        MKT_NODISCARD auto GetMaps() const -> renderer::TerrainMaps;
        MKT_NODISCARD auto GetMapsBelowLayers() const -> const renderer::TerrainMaps &;
        MKT_NODISCARD auto GetEditLayers() const -> const eastl::vector<renderer::TerrainEditLayer> &;

        MKT_NODISCARD auto GetBrushType() const -> LandscapeBrushType;
        MKT_NODISCARD auto GetWorldDescription() const -> renderer::WorldDescription;

        MKT_NODISCARD auto GetHeightmapError() const -> const eastl::string &;
        MKT_NODISCARD auto GetHeightmapReference() const -> asset::AssetRef<asset::Texture>;
        MKT_NODISCARD auto GetHeightmap() const -> eastl::shared_ptr<const asset::Heightmap>;

        MKT_NODISCARD auto IsGridVisible() const -> bool;
        MKT_NODISCARD auto AreVerticesVisible() const -> bool;
        MKT_NODISCARD auto GetNoiseSettings() const -> renderer::TerrainNoiseSettings;
        MKT_NODISCARD auto GetNoiseGeneration() const -> eastl::shared_ptr<renderer::TerrainNoiseGeneration>;

    private:
        // [Internal usage]
        auto ApplyDescription( const renderer::WorldDescription &description ) -> void;

    private:
        renderer::WorldDescription mWorldDescription{};

        core::Ref<material::TerrainMaterial> mMaterial{};
        renderer::TerrainSurfaceSettings mSurface{};
        asset::HeightmapHandle mSculptedHeightmap{};
        renderer::TerrainPaintMapHandle mPaintMap{};
        renderer::TerrainHoleMapHandle mHoleMap{};

        // The layers, and the heights and paint they go over.
        eastl::vector<renderer::TerrainEditLayer> mEditLayers{};
        renderer::TerrainMaps mBelowLayers{};

        // Heightmap
        eastl::string mHeightMapError{};
        renderer::TerrainNoiseSettings mNoiseSettings{};
        asset::AssetRef<asset::Texture> mHeightMapRef{};

        LandscapeBrushType mBrushType{ LandscapeBrushType::eDefault };

        eastl::shared_ptr<const asset::Heightmap> mHeightMap{};
        eastl::shared_ptr<renderer::TerrainNoiseGeneration> mNoiseGeneration{};

        bool mShowGrid{};
        bool mShowVertices{};
    };

    /** Directional or bounded air velocity shared by cloth and procedural vegetation. */
    class WindAreaComponent final {
    public:
        explicit WindAreaComponent() = default;
        WindAreaComponent( const WindAreaComponent &other ) = default;
        WindAreaComponent( WindAreaComponent &&other ) = default;

        auto operator=( const WindAreaComponent &other ) -> WindAreaComponent & = default;
        auto operator=( WindAreaComponent &&other ) -> WindAreaComponent & = default;

        auto SetSeed( core::u32 seed ) -> void;
        auto SetEnabled( bool enabled ) -> void;
        auto SetShape( WindAreaShape shape ) -> void;
        auto SetFalloff( core::f32 falloff ) -> void;
        auto SetGustStrength( core::f32 strength ) -> void;
        auto SetTurbulence( core::f32 turbulence ) -> void;
        auto SetGustFrequency( core::f32 frequency ) -> void;
        auto SetGustWavelength( core::f32 wavelength ) -> void;
        auto SetVelocity( const core::float3 &velocity ) -> void;
        auto SetDimensions( const core::float3 &dimensions ) -> void;

        MKT_NODISCARD auto IsEnabled() const -> bool;
        MKT_NODISCARD auto GetSeed() const -> core::u32;
        MKT_NODISCARD auto GetFalloff() const -> core::f32;
        MKT_NODISCARD auto GetShape() const -> WindAreaShape;
        MKT_NODISCARD auto GetTurbulence() const -> core::f32;
        MKT_NODISCARD auto GetGustStrength() const -> core::f32;
        MKT_NODISCARD auto GetGustFrequency() const -> core::f32;
        MKT_NODISCARD auto GetGustWavelength() const -> core::f32;
        MKT_NODISCARD auto GetVelocity() const -> const core::float3 &;
        MKT_NODISCARD auto GetDimensions() const -> const core::float3 &;

        ~WindAreaComponent() = default;

    private:
        WindAreaShape mShape{ WindAreaShape::eBox };

        core::float3 mVelocity{ 5.0f, 0.0f, 0.0f };
        core::float3 mDimensions{ 30.0f, 10.0f, 30.0f };
        core::f32 mFalloff{ .25f };

        // Gusts.
        core::f32 mGustStrength{ .35f };
        core::f32 mGustFrequency{ .2f };
        core::f32 mGustWavelength{ 20.0f };

        core::f32 mTurbulence{ .7f };
        core::u32 mSeed{ 31 };

        bool mEnabled{ true };
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_ENVIRONMENT_COMPONENTS_HH
