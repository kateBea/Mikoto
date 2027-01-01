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

#include <cmath>

#include <EASTL/memory.h>
#include <EASTL/utility.h>

#include <glm/glm.hpp>

#include <Assets/AssetRegistryService.hh>
#include <Assets/ImageProcessing.hh>
#include <Assets/Utility.hh>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Types.hh>

#include <Logging/Logger.hh>

#include <Graphics/Core/RenderSystem.hh>
#include <Graphics/Modules/Landscape/TerrainEditing.hh>

#include <Scene/Components/SeaState.hh>
#include <Scene/Components/EnvironmentComponents.hh>
#include <Scene/Actor.hh>
#include <Scene/World.hh>

namespace mikoto::scene {

    using namespace mikoto::core;

    static auto SanitizeWaterWave( WaterSimulationComponent::WaterWave wave ) -> WaterSimulationComponent::WaterWave {
        if ( glm::length( wave.mDirection ) < 1e-6f ) {
            wave.mDirection = { 1.0f, 0.0f };
        }
        else {
            // Scale first so even very large finite inputs normalize safely.
            wave.mDirection /= glm::max( glm::abs( wave.mDirection.x ), glm::abs( wave.mDirection.y ) );
            wave.mDirection = glm::normalize( wave.mDirection );
        }

        wave.mAmplitude = glm::clamp( wave.mAmplitude, 0.0f, 100.0f );
        wave.mWavelength = glm::clamp( wave.mWavelength, 0.01f, 10000.0f );
        wave.mSpeed = glm::clamp( wave.mSpeed, -100.0f, 100.0f );
        wave.mPhaseOffset = std::remainder( wave.mPhaseOffset, glm::two_pi<float>() );
        return wave;
    }

    auto CloudInteractionComponent::SetShape( graphics::CloudInteractionShape shape ) -> void {
        if ( as<u32>( shape ) > as<u32>( graphics::CloudInteractionShape::eConvexHull ) ) {
            MKT_THROW_INVALID_ARGUMENT( "Unknown cloud interaction shape." );
        }
        mShape = shape;
    }

    auto CloudInteractionComponent::SetDimensions( const float3 &dimensions ) -> void {
        if ( glm::any( glm::lessThanEqual( dimensions, float3{} ) ) ) {
            MKT_THROW_INVALID_ARGUMENT( "Cloud interaction dimensions must be positive." );
        }
        mDimensions = glm::clamp( dimensions, float3{ .001f }, float3{ 100000 } );
    }

    auto CloudInteractionComponent::SetStrength( f32 strength ) -> void {
        mStrength = glm::clamp( strength, 0.0f, 1.0f );
    }

    auto CloudInteractionComponent::SetFeather( f32 feather ) -> void {
        mFeather = glm::clamp( feather, 0.0f, 1.0f );
    }

    auto CloudInteractionComponent::SetEnabled( bool enabled ) -> void {
        mEnabled = enabled;
    }

    auto CloudInteractionComponent::GetShape() const -> graphics::CloudInteractionShape {
        return mShape;
    }

    auto CloudInteractionComponent::GetDimensions() const -> const float3 & {
        return mDimensions;
    }

    auto CloudInteractionComponent::GetStrength() const -> f32 {
        return mStrength;
    }

    auto CloudInteractionComponent::GetFeather() const -> f32 {
        return mFeather;
    }

    auto CloudInteractionComponent::IsEnabled() const -> bool {
        return mEnabled;
    }

    CloudComponent::CloudComponent() : mMaterial{ material::VolumeMaterialHandle::New( "Cloud" ) } {
        material::VolumeSettings settings{};
        settings.mDensityModel = material::VolumeDensityModel::eProceduralCloud;
        settings.mScattering = float3{ 0.02f };
        settings.mAnisotropy = 0.65f;
        mMaterial->SetSettings( settings );
    }

    auto CloudComponent::SetLightning( const graphics::CloudLightningSettings &settings ) -> void {
        mLightning = settings;
        mLightning.mBoltLength = glm::clamp( settings.mBoltLength, 1.0f, 10000.0f );
        mLightning.mBoltWidth = glm::clamp( settings.mBoltWidth, .01f, 20.0f );
        mLightning.mBoltBranches = glm::min( settings.mBoltBranches, 8u );
        mLightning.mPosition = glm::clamp( settings.mPosition, float3{ -.5f }, float3{ .5f } );
        mLightning.mColor = glm::clamp( settings.mColor, float3{}, float3{ 100 } );
        mLightning.mIntensity = glm::clamp( settings.mIntensity, 0.0f, 100000.0f );
        mLightning.mRadius = glm::clamp( settings.mRadius, 1.0f, 100000.0f );
        mLightning.mDuration = glm::clamp( settings.mDuration, .05f, 2.0f );
        mLightning.mInterval = glm::clamp( settings.mInterval, mLightning.mDuration * 2, 300.0f );
    }

    auto CloudComponent::TriggerLightning( f64 time ) -> void {
        mLightningTriggerTime = time;
    }

    auto CloudComponent::GetLightning() const -> const graphics::CloudLightningSettings & {
        return mLightning;
    }

    auto CloudComponent::GetLightningState( f64 time, const float4x4 &transform ) const -> graphics::CloudLightningState {
        graphics::CloudLightningState result{};
        if ( !mLightning.mEnabled || time < 0 ) {
            return result;
        }
        const auto hash{ []( u32 value ) -> u32 {
            value ^= value >> 16;
            value *= 0x7feb352du;
            value ^= value >> 15;
            value *= 0x846ca68bu;
            return value ^ ( value >> 16 );
        } };
        const auto random{ [&]( u32 seed ) {
            return static_cast<f32>( hash( seed ) >> 8 ) / 16777216.0f;
        } };
        const auto envelope{ [&]( f64 age ) -> f32 {
            if ( age < 0 || age > mLightning.mDuration ) {
                return 0;
            }
            const f32 t{ static_cast<f32>( age / mLightning.mDuration ) };
            const auto pulse{ [t]( f32 center, f32 width ) {
                return glm::max( 1 - glm::abs( t - center ) / width, 0.0f );
            } };
            return glm::max( pulse( .08f, .12f ), glm::max( .55f * pulse( .42f, .10f ), .3f * pulse( .72f, .08f ) ) );
        } };
        f32 strength{ mLightningTriggerTime >= 0 ? envelope( time - mLightningTriggerTime ) : 0 };
        result.mBoltSeed = hash( mLightning.mSeed ^ static_cast<u32>( std::fmod( glm::max( mLightningTriggerTime, 0.0 ) * 1000, 4294967296.0 ) ) );
        float3 position{ mLightning.mPosition };
        if ( strength == 0 && mLightning.mAutomatic ) {
            const f64 cycle{ std::floor( time / mLightning.mInterval ) };
            const u32 seed{ mLightning.mSeed ^ static_cast<u32>( std::fmod( cycle, 4294967296.0 ) ) };
            const f64 strike{ cycle * mLightning.mInterval + mLightning.mInterval * ( .15 + random( seed ) * .6 ) };
            strength = envelope( time - strike );
            result.mBoltSeed = hash( seed );
            position += float3{ ( random( seed + 1 ) - .5f ) * .4f, ( random( seed + 2 ) - .5f ) * .2f,
                ( random( seed + 3 ) - .5f ) * .4f };
            if ( strength > 0 && mMaterial && !mMaterial->GetCloudGrid().empty() ) {
                // Pick an occupied authored formation so a random strike cannot
                // disappear into an empty part of a composed sky.
                const auto &voxels{ mMaterial->GetCloudGrid() };
                const auto size{ mMaterial->GetGridDimensions() };
                f32 best{};
                for ( u32 sample{}; sample < 64; ++sample ) {
                    const usize i{ hash( seed + sample * 71u ) % voxels.size() };
                    const f32 score{ voxels[i].mProfile * voxels[i].mDensityScale };
                    if ( score <= best ) {
                        continue;
                    }
                    best = score;
                    const uint3 cell{ i % size.x, ( i / size.x ) % size.y, i / ( size.x * size.y ) };
                    position = mLightning.mPosition + ( float3{ cell } + .5f ) / float3{ size } - .5f;
                }
            }
        }
        if ( strength <= 0 ) {
            return result;
        }
        auto world{ transform };
        auto dimensions{ mDimensions };
        if ( mShape == CloudShape::eSkyLayer ) {
            world = glm::translate( float4x4{ 1 }, float3{ transform[3].x, mBottomAltitude + mLayerThickness * .5f, transform[3].z } );
            dimensions = { mHorizonRadius * 2, mLayerThickness, mHorizonRadius * 2 };
        }
        const auto direction{ glm::length( mWindDirection ) > 0 ? glm::normalize( mWindDirection ) : float2{} };
        const float3 wind{ direction.x * mWindSpeed, 0, direction.y * mWindSpeed };
        const float3 point{ world * float4{ glm::clamp( position, float3{ -.45f }, float3{ .45f } ) * dimensions, 1 } };
        result.mPositionRadius = { point + wind * static_cast<f32>( time ), mLightning.mRadius };
        result.mColorIntensity = { mLightning.mColor, mLightning.mIntensity * strength };
        return result;
    }

    auto CloudComponent::GetShape() const -> CloudShape {
        return mShape;
    }

    auto CloudComponent::GetBottomAltitude() const -> f32 {
        return mBottomAltitude;
    }

    auto CloudComponent::GetLayerThickness() const -> f32 {
        return mLayerThickness;
    }

    auto CloudComponent::GetDimensions() const -> const float3 & {
        return mDimensions;
    }

    auto CloudComponent::GetHorizonRadius() const -> f32 {
        return mHorizonRadius;
    }

    auto CloudComponent::GetMaterial() const -> material::VolumeMaterialHandle {
        return mMaterial;
    }

    auto CloudComponent::GetDensityMultiplier() const -> f32 {
        return mDensityMultiplier;
    }

    auto CloudComponent::GetWindDirection() const -> const float2 & {
        return mWindDirection;
    }

    auto CloudComponent::GetWindSpeed() const -> f32 {
        return mWindSpeed;
    }

    auto CloudComponent::IsShadowCaster() const -> bool {
        return mCastShadows;
    }

    auto CloudComponent::IsShadowReceiver() const -> bool {
        return mReceiveShadows;
    }

    auto CloudComponent::SetShape( CloudShape shape ) -> void {
        mShape = shape;
    }

    auto CloudComponent::SetBottomAltitude( f32 altitude ) -> void {
        mBottomAltitude = altitude;
    }

    auto CloudComponent::SetLayerThickness( f32 thickness ) -> void {
        mLayerThickness = thickness;
    }

    auto CloudComponent::SetDimensions( const float3 &dimensions ) -> void {
        mDimensions = dimensions;
    }

    auto CloudComponent::SetHorizonRadius( f32 radius ) -> void {
        mHorizonRadius = radius;
    }

    auto CloudComponent::SetMaterial( material::VolumeMaterialHandle material ) -> void {
        mMaterial = eastl::move( material );
    }

    auto CloudComponent::SetDensityMultiplier( f32 multiplier ) -> void {
        mDensityMultiplier = multiplier;
    }

    auto CloudComponent::SetWindDirection( const float2 &direction ) -> void {
        mWindDirection = direction;
    }

    auto CloudComponent::SetWindSpeed( f32 speed ) -> void {
        mWindSpeed = speed;
    }

    auto CloudComponent::SetPath( const eastl::vector<float3> &points ) -> void {
        if ( points.size() > graphics::kMaxCloudPathPoints ) {
            MKT_THROW_INVALID_ARGUMENT( "A cloud path has at most 32 points." );
        }

        mPath = points;
    }

    auto CloudComponent::SetPathWidth( f32 width ) -> void {
        mPathWidth = glm::max( width, 0.0f );
    }

    auto CloudComponent::GetPath() const -> const eastl::vector<float3> & {
        return mPath;
    }

    auto CloudComponent::GetPathWidth() const -> f32 {
        return mPathWidth;
    }

    auto CloudComponent::SetCastShadows( bool value ) -> void {
        mCastShadows = value;
    }

    auto CloudComponent::SetReceiveShadows( bool value ) -> void {
        mReceiveShadows = value;
    }

    FogComponent::FogComponent() : mMaterial{ material::VolumeMaterialHandle::New( "Fog" ) } {
        material::VolumeSettings settings{};
        settings.mDensityModel = material::VolumeDensityModel::eExponentialHeight;
        settings.mScattering = float3{ 0.01f };
        mMaterial->SetSettings( settings );
    }

    auto FogComponent::GetShape() const -> FogShape {
        return mShape;
    }

    auto FogComponent::GetDimensions() const -> const float3 & {
        return mDimensions;
    }

    auto FogComponent::GetHorizonRadius() const -> f32 {
        return mHorizonRadius;
    }

    auto FogComponent::GetMaterial() const -> material::VolumeMaterialHandle {
        return mMaterial;
    }

    auto FogComponent::GetDensityMultiplier() const -> f32 {
        return mDensityMultiplier;
    }

    auto FogComponent::IsShadowCaster() const -> bool {
        return mCastShadows;
    }

    auto FogComponent::IsShadowReceiver() const -> bool {
        return mReceiveShadows;
    }

    auto FogComponent::SetShape( FogShape shape ) -> void {
        mShape = shape;
    }

    auto FogComponent::SetDimensions( const float3 &dimensions ) -> void {
        mDimensions = dimensions;
    }

    auto FogComponent::SetHorizonRadius( f32 radius ) -> void {
        mHorizonRadius = radius;
    }

    auto FogComponent::SetMaterial( material::VolumeMaterialHandle material ) -> void {
        mMaterial = eastl::move( material );
    }

    auto FogComponent::SetDensityMultiplier( f32 multiplier ) -> void {
        mDensityMultiplier = multiplier;
    }

    auto FogComponent::SetCastShadows( bool value ) -> void {
        mCastShadows = value;
    }

    auto FogComponent::SetReceiveShadows( bool value ) -> void {
        mReceiveShadows = value;
    }

    WaterRenderComponent::WaterRenderComponent() {
        ApplyOceanPreset();
    }

    auto WaterRenderComponent::ApplyOceanPreset() -> void {
        // Replace this component's material so applying a preset does not edit
        // an asset shared by another water surface or a glass mesh.
        mWaterMaterial = core::Ref<material::SurfaceMaterial>::New( "Water" );
        auto water{ GetMaterial() };
        // Absorption supplies the water tint: the transmission colour is reached at its depth in metres,
        // so the surface itself stays neutral.
        static constexpr f32 kWaterIor{ 1.333f };
        static constexpr f32 kWaterRoughness{ 0.24f };
        static constexpr f32 kWaterTintDepth{ 10.0f };
        static constexpr float3 kWaterTint{ 0.12f, 0.55f, 0.68f };

        auto parameters{ water->GetOpenPbr() };
        parameters.mBase.mColor = float3{ 1.0f };
        parameters.mBase.mMetalness = 0.0f;
        parameters.mSpecular.mRoughness = kWaterRoughness;
        parameters.mSpecular.mIor = kWaterIor;
        parameters.mTransmission.mWeight = 1.0f;
        parameters.mTransmission.mColor = kWaterTint;
        parameters.mTransmission.mDepth = kWaterTintDepth;
        water->SetOpenPbr( parameters );
        water->SetDoubleSided( true );
        mShowGrid = false;
        mShowVertices = false;
        SetDebugPreviewColor( { 1.0f, 1.0f, 1.0f } );
        mFoamAmount = 0.65f;
        SetPlaneResolution( glm::max( mResolution, core::float2{ 256.0f } ) );
    }

    auto WaterRenderComponent::SetFoamTexture( const asset::AssetRef<asset::Texture> &texture ) -> void {
        if ( mFoamTexture.GetRef().GetPath() == texture.GetPath() &&
            ( texture.GetPath().IsEmpty() || mFoamTexture.GetState() != asset::AssetState::eUnloaded ) ) {
            return;
        }
        mFoamTexture = texture.GetPath().IsEmpty() ? asset::AssetHandle<asset::Texture>{} :
            asset::AssetRegistryService::Get()->Load<asset::Texture>( asset::TextureLoadDescription{ .mPath = texture.GetPath(), .mKind = asset::TextureKind::eMask } );
        BumpRevision();
    }

    auto WaterRenderComponent::SetDetailNormalTexture( const asset::AssetRef<asset::Texture> &texture ) -> void {
        if ( mDetailNormalTexture.GetRef().GetPath() == texture.GetPath() &&
            ( texture.GetPath().IsEmpty() || mDetailNormalTexture.GetState() != asset::AssetState::eUnloaded ) ) {
            return;
        }
        mDetailNormalTexture = texture.GetPath().IsEmpty() ? asset::AssetHandle<asset::Texture>{} :
            asset::AssetRegistryService::Get()->Load<asset::Texture>( asset::TextureLoadDescription{ .mPath = texture.GetPath(), .mKind = asset::TextureKind::eNormal } );
        BumpRevision();
    }

    auto WaterRenderComponent::GetFoamTexture() const -> const asset::AssetHandle<asset::Texture> & {
        return mFoamTexture;
    }

    auto WaterRenderComponent::GetDetailNormalTexture() const -> const asset::AssetHandle<asset::Texture> & {
        return mDetailNormalTexture;
    }

    auto WaterRenderComponent::SetAppearance( const WaterAppearanceSettings &settings ) -> void {
        mAppearance = settings;
        BumpRevision();
    }

    auto WaterRenderComponent::GetAppearance() const -> const WaterAppearanceSettings & {
        return mAppearance;
    }

    auto WaterRenderComponent::SetFoamAmount( float amount ) -> void {
        mFoamAmount = glm::clamp( amount, 0.0f, 1.0f );
    }

    auto WaterRenderComponent::GetFoamAmount() const -> float {
        return mFoamAmount;
    }

    auto WaterRenderComponent::GetMaterial() const -> core::Ref<material::SurfaceMaterial> {
        return mWaterMaterial.As<material::SurfaceMaterial>();
    }

    auto WaterRenderComponent::SetShape( WaterShape shape ) -> void {
        if ( mShape != shape ) {
            mShape = shape;
            BumpRevision();
        }
    }

    auto WaterRenderComponent::SetMaterial( material::MaterialHandle waterMaterial ) -> void {
        // Water is any transmissive surface material, like glass.
        if ( auto *surface{ dynamic_cast<material::SurfaceMaterial *>( waterMaterial.GetPtr() ) };
            !surface || surface->GetOpenPbr().mTransmission.mWeight <= 0.0f ) {
            return;
        }

        mWaterMaterial = waterMaterial;
    }

    auto WaterRenderComponent::GetShape() const -> WaterShape {
        return mShape;
    }

    auto WaterRenderComponent::GetPlaneResolution() const -> core::float2 {
        return mResolution;
    }

    auto WaterRenderComponent::SetPlaneResolution( core::float2 resolution ) -> void {
        resolution = glm::round( glm::clamp( resolution, core::float2{ 1 }, core::float2{ 1024 } ) );

        if ( mResolution != resolution ) {
            mResolution = resolution;
            BumpRevision();
        }
    }

    auto WaterRenderComponent::GetPlaneDimensions() const -> core::float2 {
        return mDimensions;
    }

    auto WaterRenderComponent::SetPlaneDimensions( core::float2 size ) -> void {
        size = glm::clamp( size, core::float2{ .01f }, core::float2{ 100000.f } );

        if ( mDimensions != size ) {
            mDimensions = size;
            BumpRevision();
        }
    }

    auto WaterRenderComponent::SetShowGrid( bool show ) -> void {
        mShowGrid = show;
    }

    auto WaterRenderComponent::SetShowVertices( bool show ) -> void {
        mShowVertices = show;
    }

    auto WaterRenderComponent::SetDebugPreviewColor( core::float3 color ) -> void {
        color = glm::clamp( color, core::float3{ 0.0f }, core::float3{ 1.0f } );

        if ( mDebugPreviewColor != color ) {
            mDebugPreviewColor = color;
            BumpRevision();
        }
    }

    auto WaterRenderComponent::GetDebugPreviewColor() const -> core::float3 {
        return mDebugPreviewColor;
    }

    auto WaterRenderComponent::SetDebugView( const WaterDebugView view ) -> void {
        mDebugView = view;
        BumpRevision();
    }

    auto WaterRenderComponent::GetDebugView() const -> WaterDebugView {
        return mDebugView;
    }

    auto WaterRenderComponent::IsGridVisible() const -> bool {
        return mShowGrid;
    }

    auto WaterRenderComponent::AreVerticesVisible() const -> bool {
        return mShowVertices;
    }

    WaterSimulationComponent::WaterSimulationComponent() {
        ApplyOceanPreset();
    }

    auto WaterSimulationComponent::ApplyOceanPreset() -> void {
        mType = kDefaultType;
        mFftSettings = FftSettings{};
        mTimeScale = 1.0f;
        ResetTime();

        // Seed the analytic modes for when the user switches away from FFT.
        mSteepness = 0.85f;
        // Wind-aligned swells with smaller crossing waves. Deep-water phase
        // speeds use sqrt(g * wavelength / 2*pi), assuming one local unit = 1 m.
        SetWaves( { { { 1.0f, 0.2f }, 0.85f, 28.0f, 6.61f, 0.0f },
            { { 0.9f, 0.4f }, 0.48f, 17.0f, 5.15f, 1.4f },
            { { 0.8f, -0.3f }, 0.26f, 10.0f, 3.95f, 2.8f },
            { { 0.7f, 0.7f }, 0.14f, 6.2f, 3.11f, 0.7f },
            { { -0.3f, 0.95f }, 0.075f, 4.1f, 2.53f, 2.1f },
            { { 1.0f, -0.5f }, 0.04f, 2.8f, 2.09f, 4.3f } } );
    }

    auto WaterSimulationComponent::SetType( WaterSimulationType type ) -> void {
        mType = type;
    }

    auto WaterSimulationComponent::SetWaves( eastl::vector<WaterWave> waves ) -> void {
        if ( waves.size() > kMaxWaves ) {
            waves.resize( kMaxWaves );
        }

        for ( auto &wave: waves ) {
            wave = SanitizeWaterWave( wave );
        }

        mWaves = eastl::move( waves );
    }

    auto WaterSimulationComponent::AddWave( const WaterWave &wave ) -> void {
        if ( mWaves.size() < kMaxWaves ) {
            mWaves.push_back( SanitizeWaterWave( wave ) );
        }
    }

    auto WaterSimulationComponent::RemoveWave( core::usize index ) -> bool {
        if ( index >= mWaves.size() ) {
            return false;
        }

        mWaves.erase( mWaves.begin() + index );
        return true;
    }

    auto WaterSimulationComponent::ClearWaves() -> void {
        mWaves.clear();
    }

    auto WaterSimulationComponent::SetTimeScale( float timeScale ) -> void {
        mTimeScale = glm::clamp( timeScale, 0.0f, 10.0f );
    }

    auto WaterSimulationComponent::SetSteepness( float steepness ) -> void {
        mSteepness = glm::clamp( steepness, 0.0f, 0.95f );
    }

    auto WaterSimulationComponent::ClampSettings( const FftSettings &settings ) -> FftSettings {
        constexpr FftSettings defaults{};
        auto result{ settings };
        result.mPatchLength = glm::clamp( settings.mPatchLength, FftSettings::kMinPatchLength, FftSettings::kMaxPatchLength );
        result.mWindSpeed = glm::clamp( settings.mWindSpeed, 0.0f, FftSettings::kMaxWindSpeed );
        result.mWindDirection = std::remainder( settings.mWindDirection, 360.0f );
        result.mAmplitude = glm::clamp( settings.mAmplitude, 0.0f, FftSettings::kMaxAmplitude );
        result.mChoppiness = glm::clamp( settings.mChoppiness, 0.0f, FftSettings::kMaxChoppiness );
        result.mSpectrum = settings.mSpectrum <= WaterSpectrumType::eTma ? settings.mSpectrum : defaults.mSpectrum;
        result.mCascadeCount = glm::clamp( settings.mCascadeCount, 1u, 3u );
        result.mWindFetch = glm::clamp( settings.mWindFetch, 100.0f, 1000000.0f );
        result.mPeakEnhancement = glm::clamp( settings.mPeakEnhancement, 1.0f, 7.0f );
        result.mDirectionalSpread = glm::clamp( settings.mDirectionalSpread, 1.0f, 64.0f );
        result.mWaterDepth = glm::clamp( settings.mWaterDepth, .5f, 10000.0f );
        result.mSwellHeight = glm::clamp( settings.mSwellHeight, 0.0f, 10.0f );
        result.mSwellPeriod = glm::clamp( settings.mSwellPeriod, 1.0f, 30.0f );
        result.mSwellDirection = std::remainder( settings.mSwellDirection, 360.0f );
        result.mSpreading = settings.mSpreading < WaterSpreading::eCount ? settings.mSpreading : defaults.mSpreading;
        result.mSwellElongation = glm::clamp( settings.mSwellElongation, 0.0f, 1.0f );
        result.mFoamThreshold = glm::clamp( settings.mFoamThreshold, 0.0f, 1.0f );
        result.mFoamGrowth = glm::clamp( settings.mFoamGrowth, 0.0f, 20.0f );
        result.mFoamDecay = glm::clamp( settings.mFoamDecay, .01f, 10.0f );
        result.mSpray = glm::clamp( settings.mSpray, 0.0f, 10.0f );
        return result;
    }

    auto WaterSimulationComponent::SetFftSettings( const FftSettings &settings ) -> void {
        mFftSettings = ClampSettings( settings );
        mBlend.reset();
    }

    auto WaterSimulationComponent::SetSeaState( const SeaState &state ) -> void {
        SetFftSettings( state.Apply( GetCurrentSettings() ) );
    }

    auto WaterSimulationComponent::BlendTo( const SeaState &state, const f32 seconds ) -> void {
        if ( seconds <= 0.0f ) {
            SetSeaState( state );
            return;
        }

        // A blend that starts during another one goes on from what is seen.
        SetFftSettings( GetCurrentSettings() );
        mBlend = Blend{ .mTarget = ClampSettings( state.Apply( mFftSettings ) ), .mSeconds = seconds };
    }

    auto WaterSimulationComponent::Blend::GetShare() const -> f32 {
        return glm::clamp( mElapsed / mSeconds, 0.0f, 1.0f );
    }

    auto WaterSimulationComponent::GetBlend() const -> const eastl::optional<Blend> & {
        return mBlend;
    }

    // Fetch-limited growth of the significant height, up to a fully developed sea:
    //   Hs = min( .0016 sqrt( g F / U^2 ), .24 ) U^2 / g
    // ( Hasselmann et al. 1973; Pierson and Moskowitz 1964 ). Single crests reach about as high over the
    // rest level as the significant height is from crest to trough.
    auto WaterSimulationComponent::GetWaveHeight() const -> f32 {
        static constexpr f32 kGravity{ 9.81f };
        static constexpr f32 kGrowth{ .0016f };
        static constexpr f32 kFullyDeveloped{ .24f };

        if ( mType != WaterSimulationType::eFastFourierTransform ) {
            f32 height{};

            for ( const auto &wave: mWaves ) {
                height += wave.mAmplitude;
            }

            return height;
        }

        const auto settings{ GetCurrentSettings() };
        const f32 squared{ settings.mWindSpeed * settings.mWindSpeed };
        const f32 share{ glm::min( kGrowth * glm::sqrt( kGravity * settings.mWindFetch / glm::max( squared, .01f ) ), kFullyDeveloped ) };
        const f32 swell{ settings.mSpectrum == WaterSpectrumType::ePhillips ? 0.0f : settings.mSwellHeight };
        return settings.mAmplitude * glm::length( float2{ share * squared / kGravity, swell } );
    }

    auto WaterSimulationComponent::GetCurrentSettings() const -> FftSettings {
        if ( !mBlend ) {
            return mFftSettings;
        }

        const auto &target{ mBlend->mTarget };
        const f32 share{ mBlend->GetShare() };
        const auto mix{ [&]( f32 FftSettings::*value ) {
            return glm::mix( mFftSettings.*value, target.*value, share );
        } };

        // What a sea state doesn't hold is the same on both sides.
        auto settings{ target };

        for ( const auto value: { &FftSettings::mWindSpeed, &FftSettings::mAmplitude, &FftSettings::mChoppiness, &FftSettings::mWindFetch,
                  &FftSettings::mSwellHeight, &FftSettings::mSwellPeriod, &FftSettings::mSwellElongation, &FftSettings::mFoamThreshold,
                  &FftSettings::mFoamGrowth, &FftSettings::mFoamDecay, &FftSettings::mSpray } ) {
            settings.*value = mix( value );
        }

        settings.mSwellDirection = mFftSettings.mSwellDirection + std::remainder( target.mSwellDirection - mFftSettings.mSwellDirection, 360.0f ) * share;
        return settings;
    }

    auto WaterSimulationComponent::GetFftSettings() const -> const FftSettings & {
        return mFftSettings;
    }

    auto WaterSimulationComponent::GetSteepness() const -> float {
        return mSteepness;
    }

    auto WaterSimulationComponent::GetTime() const -> core::f64 {
        return mTime;
    }

    auto WaterSimulationComponent::ResetTime() -> void {
        mTime = 0.0;
    }

    auto WaterSimulationComponent::Update( core::f32 timeStep ) -> void {
        if ( timeStep > 0.0f ) {
            mTime += static_cast<core::f64>( timeStep ) * mTimeScale;
        }

        if ( mBlend && timeStep > 0.0f ) {
            mBlend->mElapsed += timeStep;

            if ( mBlend->GetShare() >= 1.0f ) {
                mFftSettings = mBlend->mTarget;
                mBlend.reset();
            }
        }
    }

    auto WaterSimulationComponent::GetType() const -> WaterSimulationType {
        return mType;
    }

    auto WaterSimulationComponent::GetWaves() const -> const eastl::vector<WaterWave> & {
        return mWaves;
    }

    auto WaterSimulationComponent::GetWaveCount() const -> core::usize {
        return mWaves.size();
    }

    auto WaterSimulationComponent::GetTimeScale() const -> float {
        return mTimeScale;
    }

    auto LandscapeComponent::SetMaterial( core::Ref<material::TerrainMaterial> material ) -> void {
        mMaterial = eastl::move( material );
        BumpRevision();
    }

    auto LandscapeComponent::GetMaterial() const -> core::Ref<material::TerrainMaterial> {
        return mMaterial;
    }

    auto LandscapeComponent::SetSurfaceSettings( const graphics::TerrainSurfaceSettings &settings ) -> void {
        mSurface = settings;
        BumpRevision();
    }

    auto LandscapeComponent::SetMaps( const graphics::TerrainMaps &maps ) -> void {
        // Untouched heights stay what they were: an imported image or generated noise.
        if ( maps.mHeights != GetHeightmap() ) {
            mSculptedHeightmap = maps.mHeights;
        }

        mPaintMap = maps.mPaint;
        mHoleMap = maps.mHoles;
        BumpRevision();
    }

    auto LandscapeComponent::SetEditLayers( eastl::vector<graphics::TerrainEditLayer> layers ) -> void {
        if ( mEditLayers.empty() && !layers.empty() ) {
            mBelowLayers = GetMaps();
        }

        if ( layers.empty() ) {
            mBelowLayers = {};
        }

        mEditLayers = eastl::move( layers );
        BumpRevision();
    }

    auto LandscapeComponent::ComposeLayers( const eastl::function<graphics::TerrainPath( core::u64 spline )> &getPath ) -> void {
        if ( mEditLayers.empty() ) {
            return;
        }

        // Holes aren't part of the layers.
        auto below{ mBelowLayers };
        below.mHoles = mHoleMap;
        SetMaps( graphics::ComposeTerrainLayers( mWorldDescription, mSurface, below, mEditLayers, getPath ) );
    }

    auto LandscapeComponent::SetMapsBelowLayers( const graphics::TerrainMaps &maps ) -> void {
        mBelowLayers = maps;
        BumpRevision();
    }

    auto LandscapeComponent::GetMaps() const -> graphics::TerrainMaps {
        return { .mHeights = GetHeightmap(), .mPaint = mPaintMap, .mHoles = mHoleMap };
    }

    auto LandscapeComponent::GetMapsBelowLayers() const -> const graphics::TerrainMaps & {
        return mBelowLayers;
    }

    auto LandscapeComponent::GetEditLayers() const -> const eastl::vector<graphics::TerrainEditLayer> & {
        return mEditLayers;
    }

    auto LandscapeComponent::GetSurfaceSettings() const -> const graphics::TerrainSurfaceSettings & {
        return mSurface;
    }

    auto LandscapeComponent::GetSculptedHeightmap() const -> asset::HeightmapHandle {
        return mSculptedHeightmap;
    }

    auto LandscapeComponent::GetPaintMap() const -> graphics::TerrainPaintMapHandle {
        return mPaintMap;
    }

    auto LandscapeComponent::GetHoleMap() const -> graphics::TerrainHoleMapHandle {
        return mHoleMap;
    }

    auto LandscapeComponent::GetBrushType() const -> LandscapeBrushType {
        return mBrushType;
    }

    auto LandscapeComponent::GetWorldDescription() const -> graphics::WorldDescription {
        return mWorldDescription;
    }

    auto LandscapeComponent::ApplyDescription( const graphics::WorldDescription &description ) -> void {
        if ( !graphics::IsTerrainDescriptionValid( description ) ) {
            return;
        }

        const auto &current{ mWorldDescription };

        if ( current.mOrigin == description.mOrigin &&
             current.mQuadsPerSection == description.mQuadsPerSection &&
             current.mSectionsPerComponent == description.mSectionsPerComponent &&
             current.mComponentsX == description.mComponentsX && current.mComponentsY == description.mComponentsY &&
             current.mVertexSpacing == description.mVertexSpacing && current.mHeightScale == description.mHeightScale &&
             current.mBaseElevation == description.mBaseElevation && current.mPrecision == description.mPrecision &&
             current.mLowColor == description.mLowColor && current.mMiddleColor == description.mMiddleColor && current.mHighColor == description.mHighColor ) {
            return;
        }

        mWorldDescription = description;
        BumpRevision();
    }

    auto LandscapeComponent::SetTerrainSection( core::u32 quads ) -> void {
        auto description{ mWorldDescription };
        description.mQuadsPerSection = quads;
        ApplyDescription( description );
    }

    auto LandscapeComponent::SetSectionsPerComponent( core::u32 sections ) -> void {
        auto description{ mWorldDescription };
        description.mSectionsPerComponent = sections;
        ApplyDescription( description );
    }

    auto LandscapeComponent::SetOrigin( core::float2 origin ) -> void {
        auto description{ mWorldDescription };
        description.mOrigin = origin;
        ApplyDescription( description );
    }

    auto LandscapeComponent::SetVertexSpacing( core::f32 spacing ) -> void {
        auto description{ mWorldDescription };
        description.mVertexSpacing = spacing;
        ApplyDescription( description );
    }

    auto LandscapeComponent::SetHeightScale( core::f32 scale ) -> void {
        auto description{ mWorldDescription };
        description.mHeightScale = scale;
        ApplyDescription( description );
    }

    auto LandscapeComponent::SetBaseElevation( core::f32 elevation ) -> void {
        auto description{ mWorldDescription };
        description.mBaseElevation = elevation;
        ApplyDescription( description );
    }

    auto LandscapeComponent::SetComponentCount( core::u32 x, core::u32 y ) -> void {
        auto description{ mWorldDescription };
        description.mComponentsX = x;
        description.mComponentsY = y;
        ApplyDescription( description );
    }

    auto LandscapeComponent::SetLowColor( core::float3 color ) -> void {
        auto description{ mWorldDescription };
        description.mLowColor = color;
        ApplyDescription( description );
    }

    auto LandscapeComponent::SetMiddleColor( core::float3 color ) -> void {
        auto description{ mWorldDescription };
        description.mMiddleColor = color;
        ApplyDescription( description );
    }

    auto LandscapeComponent::SetHighColor( core::float3 color ) -> void {
        auto description{ mWorldDescription };
        description.mHighColor = color;
        ApplyDescription( description );
    }

    auto LandscapeComponent::SetHeightPrecision( const asset::HeightPrecision precision ) -> void {
        auto description{ mWorldDescription };
        description.mPrecision = precision;
        ApplyDescription( description );
    }

    auto LandscapeComponent::SetHeightmap( const asset::AssetRef<asset::Texture> &reference ) -> void {
        mSculptedHeightmap.reset();
        mNoiseGeneration.reset();
        mHeightMapRef = reference;
        mHeightMap.reset();
        mHeightMapError.clear();
        BumpRevision();

        if ( reference.GetPath().IsEmpty() ) {
            return;
        }

        try {
            mHeightMap = graphics::LoadTerrainHeights( reference.GetPath() );
        } catch ( const std::exception &error ) {
            mHeightMapError = error.what();
        }

        mBelowLayers.mHeights = mHeightMap;
    }

    auto LandscapeComponent::ClearHeightmap() -> void {
        if ( !mHeightMapRef.GetPath().IsEmpty() || mHeightMap || mNoiseGeneration || mSculptedHeightmap ) {
            SetHeightmap( {} );
        }
    }

    auto LandscapeComponent::GetHeightmapReference() const -> asset::AssetRef<asset::Texture> {
        return mHeightMapRef;
    }

    auto LandscapeComponent::GetHeightmap() const -> eastl::shared_ptr<const asset::Heightmap> {
        if ( mSculptedHeightmap ) {
            return mSculptedHeightmap;
        }
        return mNoiseGeneration && mNoiseGeneration->GetHeightmap() ? mNoiseGeneration->GetHeightmap() : mHeightMap;
    }

    auto LandscapeComponent::GetHeightmapError() const -> const eastl::string & {
        return mNoiseGeneration ? mNoiseGeneration->GetError() : mHeightMapError;
    }

    auto LandscapeComponent::SetGeneratedNoise( const graphics::TerrainNoiseSettings &settings ) -> void {
        if ( !settings.IsValid() ) {
            return;
        }

        if ( !mSculptedHeightmap && mNoiseGeneration && mNoiseSettings == settings && mNoiseGeneration->GetError().empty() ) {
            return;
        }
        // Keep the last complete image visible while a newer request is in flight.
        mHeightMap = GetHeightmap();
        mSculptedHeightmap.reset();
        mNoiseSettings = settings;
        mNoiseGeneration = eastl::make_shared<graphics::TerrainNoiseGeneration>( settings );
        mHeightMapRef = {};
        mHeightMapError.clear();
        BumpRevision();
    }

    auto LandscapeComponent::GetNoiseSettings() const -> graphics::TerrainNoiseSettings {
        return mNoiseSettings;
    }

    auto LandscapeComponent::GetNoiseGeneration() const -> eastl::shared_ptr<graphics::TerrainNoiseGeneration> {
        return mNoiseGeneration;
    }

    auto LandscapeComponent::SetShowGrid( bool show ) -> void {
        if ( mShowGrid != show ) {
            mShowGrid = show;
            BumpRevision();
        }
    }

    auto LandscapeComponent::SetShowVertices( bool show ) -> void {
        if ( mShowVertices != show ) {
            mShowVertices = show;
            BumpRevision();
        }
    }

    auto LandscapeComponent::IsGridVisible() const -> bool {
        return mShowGrid;
    }

    auto LandscapeComponent::AreVerticesVisible() const -> bool {
        return mShowVertices;
    }
}// namespace mikoto::scene
