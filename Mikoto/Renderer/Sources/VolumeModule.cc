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
#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/ForwardRenderer/Passes/VolumeModule.hh>
#include <Renderer/Smoke/SmokeWorld.hh>

#include <Scene/Component.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;
    using namespace mikoto::scene;
    using namespace mikoto::material;
    using namespace mikoto::renderer::rhi;

    // https://alextardif.com/ParticipatingMedia.html

    struct VolumeEntry {
        u64 mID{};
        VolumeRecord mRecord{};
        VolumeMaterialHandle mMaterial{};
    };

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

    // Fog, rain and snow in the air:
    //
    //   sigma = 3.912 / V + a R^0.67 + b S
    //
    // V is the distance at which a black thing is 2 % darker than the sky, R rain and S snow in millimetres of water
    // per hour. Koschmieder 1924; Atlas 1953, "Optical Extinction by Rainfall"; snow takes several times as much.
    static constexpr f32 kKoschmieder{ 3.912f };
    static constexpr f32 kRainExtinction{ 2.5e-4f };
    static constexpr f32 kRainPower{ 0.67f };
    static constexpr f32 kSnowExtinction{ 1.6e-3f };
    static constexpr f32 kWeatherAnisotropy{ 0.45f };

    // The weather of the whole world thins out upwards, or no light would come through it: the thicker, the lower.
    static constexpr f32 kWeatherReach{ 30'000.0f };
    static constexpr f32 kWeatherDepth{ 2.0f }; // optical, from the ground to the sky
    static constexpr f32 kLowestWeather{ 100.0f };
    static constexpr f32 kHighestWeather{ 900.0f };

    static auto GetWeatherExtinction( const WeatherState &state ) -> f32 {
        const auto snow{ state.mPrecipitation * state.GetSnowShare() };
        const auto fog{ state.mVisibility < kClearVisibility ? kKoschmieder / state.mVisibility : 0.0f };
        return fog + kRainExtinction * glm::pow( state.mPrecipitation - snow, kRainPower ) + kSnowExtinction * snow;
    }

    static auto MakeWeatherRecord( const WeatherZone &zone, const f32 extinction ) -> VolumeRecord {
        const auto world{ glm::inverse( zone.mWorldToBox ) };
        const float3 dimensions{ zone.mIsEverywhere ? float3{ 2.0f * kWeatherReach } : 2.0f * zone.mHalfSize };
        const auto place{ zone.mIsEverywhere ? glm::translate( float4x4{ 1.0f }, float3{ world[3] } ) : world };
        const auto height{ glm::clamp( kWeatherDepth / extinction, kLowestWeather, kHighestWeather ) };
        const auto model{ zone.mIsEverywhere ? static_cast<u32>( VolumeDensityModel::eExponentialHeight ) : kVolumeWeather };

        VolumeRecord record{};
        record.mWorldToLocal = glm::inverse( place * glm::scale( float4x4{ 1.0f }, dimensions ) );
        record.mAbsorptionDensity = { extinction * ( 1.0f - zone.mState.mFogColor ), 1.0f };
        record.mScatteringPhase = { extinction * zone.mState.mFogColor, kWeatherAnisotropy };
        record.mDimensionsHeight = { dimensions, world[3].y };
        record.mNoise.x = zone.mIsEverywhere ? 1.0f / height : zone.mBlendDistance;
        record.mFlags = { zone.mIsEverywhere ? 1u : 0u, model, 1u, 1u };
        record.mExtinctionMajorant = { float3{ extinction }, 1.0f };
        return record;
    }

    auto ReadVolumes( FGTask &task, const FrameGraph &graph, const FGPipelineStage stage ) -> FGTask & {
        if ( const auto *volumes{ graph.TryGetData<VolumeModuleInfo>() } ) {
            task.Reads( stage, volumes->mData ).Reads( stage, volumes->mSmoke );
        }

        return task;
    }

    auto ReadVolumes( FGTask &task, const FrameGraph &graph ) -> FGTask & {
        if ( const auto *volumes{ graph.TryGetData<VolumeModuleInfo>() } ) {
            task.Reads( volumes->mData ).Reads( volumes->mSmoke );
        }

        return task;
    }

    VolumeModule::VolumeModule() {
        mData.resize( 16, 0 );

        mNoSmoke = eastl::make_shared<FGSharedBufferStorage>();
        mNoSmoke->mDescription = BufferCreateDescription{}
            .SetName( "Smoke_Placeholder" )
            .SetByteSize( 16 )
            .SetBufferUsage( BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopyDest )
            .SetHeapType( HeapType::eDeviceLocal );
        mNoSmoke->mIsUnused = true;
    }

    auto VolumeModule::PrepareWorldGraph( const World *scene, const u64 frame ) -> void {
        auto *state{ scene ? scene->GetRenderState().GetPtr() : nullptr };
        mSmoke = state ? state->FindExtension<SmokeWorld>() : nullptr;

        if ( state && !mSmoke && !scene->GetRegistry().view<SmokeComponent>().empty() ) {
            mSmoke = &state->GetExtension<SmokeWorld>();
        }

        if ( mSmoke ) {
            mSmoke->Prepare( *scene, frame );
        }
    }

    auto VolumeModule::ExecuteWorldGraph( const u64 frame ) -> void {
        if ( mSmoke ) {
            mSmoke->Execute( frame );
        }
    }

    auto VolumeModule::GetData() const -> const eastl::vector<core::ubyte> & {
        return mData;
    }

    auto VolumeModule::Prepare( const World *scene ) -> bool {
        MKT_BEGIN_PROFILER();

        eastl::vector<VolumeEntry> entries{};

        if ( scene ) {
            const auto &registry{ scene->GetRegistry() };
            // Clouds are not volumes here: raster marches them in CloudsModule, and the path tracer
            // reads the same density ( PathTracing_Clouds.slang ).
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

        mWeatherRecords.clear();

        if ( scene ) {
            for ( const auto &zone: scene->GetWeather().GetZones() ) {
                if ( const auto extinction{ GetWeatherExtinction( zone.mState ) }; extinction > 0.0f ) {
                    mWeatherRecords.push_back( MakeWeatherRecord( zone, extinction ) );
                }
            }
        }

        mSmokeRecords.clear();

        if ( mSmoke ) {
            for ( const auto &visible: mSmoke->GetVisible() ) {
                mSmokeRecords.push_back( visible.mVolume->MakeRecord() );
            }
        }

        mSmokeCount = as<u32>( mSmokeRecords.size() );
        mCount = as<u32>( entries.size() + mWeatherRecords.size() ) + mSmokeCount;
        mVolumeSet = entries.size() + mWeatherRecords.size();
        mHasSampledShadowCasters = false;
        mMaterials.clear();

        for ( const auto &entry: entries ) {
            const auto &record{ entry.mRecord };
            const bool isSampled{ record.mFlags.y > static_cast<u32>( VolumeDensityModel::eExponentialHeight ) || record.mGraph.mConnectedMask != 0 };
            mHasSampledShadowCasters |= isSampled && record.mFlags.z != 0;
            mVolumeSet = ( mVolumeSet ^ entry.mID ) * 1099511628211ull;
            mMaterials.push_back( entry.mMaterial );
        }

        for ( const auto &record: mWeatherRecords ) {
            mHasSampledShadowCasters |= record.mFlags.y == kVolumeWeather;
        }

        for ( const auto &record: mSmokeRecords ) {
            mHasSampledShadowCasters |= record.mFlags.z != 0;
        }

        // The weather follows fog, and smoke the weather.
        const usize weatherBytes{ mWeatherRecords.size() * sizeof( VolumeRecord ) };
        const usize fogBytes{ entries.size() * sizeof( VolumeRecord ) + weatherBytes };
        const usize headerBytes{ 16 + fogBytes + mSmokeRecords.size() * sizeof( VolumeRecord ) };
        u64 payloadHash{ mCount };
        for ( const auto &entry: entries ) {
            const auto size{ entry.mMaterial->GetGridDimensions() };
            payloadHash = ( payloadHash ^ entry.mMaterial->GetGridHash() ^ VolumeHash( &size, sizeof( size ) ) ) * 1099511628211ull;
        }
        // A grid's numbers count from the start of the buffer, behind all records.
        payloadHash = ( payloadHash ^ headerBytes ) * 1099511628211ull;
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

        if ( !mWeatherRecords.empty() ) {
            std::memcpy( mData.data() + 16 + fogBytes - weatherBytes, mWeatherRecords.data(), weatherBytes );
        }

        if ( !mSmokeRecords.empty() ) {
            std::memcpy( mData.data() + 16 + fogBytes, mSmokeRecords.data(), mSmokeRecords.size() * sizeof( VolumeRecord ) );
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

        const u64 fogHash{ VolumeHash( mData.data() + 16, fogBytes ) ^ payloadHash ^ graphRevision };
        mHasFogChanged = fogHash != mFogHash;
        mFogHash = fogHash;

        return changed;
    }

    // Graph programs can change with what their textures have resident, and smoke can get a new buffer, so volumes
    // ask every frame; without any, only a change ( the last one removed, a new buffer ) has to reach the GPU.
    auto VolumeModule::NeedsUpload() const -> bool {
        return mUploadDirty || mCount != 0;
    }

    auto VolumeModule::AddSmokeAddress( const u64 address ) -> void {
        const usize first{ 16 + ( mCount - mSmokeCount ) * sizeof( VolumeRecord ) };

        for ( usize index{}; index < mSmokeCount; ++index ) {
            VolumeRecord record{};
            auto *place{ mData.data() + first + index * sizeof( VolumeRecord ) };
            std::memcpy( &record, place, sizeof( record ) );
            record.mGraphOptions.z = as<u32>( address & 0xffffffffull );
            record.mGraphOptions.w = as<u32>( address >> 32u );
            std::memcpy( place, &record, sizeof( record ) );
        }

        mUploadDirty |= mSmokeCount != 0 && address != mSmokeAddress;
        mSmokeAddress = address;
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

        info.mSmoke = graph.ImportBuffer( "Smoke_Voxels", [this] {
            return mSmoke ? mSmoke->GetVoxels() : mNoSmoke;
        } );

        info.mGraphSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Volume_MaterialGraphSampler" )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eRepeat ) );

        // Allocate before the upload pass records barriers for the new storage.
        graph.AddTask( FGTask::Transfer( "Pass_Volumes_Prepare", kPassGroup )
            .CopyDestination( graph.GetData<VolumeModuleInfo>().mData )
            .CopySource( graph.GetData<VolumeModuleInfo>().mSmoke )
            .RunsWhen( [this] { return NeedsUpload(); } )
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
                AddSmokeAddress( context.GetAddress( info.mSmoke ) );
                mUploadDirty |= mGraphPayload.HasChanges();
                if ( oldAddress != context.GetAddress( info.mData ) ) {
                    mPayloadDirty = mUploadDirty = true;
                }
                if ( context.EnsureBufferCapacity( b.Get<VolumeModuleInfo>().mData, mData.size() ) ) {
                    mPayloadDirty = mUploadDirty = true;
                }
            } ) );

        graph.AddTask( FGTask::Transfer( "Pass_Volumes_Upload", kPassGroup )
            .CopyDestination( graph.GetData<VolumeModuleInfo>().mData )
            .RunsWhen( [this] { return NeedsUpload(); } )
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
}// namespace mikoto::renderer
