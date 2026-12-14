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

#include <EASTL/sort.h>

#include <Core/Profiler.hh>

#include <Material/VolumeMaterial.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/Volumes.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/CloudsModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/ShadowMappingModule.hh>
#include <Renderer/ForwardRenderer/Passes/VolumeModule.hh>

#include <Scene/Camera.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;
    using namespace mikoto::scene;
    using namespace mikoto::material;
    using namespace mikoto::renderer::rhi;

    // https://alextardif.com/ParticipatingMedia.html

    struct FogParameters {
        SPointer mVolumes{};
        SPointer mCamera{};
        SPointer mFrame{};
        SPointer mLights{};
        SPointer mShadows{};
        SPointer mClusters{};

        u32 mLighting{};
        u32 mExtinction{};
        u32 mHistory{};
        u32 mExtinctionHistory{};
        u32 mRadiance{};
        u32 mTransmittance{};
        u32 mSource{};
        u32 mDepth{};

        u32 mSampler{};
        u32 mLightCount{};
        u32 mShadowCount{};
        u32 mStage{};
        u32 mIrradiance{};
        f32 mAmbientScale{};
        float2 mLightGridXY{};
        f32 mLightGridZ{};
        u32 mClusterCount{};
    };

    struct VolumeEntry {
        u64 mID{};
        VolumeRecord mRecord{};
        VolumeMaterialHandle mMaterial{};
    };

    static auto MakeFogParameters( PassContext &context, Blackboard &blackboard, u32 stage ) -> FogParameters {
        const auto &fog{ blackboard.Get<FogModuleInfo>() };
        const auto &prepass{ blackboard.Get<PrepassModuleInfo>() };
        const auto &shadows{ blackboard.Get<ShadowMapInfo>() };

        FogParameters parameters{
            .mFrame = context.GetAddress( fog.mFrame ),
            .mSampler = stage != 1 ? context.GetSampler( fog.mSampler ) : 0,
            .mStage = stage
        };

        if ( stage == 0 ) {
            parameters.mVolumes = context.GetAddress( blackboard.Get<VolumeModuleInfo>().mData );
            parameters.mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData );
            parameters.mLights = context.GetAddress( prepass.mLightsBuffer );
            parameters.mShadows = context.GetAddress( shadows.mRecordsBuffer );
            parameters.mClusters = context.GetAddress( prepass.mClusterBuffer );

            parameters.mLighting = context.GetUAV( fog.mLighting );
            parameters.mExtinction = context.GetUAV( fog.mExtinction );
            parameters.mHistory = context.GetSRV( fog.mHistory );
            parameters.mExtinctionHistory = context.GetSRV( fog.mExtinctionHistory );
            parameters.mIrradiance = context.GetSRV( blackboard.Get<GeomShadingModuleInfo>().mIrradianceCubeRT );

            parameters.mLightCount = prepass.mActiveLightCount;
            parameters.mShadowCount = shadows.mRecordCount;
            parameters.mLightGridXY = float2{ prepass.mGridSize };
            parameters.mLightGridZ = prepass.mGridSize.z;
            parameters.mClusterCount = prepass.mClusterCount;
        }
        else if ( stage == 1 ) {
            parameters.mLighting = context.GetSRV( fog.mLighting );
            parameters.mExtinction = context.GetSRV( fog.mExtinction );

            parameters.mRadiance = context.GetUAV( fog.mRadiance );
            parameters.mTransmittance = context.GetUAV( fog.mTransmittance );
        }
        else if ( stage == 2 ) {
            parameters.mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData );
            parameters.mSource = context.GetSRV( fog.mSceneCopy );
            parameters.mDepth = context.GetSRV( prepass.mPrepassDepthTarget );

            parameters.mRadiance = context.GetSRV( fog.mRadiance );
            parameters.mTransmittance = context.GetSRV( fog.mTransmittance );
        }
        else {
            parameters.mSource = context.GetSRV( blackboard.Get<GeomShadingModuleInfo>().mColorImage );
        }

        return parameters;
    }

    static auto VolumeHash( const void *data, usize bytes ) -> u64 {
        u64 hash{ 1469598103934665603ull };
        const auto *values{ static_cast<const ubyte *>( data ) };
        for ( usize i{}; i < bytes; ++i ) {
            hash = ( hash ^ values[i] ) * 1099511628211ull;
        }

        return hash;
    }

    struct VolumeMajorantGrid {
        uint3 mDimensions{};
        eastl::vector<f32> mValues{};
    };

    // Include every texel whose trilinear filter can touch a coarse cell.
    // These are upper bounds, not averages: underestimates bias null tracking.
    static auto BuildVolumeMajorants( uint3 size, const eastl::vector<f32> &density ) -> VolumeMajorantGrid {
        VolumeMajorantGrid result{};
        result.mDimensions = glm::max( ( size - 1u + 7u ) / 8u, uint3{ 1 } );
        const auto cells{ result.mDimensions };
        result.mValues.resize( usize( cells.x ) * cells.y * cells.z );
        for ( u32 z{}; z < cells.z; ++z ) {
            for ( u32 y{}; y < cells.y; ++y ) {
                for ( u32 x{}; x < cells.x; ++x ) {
                    const uint3 cell{ x, y, z };
                    const uint3 lo{ cell * ( size - 1u ) / cells };
                    const uint3 hi{ ( ( cell + 1u ) * ( size - 1u ) + cells - 1u ) / cells };
                    f32 maximum{};
                    for ( u32 iz{ lo.z }; iz <= hi.z; ++iz ) {
                        for ( u32 iy{ lo.y }; iy <= hi.y; ++iy ) {
                            for ( u32 ix{ lo.x }; ix <= hi.x; ++ix ) {
                                maximum = glm::max( maximum, density[ix + usize( size.x ) * ( iy + usize( size.y ) * iz )] );
                            }
                        }
                    }
                    result.mValues[x + usize( cells.x ) * ( y + usize( cells.y ) * z )] = maximum;
                }
            }
        }
        return result;
    }

    static auto MakeVolumeRecord( const VolumeMaterial &material, float4x4 world, float3 dimensions,
        f32 referenceHeight, f32 multiplier, bool sphere, bool casts, bool receives, float3 wind ) -> VolumeRecord {
        const auto &s{ material.GetSettings() };
        const MediumProperties properties{
            .mAbsorption = s.mAbsorption,
            .mScattering = s.mScattering
        };

        VolumeRecord result{};
        result.mColorGradient = material.GetColorGradient();
        result.mGraph = material.GetGraph()->GetProgram().GetBinding();
        result.mWorldToLocal = glm::inverse( world * glm::scale( float4x4{ 1 }, dimensions ) );
        result.mAbsorptionDensity = float4{ s.mAbsorption, s.mDensity * multiplier };
        result.mScatteringPhase = float4{ s.mScattering, s.mAnisotropy };
        result.mDimensionsHeight = float4{ dimensions, referenceHeight };
        result.mNoise = float4{ s.mNoiseScale, s.mErosionScale, s.mErosion, s.mCoverage };
        // Cloudscapes are evaluated by the raster cloud march only. Generic volume consumers ( the
        // path tracer, fog ) approximate them with seeded procedural formations.
        const auto model{ s.mDensityModel == VolumeDensityModel::eCloudscape ? VolumeDensityModel::eProceduralCloud : s.mDensityModel };
        result.mFlags = uint4{ sphere, as<u32>( model ), casts, receives };
        result.mWindOctaves = float4{ wind, as<f32>( s.mOctaves ) };
        result.mCloudPattern = uint4{ s.mCloudFormationCount, s.mCloudSeed, 0, 0 };
        result.mCloudProfile = float4{ as<f32>( s.mCloudForm ), s.mCloudProfileDepth,
            s.mCloudFormationScale, s.mCloudFormationVariation };
        result.mCloudWeather = float4{ s.mWeatherScale, s.mCoverageVariation,
            s.mCloudTypeVariation, s.mCloudHeightVariation };

        // Height falloff is otherwise unused for the procedural/grid density models.
        if ( s.mDensityModel == VolumeDensityModel::eExponentialHeight ) {
            result.mNoise.x = s.mHeightFalloff;
        }

        result.mGrid = uint4{ material.GetGridDimensions(), 0 };
        const f32 bound{ s.mDensityModel == VolumeDensityModel::eDensityGrid && material.GetDensityGrid().empty() ? 0.0f : s.mDensity * multiplier };
        result.mExtinctionMajorant = float4{ properties.GetExtinction() * bound, bound };
        return result;
    }

    VolumeModule::VolumeModule( RenderResolution resolution ) : mResolution{ resolution } {
        mData.resize( 16, 0 );
    }

    auto VolumeModule::GetData() const -> const eastl::vector<core::ubyte> & {
        return mData;
    }

    auto VolumeModule::ResetHistory() -> void {
        mHistoryValid = false;
    }

    auto VolumeModule::Prepare( const World *scene, const Camera *camera, f32 ambientScale, bool includeClouds ) -> bool {
        MKT_BEGIN_PROFILER();

        mHistoryValid &= mScene == scene && mCamera == camera && mAmbientScale == ambientScale;
        mScene = scene;
        mCamera = camera;
        mAmbientScale = ambientScale;

        eastl::vector<VolumeEntry> entries{};

        if ( scene ) {
            const auto &registry{ scene->GetRegistry() };
            for ( const auto [entity, tag, transform, source]: registry.view<TagComponent, TransformComponent, CloudComponent>().each() ) {
                if ( !includeClouds || !tag.IsActive() || !source.GetMaterial() ) {
                    continue;
                }
                const auto &cloud{ source };
                auto world{ transform.GetWorldTransform() };
                float3 dimensions{ cloud.GetDimensions() };
                if ( cloud.GetShape() == CloudShape::eSkyLayer ) {
                    world = glm::translate( float4x4{ 1 }, float3{ world[3].x, cloud.GetBottomAltitude() + cloud.GetLayerThickness() * .5f, world[3].z } );
                    dimensions = float3{ 2 * cloud.GetHorizonRadius(), cloud.GetLayerThickness(), 2 * cloud.GetHorizonRadius() };
                }
                if ( glm::abs( glm::determinant( world ) ) < 1e-12f ) {
                    continue;
                }
                const auto direction{ glm::length( cloud.GetWindDirection() ) > 0 ? glm::normalize( cloud.GetWindDirection() ) : float2{ 0 } };
                const float2 wind{ direction * cloud.GetWindSpeed() * as<f32>( scene->GetTime().mSimulationTime ) };
                // Bounds and authored grids must move with the same wind as density.
                world[3] += float4{ wind.x, 0, wind.y, 0 };
                entries.push_back( { tag.GetGuid(), MakeVolumeRecord( *cloud.GetMaterial(), world, dimensions, world[3].y, cloud.GetDensityMultiplier(), cloud.GetShape() == CloudShape::eSphere, cloud.IsShadowCaster(), cloud.IsShadowReceiver(), float3{ wind.x, 0, wind.y } ), cloud.GetMaterial() } );
            }

            for ( const auto [entity, tag, transform, source]: registry.view<TagComponent, TransformComponent, FogComponent>().each() ) {
                if ( !tag.IsActive() || !source.GetMaterial() ) {
                    continue;
                }
                const auto &fog{ source };
                auto world{ transform.GetWorldTransform() };
                float3 dimensions{ fog.GetDimensions() };
                if ( fog.GetShape() == FogShape::eGlobal ) {
                    world = glm::translate( float4x4{ 1 }, float3{ world[3] } );
                    dimensions = float3{ 2 * fog.GetHorizonRadius() };
                }
                if ( glm::abs( glm::determinant( world ) ) < 1e-12f ) {
                    continue;
                }
                entries.push_back( { tag.GetGuid(), MakeVolumeRecord( *fog.GetMaterial(), world, dimensions, world[3].y, fog.GetDensityMultiplier(), fog.GetShape() != FogShape::eBox, fog.IsShadowCaster(), fog.IsShadowReceiver(), float3{ 0 } ), fog.GetMaterial() } );
            }
        }

        // Stable entity order keeps save/load and EnTT compaction from resetting accumulation.
        eastl::sort( entries.begin(), entries.end(), []( const VolumeEntry &a, const VolumeEntry &b ) {
            return a.mID < b.mID;
        } );

        mCount = as<u32>( entries.size() );
        mMaterials.clear();
        for ( const auto& entry: entries ) {
            mMaterials.push_back( entry.mMaterial );
        }
        const usize headerBytes{ 16 + entries.size() * sizeof( VolumeRecord ) };
        u64 payloadHash{ entries.size() };
        for ( const auto &entry: entries ) {
            const auto size{ entry.mMaterial->GetGridDimensions() };
            payloadHash = ( payloadHash ^ entry.mMaterial->GetGridHash() ^ VolumeHash( &size, sizeof( size ) ) ) * 1099511628211ull;
        }
        const bool payloadChanged{ payloadHash != mPayloadHash || mGridOffsets.size() != entries.size() };
        if ( payloadChanged || mData.size() < headerBytes ) {
            mPayloadDirty = true;
            mPayloadHash = payloadHash;
            mData.assign( headerBytes, 0 );
            mGridOffsets.assign( entries.size(), 0 );
            mMajorantLayouts.assign( entries.size(), uint4{} );
            for ( usize i{}; i < entries.size(); ++i ) {
                const auto &grid{ entries[i].mMaterial->GetDensityGrid() };
                if ( grid.empty() ) {
                    continue;
                }
                const usize offset{ mData.size() };
                mGridOffsets[i] = as<u32>( offset );
                mData.resize( offset + grid.size() * sizeof( f32 ) );
                std::memcpy( mData.data() + offset, grid.data(), grid.size() * sizeof( f32 ) );

                const auto bounds{ BuildVolumeMajorants( entries[i].mMaterial->GetGridDimensions(), grid ) };
                const usize majorantOffset{ mData.size() };
                mMajorantLayouts[i] = uint4{ bounds.mDimensions, as<u32>( majorantOffset ) };
                mData.resize( majorantOffset + bounds.mValues.size() * sizeof( f32 ) );
                std::memcpy( mData.data() + majorantOffset, bounds.mValues.data(), bounds.mValues.size() * sizeof( f32 ) );
            }
        }
        std::memcpy( mData.data(), &mCount, sizeof( mCount ) );
        for ( usize i{}; i < entries.size(); ++i ) {
            entries[i].mRecord.mGrid.w = mGridOffsets[i];
            entries[i].mRecord.mMajorantGrid = mMajorantLayouts[i];
            std::memcpy( mData.data() + 16 + i * sizeof( VolumeRecord ), &entries[i].mRecord, sizeof( VolumeRecord ) );
        }

        // Animated placement invalidates accumulation, but does not recopy or
        // rehash immutable voxel payloads or rebuild their majorant grids.
        u64 graphRevision{};
        for ( const auto& material: mMaterials ) {
            graphRevision = ( graphRevision ^ material->GetGraph()->GetRevision() ) * 1099511628211ull;
        }
        const u64 hash{ VolumeHash( mData.data(), headerBytes ) ^ payloadHash ^ graphRevision };
        const bool changed{ hash != mHash };
        mHash = hash;
        mUploadDirty |= changed;
        mHistoryValid &= !changed && mCount != 0;

        return changed;
    }

    auto VolumeModule::RegisterUpload( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();
        mUploadDirty = mPayloadDirty = true;

        auto &info{ graph.GetOrCreate<VolumeModuleInfo>() };
        info.mData = graph.Create( FGBufferDescription{}
            .SetName( "Volumes_Data" )
            .SetUsage( BufferUsageFlagsBits::Structured |
                           BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( 16 )
            .SetHeapType( HeapType::eDeviceLocal ) );

        info.mGraphSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Volume_MaterialGraphSampler" )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eRepeat ) );

        // Allocate before the upload pass records barriers for the new storage.
        graph.AddTask( FGTask::Transfer( "Pass_Volumes_Prepare" )
            .CopyDestination( graph.GetData<VolumeModuleInfo>().mData )
            .Executes( [this]( TransferContext &context, Blackboard &b ) {
                const auto& info{ b.Get<VolumeModuleInfo>() };
                mGraphPayload.Begin();
                eastl::vector<material::MaterialGraphBinding> bindings{};
                for ( const auto& material: mMaterials ) {
                    bindings.push_back( mGraphPayload.Append( context, material->GetGraph()->GetProgram() ) );
                }
                const auto oldAddress{ context.GetAddress( info.mData ) };
                const auto address{ mGraphPayload.Prepare( context, info.mData, mData.size() ) };
                for ( usize index{}; index < bindings.size(); ++index ) {
                    auto& binding{ bindings[index] };
                    if ( binding.mProgram != 0 ) {
                        binding.mProgram += address - 1;
                    }
                    const auto offset{ 16 + index * sizeof( VolumeRecord ) };
                    VolumeRecord record{};
                    std::memcpy( &record, mData.data() + offset, sizeof( record ) );
                    // Prepare() rewrites address-free source records each time.
                    // Compare against the last resolved binding, not that source,
                    // so static graph volumes do not force an upload every frame.
                    if ( index >= mResolvedGraphBindings.size() ||
                         std::memcmp( &mResolvedGraphBindings[index], &binding, sizeof( binding ) ) != 0 ) {
                        mUploadDirty = true;
                    }
                    record.mGraph = binding;
                    record.mGraphOptions.x = context.GetSampler( info.mGraphSampler );
                    std::memcpy( mData.data() + offset, &record, sizeof( record ) );
                }
                mResolvedGraphBindings = eastl::move( bindings );
                mUploadDirty |= mGraphPayload.HasChanges();
                mHistoryValid &= !mGraphPayload.HasChanges();
                if ( oldAddress != context.GetAddress( info.mData ) ) {
                    mPayloadDirty = mUploadDirty = true;
                }
                if ( context.EnsureBufferCapacity( b.Get<VolumeModuleInfo>().mData, mData.size() ) ) {
                    mPayloadDirty = mUploadDirty = true;
                }
            } ) );

        graph.AddTask( FGTask::Transfer( "Pass_Volumes_Upload" )
            .CopyDestination( graph.GetData<VolumeModuleInfo>().mData )
            .Executes( [this]( TransferContext &context, Blackboard &b ) {
                mGraphPayload.Upload( context, b.Get<VolumeModuleInfo>().mData, mData.size() );
                if ( !mUploadDirty ) {
                    return;
                }

                const auto buffer{ b.Get<VolumeModuleInfo>().mData };
                const usize bytes{ mPayloadDirty ? mData.size() : 16 + mCount * sizeof( VolumeRecord ) };
                context.Upload( buffer, 0, mData.data(), bytes );
                mPayloadDirty = false;

                mUploadDirty = false;
            } ) );
    }

    auto VolumeModule::RegisterFog( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        // Design reference: Bart Wronski, SIGGRAPH 2014, "Volumetric Fog".
        // Use separate lighting injection, integration and composition passes.
        // Godot's implementation is the reference for temporal density/lighting history.
        // https://github.com/godotengine/godot/blob/master/servers/rendering/renderer_rd/environment/fog.cpp
        // https://bartwronski.com/wp-content/uploads/2014/08/bwronski_volumetric_fog_siggraph2014.pdf

        const auto dimensions{ InferDimensions( mResolution ) };
        const u32 width{ as<u32>( dimensions.first ) };
        const u32 height{ as<u32>( dimensions.second ) };
        mFogFrame.mGrid = uint4{ ( width + 15u ) / 16u, ( height + 15u ) / 16u, 64, 8 };
        mHistoryValid = false;
        auto &info{ graph.GetOrCreate<FogModuleInfo>() };
        info.mFrame = graph.Create( FGBufferDescription{}
            .SetName( "Fog_Frame" )
            .SetSizeBytes( sizeof( FogFrameData ) )
            .SetUsage( BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopyDest )
            .SetHeapType( HeapType::eDeviceLocal ) );
        auto volume{ FGTextureDescription{}
            .SetWidth( mFogFrame.mGrid.x * mFogFrame.mGrid.w )
            .SetHeight( mFogFrame.mGrid.y * mFogFrame.mGrid.w )
            .SetFormat( Format::eRGBA16_FLOAT )
            .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess |
                           TextureUsageFlagsBits::CopySource | TextureUsageFlagsBits::CopyDest ) };
        info.mLighting = graph.Create( volume.SetName( "Fog_Lighting" ) );
        info.mExtinction = graph.Create( volume.SetName( "Fog_Extinction" ) );
        info.mHistory = graph.Create( volume.SetName( "Fog_LightingHistory" ) );
        info.mExtinctionHistory = graph.Create( volume.SetName( "Fog_ExtinctionHistory" ) );
        info.mRadiance = graph.Create( volume.SetName( "Fog_IntegratedRadiance" ) );
        info.mTransmittance = graph.Create( volume.SetName( "Fog_IntegratedTransmittance" ) );
        // Only alive between the scene copy and the composite.
        info.mSceneCopy = graph.CreateTransient( FGTextureDescription{}
            .SetName( "Fog_SceneCopy" )
            .SetWidth( width )
            .SetHeight( height )
            .SetFormat( Format::eRGBA16_FLOAT )
            .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::CopyDest ) );
        info.mSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Fog_VolumeSampler" )
            .SetFilter( SamplerFilter::eLinear )
            .SetWrap( SamplerWrapMode::eClampToEdge ) );

        // Register after allocation so the graph sees the frame's copy-write edge.
        graph.AddTask( FGTask::Transfer( "Pass_Fog_Upload" )
            .CopyDestination( graph.GetData<FogModuleInfo>().mFrame )
            .Executes( [this]( TransferContext &context, Blackboard &b ) {
                if ( !mCamera ) {
                    return;
                }
                const auto &fog{ b.Get<FogModuleInfo>() };
                auto frame{ mFogFrame };
                const f32 distance{ glm::max( mCamera->GetFarPlane(), 0.001f ) };
                frame.mRange = float4{ 0.0f, distance, mFogFrame.mRange.y, mHistoryValid ? 0.9f : 0.0f };
                frame.mTextures = uint4{ context.GetSRV( fog.mRadiance ), context.GetSRV( fog.mTransmittance ),
                    context.GetSampler( fog.mSampler ), mCount };
                context.Upload( fog.mFrame, 0, &frame, sizeof( frame ) );

                mFogFrame.mPreviousViewProjection = mCamera->GetViewProjection();
                mFogFrame.mPreviousInverseViewProjection = glm::inverse( mFogFrame.mPreviousViewProjection );
                mFogFrame.mPreviousCamera = float4{ mCamera->GetPosition(), 1.0f };
                mFogFrame.mRange.y = distance;
                ++mFogFrame.mFrame.x;
                mFogFrame.mFrame.y = mCamera->IsOrthographic();
                mHistoryValid = mCount != 0;
            } ) );

        RegisterFogLighting( graph );
        RegisterFogIntegration( graph );
        RegisterFogComposite( graph );
    }

    auto VolumeModule::RegisterFogLighting( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Fog_Lighting" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "FogLighting_Comp.slang", FGStageType::eCompute ) ) };

        {
            const auto &fog{ graph.GetData<FogModuleInfo>() };

            auto task{ FGTask::Compute( "Fog_Lighting" ) };

            if ( const auto *clouds{ graph.TryGetData<CloudsModuleInfo>() } ) {
                DeclareCloudShadowReads( task, *clouds );
            }

            task.Reads( graph.GetData<VolumeModuleInfo>().mData )
                .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
                .Reads( graph.GetData<PrepassModuleInfo>().mLightsBuffer )
                .Reads( graph.GetData<PrepassModuleInfo>().mClusterBuffer )
                .Reads( graph.GetData<ShadowMapInfo>().mRecordsBuffer )
                .Reads( graph.GetData<GeomShadingModuleInfo>().mIrradianceCubeRT )
                .Reads( fog.mFrame )
                .Reads( fog.mHistory )
                .Reads( fog.mExtinctionHistory )
                .Writes( fog.mLighting )
                .Writes( fog.mExtinction );

            for ( const auto map: graph.GetData<ShadowMapInfo>().mMaps ) {
                task.Reads( map );
            }

            graph.AddTask( task.Executes( [this, pipeline]( ComputeContext &context, Blackboard &b ) {
                if ( !mCamera || mCount == 0 ) {
                    return;
                }
                context.Bind( pipeline );
                auto parameters{ MakeFogParameters( context, b, 0 ) };
                parameters.mAmbientScale = mAmbientScale;
                context.SetParameters( parameters );
                context.Dispatch( ( mFogFrame.mGrid.x + 3 ) / 4, ( mFogFrame.mGrid.y + 3 ) / 4, mFogFrame.mGrid.z / 4 );
            } ) );
        }
    }

    auto VolumeModule::RegisterFogIntegration( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Fog_Integration" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "FogIntegrate_Comp.slang", FGStageType::eCompute ) ) };

        {
            const auto &fog{ graph.GetData<FogModuleInfo>() };

            graph.AddTask( FGTask::Compute( "Fog_Integration" )
                .Reads( fog.mFrame )
                .Reads( fog.mLighting )
                .Reads( fog.mExtinction )
                .Writes( fog.mRadiance )
                .Writes( fog.mTransmittance )
                .Executes( [this, pipeline]( ComputeContext &context, Blackboard &b ) {
                    if ( !mCamera || mCount == 0 ) {
                        return;
                    }
                    context.Bind( pipeline );
                    context.SetParameters( MakeFogParameters( context, b, 1 ) );
                    context.Dispatch( ( mFogFrame.mGrid.x + 7 ) / 8, ( mFogFrame.mGrid.y + 7 ) / 8, 1 );
                } ) );
        }

        // Ping-pong: this frame's froxel lighting becomes next frame's history by
        // exchanging storage after Fog_Lighting, instead of copying both volumes.
        const auto &fog{ graph.GetData<FogModuleInfo>() };
        graph.SwapTexturesAfterPass( "Fog_Lighting", fog.mLighting, fog.mHistory );
        graph.SwapTexturesAfterPass( "Fog_Lighting", fog.mExtinction, fog.mExtinctionHistory );
    }

    auto VolumeModule::RegisterFogComposite( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Fog_Composite" )
            .SetPipelineType( PipelineType::eGraphics )
            .SetTopology( PrimitiveTopology::eTriangleList )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .AddColorFormat( Format::eRGBA16_FLOAT )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "FogComposite_Frag.slang", FGStageType::ePixel ) ) };

        graph.AddTask( FGTask::Transfer( "Fog_SceneCopy" )
            .CopySource( graph.GetData<GeomShadingModuleInfo>().mColorImage )
            .CopyDestination( graph.GetData<FogModuleInfo>().mSceneCopy )
            .Executes( [this]( TransferContext &context, Blackboard &b ) {
                if ( !mCamera || mCount == 0 ) {
                    return;
                }
                const auto [width, height]{ InferDimensions( mResolution ) };
                const TextureSlice slice{ .mWidth = as<u32>( width ), .mHeight = as<u32>( height ), .mDepth = 1 };
                context.CopyTexture( b.Get<GeomShadingModuleInfo>().mColorImage, slice, b.Get<FogModuleInfo>().mSceneCopy, slice );
            } ) );

        {
            const auto &fog{ graph.GetData<FogModuleInfo>() };

            auto task{ FGTask::Raster( "Fog_Composite" ) };

            task.Reads( fog.mFrame )
                .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
                .Reads( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget );

            for ( const auto texture: { fog.mSceneCopy, fog.mRadiance, fog.mTransmittance } ) {
                task.Reads( texture );
            }

            task.ColorAttachment( graph.GetData<GeomShadingModuleInfo>().mColorImage );

            graph.AddTask( task.Executes( [this, pipeline]( RasterContext &context, Blackboard &b ) {
                if ( !mCamera || mCount == 0 ) {
                    return;
                }
                const auto [width, height]{ InferDimensions( mResolution ) };
                context.SetParameters( MakeFogParameters( context, b, 2 ) );
                context.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( Rect{ as<i32>( width ), as<i32>( height ) } )
                    .AddRenderTarget( b.Get<GeomShadingModuleInfo>().mColorImage, Color{}, LoadOp::eClear ) );
                context.SetViewport( ViewportState{}.AddViewportAndScissorRect( Viewport{ width, height } ) );
                context.Bind( pipeline );
                context.Draw( 3 );
                context.EndRender();
            } ) );
        }
    }

    auto VolumeModule::RegisterFogMultisample( FrameGraph &graph, Multisampling samples ) -> void {
        // Seed all samples with the fogged opaque result before blending transparent
        // surfaces. Their shader evaluates fog at each surface's own depth.
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Fog_Multisample" )
            .SetPipelineType( PipelineType::eGraphics )
            .SetTopology( PrimitiveTopology::eTriangleList )
            .SetMultisampling( samples )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .AddColorFormat( Format::eRGBA16_FLOAT )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "FogComposite_Frag.slang", FGStageType::ePixel ) ) };
        {
            const auto &shading{ graph.GetData<GeomShadingModuleInfo>() };

            graph.AddTask( FGTask::Raster( "Fog_Multisample" )
                .Reads( shading.mColorImage )
                .ColorAttachment( shading.mRasterColorImage )
                .Executes( [this, pipeline]( RasterContext &context, Blackboard &b ) {
                    const auto [width, height]{ InferDimensions( mResolution ) };
                    context.SetParameters( MakeFogParameters( context, b, 3 ) );
                    context.BeginRender( RenderBeginDescription{}
                        .SetRenderArea( Rect{ as<i32>( width ), as<i32>( height ) } )
                        .AddRenderTarget( b.Get<GeomShadingModuleInfo>().mRasterColorImage, Color{}, LoadOp::eClear ) );
                    context.SetViewport( ViewportState{}.AddViewportAndScissorRect( Viewport{ width, height } ) );
                    context.Bind( pipeline );
                    context.Draw( 3 );
                    context.EndRender();
                } ) );
        }
    }
}// namespace mikoto::renderer
