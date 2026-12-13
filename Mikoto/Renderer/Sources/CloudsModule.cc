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
#include <cstring>
#include <limits>

#include <EASTL/sort.h>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Material/VolumeMaterial.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/CloudsModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/TerrainGenerationModule.hh>
#include <Renderer/ForwardRenderer/Passes/VolumeModule.hh>

namespace mikoto::renderer {
    
    using namespace mikoto::core;
    using namespace mikoto::renderer::rhi;

    struct CloudsParameters {
        SPointer mFrame{};
        SPointer mModels{};
        SPointer mCamera{};
        core::u32 mOutput{};
        core::u32 mMetadata{};
        core::u32 mInput{};
        core::u32 mInputMetadata{};
        core::u32 mHistory{};
        core::u32 mHistoryMetadata{};
        core::u32 mDepth{};
        core::u32 mVolume{};
    };

    // Every cloud dispatch reads the frame constants and the volume models.
    static auto CloudParameters( ComputeContext &ctx, Blackboard &blackboard ) -> CloudsParameters {
        const auto &clouds{ blackboard.Get<CloudsModuleInfo>() };
        return {
            .mFrame = ctx.GetAddress( clouds.mFrame ),
            .mModels = ctx.GetAddress( clouds.mModels ),
        };
    }

    // The view passes ( trace, temporal, composite ) also read the camera.
    static auto CloudViewParameters( ComputeContext &ctx, Blackboard &blackboard ) -> CloudsParameters {
        auto parameters{ CloudParameters( ctx, blackboard ) };
        parameters.mCamera = ctx.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData );

        return parameters;
    }

    // The declarations matching CloudParameters and CloudViewParameters. The camera module
    // registers after the cloud model passes, so only the view passes may name its buffer.
    static auto ReadsCloudParameters( FGTask &task, FrameGraph &graph ) -> FGTask & {
        const auto &clouds{ graph.GetData<CloudsModuleInfo>() };

        return task.Reads( clouds.mFrame )
            .Reads( clouds.mModels );
    }

    static auto ReadsCloudViewParameters( FGTask &task, FrameGraph &graph ) -> FGTask & {
        return ReadsCloudParameters( task, graph )
            .Reads( graph.GetData<CameraModuleInfo>().mCameraData );
    }

    CloudsModule::CloudsModule( RenderResolution resolution ) : mResolution{ resolution } {
    }

    auto CloudsModule::SetSettings( const CloudsSettings &settings ) -> void {
        if ( mSettings != settings ) {
            mHistoryValid = false;
            mResetLighting = true;
        }
        if ( mSettings.mDistanceFieldEnabled != settings.mDistanceFieldEnabled ) {
            for ( auto &&dirty: mDistanceDirty ) {
                dirty = true;
            }
        }
        mSettings = settings;
    }

    auto CloudsModule::GetSettings() const -> const CloudsSettings & {
        return mSettings;
    }

    auto CloudsModule::ResetHistory() -> void {
        mHistoryValid = false;
    }

    auto CloudsModule::Prepare( const scene::World *scene, const scene::Camera *camera,
        const AtmosphereData *atmosphere, bool aerialPerspective ) -> void {
        MKT_BEGIN_PROFILER();

        const auto hashBytes{ []( const void *source, usize count ) -> u64 {
            const auto *bytes{ static_cast<const ubyte *>( source ) };
            u64 result{ 1469598103934665603ull };
            for ( usize index{}; index < count; ++index ) {
                result = ( result ^ bytes[index] ) * 1099511628211ull;
            }
            return result;
        } };

        mHistoryValid &= mScene == scene && mCamera == camera && scene && camera;
        mScene = scene;
        mCamera = camera;
        mRecords.clear();
        mMaterials.clear();
        mLocalLights.clear();
        mInteractions.clear();
        mBolts.clear();
        mFrame.mLightingControl = {};
        if ( !scene || !camera || !mSettings.mEnabled ) {
            mFrame.mControl.x = 0;
            mHistoryValid = false;
            return;
        }

        const auto previousInverse{ mFrame.mInverseViewProjection };
        const auto previousViewDirection{ mViewDirection };
        const auto previousCamera{ mFrame.mCamera };
        const auto previousTime{ mFrame.mClock.x };
        const auto previousSun{ mFrame.mSunDirection };
        const auto previousSunColor{ mFrame.mSunColor };
        const float time{ as<float>( scene->GetTime().mSimulationTime ) };
        const auto &registry{ scene->GetRegistry() };
        eastl::vector<entt::entity> entities{};

        for ( const auto entity: registry.view<scene::TagComponent, scene::TransformComponent, scene::CloudComponent>() ) {
            const auto &tag{ registry.get<scene::TagComponent>( entity ) };
            const auto &cloud{ registry.get<scene::CloudComponent>( entity ) };
            if ( tag.IsActive() && cloud.GetMaterial() ) {
                entities.push_back( entity );
            }
        }
        eastl::sort( entities.begin(), entities.end(), [&]( auto a, auto b ) {
            return registry.get<scene::TagComponent>( a ).GetGuid() < registry.get<scene::TagComponent>( b ).GetGuid();
        } );

        struct SourceGrid {
            const eastl::vector<f32> *mValues{};
            const eastl::vector<CloudVoxel> *mVoxels{};
        };
        eastl::vector<SourceGrid> grids{};
        float3 minimum{ std::numeric_limits<float>::max() };
        float3 maximum{ -std::numeric_limits<float>::max() };
        u64 historyHash{ 1469598103934665603ull };
        u64 gridDataHash{ 1469598103934665603ull };
        u64 terrainHash{ 1469598103934665603ull };
        u64 graphDensityHash{ 1469598103934665603ull };
        for ( const auto [entity, terrain, tag, transform]: registry.view<scene::LandscapeComponent, scene::TagComponent, scene::TransformComponent>().each() ) {
            if ( !tag.IsActive() ) {
                continue;
            }
            const auto revision{ terrain.GetRevision() };
            const auto world{ transform.GetWorldTransform() };
            terrainHash = ( terrainHash ^ hashBytes( &revision, sizeof( revision ) ) ^ hashBytes( &world, sizeof( world ) ) ) * 1099511628211ull;
        }
        mResetLighting |= terrainHash != mTerrainHash;
        historyHash ^= terrainHash;
        mTerrainHash = terrainHash;

        for ( const auto entity: entities ) {
            if ( mRecords.size() >= mCapacity ) {
                break;
            }
            const auto &cloud{ registry.get<scene::CloudComponent>( entity ) };
            const auto &tag{ registry.get<scene::TagComponent>( entity ) };
            const auto material{ cloud.GetMaterial() };
            const auto &settings{ material->GetSettings() };
            auto world{ registry.get<scene::TransformComponent>( entity ).GetWorldTransform() };
            auto dimensions{ cloud.GetDimensions() };
            if ( cloud.GetShape() == scene::CloudShape::eSkyLayer ) {
                world = glm::translate( float4x4{ 1 }, float3{ world[3].x,
                                                           cloud.GetBottomAltitude() + cloud.GetLayerThickness() * 0.5f, world[3].z } );
                dimensions = { cloud.GetHorizonRadius() * 2, cloud.GetLayerThickness(), cloud.GetHorizonRadius() * 2 };
            }
            world *= glm::scale( float4x4{ 1 }, dimensions );
            const auto determinant{ glm::determinant( world ) };
            if ( glm::abs( determinant ) < 1e-12f ) {
                continue;
            }

            // Authored transforms invalidate history. Continuous wind translation
            // uses reprojection and never regenerates the local voxel field.
            historyHash = ( historyHash ^ hashBytes( &world, sizeof( world ) ) ) * 1099511628211ull;
            const auto direction{ glm::length( cloud.GetWindDirection() ) > 0 ? glm::normalize( cloud.GetWindDirection() ) : float2{ 0 } };
            // The authored drift plus the world's prevailing wind at the volume, horizontal only:
            // weather moves with the steady wind, not its gusts ( Nubis: weather offset by wind ).
            const float3 prevailing{ mScene->GetWindField().SamplePrevailing( float3{ world[3] } ) };
            const float3 velocity{ direction.x * cloud.GetWindSpeed() + prevailing.x, 0, direction.y * cloud.GetWindSpeed() + prevailing.z };
            world[3] += float4{ velocity * time, 0 };

            CloudRecord record{};
            const auto& graph{ material->GetGraph()->GetProgram() };
            const auto graphRevision{ material->GetGraph()->GetRevision() };
            historyHash = ( historyHash ^ graphRevision ) * 1099511628211ull;
            if ( graph.IsConnected( material::MaterialGraphOutput::eDensity ) ||
                 graph.IsConnected( material::MaterialGraphOutput::eOpacity ) ) {
                graphDensityHash = ( graphDensityHash ^ graphRevision ) * 1099511628211ull;
            }
            // World-space expressions may change under wind translation: their radiance and
            // optical-depth caches cannot simply advect.
            using Input = material::graph::MaterialInput;
            constexpr auto densityOutputs{ ( 1u << core::as<u32>( material::MaterialGraphOutput::eDensity ) ) |
                                           ( 1u << core::as<u32>( material::MaterialGraphOutput::eOpacity ) ) };
            const bool usesWorldPosition{ graph.ReadsInput( Input::eWorldPosition ) || graph.ReadsInput( Input::eHeight ) };
            const bool densityUsesWorldPosition{ graph.ReadsInput( Input::eWorldPosition, densityOutputs ) || graph.ReadsInput( Input::eHeight, densityOutputs ) };
            if ( usesWorldPosition ) {
                historyHash = ( historyHash ^ hashBytes( &world, sizeof( world ) ) ) * 1099511628211ull;
            }
            if ( densityUsesWorldPosition ) {
                graphDensityHash = ( graphDensityHash ^ hashBytes( &world, sizeof( world ) ) ) * 1099511628211ull;
            }
            record.mColorGradient = material->GetColorGradient();
            record.mWorldToLocal = glm::inverse( world );
            record.mLocalToWorld = world;
            const float3 extent{ glm::length( float3{ world[0] } ), glm::length( float3{ world[1] } ), glm::length( float3{ world[2] } ) };
            const auto metricInverse{ glm::scale( float4x4{ 1 }, extent ) * record.mWorldToLocal };
            const float inverseScale{ glm::length( float3{ metricInverse[0] } ) +
                                      glm::length( float3{ metricInverse[1] } ) + glm::length( float3{ metricInverse[2] } ) };
            const float distanceScale{ glm::min( extent.x, glm::min( extent.y, extent.z ) ) / inverseScale };
            // These volume invariants are reused at every ray-march sample.
            const float3 fieldDimensions{ mSettings.mFieldResolution, mSettings.mFieldResolution / 2, mSettings.mFieldResolution };
            const float3 metricExtent{ extent / glm::min( extent.x, glm::min( extent.y, extent.z ) ) };
            record.mSamplingMetrics = float4{ extent, glm::length( metricExtent / fieldDimensions ) };
            record.mExtinction = float4{ settings.mAbsorption + settings.mScattering, 0 };
            record.mScatteringPhase = float4{ settings.mScattering, settings.mAnisotropy };
            record.mDensityDetail = { settings.mDensity * cloud.GetDensityMultiplier(),
                settings.mNoiseScale, settings.mErosionScale, settings.mErosion };
            record.mFormation = { settings.mCloudFormationCount, settings.mCloudFormationScale, settings.mCloudFormationVariation, 0 };
            record.mShape = { settings.mCoverage, settings.mCloudDetailType, distanceScale, settings.mCloudProfileDepth };
            record.mWind = float4{ velocity, 0 };
            record.mWeather = { settings.mWeatherScale, settings.mCoverageVariation,
                settings.mCloudTypeVariation, settings.mCloudHeightVariation };
            const auto localShear{ float3{ record.mWorldToLocal * float4{ direction.x, 0, direction.y, 0 } } };
            // Shape coordinates are measured in metres, so remove the inverse
            // scale before using wind to shear a non-uniformly sized volume.
            const float2 metricShear{ localShear.x * glm::length( float3{ world[0] } ),
                localShear.z * glm::length( float3{ world[2] } ) };
            const auto shearLength{ glm::length( metricShear ) };
            const auto shearAxis{ shearLength > 0 ? metricShear / shearLength : float2{ 1, 0 } };
            record.mProfile = { as<f32>( settings.mCloudForm ), settings.mWindShear, shearAxis.x, shearAxis.y };
            record.mFlags = { as<u32>( cloud.GetShape() ), as<u32>( settings.mDensityModel ),
                settings.mCloudSeed != 0 ? settings.mCloudSeed : as<u32>( tag.GetGuid() ),
                ( cloud.IsShadowCaster() ? 1u : 0u ) | ( cloud.IsShadowReceiver() ? 2u : 0u ) |
                    ( material->GetCloudGrid().empty() ? 0u : 4u ) };
            record.mGrid = uint4{ material->GetGridDimensions(), 0 };

            const auto flash{ cloud.GetLightningState( scene->GetTime().mSimulationTime, registry.get<scene::TransformComponent>( entity ).GetWorldTransform() ) };
            PrepareBolt( cloud.GetLightning(), flash );
            record.mLightningPositionRadius = flash.mPositionRadius;
            record.mLightningColorIntensity = flash.mColorIntensity;
            // Flashes invalidate temporal radiance, but never rebuild density/SDF.
            historyHash ^= hashBytes( &flash, sizeof( flash ) );

            // Color changes invalidate radiance history, but not density/SDF
            // generation or optical-depth caches: total extinction is unchanged.
            historyHash ^= hashBytes( &record.mColorGradient, sizeof( record.mColorGradient ) );
            auto modelKey{ record };
            modelKey.mColorGradient = {};
            modelKey.mWorldToLocal = float4x4{ 1 };
            // Procedural density is authored at metric frequencies. Changing
            // scale rebuilds the field; rigid placement and wind do not.
            modelKey.mLocalToWorld = glm::scale( float4x4{ 1 }, float3{
                                                                    glm::length( float3{ world[0] } ), glm::length( float3{ world[1] } ), glm::length( float3{ world[2] } ) } );
            modelKey.mWind = {};
            modelKey.mLightningPositionRadius = {};
            modelKey.mLightningColorIntensity = {};
            modelKey.mShape.z = 0;
            u64 modelHash{ hashBytes( &modelKey, sizeof( modelKey ) ) };
            const auto &grid{ material->GetDensityGrid() };
            const auto &voxels{ material->GetCloudGrid() };
            // Content hashes are computed once by material grid setters.
            // Wind, camera motion and lightning never rescan megabytes of voxels.
            modelHash ^= material->GetGridHash();
            gridDataHash = ( gridDataHash ^ hashBytes( &record.mGrid, sizeof( record.mGrid ) ) ^
                               material->GetGridHash() ^ ( voxels.empty() ? 0ull : 4ull ) ) *
                           1099511628211ull;
            const auto index{ mRecords.size() };
            mModelDirty[index] = mModelDirty[index] || mFieldHashes[index] != modelHash;
            mDistanceDirty[index] = mDistanceDirty[index] || mModelDirty[index];
            mResetLighting |= mModelDirty[index];
            mFieldHashes[index] = modelHash;
            historyHash = ( historyHash ^ modelHash ) * 1099511628211ull;
            historyHash ^= hashBytes( &velocity, sizeof( velocity ) );

            for ( u32 corner{}; corner < 8; ++corner ) {
                const float3 local{ ( corner & 1 ) ? .5f : -.5f, ( corner & 2 ) ? .5f : -.5f, ( corner & 4 ) ? .5f : -.5f };
                const float3 point{ world * float4{ local, 1 } };
                minimum = glm::min( minimum, point );
                maximum = glm::max( maximum, point );
            }
            mRecords.push_back( record );
            mMaterials.push_back( material );
            grids.push_back( { &grid, &voxels } );
        }

        mResetLighting |= graphDensityHash != mGraphDensityHash;
        mGraphDensityHash = graphDensityHash;
        const bool layoutChanged{ gridDataHash != mGridDataHash || mGridOffsets.size() != mRecords.size() };
        if ( layoutChanged || mModelData.empty() ) {
            mSourceDataDirty = true;
            mGridDataHash = gridDataHash;
            mGridOffsets.assign( mRecords.size(), 0 );
            mModelData.assign( 16 + mRecords.size() * sizeof( CloudRecord ), 0 );
            for ( usize index{}; index < mRecords.size(); ++index ) {
                const auto &values{ *grids[index].mValues };
                const auto &voxels{ *grids[index].mVoxels };
                const usize bytes{ voxels.empty() ? values.size() * sizeof( f32 ) : voxels.size() * sizeof( CloudVoxel ) };
                if ( bytes == 0 ) {
                    continue;
                }
                const auto offset{ mModelData.size() };
                mGridOffsets[index] = as<u32>( offset );
                mModelData.resize( offset + bytes );
                std::memcpy( mModelData.data() + offset, voxels.empty() ? static_cast<const void *>( values.data() ) : static_cast<const void *>( voxels.data() ), bytes );
            }
        }
        for ( usize index{}; index < mRecords.size(); ++index ) {
            mRecords[index].mGrid.w = mGridOffsets[index];
        }

        mFrame.mPreviousInverseViewProjection = previousInverse;
        mFrame.mPreviousViewProjection = mViewProjection;
        mViewProjection = camera->GetProjection() * camera->GetViewMatrix();
        mFrame.mPreviousCamera = previousCamera;
        mFrame.mInverseViewProjection = glm::inverse( mViewProjection );
        mFrame.mCamera = float4{ camera->GetPosition(), camera->IsOrthographic() ? 1.0f : 0.0f };
        mFrame.mBoundsMin = float4{ mRecords.empty() ? float3{ 0 } : minimum, 0 };
        mFrame.mBoundsMax = float4{ mRecords.empty() ? float3{ 0 } : maximum, 0 };
        mFrame.mSunDirection = atmosphere ? atmosphere->mSunDirection : float4{ glm::normalize( float3{ .4f, .8f, .2f } ), 0 };
        mFrame.mSunColor = atmosphere ? atmosphere->mSunIlluminance : float4{ 6, 5.7f, 5.3f, 1 };
        if ( !atmosphere ) {
            for ( const auto [entity, tag, transform, light]: registry.view<scene::TagComponent, scene::TransformComponent, scene::LightComponent>().each() ) {
                if ( tag.IsActive() && light.GetActiveType() == LightType::eDirectional ) {
                    const auto &sun{ light.Get<DirectionalLight>() };
                    mFrame.mSunDirection = float4{ -sun.GetWorldDirection( transform.GetWorldTransform() ), 0 };
                    mFrame.mSunColor = float4{ sun.GetColor() * sun.GetIntensity(), 1 };
                    break;
                }
            }
        }
        mResetLighting |= mFrame.mSunDirection != previousSun || mFrame.mSunColor != previousSunColor;
        mFrame.mAmbientColor = { .40f, .55f, .85f, mSettings.mAmbientIntensity };
        mFrame.mMarch = { mSettings.mStepLength, mSettings.mMaxDistance, mSettings.mHistoryWeight, mSettings.mMultipleScattering };
        const float elapsed{ glm::max( 0.0f, time - previousTime ) };
        mFrame.mClock = { time, elapsed, mSettings.mDetailStrength, .005f };
        mFrame.mDetail = { mSettings.mEdgeDarkening, mSettings.mInnerGlow, mSettings.mDetailMipBias, mSettings.mAnimatedJitterDistance };
        mFrame.mControl = { as<u32>( mRecords.size() ), mFrame.mControl.y + 1, 0, as<u32>( mSettings.mDebugView ) };
        mFrame.mResolution.w = mSettings.mSunSteps;
        mFrame.mFiltering = { mSettings.mMaxSteps, mResetLighting ? 1u : 0u, atmosphere ? 1u : 0u, atmosphere && aerialPerspective ? 1u : 0u };

        // Reject camera cuts as well as teleports; normal camera motion keeps
        // the wind-aware reprojected history.
        const auto &view{ camera->GetViewMatrix() };
        mViewDirection = glm::normalize( float3{ -view[0].z, -view[1].z, -view[2].z } );
        const bool cameraCut{ glm::dot( previousViewDirection, mViewDirection ) < .8f };
        const float movement{ glm::length( float3{ mFrame.mCamera - previousCamera } ) };
        mHistoryValid &= historyHash == mHistoryHash && elapsed < 0.25f && movement < 200.0f && !cameraCut;
        mFrame.mControl.z = mHistoryValid && !mRecords.empty() ? 1u : 0u;
        mHistoryHash = historyHash;
        mHistoryValid = !mRecords.empty();
        PrepareLocalLighting();
        PrepareInteractions();
    }

    auto CloudsModule::RegisterResources( FrameGraph &graph, u32 volumeCapacity ) -> void {
        mCapacity = glm::clamp( volumeCapacity, 1u, kMaxCloudVolumes );
        mGridDataHash = 0;
        mSourceDataDirty = true;
        mFieldHashes.assign( mCapacity, 0 );
        mModelDirty.assign( mCapacity, true );
        mDistanceDirty.assign( mCapacity, true );
        mNoiseDirty = true;
        mHistoryValid = false;
        mResetLighting = true;

        auto &info{ graph.GetOrCreate<CloudsModuleInfo>() };
        info.mFrame = graph.Create( FGBufferDescription{}
            .SetName( "Clouds_Frame" )
            .SetSizeBytes( sizeof( CloudsFrameData ) )
            .SetHeapType( HeapType::eDeviceLocal )
            .SetUsage( BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopyDest ) );
        info.mInteractions = graph.Create( FGBufferDescription{}
            .SetName( "Clouds_Interactions" )
            .SetSizeBytes( 64 * sizeof( CloudInteractionRecord ) )
            .SetHeapType( HeapType::eDeviceLocal )
            .SetUsage( BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopyDest ) );
        info.mModels = graph.Create( FGBufferDescription{}
            .SetName( "Clouds_Models" )
            .SetSizeBytes( 16 + mCapacity * sizeof( CloudRecord ) )
            .SetHeapType( HeapType::eDeviceLocal )
            .SetUsage( BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopyDest ) );
        info.mClampSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Clouds_ClampLinear" )
            .SetFilter( SamplerFilter::eLinear )
            .SetWrap( SamplerWrapMode::eClampToEdge ) );
        info.mRepeatSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Clouds_RepeatLinear" )
            .SetMipLevels( kCloudDetailNoiseMipCount )
            .SetFilter( SamplerFilter::eLinear )
            .SetWrap( SamplerWrapMode::eRepeat ) );

        const auto fieldSize{ mSettings.mFieldResolution };
        mFrame.mResolution = { fieldSize, fieldSize / 2, fieldSize, mSettings.mSunSteps };
        const auto usage{ TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess };
        const auto createVolume{ [&]( core::cstr name, u32 width, u32 height, u32 depth,
                                     u32 mipCount = 1, TextureUsageFlags extraUsage = {} ) {
            return graph.Create( FGTextureDescription{}
                .SetName( name )
                .SetWidth( width )
                .SetHeight( height )
                .SetDepth( depth )
                .SetDimensions( TextureDimension::eTexture3D )
                .SetMipCount( mipCount )
                .SetFormat( Format::eRGBA16_FLOAT )
                .SetUsage( usage | extraUsage ) );
        } };
        info.mNoise = createVolume( "Clouds_DetailNoise", kCloudDetailNoiseSide, kCloudDetailNoiseSide, kCloudDetailNoiseSide,
            kCloudDetailNoiseMipCount, TextureUsageFlagsBits::CopyDest );
        info.mBaseShapeNoise = createVolume( "Clouds_BaseShapeNoise", 128, 128, 128 );
        info.mWeatherMap = graph.Create( FGTextureDescription{}
            .SetName( "Clouds_WeatherMap" )
            .SetWidth( 512 )
            .SetHeight( 512 )
            .SetFormat( Format::eRGBA16_FLOAT )
            .SetUsage( usage ) );
        // Reuse one scratch image while building the hardware mip chain. The
        // typed copy API selects destination mips; no native barriers/views leak
        // into this module. This work runs only when noise is regenerated.
        constexpr auto scratchSide{ kCloudDetailNoiseSide / 2 };
        info.mNoiseMipScratch = createVolume( "Clouds_NoiseMipScratch", scratchSide, scratchSide, scratchSide,
            1, TextureUsageFlagsBits::CopySource );
        const usize voxelCount{ usize( fieldSize ) * ( fieldSize / 2 ) * fieldSize };
        const auto createDistanceBuffer{ [&]( core::cstr name, usize bytes ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetSizeBytes( bytes )
                .SetHeapType( HeapType::eDeviceLocal )
                .SetUsage( BufferUsageFlagsBits::Structured ) );
        } };
        info.mDistanceFields = createDistanceBuffer( "Clouds_PackedDistances", voxelCount * mCapacity );
        info.mDistanceScratchA = createDistanceBuffer( "Clouds_DistanceScratchA", voxelCount * sizeof( float2 ) );
        info.mDistanceScratchB = createDistanceBuffer( "Clouds_DistanceScratchB", voxelCount * sizeof( float2 ) );
        for ( u32 index{}; index < mCapacity; ++index ) {
            const auto name{ string::Format( "Clouds_Volume{}", index ) };
            info.mVolumes.push_back( { createVolume( ( name + "_NVDF" ).c_str(), fieldSize, fieldSize / 2, fieldSize ),
                createVolume( ( name + "_Lighting" ).c_str(), fieldSize / 2, fieldSize / 4, fieldSize / 2 ),
                createVolume( ( name + "_LocalLighting" ).c_str(), fieldSize / 4, fieldSize / 8, fieldSize / 4 ) } );
        }

        const auto dimensions{ InferDimensions( mResolution ) };
        const auto width{ as<u32>( dimensions.first ) };
        const auto height{ as<u32>( dimensions.second ) };
        const u32 traceWidth{ mSettings.mHalfResolution ? ( width + 1 ) / 2 : width };
        const u32 traceHeight{ mSettings.mHalfResolution ? ( height + 1 ) / 2 : height };
        mFrame.mScreen = float4{ width, height, traceWidth, traceHeight };
        const auto viewDescription{ [&]( core::cstr name ) {
            // Alpha stores metric distance, so retain float32 precision in the view/history textures.
            return FGTextureDescription{}
                .SetName( name )
                .SetWidth( traceWidth )
                .SetHeight( traceHeight )
                .SetFormat( Format::eRGBA32_FLOAT )
                .SetUsage( usage | TextureUsageFlagsBits::CopySource | TextureUsageFlagsBits::CopyDest );
        } };

        // The raw trace is consumed by the temporal filter in the same frame, so it
        // aliases other per-frame memory. The filtered views ping-pong with history.
        info.mRawRadiance = graph.CreateTransient( viewDescription( "Clouds_RawRadiance" ) );
        info.mRawTransmittance = graph.CreateTransient( viewDescription( "Clouds_RawTransmittance" ) );
        info.mRadiance = graph.Create( viewDescription( "Clouds_FilteredRadiance" ) );
        info.mTransmittance = graph.Create( viewDescription( "Clouds_FilteredTransmittance" ) );
        info.mRadianceHistory = graph.Create( viewDescription( "Clouds_RadianceHistory" ) );
        info.mTransmittanceHistory = graph.Create( viewDescription( "Clouds_TransmittanceHistory" ) );

        // Scene copy and composite only live between the copy-in and copy-out passes.
        info.mSceneCopy = graph.CreateTransient( FGTextureDescription{}
            .SetName( "Clouds_SceneCopy" )
            .SetWidth( width )
            .SetHeight( height )
            .SetFormat( Format::eRGBA16_FLOAT )
            .SetUsage( TextureUsageFlagsBits::CopyDest | TextureUsageFlagsBits::ShaderResource ) );
        info.mComposite = graph.CreateTransient( FGTextureDescription{}
            .SetName( "Clouds_Composite" )
            .SetWidth( width )
            .SetHeight( height )
            .SetFormat( Format::eRGBA16_FLOAT )
            .SetUsage( TextureUsageFlagsBits::CopySource | TextureUsageFlagsBits::UnorderedAccess ) );

        // Storage growth must precede the upload pass's native barriers.
        graph.AddTask( FGTask::Transfer( "Pass_Clouds_Prepare" )
            .CopyDestination( graph.GetData<CloudsModuleInfo>().mModels )
            .Executes( [this]( TransferContext &ctx, Blackboard &b ) {
                const auto& info{ b.Get<CloudsModuleInfo>() };
                const auto previousAddress{ ctx.GetAddress( info.mModels ) };
                mGraphPayload.Begin();
                for ( usize index{}; index < mMaterials.size(); ++index ) {
                    mRecords[index].mGraph = mGraphPayload.Append( ctx, mMaterials[index]->GetGraph()->GetProgram() );
                    mRecords[index].mGraphOptions.x = ctx.GetSampler( info.mRepeatSampler );
                }
                const auto programAddress{ mGraphPayload.Prepare( ctx, info.mModels, glm::max<usize>( mModelData.size(), 16 ) ) };
                mSourceDataDirty |= previousAddress != ctx.GetAddress( info.mModels );
                for ( auto& record: mRecords ) {
                    if ( record.mGraph.mProgram != 0 ) {
                        record.mGraph.mProgram += programAddress - 1;
                    }
                }
                if ( mGraphPayload.HasChanges() ) {
                    // Includes texture residency changes, which do not alter the
                    // authored graph revision checked during world preparation.
                    mFrame.mControl.z = 0;
                    mFrame.mFiltering.y = 1;
                }
            } ) );

        {
            const auto &clouds{ graph.GetData<CloudsModuleInfo>() };
            const auto &terrain{ graph.GetData<TerrainGenerationInfo>() };

            auto task{ FGTask::Transfer( "Pass_Clouds_Upload" ) };

            // These callbacks capture backing addresses after terrain growth.
            for ( const auto handle: { terrain.mVertices, terrain.mSamplingRecords, terrain.mHeightBounds } ) {
                task.CopySource( handle );
            }

            task.CopyDestination( clouds.mFrame )
                .CopyDestination( clouds.mModels )
                .CopyDestination( clouds.mInteractions );

            graph.AddTask( task.Executes( [this]( TransferContext &ctx, Blackboard &b ) {
                auto &clouds{ b.Get<CloudsModuleInfo>() };
                mGraphPayload.Upload( ctx, clouds.mModels, glm::max<usize>( mModelData.size(), 16 ) );
                mFrame.mModels = ctx.GetAddress( clouds.mModels );
                mFrame.mInteractions = ctx.GetAddress( clouds.mInteractions );
                mFrame.mLocalLights = ctx.GetAddress( clouds.mLocalLights );
                mFrame.mMeshShadows = ctx.GetAddress( clouds.mMeshShadows );
                mFrame.mBolts = ctx.GetAddress( clouds.mBolts );
                const auto &terrain{ b.Get<TerrainGenerationInfo>() };
                mFrame.mTerrainVertices = ctx.GetAddress( terrain.mVertices );
                mFrame.mTerrainRecords = ctx.GetAddress( terrain.mSamplingRecords );
                mFrame.mTerrainBounds = ctx.GetAddress( terrain.mHeightBounds );
                mFrame.mShapeResources = { ctx.GetSRV( clouds.mBaseShapeNoise ),
                    ctx.GetSRV( clouds.mWeatherMap ), 0, 0 };
                mFrame.mDistanceFields = ctx.GetAddress( clouds.mDistanceFields );
                mFrame.mNoiseInfo = { kCloudDetailNoiseSide, kCloudDetailNoiseMipCount, 0, 0 };
                mFrame.mResources = { ctx.GetSRV( clouds.mNoise ), ctx.GetSampler( clouds.mClampSampler ),
                    ctx.GetSampler( clouds.mRepeatSampler ), mSettings.mCastSurfaceShadows ? 1u : 0u };
                mFrame.mAtmosphere = 0;
                if ( mFrame.mFiltering.z ) {
                    const auto &atmosphere{ b.Get<AtmosphereModuleInfo>() };
                    mFrame.mAtmosphere = ctx.GetAddress( atmosphere.mParameters );
                    mFrame.mAtmosphereTextures = { ctx.GetSRV( atmosphere.mTransmittance ), ctx.GetSRV( atmosphere.mAerialRadiance ),
                        ctx.GetSRV( atmosphere.mAerialTransmittance ), ctx.GetSampler( atmosphere.mSampler ) };
                }
                mFrame.mFogFrame = 0;
                if ( const auto *fog{ b.TryGet<FogModuleInfo>() } ) {
                    mFrame.mFogFrame = ctx.GetAddress( fog->mFrame );
                    mFrame.mFogTextures = { ctx.GetSRV( fog->mRadiance ), ctx.GetSRV( fog->mTransmittance ),
                        ctx.GetSampler( fog->mSampler ), 0 };
                }
                for ( usize index{}; index < mRecords.size(); ++index ) {
                    mFrame.mLocalTextures[index / 4][index % 4] = ctx.GetSRV( clouds.mVolumes[index].mLocalLighting );
                    mRecords[index].mTextures = { ctx.GetSRV( clouds.mVolumes[index].mModel ),
                        ctx.GetSRV( clouds.mVolumes[index].mLighting ),
                        as<u32>( index * mFrame.mResolution.x * mFrame.mResolution.y * mFrame.mResolution.z ),
                        mSettings.mDistanceFieldEnabled ? 1u : 0u };
                    std::memcpy( mModelData.data() + 16 + index * sizeof( CloudRecord ), &mRecords[index], sizeof( CloudRecord ) );
                }
                if ( !mInteractions.empty() ) {
                    ctx.Upload( clouds.mInteractions, 0, mInteractions.data(), mInteractions.size() * sizeof( CloudInteractionRecord ) );
                }
                ctx.Upload( clouds.mFrame, 0, &mFrame, sizeof( mFrame ) );
                if ( !mModelData.empty() ) {
                    const usize bytes{ mSourceDataDirty ? mModelData.size() : 16 + mRecords.size() * sizeof( CloudRecord ) };
                    ctx.Upload( clouds.mModels, 0, mModelData.data(), bytes );
                    mSourceDataDirty = false;
                }
            } ) );
        }
    }

    auto CloudsModule::RegisterModelPasses( FrameGraph &graph ) -> void {
        const auto noise{ graph.GetData<CloudsModuleInfo>().mNoise };
        const auto noisePipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Clouds_NoisePipeline" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "CloudsNoise_Comp.slang", FGStageType::eCompute ) ) };
        const auto baseShape{ graph.GetData<CloudsModuleInfo>().mBaseShapeNoise };
        const auto weather{ graph.GetData<CloudsModuleInfo>().mWeatherMap };
        const auto shapePipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Clouds_ShapeNoisePipeline" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "CloudsShapeNoise_Comp.slang", FGStageType::eCompute ) ) };
        const auto weatherPipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Clouds_WeatherPipeline" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "CloudsWeather_Comp.slang", FGStageType::eCompute ) ) };
        {
            auto task{ FGTask::Compute( "Pass_Clouds_Noise" ) };

            ReadsCloudParameters( task, graph );

            for ( const auto output: { noise, baseShape, weather } ) {
                task.Writes( output );
            }

            graph.AddTask( task.Executes( [this, noise, baseShape, weather, noisePipeline, shapePipeline, weatherPipeline]( ComputeContext &ctx, Blackboard &b ) {
                if ( !mNoiseDirty ) {
                    return;
                }
                auto parameters{ CloudParameters( ctx, b ) };
                parameters.mOutput = ctx.GetUAV( noise );
                ctx.Bind( noisePipeline );
                ctx.SetParameters( parameters );
                ctx.Dispatch( 32, 32, 32 );

                parameters.mOutput = ctx.GetUAV( baseShape );
                ctx.Bind( shapePipeline );
                ctx.SetParameters( parameters );
                ctx.Dispatch( 32, 32, 32 );

                parameters.mOutput = ctx.GetUAV( weather );
                ctx.Bind( weatherPipeline );
                ctx.SetParameters( parameters );
                ctx.Dispatch( 64, 64, 1 );
            } ) );
        }

        const auto mipPipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Clouds_NoiseMipPipeline" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "CloudsNoiseMip_Comp.slang", FGStageType::eCompute ) ) };
        const auto scratch{ graph.GetData<CloudsModuleInfo>().mNoiseMipScratch };
        for ( u32 mip{ 1 }; mip < kCloudDetailNoiseMipCount; ++mip ) {
            const auto side{ kCloudDetailNoiseSide >> mip };
            graph.AddTask( FGTask::Compute( string::Format( "Pass_CloudNoiseMip_{}", mip ) )
                .Reads( noise )
                .Writes( scratch )
                .Executes( [this, noise, scratch, mipPipeline, mip, side]( ComputeContext &ctx, Blackboard & ) {
                    if ( !mNoiseDirty ) {
                        return;
                    }
                    struct NoiseMipParameters {
                        core::u32 mInput{};
                        core::u32 mOutput{};
                        core::u32 mMip{};
                    } parameters{
                        .mInput = ctx.GetSRV( noise ),
                        .mOutput = ctx.GetUAV( scratch ),
                        .mMip = mip,
                    };
                    ctx.Bind( mipPipeline );
                    ctx.SetParameters( parameters );
                    constexpr u32 groupSide{ 4 };
                    const auto groups{ ( side + groupSide - 1 ) / groupSide };
                    ctx.Dispatch( groups, groups, groups );
                } ) );

            graph.AddTask( FGTask::Transfer( string::Format( "Pass_CloudNoiseMipCopy_{}", mip ) )
                .CopySource( scratch )
                .CopyDestination( noise )
                .Executes( [this, noise, scratch, mip, side]( TransferContext &ctx, Blackboard & ) {
                    if ( !mNoiseDirty ) {
                        return;
                    }
                    const TextureSlice source{
                        .mWidth = side,
                        .mHeight = side,
                        .mDepth = side,
                    };
                    auto destination{ source };
                    destination.mMipLevel = mip;
                    ctx.CopyTexture( scratch, source, noise, destination );
                    if ( mip + 1 == kCloudDetailNoiseMipCount ) {
                        mNoiseDirty = false;
                    }
                } ) );
        }

        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Clouds_ModelPipeline" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "CloudsModel_Comp.slang", FGStageType::eCompute ) ) };
        for ( u32 index{}; index < mCapacity; ++index ) {
            const auto field{ graph.GetData<CloudsModuleInfo>().mVolumes[index].mModel };
            const auto name{ string::Format( "Pass_Clouds_Model_{}", index ) };
            auto task{ FGTask::Compute( name ) };

            ReadsCloudParameters( task, graph );

            graph.AddTask( task
                .Reads( graph.GetData<CloudsModuleInfo>().mNoise )
                .Reads( graph.GetData<CloudsModuleInfo>().mBaseShapeNoise )
                .Reads( graph.GetData<CloudsModuleInfo>().mWeatherMap )
                .Writes( field )
                .Executes( [this, pipeline, index, field]( ComputeContext &ctx, Blackboard &b ) {
                    if ( index >= mRecords.size() || !mModelDirty[index] ) {
                        return;
                    }
                    auto parameters{ CloudParameters( ctx, b ) };
                    parameters.mVolume = index;
                    parameters.mOutput = ctx.GetUAV( field );
                    ctx.Bind( pipeline );
                    ctx.SetParameters( parameters );
                    ctx.Dispatch( mFrame.mResolution.x / 4, mFrame.mResolution.y / 4, mFrame.mResolution.z / 4 );
                    mModelDirty[index] = false;
                } ) );
        }
        RegisterDistancePasses( graph );
    }

    // Distance/profile rebuilds run after model changes even when skip acceleration
    // is disabled. Two shared float2 scratch grids total 128 MiB at 256x128x256;
    // only conservative, rounded-down one-byte skip distances persist per volume.
    // A voxel support guard makes skips safe. This is not block-compressed sparse
    // Nubis storage; authored dimensional profiles must survive the acceleration bake.
    auto CloudsModule::RegisterDistancePasses( FrameGraph &graph ) -> void {
        struct DistanceParameters {
            SPointer mFrame{};
            SPointer mInput{};
            SPointer mOutput{};
            u32 mVolume{};
            u32 mAxis{};
            u32 mModelOutput{};
        };

        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Clouds_DistancePipeline" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "CloudsDistance_Comp.slang", FGStageType::eCompute ) ) };

        // The two scratch buffers are shared by all volumes. Graph dependencies
        // serialize their bakes; only the one-byte distance fields persist.
        for ( u32 index{}; index < mCapacity; ++index ) {
            for ( u32 axis{}; axis < 4; ++axis ) {
                const auto &clouds{ graph.GetData<CloudsModuleInfo>() };
                const auto input{ axis == 1 ? clouds.mDistanceScratchA : axis == 2 ? clouds.mDistanceScratchB
                                                                                   : clouds.mDistanceScratchA };
                const auto output{ axis == 3 ? clouds.mDistanceFields : axis == 1 ? clouds.mDistanceScratchB
                                                                                  : clouds.mDistanceScratchA };
                const auto model{ clouds.mVolumes[index].mModel };

                {
                    const auto &clouds{ graph.GetData<CloudsModuleInfo>() };

                    auto task{ FGTask::Compute( string::Format( "Pass_CloudDistance_{}_{}", index, axis ) ) };

                    task.Reads( clouds.mFrame )
                        .Reads( clouds.mInteractions )
                        .Reads( clouds.mModels );

                    if ( axis == 0 ) {
                        task.Reads( model );
                    }
                    else {
                        task.Reads( input );
                    }

                    if ( axis == 3 ) {
                        // Finalize profile/SDF through one UAV per voxel;
                        // unordered access retains both read and write access.
                        task.Writes( model );
                    }

                    // Packing a later cloud must preserve the earlier ranges.
                    task.Writes( output );

                    graph.AddTask( task.Executes( [this, input, output, model, pipeline, index, axis]( ComputeContext &ctx, Blackboard &b ) {
                        if ( index >= mRecords.size() || !mDistanceDirty[index] ) {
                            return;
                        }
                        const auto count{ mFrame.mResolution.x * mFrame.mResolution.y * mFrame.mResolution.z };
                        const DistanceParameters parameters{
                            .mFrame = ctx.GetAddress( b.Get<CloudsModuleInfo>().mFrame ),
                            .mInput = axis == 0 ? 0 : ctx.GetAddress( input ),
                            .mOutput = ctx.GetAddress( output ),
                            .mVolume = index,
                            .mAxis = axis,
                            .mModelOutput = axis == 3 ? ctx.GetUAV( model ) : 0,
                        };
                        ctx.Bind( pipeline );
                        ctx.SetParameters( parameters );
                        const auto groups{ axis == 3 ? ( count + 1023 ) / 1024 : count / mFrame.mResolution[axis] };
                        ctx.Dispatch( glm::min( groups, 16384u ), ( groups + 16383 ) / 16384, 1 );
                        if ( axis == 3 ) {
                            mDistanceDirty[index] = false;
                        }
                    } ) );
                }
            }
        }
    }

    auto CloudsModule::RegisterLightingPasses( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Clouds_LightingPipeline" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "CloudsLighting_Comp.slang", FGStageType::eCompute ) ) };
        for ( u32 index{}; index < mCapacity; ++index ) {
            const auto output{ graph.GetData<CloudsModuleInfo>().mVolumes[index].mLighting };
            const auto name{ string::Format( "Pass_Clouds_Lighting_{}", index ) };
            {
                const auto &clouds{ graph.GetData<CloudsModuleInfo>() };
                const auto &terrain{ graph.GetData<TerrainGenerationInfo>() };

                auto task{ FGTask::Compute( name ) };

                for ( const auto handle: { terrain.mVertices, terrain.mSamplingRecords, terrain.mHeightBounds } ) {
                    task.Reads( handle );
                }

                ReadsCloudParameters( task, graph )
                    .Reads( clouds.mInteractions )
                    .Reads( clouds.mNoise )
                    .Reads( clouds.mDistanceFields );

                for ( const auto &volume: clouds.mVolumes ) {
                    task.Reads( volume.mModel );
                }

                task.Writes( output );

                graph.AddTask( task.Executes( [this, pipeline, output, index]( ComputeContext &ctx, Blackboard &b ) {
                    if ( index >= mRecords.size() ) {
                        return;
                    }
                    auto parameters{ CloudParameters( ctx, b ) };
                    parameters.mVolume = index;
                    parameters.mOutput = ctx.GetUAV( output );
                    ctx.Bind( pipeline );
                    ctx.SetParameters( parameters );
                    ctx.Dispatch( mFrame.mResolution.x / 8, mFrame.mResolution.y / 8, mFrame.mResolution.z / 8 );
                    mResetLighting = false;
                } ) );
            }
        }
    }

    auto CloudsModule::RegisterViewPasses( FrameGraph &graph ) -> void {
        RegisterTrace( graph );
        RegisterTemporal( graph );
        RegisterHistory( graph );
        RegisterComposite( graph );
        RegisterBolts( graph );
    }

    auto CloudsModule::RegisterTrace( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Clouds_TracePipeline" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "CloudsTrace_Comp.slang", FGStageType::eCompute ) ) };
        {
            const auto &clouds{ graph.GetData<CloudsModuleInfo>() };

            auto task{ FGTask::Compute( "Pass_Clouds_Trace" ) };

            task.Reads( clouds.mMeshShadows );

            for ( u32 i{}; i < mCapacity; ++i ) {
                task.Reads( clouds.mSunMaps[i] )
                    .Reads( clouds.mVolumes[i].mLocalLighting );
            }

            ReadsCloudViewParameters( task, graph )
                .Reads( clouds.mInteractions )
                .Reads( clouds.mNoise )
                .Reads( clouds.mDistanceFields )
                .Reads( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget )
                .Reads( graph.GetData<AtmosphereModuleInfo>().mParameters )
                .Reads( graph.GetData<AtmosphereModuleInfo>().mTransmittance );

            for ( const auto &volume: clouds.mVolumes ) {
                task.Reads( volume.mModel )
                    .Reads( volume.mLighting );
            }

            task.Writes( clouds.mRawRadiance )
                .Writes( clouds.mRawTransmittance );

            graph.AddTask( task.Executes( [this, pipeline]( ComputeContext &ctx, Blackboard &b ) {
                auto parameters{ CloudViewParameters( ctx, b ) };
                const auto &clouds{ b.Get<CloudsModuleInfo>() };
                parameters.mDepth = ctx.GetSRV( b.Get<PrepassModuleInfo>().mPrepassDepthTarget );
                parameters.mOutput = ctx.GetUAV( clouds.mRawRadiance );
                parameters.mMetadata = ctx.GetUAV( clouds.mRawTransmittance );
                ctx.Bind( pipeline );
                ctx.SetParameters( parameters );
                ctx.Dispatch( ( as<u32>( mFrame.mScreen.z ) + 7 ) / 8, ( as<u32>( mFrame.mScreen.w ) + 7 ) / 8, 1 );
            } ) );
        }
    }

    auto CloudsModule::RegisterTemporal( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Clouds_TemporalPipeline" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "CloudsTemporal_Comp.slang", FGStageType::eCompute ) ) };
        {
            const auto &clouds{ graph.GetData<CloudsModuleInfo>() };

            auto task{ FGTask::Compute( "Pass_Clouds_Temporal" ) };

            ReadsCloudViewParameters( task, graph )
                .Reads( clouds.mInteractions );

            for ( const auto input: { clouds.mRawRadiance, clouds.mRawTransmittance, clouds.mRadianceHistory, clouds.mTransmittanceHistory } ) {
                task.Reads( input );
            }

            task.Writes( clouds.mRadiance )
                .Writes( clouds.mTransmittance );

            graph.AddTask( task.Executes( [this, pipeline]( ComputeContext &ctx, Blackboard &b ) {
                const auto &clouds{ b.Get<CloudsModuleInfo>() };
                auto parameters{ CloudViewParameters( ctx, b ) };
                parameters.mInput = ctx.GetSRV( clouds.mRawRadiance );
                parameters.mInputMetadata = ctx.GetSRV( clouds.mRawTransmittance );
                parameters.mHistory = ctx.GetSRV( clouds.mRadianceHistory );
                parameters.mHistoryMetadata = ctx.GetSRV( clouds.mTransmittanceHistory );
                parameters.mOutput = ctx.GetUAV( clouds.mRadiance );
                parameters.mMetadata = ctx.GetUAV( clouds.mTransmittance );
                ctx.Bind( pipeline );
                ctx.SetParameters( parameters );
                ctx.Dispatch( ( as<u32>( mFrame.mScreen.z ) + 7 ) / 8, ( as<u32>( mFrame.mScreen.w ) + 7 ) / 8, 1 );
            } ) );
        }
    }

    auto CloudsModule::RegisterHistory( FrameGraph &graph ) -> void {
        // Ping-pong: the filtered output written by the temporal pass becomes next
        // frame's history by exchanging storage, instead of copying two full-resolution
        // RGBA32F images (about 1.4 ms at 4K) every frame.
        const auto &clouds{ graph.GetOrCreate<CloudsModuleInfo>() };
        graph.SwapTexturesAfterPass( "Pass_Clouds_Temporal", clouds.mRadiance, clouds.mRadianceHistory );
        graph.SwapTexturesAfterPass( "Pass_Clouds_Temporal", clouds.mTransmittance, clouds.mTransmittanceHistory );
    }

    auto CloudsModule::RegisterComposite( FrameGraph &graph ) -> void {
        graph.AddTask( FGTask::Transfer( "Pass_Clouds_SceneCopy" )
            .CopySource( graph.GetData<GeomShadingModuleInfo>().mColorImage )
            .CopyDestination( graph.GetData<CloudsModuleInfo>().mSceneCopy )
            .Executes( [this]( TransferContext &ctx, Blackboard &b ) {
                const TextureSlice slice{ .mWidth = as<u32>( mFrame.mScreen.x ), .mHeight = as<u32>( mFrame.mScreen.y ) };
                ctx.CopyTexture( b.Get<GeomShadingModuleInfo>().mColorImage, slice, b.Get<CloudsModuleInfo>().mSceneCopy, slice );
            } ) );
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Clouds_CompositePipeline" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "CloudsComposite_Comp.slang", FGStageType::eCompute ) ) };
        {
            const auto &clouds{ graph.GetData<CloudsModuleInfo>() };

            auto task{ FGTask::Compute( "Pass_Clouds_Composite" ) };

            ReadsCloudViewParameters( task, graph )
                .Reads( clouds.mInteractions );

            for ( const auto input: { clouds.mSceneCopy, clouds.mRadiance, clouds.mTransmittance, graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget,
                      graph.GetData<AtmosphereModuleInfo>().mAerialRadiance, graph.GetData<AtmosphereModuleInfo>().mAerialTransmittance } ) {
                task.Reads( input );
            }

            if ( const auto *fog{ graph.TryGetData<FogModuleInfo>() } ) {
                task.Reads( fog->mFrame )
                    .Reads( fog->mRadiance )
                    .Reads( fog->mTransmittance );
            }

            task.Writes( clouds.mComposite );

            graph.AddTask( task.Executes( [this, pipeline]( ComputeContext &ctx, Blackboard &b ) {
                const auto &clouds{ b.Get<CloudsModuleInfo>() };
                auto parameters{ CloudViewParameters( ctx, b ) };
                parameters.mInput = ctx.GetSRV( clouds.mSceneCopy );
                parameters.mHistory = ctx.GetSRV( clouds.mRadiance );
                parameters.mHistoryMetadata = ctx.GetSRV( clouds.mTransmittance );
                parameters.mDepth = ctx.GetSRV( b.Get<PrepassModuleInfo>().mPrepassDepthTarget );
                parameters.mOutput = ctx.GetUAV( clouds.mComposite );
                ctx.Bind( pipeline );
                ctx.SetParameters( parameters );
                ctx.Dispatch( ( as<u32>( mFrame.mScreen.x ) + 7 ) / 8, ( as<u32>( mFrame.mScreen.y ) + 7 ) / 8, 1 );
            } ) );
        }
        graph.AddTask( FGTask::Transfer( "Pass_Clouds_Publish" )
            .CopySource( graph.GetData<CloudsModuleInfo>().mComposite )
            .CopyDestination( graph.GetData<GeomShadingModuleInfo>().mColorImage )
            .Executes( [this]( TransferContext &ctx, Blackboard &b ) {
                const TextureSlice slice{ .mWidth = as<u32>( mFrame.mScreen.x ), .mHeight = as<u32>( mFrame.mScreen.y ) };
                ctx.CopyTexture( b.Get<CloudsModuleInfo>().mComposite, slice, b.Get<GeomShadingModuleInfo>().mColorImage, slice );
            } ) );
    }

}// namespace mikoto::renderer
