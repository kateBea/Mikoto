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

#include <cstring>
#include <fstream>
#include <limits>

#include <EASTL/sort.h>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Logging/Logger.hh>

#include <Material/VolumeMaterial.hh>

#include <Memory/BufferSpan.hh>

#include <Renderer/Clouds/CloudShadowMap.hh>
#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/CloudsModule.hh>
#include <Renderer/ForwardRenderer/Passes/TerrainModule.hh>
#include <Renderer/ForwardRenderer/Passes/VolumeModule.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;
    using namespace mikoto::renderer::rhi;

    // FNV-1a ( Fowler, Noll and Vo ): change detection for records, transforms and grids.
    static constexpr u64 kHashOffset{ 1469598103934665603ull };
    static constexpr u64 kHashPrime{ 1099511628211ull };

    static auto HashBytes( const void *source, usize count, u64 hash = kHashOffset ) -> u64 {
        const auto *bytes{ static_cast<const ubyte *>( source ) };

        for ( usize index{}; index < count; ++index ) {
            hash = ( hash ^ bytes[index] ) * kHashPrime;
        }

        return hash;
    }

    template<typename T>
    static auto HashValue( const T &value, u64 hash = kHashOffset ) -> u64 {
        return HashBytes( &value, sizeof( T ), hash );
    }

    static auto CombineHash( u64 hash, u64 value ) -> u64 {
        return ( hash ^ value ) * kHashPrime;
    }

    // Transforms closer to singular than this have no volume.
    static constexpr f32 kMinimumDeterminant{ 1e-12f };

    // The field is half as tall as it is wide and deep: clouds are flatter than they are wide.
    static auto GetFieldSize( u32 resolution ) -> uint3 {
        return uint3{ resolution, resolution / 2, resolution };
    }

    // History survives a frame only if the frame was short, the camera moved less than 200 m and
    // turned less than about 37 degrees.
    static constexpr f32 kHistoryMaxElapsed{ 0.25f };
    static constexpr f32 kHistoryMaxMovement{ 200.0f };
    static constexpr f32 kHistoryCutCosine{ 0.8f };

    // Without an atmosphere or a directional light, a default sun.
    static constexpr float3 kDefaultSunDirection{ 0.4f, 0.8f, 0.2f };
    static constexpr float4 kDefaultSunColor{ 6.0f, 5.7f, 5.3f, 1.0f };

    // The legacy ambient sky colour ( CloudAmbientModel::eLegacy ).
    static constexpr float3 kLegacySkyColor{ 0.40f, 0.55f, 0.85f };

    // The pixel of a block the near layer traces, frame by frame: a Bayer order, so consecutive
    // frames land far apart.
    static constexpr uint2 kNearSamples[]{
        { 0, 0 }, { 2, 2 }, { 2, 0 }, { 0, 2 },
        { 1, 1 }, { 3, 3 }, { 3, 1 }, { 1, 3 },
        { 1, 0 }, { 3, 2 }, { 3, 0 }, { 1, 2 },
        { 0, 1 }, { 2, 3 }, { 2, 1 }, { 0, 3 },
    };

    // The blue noise's bytes, or nothing when the file is missing or has another size.
    static auto LoadBlueNoise() -> eastl::vector<ubyte> {
        constexpr usize kBytes{ usize{ kCloudBlueNoiseSide } * kCloudBlueNoiseSide * kCloudBlueNoiseSlices };
        eastl::vector<ubyte> noise( kBytes );
        std::ifstream file{ kCloudBlueNoisePath, std::ios::binary };

        if ( !file.read( reinterpret_cast<char *>( noise.data() ), as<std::streamsize>( kBytes ) ) ) {
            MKT_CORE_LOGGER_ERROR( "Clouds: {} is missing or too short; the march uses interleaved gradient noise instead.", kCloudBlueNoisePath );
            noise.clear();
        }

        return noise;
    }

    // The march stops once every channel's transmittance is below this.
    static constexpr f32 kTransmittanceCutoff{ 0.005f };

    CloudsModule::CloudsModule( RenderResolution resolution ) : mResolution{ resolution } {
    }

    auto CloudsModule::SetSettings( const CloudsSettings &settings ) -> void {
        if ( mSettings == settings ) {
            return;
        }

        if ( mSettings.mDistanceFieldEnabled != settings.mDistanceFieldEnabled ) {
            mDistanceDirty.assign( mDistanceDirty.size(), true );
        }

        mHistoryValid = false;
        mResetLighting = true;
        mShadowReset = true;
        mSettings = settings;
    }

    auto CloudsModule::GetSettings() const -> const CloudsSettings & {
        return mSettings;
    }

    auto CloudsModule::SetGeometryManager( GeometryModule &geometry ) -> void {
        mGeometry = &geometry;
    }

    auto CloudsModule::ResetHistory() -> void {
        mHistoryValid = false;
    }

    auto CloudsModule::GetCloudCount() const -> u32 {
        return as<u32>( mClouds.size() );
    }

    auto CloudsModule::HasField( u32 index ) const -> bool {
        return index < mClouds.size() && mClouds[index].mRecord.mModel != as<u32>( material::VolumeDensityModel::eCloudscape );
    }

    auto CloudsModule::HasNearLayer() const -> bool {
        return mSettings.mTraceResolution == CloudTraceResolution::eNearQuarter;
    }

    auto CloudsModule::Prepare( const scene::World *scene, const scene::Camera *camera, const AtmosphereData *atmosphere, bool aerialPerspective ) -> void {
        MKT_BEGIN_PROFILER();

        mHistoryValid &= mScene == scene && mCamera == camera && scene && camera;
        mScene = scene;
        mCamera = camera;

        mClouds.clear();
        mLocalLights.clear();
        mInteractions.clear();
        mHullPlanes.clear();
        mPathPoints.clear();
        mBolts.clear();

        if ( !scene || !camera || !mSettings.mEnabled ) {
            mFrame.mCloudCount = 0;
            mFrame.mShadow.mEnabled = 0;
            mHistoryValid = false;
            UpdateDensityHash();

            return;
        }

        const auto previousSun{ mFrame.mSunDirection };
        const auto previousSunColor{ mFrame.mSunColor };

        GatherClouds();
        GatherGrids();
        PrepareFrame( atmosphere, aerialPerspective );

        mResetLighting |= mFrame.mSunDirection != previousSun || mFrame.mSunColor != previousSunColor;
        mFrame.mResetLighting = mResetLighting ? 1u : 0u;

        PrepareHistory();
        PrepareLocalLighting();
        PrepareInteractions();
        PrepareShadowMap();
        UpdateDensityHash();
    }

    auto CloudsModule::HasDensityChanged() const -> bool {
        return mDensityChanged;
    }

    // Everything Clouds_Density.slang reads: the records ( placement, material, wind ), the fields,
    // grids and density graphs, the interaction shapes, the detail strength, the edge and base shaping,
    // and the time when wind moves the noise. Lightning only lights the clouds, so its flashes are left out.
    auto CloudsModule::UpdateDensityHash() -> void {
        u64 hash{ CombineHash( mHashes.mGrid, mHashes.mGraphDensity ) };
        hash = CombineHash( hash, mInteractionHash );
        hash = HashBytes( mFieldHashes.data(), mFieldHashes.size() * sizeof( u64 ), hash );
        hash = HashValue( mFrame.mDetailStrength, HashValue( mFrame.mFieldSize, hash ) );
        hash = HashValue( mFrame.mBaseFlatness, HashValue( mFrame.mEdgeSharpness, hash ) );
        bool windy{};

        for ( const auto &source: mClouds ) {
            auto record{ source.mRecord };
            record.mLightningPositionRadius = {};
            record.mLightningColorIntensity = {};
            hash = HashValue( record, hash );
            windy |= record.mWind.x != 0.0f || record.mWind.y != 0.0f || record.mWind.z != 0.0f;
        }

        if ( windy ) {
            hash = HashValue( mFrame.mTime, hash );
        }

        mDensityChanged = hash != mDensityHash;
        mDensityHash = hash;
    }

    // Every active cloud, in GUID order so records keep their slots between frames.
    auto CloudsModule::GatherClouds() -> void {
        const auto &registry{ mScene->GetRegistry() };

        // Terrain revisions reset the light caches: the sun's terrain visibility changed.
        u64 terrainHash{ kHashOffset };

        for ( const auto [entity, terrain, tag, transform]: registry.view<scene::LandscapeComponent, scene::TagComponent, scene::TransformComponent>().each() ) {
            if ( tag.IsActive() ) {
                const auto revision{ terrain.GetRevision() };
                const auto world{ transform.GetWorldTransform() };
                terrainHash = CombineHash( terrainHash, HashValue( world, HashValue( revision ) ) );
            }
        }

        mResetLighting |= terrainHash != mTerrainHash;
        mTerrainHash = terrainHash;

        eastl::vector<entt::entity> entities{};

        for ( const auto entity: registry.view<scene::TagComponent, scene::TransformComponent, scene::CloudComponent>() ) {
            if ( registry.get<scene::TagComponent>( entity ).IsActive() && registry.get<scene::CloudComponent>( entity ).GetMaterial() ) {
                entities.push_back( entity );
            }
        }

        eastl::sort( entities.begin(), entities.end(), [&]( auto a, auto b ) {
            return registry.get<scene::TagComponent>( a ).GetGuid() < registry.get<scene::TagComponent>( b ).GetGuid();
        } );

        mGathered.mHistory = CombineHash( kHashOffset, terrainHash );
        mGathered.mGraphDensity = kHashOffset;
        mGathered.mGrid = kHashOffset;

        float3 minimum{ std::numeric_limits<f32>::max() };
        float3 maximum{ std::numeric_limits<f32>::lowest() };

        for ( const auto entity: entities ) {
            if ( mClouds.size() >= mCapacity ) {
                break;
            }

            GatherCloud( entity );
        }

        for ( const auto &cloud: mClouds ) {
            for ( u32 corner{}; corner < 8; ++corner ) {
                const float3 point{ cloud.mRecord.mLocalToWorld * GetCloudBoxCorner( corner ) };
                minimum = glm::min( minimum, point );
                maximum = glm::max( maximum, point );
            }
        }

        mFrame.mBoundsMin = float4{ mClouds.empty() ? float3{ 0 } : minimum, 0 };
        mFrame.mBoundsMax = float4{ mClouds.empty() ? float3{ 0 } : maximum, 0 };
    }

    auto CloudsModule::GatherCloud( entt::entity entity ) -> void {
        const auto &registry{ mScene->GetRegistry() };
        const auto &cloud{ registry.get<scene::CloudComponent>( entity ) };
        const auto &tag{ registry.get<scene::TagComponent>( entity ) };
        const auto &transform{ registry.get<scene::TransformComponent>( entity ) };
        const auto material{ cloud.GetMaterial() };
        const auto &settings{ material->GetSettings() };
        const f32 time{ as<f32>( mScene->GetTime().mSimulationTime ) };

        // A sky layer is a wide box at its altitude, centred under the entity.
        auto world{ transform.GetWorldTransform() };
        auto dimensions{ cloud.GetDimensions() };

        if ( cloud.GetShape() == scene::CloudShape::eSkyLayer ) {
            world = glm::translate( float4x4{ 1 }, float3{ world[3].x, cloud.GetBottomAltitude() + cloud.GetLayerThickness() * 0.5f, world[3].z } );
            dimensions = float3{ cloud.GetHorizonRadius() * 2, cloud.GetLayerThickness(), cloud.GetHorizonRadius() * 2 };
        }

        world *= glm::scale( float4x4{ 1 }, dimensions );

        if ( glm::abs( glm::determinant( world ) ) < kMinimumDeterminant ) {
            return;
        }

        // Authored placement invalidates history; wind drift is reprojected and never rebakes.
        mGathered.mHistory = CombineHash( mGathered.mHistory, HashValue( world ) );

        // The path in the box's local units, before wind: it drifts with the cloud.
        const auto boxToLocal{ glm::inverse( world ) };
        const auto &path{ cloud.GetPath() };
        const u32 pathOffset{ as<u32>( mPathPoints.size() ) };
        u64 pathHash{ HashValue( cloud.GetPathWidth() ) };

        for ( const auto &point: path ) {
            const float3 local{ boxToLocal * transform.GetWorldTransform() * float4{ point, 1 } };
            mPathPoints.push_back( float4{ local, 0 } );
            pathHash = HashValue( local, pathHash );
        }

        // The authored drift plus the world's prevailing wind at the cloud, horizontal only:
        // weather moves with the steady wind, not with its gusts.
        const float2 direction{ glm::length( cloud.GetWindDirection() ) > 0 ? glm::normalize( cloud.GetWindDirection() ) : float2{ 0 } };
        const float3 prevailing{ mScene->GetWindField().SamplePrevailing( float3{ world[3] } ) };
        const float3 velocity{ direction.x * cloud.GetWindSpeed() + prevailing.x, 0, direction.y * cloud.GetWindSpeed() + prevailing.z };
        world[3] += float4{ velocity * time, 0 };

        // Graph changes reset history; graphs that shape density also reset the light caches.
        // Graphs that read world position cannot be advected with the wind either.
        using Input = material::graph::MaterialInput;
        const auto &graph{ material->GetGraph()->GetProgram() };
        const auto graphRevision{ material->GetGraph()->GetRevision() };
        constexpr u32 kDensityOutputs{ ( 1u << as<u32>( material::MaterialGraphOutput::eDensity ) ) | ( 1u << as<u32>( material::MaterialGraphOutput::eOpacity ) ) };
        const bool shapesDensity{ graph.IsConnected( material::MaterialGraphOutput::eDensity ) || graph.IsConnected( material::MaterialGraphOutput::eOpacity ) };
        const bool readsWorld{ graph.ReadsInput( Input::eWorldPosition ) || graph.ReadsInput( Input::eHeight ) };
        const bool densityReadsWorld{ graph.ReadsInput( Input::eWorldPosition, kDensityOutputs ) || graph.ReadsInput( Input::eHeight, kDensityOutputs ) };

        mGathered.mHistory = CombineHash( mGathered.mHistory, graphRevision );

        if ( shapesDensity ) {
            mGathered.mGraphDensity = CombineHash( mGathered.mGraphDensity, graphRevision );
        }

        if ( readsWorld ) {
            mGathered.mHistory = CombineHash( mGathered.mHistory, HashValue( world ) );
        }

        if ( densityReadsWorld ) {
            mGathered.mGraphDensity = CombineHash( mGathered.mGraphDensity, HashValue( world ) );
        }

        CloudSource source{ .mMaterial = material, .mGrid = { &material->GetDensityGrid(), &material->GetCloudGrid() }, .mLightning = cloud.GetLightning() };
        auto &record{ source.mRecord };

        record.mWorldToLocal = glm::inverse( world );
        record.mLocalToWorld = world;

        // Distances are measured in metric units, where the shortest box side is 1. The distance
        // scale turns them into metres, conservatively for skewed transforms: the shortest side
        // over the summed lengths of the inverse's metric columns.
        const float3 extent{ glm::length( float3{ world[0] } ), glm::length( float3{ world[1] } ), glm::length( float3{ world[2] } ) };
        const f32 shortest{ glm::min( extent.x, glm::min( extent.y, extent.z ) ) };
        const auto metricInverse{ glm::scale( float4x4{ 1 }, extent ) * record.mWorldToLocal };
        const f32 inverseScale{ glm::length( float3{ metricInverse[0] } ) + glm::length( float3{ metricInverse[1] } ) + glm::length( float3{ metricInverse[2] } ) };

        // A trilinear distance read can be off by one cell diagonal: the guard.
        const float3 fieldSize{ GetFieldSize( mSettings.mFieldResolution ) };
        const float3 metricExtent{ extent / shortest };

        record.mExtent = float4{ extent, glm::length( metricExtent / fieldSize ) };
        record.mExtinction = float4{ settings.mAbsorption + settings.mScattering, 0 };
        record.mScattering = float4{ settings.mScattering, settings.mAnisotropy };
        record.mWind = float4{ velocity, settings.mDropletDiameter };

        record.mDensity = settings.mDensity * cloud.GetDensityMultiplier();
        record.mShapeFrequency = settings.mNoiseScale;
        record.mErosionFrequency = settings.mErosionScale;
        record.mErosion = settings.mErosion;

        record.mCoverage = settings.mCoverage;
        record.mDetailType = settings.mCloudDetailType;
        record.mDistanceScale = shortest / inverseScale;
        record.mProfileDepth = settings.mCloudProfileDepth;

        record.mWeather = float4{ settings.mWeatherScale, settings.mCoverageVariation, settings.mCloudTypeVariation, settings.mCloudHeightVariation };
        record.mFormation = float4{ as<f32>( settings.mCloudFormationCount ), settings.mCloudFormationScale, settings.mCloudFormationVariation, as<f32>( settings.mCloudForm ) };

        // Shear runs along the wind in the cloud's metric frame: remove the inverse scale first,
        // so a non-uniformly sized box shears in the wind's real direction.
        const float3 localWind{ record.mWorldToLocal * float4{ direction.x, 0, direction.y, 0 } };
        const float2 metricWind{ localWind.x * extent.x, localWind.z * extent.z };
        record.mShearAxis = glm::length( metricWind ) > 0 ? glm::normalize( metricWind ) : float2{ 1, 0 };
        record.mShear = settings.mWindShear;
        record.mSeed = settings.mCloudSeed != 0 ? settings.mCloudSeed : as<u32>( tag.GetGuid() );

        record.mShape = as<u32>( cloud.GetShape() );
        record.mModel = as<u32>( settings.mDensityModel );
        record.mFlags = ( cloud.IsShadowCaster() ? kCloudCastsShadows : 0u ) | ( cloud.IsShadowReceiver() ? kCloudReceivesShadows : 0u ) |
                        ( material->GetCloudGrid().empty() ? 0u : kCloudAuthoredVoxels );
        record.mGridSize = uint3{ material->GetGridDimensions() };
        record.mColorGradient = material->GetColorGradient();
        record.mPathOffset = pathOffset;
        record.mPathCount = as<u32>( path.size() );
        record.mPathWidth = cloud.GetPathWidth();

        // Lightning: flashes change radiance only, never the field or the light caches' density.
        source.mFlash = cloud.GetLightningState( mScene->GetTime().mSimulationTime, transform.GetWorldTransform() );
        BuildCloudBolt( source.mLightning, source.mFlash, mBolts );
        record.mLightningPositionRadius = source.mFlash.mPositionRadius;
        record.mLightningColorIntensity = source.mFlash.mColorIntensity;
        mGathered.mHistory ^= HashValue( source.mFlash );

        // Colour changes reset history, but not the field or the light caches: extinction is unchanged.
        mGathered.mHistory ^= HashValue( record.mColorGradient );

        // The field depends on the record without its placement, wind, lightning and colour, but on
        // the box's size: procedural density is authored at metric frequencies.
        auto fieldKey{ record };
        fieldKey.mColorGradient = {};
        fieldKey.mWorldToLocal = float4x4{ 1 };
        fieldKey.mLocalToWorld = glm::scale( float4x4{ 1 }, extent );
        fieldKey.mWind = {};
        fieldKey.mLightningPositionRadius = {};
        fieldKey.mLightningColorIntensity = {};
        fieldKey.mDistanceScale = 0;

        // Grid content hashes are kept by the material's setters: wind, camera motion and
        // lightning never rescan megabytes of voxels.
        const u64 fieldHash{ HashValue( fieldKey ) ^ material->GetGridHash() ^ pathHash };
        mGathered.mGrid = CombineHash( mGathered.mGrid, HashValue( record.mGridSize, material->GetGridHash() ) ^ ( material->GetCloudGrid().empty() ? 0ull : kCloudAuthoredVoxels ) );

        const auto index{ mClouds.size() };
        mFieldDirty[index] = mFieldDirty[index] || mFieldHashes[index] != fieldHash;
        mDistanceDirty[index] = mDistanceDirty[index] || mFieldDirty[index];
        mResetLighting |= mFieldDirty[index];
        mFieldHashes[index] = fieldHash;

        mGathered.mHistory = CombineHash( mGathered.mHistory, fieldHash );
        mGathered.mHistory ^= HashValue( velocity );

        mClouds.push_back( eastl::move( source ) );
    }

    // Authored grids follow the records in the model buffer. They are copied only when the
    // grids or their layout change.
    auto CloudsModule::GatherGrids() -> void {
        mResetLighting |= mGathered.mGraphDensity != mHashes.mGraphDensity;

        const bool layoutChanged{ mGathered.mGrid != mHashes.mGrid || mGridOffsets.size() != mClouds.size() };

        if ( layoutChanged || mModelData.empty() ) {
            mGridsDirty = true;
            mGridOffsets.assign( mClouds.size(), 0 );
            mModelData.assign( kCloudRecordsOffset + mClouds.size() * sizeof( CloudRecord ), 0 );

            for ( usize index{}; index < mClouds.size(); ++index ) {
                const auto &density{ *mClouds[index].mGrid.mDensity };
                const auto &voxels{ *mClouds[index].mGrid.mVoxels };
                const usize bytes{ voxels.empty() ? density.size() * sizeof( f32 ) : voxels.size() * sizeof( CloudVoxel ) };

                if ( bytes == 0 ) {
                    continue;
                }

                const auto offset{ mModelData.size() };
                mGridOffsets[index] = as<u32>( offset );
                mModelData.resize( offset + bytes );
                std::memcpy( mModelData.data() + offset, voxels.empty() ? static_cast<const void *>( density.data() ) : static_cast<const void *>( voxels.data() ), bytes );
            }
        }

        for ( usize index{}; index < mClouds.size(); ++index ) {
            mClouds[index].mRecord.mGridOffset = mGridOffsets[index];
        }
    }

    auto CloudsModule::PrepareFrame( const AtmosphereData *atmosphere, bool aerialPerspective ) -> void {
        const auto previousCamera{ mFrame.mCamera };
        const auto previousTime{ mFrame.mTime };
        const f32 time{ as<f32>( mScene->GetTime().mSimulationTime ) };

        mFrame.mPreviousViewProjection = mViewProjection;
        mViewProjection = mCamera->GetProjection() * mCamera->GetViewMatrix();
        mFrame.mPreviousCamera = previousCamera;
        mFrame.mCamera = float4{ mCamera->GetPosition(), mCamera->IsOrthographic() ? 1.0f : 0.0f };

        // The sun: the atmosphere's, else the scene's sun ( World::FindSunLight ), else a default.
        mFrame.mSunDirection = atmosphere ? atmosphere->mSunDirection : float4{ glm::normalize( kDefaultSunDirection ), 0 };
        mFrame.mSunColor = atmosphere ? atmosphere->mSunIlluminance : kDefaultSunColor;

        if ( !atmosphere ) {
            if ( const auto sun{ mScene->FindSunLight() } ) {
                mFrame.mSunDirection = float4{ sun->mDirection, 0 };
                mFrame.mSunColor = float4{ sun->mIlluminance * kPhotometricScale, 1 };
            }
        }

        mFrame.mAmbientColor = float4{ kLegacySkyColor, mSettings.mAmbientIntensity };

        mFrame.mStepLength = mSettings.mStepLength;
        mFrame.mMaxDistance = mSettings.mMaxDistance;
        mFrame.mHistoryWeight = mSettings.mHistoryWeight;
        mFrame.mMultipleScattering = mSettings.mMultipleScattering;

        mFrame.mTime = time;
        mFrame.mElapsed = glm::max( 0.0f, time - previousTime );
        mFrame.mDetailStrength = mSettings.mDetailStrength;
        mFrame.mTransmittanceCutoff = kTransmittanceCutoff;

        mFrame.mEdgeDarkening = mSettings.mEdgeDarkening;
        mFrame.mInnerGlow = mSettings.mInnerGlow;
        mFrame.mDetailMipBias = mSettings.mDetailMipBias;
        mFrame.mAnimatedJitterDistance = mSettings.mAnimatedJitterDistance;

        mFrame.mCloudCount = GetCloudCount();
        ++mFrame.mFrameIndex;
        mFrame.mDebugView = as<u32>( mSettings.mDebugView );

        mFrame.mFieldSize = GetFieldSize( mSettings.mFieldResolution );
        mFrame.mSunSteps = mSettings.mSunSteps;
        mFrame.mViewSteps = mSettings.mMaxSteps;
        mFrame.mAtmosphereEnabled = atmosphere ? 1u : 0u;
        mFrame.mAerialEnabled = atmosphere && aerialPerspective ? 1u : 0u;
        mFrame.mCastSurfaceShadows = mSettings.mCastSurfaceShadows ? 1u : 0u;

        mFrame.mPhaseModel = as<u32>( mSettings.mPhaseModel );
        mFrame.mAmbientModel = atmosphere ? as<u32>( mSettings.mAmbientModel ) : as<u32>( CloudAmbientModel::eLegacy );
        mFrame.mAerialModel = as<u32>( mSettings.mAerialModel );
        mFrame.mJitterModel = as<u32>( mSettings.mJitterModel );
        mFrame.mNearDetailFootprint = mSettings.mNearDetailFootprint;
        mFrame.mSplitDistance = mSettings.mSplitDistance;

        mFrame.mNearSample = kNearSamples[mFrame.mFrameIndex % std::size( kNearSamples )];
        mFrame.mLayerDistance = mSettings.mLayerDistance;
        mFrame.mEdgeSharpness = mSettings.mEdgeSharpness;
        mFrame.mBaseFlatness = mSettings.mBaseFlatness;
        mFrame.mBaseDarkness = mSettings.mBaseDarkness;
    }

    // Reject history on camera cuts and teleports as well as content changes; ordinary motion
    // keeps the wind-aware reprojection.
    auto CloudsModule::PrepareHistory() -> void {
        const auto previousDirection{ mViewDirection };
        const auto &view{ mCamera->GetViewMatrix() };
        mViewDirection = glm::normalize( float3{ -view[0].z, -view[1].z, -view[2].z } );

        const bool cut{ glm::dot( previousDirection, mViewDirection ) < kHistoryCutCosine };
        const f32 movement{ glm::length( float3{ mFrame.mCamera - mFrame.mPreviousCamera } ) };

        mHistoryValid &= mGathered.mHistory == mHashes.mHistory && mFrame.mElapsed < kHistoryMaxElapsed && movement < kHistoryMaxMovement && !cut;
        mFrame.mHistoryValid = mHistoryValid && !mClouds.empty() ? 1u : 0u;

        mHashes = mGathered;
        mHistoryValid = !mClouds.empty();
    }

    // ---------------------------------------------------------------------------------------------
    // Resources and upload
    // ---------------------------------------------------------------------------------------------

    static auto GetTraceDivisor( CloudTraceResolution resolution ) -> u32 {
        switch ( resolution ) {
            case CloudTraceResolution::eFull:
            case CloudTraceResolution::eNearQuarter: {
                return 1;
            }
            case CloudTraceResolution::eHalf: {
                return 2;
            }
            case CloudTraceResolution::eQuarter: {
                return 4;
            }
        }

        return 2;
    }

    auto CloudsModule::RegisterResources( FrameGraph &graph, u32 volumeCapacity ) -> void {
        mCapacity = glm::clamp( volumeCapacity, 1u, kMaxCloudVolumes );
        mHashes = {};
        mGridsDirty = true;
        mFieldHashes.assign( mCapacity, 0 );
        mFieldDirty.assign( mCapacity, true );
        mDistanceDirty.assign( mCapacity, true );
        mNoiseDirty = true;
        mHistoryValid = false;
        mResetLighting = true;
        mShadowReset = true;

        auto &info{ graph.GetOrCreate<CloudsModuleInfo>() };

        const auto buffer{ [&]( cstr name, usize bytes ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetSizeBytes( bytes )
                .SetHeapType( HeapType::eDeviceLocal )
                .SetUsage( BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopyDest ) );
        } };

        info.mFrame = buffer( "Clouds_Frame", sizeof( CloudsFrameData ) );
        info.mInteractions = buffer( "Clouds_Interactions", kMaxCloudInteractions * sizeof( CloudInteractionRecord ) );
        info.mHullPlanes = buffer( "Clouds_HullPlanes", kMaxCloudInteractions * kMaxCloudHullPlanes * sizeof( float4 ) );
        info.mModels = buffer( "Clouds_Models", kCloudRecordsOffset + mCapacity * sizeof( CloudRecord ) );
        info.mAmbient = buffer( "Clouds_Ambient", sizeof( CloudAmbientLight ) );
        info.mPaths = buffer( "Clouds_Paths", kMaxCloudVolumes * kMaxCloudPathPoints * sizeof( float4 ) );

        const auto noise{ LoadBlueNoise() };
        info.mHasBlueNoise = !noise.empty();

        if ( info.mHasBlueNoise ) {
            info.mBlueNoise = graph.Create( FGBufferDescription{}
                .SetName( "Clouds_BlueNoise" )
                .SetSizeBytes( noise.size() )
                .SetUsage( BufferUsageFlagsBits::Structured )
                .SetInitialData( memory::BufferSpanHandle::New( noise.data(), noise.size() ) ) );
        }

        info.mClampSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Clouds_ClampLinear" )
            .SetFilter( SamplerFilter::eLinear )
            .SetWrap( SamplerWrapMode::eClampToEdge ) );
        info.mRepeatSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Clouds_RepeatLinear" )
            .SetMipLevels( kCloudDetailNoiseMipCount )
            .SetFilter( SamplerFilter::eLinear )
            .SetWrap( SamplerWrapMode::eRepeat ) );

        const auto storage{ TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess };
        const auto volume{ [&]( const eastl::string &name, uint3 size, u32 mips = 1, TextureUsageFlags extra = {} ) {
            return graph.Create( FGTextureDescription{}
                .SetName( name.c_str() )
                .SetWidth( size.x )
                .SetHeight( size.y )
                .SetDepth( size.z )
                .SetDimensions( TextureDimension::eTexture3D )
                .SetMipCount( mips )
                .SetFormat( Format::eRGBA16_FLOAT )
                .SetUsage( storage | extra ) );
        } };

        info.mDetailNoise = volume( "Clouds_DetailNoise", uint3{ kCloudDetailNoiseSide }, kCloudDetailNoiseMipCount, TextureUsageFlagsBits::CopyDest );
        info.mShapeNoise = volume( "Clouds_ShapeNoise", uint3{ kCloudShapeNoiseSide } );

        // One scratch volume, the size of mip 1, builds every mip in turn; graph copies place it.
        info.mNoiseMipScratch = volume( "Clouds_NoiseMipScratch", uint3{ kCloudDetailNoiseSide / 2 }, 1, TextureUsageFlagsBits::CopySource );

        info.mWeatherMap = graph.Create( FGTextureDescription{}
            .SetName( "Clouds_WeatherMap" )
            .SetWidth( kCloudWeatherSide )
            .SetHeight( kCloudWeatherSide )
            .SetFormat( Format::eRGBA16_FLOAT )
            .SetUsage( storage ) );

        // Per cloud: the field, the light cache at half and the local-light cache at a quarter of
        // its resolution. Distances are packed one byte per voxel for every cloud; two float2
        // scratch grids, shared by all clouds, hold the transform's channels.
        const auto fieldSize{ GetFieldSize( mSettings.mFieldResolution ) };
        const usize voxelCount{ usize( fieldSize.x ) * fieldSize.y * fieldSize.z };

        info.mVolumes.clear();

        for ( u32 index{}; index < mCapacity; ++index ) {
            const auto name{ string::Format( "Clouds_Volume{}", index ) };
            info.mVolumes.push_back( {
                .mField = volume( name + "_Field", fieldSize ),
                .mLighting = volume( name + "_Lighting", fieldSize / 2u ),
                .mLocalLighting = volume( name + "_LocalLighting", fieldSize / 4u ),
            } );
        }

        const auto distanceBuffer{ [&]( cstr name, usize bytes ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetSizeBytes( bytes )
                .SetHeapType( HeapType::eDeviceLocal )
                .SetUsage( BufferUsageFlagsBits::Structured ) );
        } };

        info.mDistanceFields = distanceBuffer( "Clouds_PackedDistances", voxelCount * mCapacity );
        info.mDistanceScratchA = distanceBuffer( "Clouds_DistanceScratchA", voxelCount * sizeof( float2 ) );
        info.mDistanceScratchB = distanceBuffer( "Clouds_DistanceScratchB", voxelCount * sizeof( float2 ) );

        // The cloud shadow map: the cascades side by side.
        const auto shadowSide{ glm::max( mSettings.mShadowMapResolution, 1u ) };
        const auto shadowMap{ [&]( cstr name ) {
            return graph.Create( FGTextureDescription{}
                .SetName( name )
                .SetWidth( shadowSide * kCloudShadowCascades )
                .SetHeight( shadowSide )
                .SetFormat( Format::eRGBA16_FLOAT )
                .SetUsage( storage ) );
        } };

        info.mShadowOpticalDepth = shadowMap( "Clouds_ShadowOpticalDepth" );
        info.mShadowDepth = shadowMap( "Clouds_ShadowDepth" );

        RegisterViewTargets( graph );

        // Graph programs are appended to the model buffer, which may grow: that must happen
        // before the upload pass records its barriers.
        graph.AddTask( FGTask::Transfer( "Pass_Clouds_Prepare" )
            .CopyDestination( info.mModels )
            .Executes( [this]( TransferContext &ctx, Blackboard &b ) {
                const auto &clouds{ b.Get<CloudsModuleInfo>() };
                const auto previousAddress{ ctx.GetAddress( clouds.mModels ) };

                mGraphPayload.Begin();

                for ( auto &cloud: mClouds ) {
                    cloud.mRecord.mGraph = mGraphPayload.Append( ctx, cloud.mMaterial->GetGraph()->GetProgram() );
                    cloud.mRecord.mGraphSampler.x = ctx.GetSampler( clouds.mRepeatSampler );
                }

                const auto programs{ mGraphPayload.Prepare( ctx, clouds.mModels, glm::max<usize>( mModelData.size(), kCloudRecordsOffset ) ) };
                mGridsDirty |= previousAddress != ctx.GetAddress( clouds.mModels );

                for ( auto &cloud: mClouds ) {
                    if ( cloud.mRecord.mGraph.mProgram != 0 ) {
                        cloud.mRecord.mGraph.mProgram += programs - 1;
                    }
                }

                // Texture residency changes do not change the authored graph revision.
                if ( mGraphPayload.HasChanges() ) {
                    mFrame.mHistoryValid = 0;
                    mFrame.mResetLighting = 1;
                }
            } ) );

        {
            const auto &terrain{ graph.GetData<TerrainModuleInfo>() };
            auto task{ FGTask::Transfer( "Pass_Clouds_Upload" ) };

            // Read for their addresses, after terrain growth.
            for ( const auto handle: { terrain.mVertices, terrain.mSamplingRecords, terrain.mHeightBounds } ) {
                task.CopySource( handle );
            }

            for ( const auto handle: { info.mFrame, info.mModels, info.mInteractions, info.mHullPlanes, info.mPaths } ) {
                task.CopyDestination( handle );
            }

            graph.AddTask( task.Executes( [this]( TransferContext &ctx, Blackboard &b ) {
                Upload( ctx, b );
            } ) );
        }
    }

    // The view targets. They are half floats, with their distances in kilometres ( StoreCloudDistance ).
    auto CloudsModule::RegisterViewTargets( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<CloudsModuleInfo>() };
        const auto dimensions{ InferDimensions( mResolution ) };
        const uint2 screen{ as<u32>( dimensions.first ), as<u32>( dimensions.second ) };
        const auto divided{ [&]( u32 divisor ) { return ( screen + divisor - 1u ) / divisor; } };
        const auto trace{ divided( GetTraceDivisor( mSettings.mTraceResolution ) ) };
        const auto nearTrace{ HasNearLayer() ? divided( kCloudNearBlock ) : uint2{} };

        mFrame.mScreenSize = float2{ screen };
        mFrame.mTraceSize = float2{ trace };
        mFrame.mNearTraceSize = float2{ nearTrace };

        const auto target{ []( cstr name, uint2 size, TextureUsageFlags usage ) {
            return FGTextureDescription{}
                .SetName( name )
                .SetWidth( size.x )
                .SetHeight( size.y )
                .SetFormat( Format::eRGBA16_FLOAT )
                .SetUsage( usage );
        } };

        // The raw traces are consumed in the same frame, so they may alias other memory; the
        // filtered views swap with their history each frame.
        const auto storage{ TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess };
        info.mRawRadiance = graph.CreateTransient( target( "Clouds_RawRadiance", trace, storage ) );
        info.mRawTransmittance = graph.CreateTransient( target( "Clouds_RawTransmittance", trace, storage ) );
        info.mRadiance = graph.Create( target( "Clouds_FilteredRadiance", trace, storage ) );
        info.mTransmittance = graph.Create( target( "Clouds_FilteredTransmittance", trace, storage ) );
        info.mRadianceHistory = graph.Create( target( "Clouds_RadianceHistory", trace, storage ) );
        info.mTransmittanceHistory = graph.Create( target( "Clouds_TransmittanceHistory", trace, storage ) );

        if ( HasNearLayer() ) {
            info.mNearRawRadiance = graph.CreateTransient( target( "Clouds_NearRawRadiance", nearTrace, storage ) );
            info.mNearRawTransmittance = graph.CreateTransient( target( "Clouds_NearRawTransmittance", nearTrace, storage ) );
            info.mNearRadiance = graph.Create( target( "Clouds_NearRadiance", screen, storage ) );
            info.mNearTransmittance = graph.Create( target( "Clouds_NearTransmittance", screen, storage ) );
            info.mNearRadianceHistory = graph.Create( target( "Clouds_NearRadianceHistory", screen, storage ) );
            info.mNearTransmittanceHistory = graph.Create( target( "Clouds_NearTransmittanceHistory", screen, storage ) );
        }

        // The scene copy and composite live only between the copy-in and copy-out passes.
        info.mSceneCopy = graph.CreateTransient( target( "Clouds_SceneCopy", screen, TextureUsageFlagsBits::CopyDest | TextureUsageFlagsBits::ShaderResource ) );
        info.mComposite = graph.CreateTransient( target( "Clouds_Composite", screen, TextureUsageFlagsBits::CopySource | TextureUsageFlagsBits::UnorderedAccess ) );
    }

    auto CloudsModule::Upload( TransferContext &ctx, Blackboard &b ) -> void {
        const auto &clouds{ b.Get<CloudsModuleInfo>() };
        const auto &terrain{ b.Get<TerrainModuleInfo>() };

        mGraphPayload.Upload( ctx, clouds.mModels, glm::max<usize>( mModelData.size(), kCloudRecordsOffset ) );

        mFrame.mModels = ctx.GetAddress( clouds.mModels );
        mFrame.mInteractions = ctx.GetAddress( clouds.mInteractions );
        mFrame.mLocalLights = ctx.GetAddress( clouds.mLocalLights );
        mFrame.mMeshShadows = ctx.GetAddress( clouds.mMeshShadows );
        mFrame.mBolts = ctx.GetAddress( clouds.mBolts );
        mFrame.mAmbient = ctx.GetAddress( clouds.mAmbient );
        mFrame.mPaths = ctx.GetAddress( clouds.mPaths );
        mFrame.mBlueNoise = clouds.mHasBlueNoise ? ctx.GetAddress( clouds.mBlueNoise ) : 0;
        mFrame.mDistanceFields = ctx.GetAddress( clouds.mDistanceFields );
        mFrame.mTerrainVertices = ctx.GetAddress( terrain.mVertices );
        mFrame.mTerrainRecords = ctx.GetAddress( terrain.mSamplingRecords );
        mFrame.mTerrainBounds = ctx.GetAddress( terrain.mHeightBounds );

        mFrame.mDetailNoise = ctx.GetSRV( clouds.mDetailNoise );
        mFrame.mShapeNoise = ctx.GetSRV( clouds.mShapeNoise );
        mFrame.mWeatherMap = ctx.GetSRV( clouds.mWeatherMap );
        mFrame.mClampSampler = ctx.GetSampler( clouds.mClampSampler );
        mFrame.mRepeatSampler = ctx.GetSampler( clouds.mRepeatSampler );
        mFrame.mNoiseSide = kCloudDetailNoiseSide;
        mFrame.mNoiseMips = kCloudDetailNoiseMipCount;

        mFrame.mShadow.mOpticalDepth = ctx.GetSRV( clouds.mShadowOpticalDepth );
        mFrame.mShadow.mDepth = ctx.GetSRV( clouds.mShadowDepth );
        mFrame.mShadow.mSampler = ctx.GetSampler( clouds.mClampSampler );

        mFrame.mAtmosphere = 0;

        if ( mFrame.mAtmosphereEnabled != 0 ) {
            const auto &atmosphere{ b.Get<AtmosphereModuleInfo>() };
            mFrame.mAtmosphere = ctx.GetAddress( atmosphere.mParameters );
            mFrame.mAtmosphereTransmittance = ctx.GetSRV( atmosphere.mTransmittance );
            mFrame.mAerialRadiance = ctx.GetSRV( atmosphere.mAerialRadiance );
            mFrame.mAerialTransmittance = ctx.GetSRV( atmosphere.mAerialTransmittance );
            mFrame.mAtmosphereSampler = ctx.GetSampler( atmosphere.mSampler );
        }

        mFrame.mFogFrame = 0;

        if ( const auto *fog{ b.TryGet<FogModuleInfo>() } ) {
            mFrame.mFogFrame = ctx.GetAddress( fog->mFrame );
            mFrame.mFogRadiance = ctx.GetSRV( fog->mRadiance );
            mFrame.mFogTransmittance = ctx.GetSRV( fog->mTransmittance );
            mFrame.mFogSampler = ctx.GetSampler( fog->mSampler );
        }

        const auto fieldSize{ GetFieldSize( mSettings.mFieldResolution ) };
        const u32 voxelCount{ fieldSize.x * fieldSize.y * fieldSize.z };

        for ( usize index{}; index < mClouds.size(); ++index ) {
            auto &record{ mClouds[index].mRecord };
            const auto &textures{ clouds.mVolumes[index] };

            record.mFieldTexture = ctx.GetSRV( textures.mField );
            record.mLightTexture = ctx.GetSRV( textures.mLighting );
            record.mLocalLightTexture = ctx.GetSRV( textures.mLocalLighting );
            record.mDistanceOffset = as<u32>( index ) * voxelCount;
            record.mDistanceEnabled = mSettings.mDistanceFieldEnabled ? 1u : 0u;

            std::memcpy( mModelData.data() + kCloudRecordsOffset + index * sizeof( CloudRecord ), &record, sizeof( CloudRecord ) );
        }

        // Hull interactions point at their planes in the plane buffer.
        const auto planes{ ctx.GetAddress( clouds.mHullPlanes ) };

        for ( auto &interaction: mInteractions ) {
            if ( interaction.mParameters.w > 0 ) {
                interaction.mHullPlanes += planes;
            }
        }

        if ( !mPathPoints.empty() ) {
            ctx.Upload( clouds.mPaths, 0, mPathPoints.data(), mPathPoints.size() * sizeof( float4 ) );
        }

        if ( !mHullPlanes.empty() ) {
            ctx.Upload( clouds.mHullPlanes, 0, mHullPlanes.data(), mHullPlanes.size() * sizeof( float4 ) );
        }

        if ( !mInteractions.empty() ) {
            ctx.Upload( clouds.mInteractions, 0, mInteractions.data(), mInteractions.size() * sizeof( CloudInteractionRecord ) );
        }

        ctx.Upload( clouds.mFrame, 0, &mFrame, sizeof( mFrame ) );

        if ( !mModelData.empty() ) {
            const usize bytes{ mGridsDirty ? mModelData.size() : kCloudRecordsOffset + mClouds.size() * sizeof( CloudRecord ) };
            ctx.Upload( clouds.mModels, 0, mModelData.data(), bytes );
            mGridsDirty = false;
        }
    }

}// namespace mikoto::renderer
