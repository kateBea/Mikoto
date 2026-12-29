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

#include <bit>
#include <cmath>

#include <EASTL/algorithm.h>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>
#include <Core/Types.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Water/WaterWorld.hh>

#include <Scene/Component.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {
    using namespace mikoto::core;

    // Seeds of consecutive cascades differ by the golden-ratio increment, so bands decorrelate.
    static constexpr u32 kCascadeSeedStep{ 0x9e3779b9u };

    // Patches shorter than this, in metres, fold everywhere at once: no foam from their ripples.
    static constexpr f32 kSmallestFoamPatch{ 16.0f };

    // History older than this is not a time derivative of the current displacement.
    static constexpr f64 kMaximumHistorySeconds{ .25 };

    // The snapshot buffer starts with one header record ( sequence, patch count ), then
    // kWaterFftSnapshotMaxPatches levels. Readback buffers cannot grow, so its size is fixed.
    static constexpr u32 kSnapshotHeaderRecords{ 1 };
    static constexpr usize kSnapshotPatchSamples{ kWaterFftSnapshotResolution * kWaterFftSnapshotResolution };
    static constexpr usize kSnapshotRecords{ kSnapshotHeaderRecords + kWaterFftSnapshotMaxPatches * kSnapshotPatchSamples };

    // Keep in sync with WaterFFT_Spectrum_Comp, WaterFFT_Transform_Comp, WaterFFT_Gradients_Comp,
    // WaterFFT_GradientMip_Comp and WaterFFT_Snapshot_Comp.
    struct WaterFftSpectrumParameters {
        u64 mInitialSpectrum{};
        u64 mOutput{};
        u32 mInitialOffset{};
        u32 mOutputOffset{};
        f32 mPatchLength{};
        f32 mTime{};
        f32 mChoppiness{};
        f32 mDepth{};
        u32 mTargetOffset{};
        f32 mBlend{};
    };

    struct WaterFftTransformParameters {
        u64 mInput{};
        u64 mOutput{};
        u32 mSampleOffset{};
        u32 mColumns{};
    };

    struct WaterFftGradientParameters {
        u64 mDisplacement{};
        u64 mGradients{};
        u64 mPrevious{};
        u32 mSampleOffset{};
        f32 mInverseDoubleSpacing{};
        f32 mInverseDelta{};
        f32 mFoamThreshold{};
        f32 mFoamGrowth{};
        f32 mFoamDecay{};
    };

    struct WaterFftGradientMipParameters {
        u64 mGradients{};
        u64 mDisplacement{};
        u32 mDisplacementSourceOffset{};
        u32 mDisplacementTargetOffset{};
        u32 mSourceOffset{};
        u32 mTargetOffset{};
        u32 mSourceResolution{};
        u32 mTargetResolution{};
    };

    struct WaterFftSnapshotParameters {
        u64 mDisplacement{};
        u64 mGradients{};
        u64 mSnapshot{};
        u32 mLevelOffset{};
        u32 mResolution{};
        u32 mPatchCount{};
        u32 mSequence{};
    };

    struct WaterWorldInfo {
        eastl::array<FGBufferHandle, kWaterFftStorageCount> mBuffers{};
        FGBufferHandle mSnapshot{};
        FGBufferHandle mSnapshotReadback{};
        FGPipelineHandle mSpectrumPipeline{};
        FGPipelineHandle mTransformPipeline{};
        FGPipelineHandle mGradientsPipeline{};
        FGPipelineHandle mGradientMipPipeline{};
        FGPipelineHandle mSnapshotPipeline{};

        MKT_NODISCARD auto Get( WaterFftStorage storage ) const -> FGBufferHandle {
            return mBuffers[static_cast<usize>( storage )];
        }
    };

    // Samples before a mip level of one patch's chain: sum( 4^-i N^2 ) over the larger levels.
    MKT_NODISCARD static constexpr auto GetMipOffset( u32 level ) -> u32 {
        const auto resolution{ kWaterFftResolution >> level };
        return ( kWaterFftSampleCount - resolution * resolution ) * 4 / 3;
    }

    MKT_NODISCARD static auto CreateStorage( cstr name ) -> eastl::shared_ptr<FGSharedBufferStorage> {
        auto storage{ eastl::make_shared<FGSharedBufferStorage>() };
        storage->mDescription = rhi::BufferCreateDescription{}
            .SetName( name )
            .SetByteSize( sizeof( float4 ) )
            .SetBufferUsage( rhi::BufferUsageFlagsBits::Structured |
                rhi::BufferUsageFlagsBits::CopySource | rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal );
        return storage;
    }

    MKT_NODISCARD static auto CreatePipeline( FrameGraph &graph, cstr name, cstr shader ) -> FGPipelineHandle {
        return graph.Create( FGPipelineDescription{}
            .SetName( name )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( shader, FGStageType::eCompute ) );
    }

    MKT_NODISCARD static auto GetGroupCount( u32 threads ) -> u32 {
        return ( threads + kWaterFftTileSize - 1 ) / kWaterFftTileSize;
    }

    WaterWorld::WaterWorld( const scene::World *world )
        : mScene{ world } {
        ResetStorages();
    }

    auto WaterWorld::ResetStorages() -> void {
        static constexpr cstr kNames[kWaterFftStorageCount]{
            "World_WaterInitialSpectrum", "World_WaterSpectrum", "World_WaterFftRows",
            "World_WaterDisplacement", "World_WaterPreviousDisplacement", "World_WaterGradients"
        };

        for ( usize index{}; index < kWaterFftStorageCount; ++index ) {
            mStorages[index] = CreateStorage( kNames[index] );
        }

        Invalidate();
    }

    auto WaterWorld::Invalidate() -> void {
        mHasCompleted = false;
        mCompletedPatches.clear();
        mUploadedSpectra.clear();
    }

    auto WaterWorld::GetStorage( WaterFftStorage storage ) const -> const eastl::shared_ptr<FGSharedBufferStorage> & {
        return mStorages[static_cast<usize>( storage )];
    }

    auto WaterWorld::GetFirstPatch( entt::entity entity ) const -> u32 {
        const auto found{ mFirstPatches.find( entity ) };
        return found != mFirstPatches.end() ? found->second : kInvalidPatch;
    }

    auto WaterWorld::HasFftWater( const scene::World &world ) -> bool {
        for ( const auto [entity, simulation]: world.GetRegistry().view<scene::WaterSimulationComponent>().each() ) {
            if ( simulation.GetType() == scene::WaterSimulationType::eFastFourierTransform ) {
                return true;
            }
        }

        return false;
    }

    auto WaterWorld::ResolveFftSettings( entt::entity entity, const scene::WaterSimulationComponent::FftSettings &authored ) const
        -> scene::WaterSimulationComponent::FftSettings {
        using FftSettings = scene::WaterSimulationComponent::FftSettings;

        // Steps small enough to look continuous, large enough that a steady wind keeps one spectrum.
        constexpr f32 kWindSpeedStep{ .25f };
        constexpr f32 kWindDirectionStep{ 2.0f };
        constexpr f32 kCalmSpeed{ 1e-3f };

        auto settings{ authored };
        const auto *transform{ mScene ? mScene->GetRegistry().try_get<scene::TransformComponent>( entity ) : nullptr };

        if ( !settings.mUseWorldWind || !transform ) {
            return settings;
        }

        // The prevailing wind ( no gusts ), turned into the water's local frame: directions
        // are degrees from local +X toward +Z.
        const auto &model{ transform->GetTransform() };
        const auto wind{ mScene->GetWindField().SamplePrevailing( float3{ model[3] } ) };
        const float2 horizontal{ glm::dot( wind, glm::normalize( float3{ model[0] } ) ),
            glm::dot( wind, glm::normalize( float3{ model[2] } ) ) };
        const auto speed{ glm::length( horizontal ) };

        settings.mWindSpeed = glm::min( glm::round( speed / kWindSpeedStep ) * kWindSpeedStep, FftSettings::kMaxWindSpeed );

        if ( speed > kCalmSpeed ) {
            settings.mWindDirection = glm::round( glm::degrees( glm::atan( horizontal.y, horizontal.x ) ) / kWindDirectionStep ) * kWindDirectionStep;
        }

        return settings;
    }

    // The key is water membership, authored spectrum and ocean time, never a frame index:
    // paused frames and extra views reuse completed work.
    auto WaterWorld::CollectPatches() -> void {
        mPatches.clear();
        mFirstPatches.clear();

        if ( !mScene ) {
            return;
        }

        for ( const auto [entity, water, tag]: mScene->GetRegistry().view<scene::WaterRenderComponent, scene::TagComponent>().each() ) {
            const auto *simulation{ mScene->GetRegistry().try_get<scene::WaterSimulationComponent>( entity ) };

            if ( !tag.IsActive() || water.GetShape() == scene::WaterShape::eCustom || !simulation ||
                 simulation->GetType() != scene::WaterSimulationType::eFastFourierTransform ) {
                continue;
            }

            const auto &blend{ simulation->GetBlend() };
            const auto settings{ ResolveFftSettings( entity, simulation->GetCurrentSettings() ) };
            const auto from{ ResolveFftSettings( entity, simulation->GetFftSettings() ) };
            const auto to{ blend ? ResolveFftSettings( entity, blend->mTarget ) : from };
            mFirstPatches[entity] = as<u32>( mPatches.size() );

            for ( u32 cascade{}; cascade < settings.mCascadeCount; ++cascade ) {
                WaterFftPatch patch{
                    .mEntity = entity,
                    .mSettings = settings,
                    .mBand = GetWaterSpectrumBand( settings, cascade ),
                    .mTime = simulation->GetTime(),
                    .mFrom = from,
                    .mTo = to,
                    .mBlend = blend ? blend->GetShare() : 0.0f,
                };

                for ( auto *band: { &patch.mSettings, &patch.mFrom, &patch.mTo } ) {
                    band->mSeed += cascade * kCascadeSeedStep;
                }

                mPatches.push_back( patch );
            }
        }
    }

    auto WaterWorld::Prepare( FGResourcePreparationContext &context, Blackboard &blackboard ) -> void {
        MKT_BEGIN_PROFILER();

        // Another device can't use the old allocations; start over.
        const auto &initial{ GetStorage( WaterFftStorage::eInitialSpectrum ) };

        if ( initial->mBuffer && initial->mBuffer->GetOwningDevice() != RenderSystem::Get()->GetGpuDevice() ) {
            ResetStorages();
        }

        CollectPatches();

        mSimulate = !mPatches.empty() && ( !mHasCompleted || mCompletedPatches != mPatches );
        mHistoryValid = mHasCompleted && mCompletedPatches.size() == mPatches.size();

        if ( mPatches.empty() ) {
            return;
        }

        const auto &info{ blackboard.Get<WaterWorldInfo>() };
        const auto patches{ mPatches.size() };
        const auto samples{ patches * kWaterFftSampleCount };
        const auto chain{ patches * kWaterFftGradientSampleCount * sizeof( float4 ) };

        using enum WaterFftStorage;
        bool replaced{ context.EnsureBufferCapacity( info.Get( eInitialSpectrum ), samples * kWaterFftSpectraPerPatch * sizeof( float2 ) ) };
        replaced |= context.EnsureBufferCapacity( info.Get( eSpectrum ), samples * sizeof( float4 ) );
        replaced |= context.EnsureBufferCapacity( info.Get( eRows ), samples * sizeof( float4 ) );
        replaced |= context.EnsureBufferCapacity( info.Get( eDisplacement ), chain );
        replaced |= context.EnsureBufferCapacity( info.Get( ePrevious ), chain );
        replaced |= context.EnsureBufferCapacity( info.Get( eGradients ), chain * kWaterFftGradientComponents );

        // New storage holds nothing: every spectrum is uploaded and evaluated again.
        if ( replaced ) {
            Invalidate();
            mSimulate = true;
            mHistoryValid = false;
        }

        if ( mSimulate ) {
            RecordSnapshotLayout();
        }
    }

    // A patch keeps the spectra it still needs; the rest are made again. A change that ends finds
    // its target already here.
    auto WaterWorld::UploadSpectra( TransferContext &context, const FGBufferHandle target ) -> void {
        const auto cached{ mHasCompleted ? mUploadedSpectra.size() : 0 };

        // Recording may fail part-way: until the evaluation completes, nothing is cached.
        mHasCompleted = false;
        mUploadedSpectra.resize( cached );
        mUploadedSpectra.resize( mPatches.size() * kWaterFftSpectraPerPatch );
        mSpectrumPairs.assign( mPatches.size(), {} );

        eastl::vector<float2> values{};

        for ( usize index{}; index < mPatches.size(); ++index ) {
            const auto &patch{ mPatches[index] };
            const eastl::span<Spectrum, kWaterFftSpectraPerPatch> slots{ mUploadedSpectra.data() + index * kWaterFftSpectraPerPatch, kWaterFftSpectraPerPatch };

            const auto getSpectrum{ [&]( scene::WaterSimulationComponent::FftSettings settings ) {
                // These don't enter h0, so changing them doesn't make it again.
                settings.mChoppiness = 0.0f;
                settings.mFoamThreshold = 0.0f;
                settings.mFoamGrowth = 0.0f;
                settings.mFoamDecay = 0.0f;
                settings.mSpray = 0.0f;
                return Spectrum{ .mEntity = patch.mEntity, .mSettings = settings, .mBand = patch.mBand };
            } };

            const auto provide{ [&]( const Spectrum &wanted, const Spectrum &kept ) {
                for ( u32 slot{}; slot < kWaterFftSpectraPerPatch; ++slot ) {
                    if ( slots[slot] == wanted ) {
                        return slot;
                    }
                }

                const u32 slot{ slots[0] == kept ? 1u : 0u };
                GenerateWaterSpectrum( wanted.mSettings, wanted.mBand, values );
                const auto bytes{ values.size() * sizeof( float2 ) };
                context.Upload( target, ( index * kWaterFftSpectraPerPatch + slot ) * bytes, values.data(), bytes );
                slots[slot] = wanted;
                return slot;
            } };

            const auto from{ getSpectrum( patch.mFrom ) };
            const auto to{ getSpectrum( patch.mTo ) };
            auto &pair{ mSpectrumPairs[index] };
            pair.mFrom = provide( from, to );
            pair.mTo = provide( to, from );
        }
    }

    auto WaterWorld::RecordSnapshotLayout() -> void {
        ++mSnapshotSequence;
        auto &layout{ mSnapshotLayouts[mSnapshotSequence % kSnapshotLayoutCount] };
        layout.mSequence = mSnapshotSequence;
        layout.mPatchCount = GetSnapshotPatchCount();
        layout.mEntities.clear();

        for ( const auto &[entity, first]: mFirstPatches ) {
            // Patches past the snapshot's capacity are not read back; their water floats on its plane.
            if ( first >= layout.mPatchCount ) {
                continue;
            }

            SnapshotLayout::Entity entry{ .mEntity = entity, .mFirstPatch = first, .mTime = mPatches[first].mTime };

            for ( u32 patch{ first }; patch < layout.mPatchCount && mPatches[patch].mEntity == entity; ++patch ) {
                if ( entry.mInverseLengths.size() < scene::WaterFftSnapshot::kMaxCascades ) {
                    entry.mInverseLengths.push_back( 1.0f / mPatches[patch].mBand.mPatchLength );
                }
            }

            layout.mEntities.push_back( eastl::move( entry ) );
        }
    }

    // The readback names its frame by sequence; a stale or torn copy is skipped.
    auto WaterWorld::PublishSnapshot( const float4 *data, usize count ) -> void {
        const auto header{ std::bit_cast<uint4>( data[0] ) };
        const auto sequence{ header.x };

        if ( sequence == 0 || sequence == mPublishedSequence || !mScene ) {
            return;
        }

        const auto &layout{ mSnapshotLayouts[sequence % kSnapshotLayoutCount] };

        if ( layout.mSequence != sequence || header.y != layout.mPatchCount || count < kSnapshotRecords ) {
            return;
        }

        // The filtered level's grid is shifted so each sample sits at its footprint's centre
        // ( GetWaterFftDisplacementLevel ).
        constexpr f32 kTexelOffset{ .5f * ( 1.0f - static_cast<f32>( kWaterFftSnapshotResolution ) / kWaterFftResolution ) };
        const auto &snapshots{ mScene->GetWaterSurfaces() };

        for ( const auto &entity: layout.mEntities ) {
            auto snapshot{ eastl::make_shared<scene::WaterFftSnapshot>() };
            snapshot->mTime = entity.mTime;
            snapshot->mResolution = kWaterFftSnapshotResolution;
            snapshot->mTexelOffset = kTexelOffset;
            snapshot->mDisplacement.reserve( entity.mInverseLengths.size() * kSnapshotPatchSamples );

            for ( usize cascade{}; cascade < entity.mInverseLengths.size(); ++cascade ) {
                snapshot->mCascades.push_back( { .mInverseLength = entity.mInverseLengths[cascade] } );
                const auto *samples{ data + kSnapshotHeaderRecords + ( entity.mFirstPatch + cascade ) * kSnapshotPatchSamples };

                for ( usize sample{}; sample < kSnapshotPatchSamples; ++sample ) {
                    snapshot->mDisplacement.push_back( samples[sample] );
                }
            }

            snapshots.Publish( entity.mEntity, eastl::move( snapshot ) );
        }

        mPublishedSequence = sequence;
    }

    auto WaterWorld::GetSnapshotPatchCount() const -> u32 {
        return eastl::min( as<u32>( mPatches.size() ), kWaterFftSnapshotMaxPatches );
    }

    auto WaterWorld::GetInverseDelta( usize index ) const -> f32 {
        if ( !mHistoryValid || index >= mCompletedPatches.size() ) {
            return 0.0f;
        }

        const auto &previous{ mCompletedPatches[index] };
        const auto &current{ mPatches[index] };
        const auto delta{ current.mTime - previous.mTime };

        if ( previous.mEntity != current.mEntity || previous.mBand != current.mBand || delta <= 0.0 || delta > kMaximumHistorySeconds ) {
            return 0.0f;
        }

        return as<f32>( 1.0 / delta );
    }

    auto WaterWorld::RegisterWorldGraph( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<WaterWorldInfo>() };

        static constexpr cstr kNames[kWaterFftStorageCount]{
            "Water_FftInitialSpectrum", "Water_FftSpectrum", "Water_FftRows",
            "Water_FftDisplacement", "Water_FftPrevious", "Water_FftGradients"
        };

        for ( usize index{}; index < kWaterFftStorageCount; ++index ) {
            info.mBuffers[index] = graph.ImportBuffer( kNames[index], [this, index] {
                return mStorages[index];
            } );
        }

        info.mSnapshot = graph.Create( FGBufferDescription{}
            .SetName( "Water_FftSnapshot" )
            .SetSizeBytes( kSnapshotRecords * sizeof( float4 ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopySource )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );

        info.mSnapshotReadback = graph.Create( FGBufferDescription{}
            .SetName( "Water_FftSnapshotReadback" )
            .SetSizeBytes( kSnapshotRecords * sizeof( float4 ) )
            .SetUsage( rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eReadback ) );

        info.mSpectrumPipeline = CreatePipeline( graph, "Water_FftSpectrumPipeline", "WaterFFT_Spectrum_Comp.slang" );
        info.mTransformPipeline = CreatePipeline( graph, "Water_FftTransformPipeline", "WaterFFT_Transform_Comp.slang" );
        info.mGradientsPipeline = CreatePipeline( graph, "Water_FftGradientsPipeline", "WaterFFT_Gradients_Comp.slang" );
        info.mGradientMipPipeline = CreatePipeline( graph, "Water_FftGradientMipPipeline", "WaterFFT_GradientMip_Comp.slang" );
        info.mSnapshotPipeline = CreatePipeline( graph, "Water_FftSnapshotPipeline", "WaterFFT_Snapshot_Comp.slang" );

        using enum WaterFftStorage;

        // 1. Initial spectra, only for patch slots whose settings or band changed.
        graph.AddTask( FGTask::Transfer( "WaterWorld_Upload", kPassGroup )
            .CopyDestination( info.Get( eInitialSpectrum ) )
            .RunsWhen( [this] { return mSimulate; } )
            .Executes( [this]( TransferContext &context, Blackboard &blackboard ) {
                UploadSpectra( context, blackboard.Get<WaterWorldInfo>().Get( eInitialSpectrum ) );
            } ) );

        // 2. Last frame's displacement becomes the history of the gradients' time derivative.
        graph.AddTask( FGTask::Transfer( "WaterWorld_History", kPassGroup )
            .CopySource( info.Get( eDisplacement ) )
            .CopyDestination( info.Get( ePrevious ) )
            .RunsWhen( [this] { return mSimulate && mHistoryValid; } )
            .Executes( []( TransferContext &context, Blackboard &blackboard ) {
                const auto &data{ blackboard.Get<WaterWorldInfo>() };
                context.CopyBuffer( data.Get( eDisplacement ), data.Get( ePrevious ) );
            } ) );

        // 3. h0 evolved to each patch's time.
        graph.AddTask( FGTask::Compute( "WaterWorld_Spectrum", kPassGroup )
            .Reads( info.Get( eInitialSpectrum ) )
            .Writes( info.Get( eSpectrum ) )
            .RunsWhen( [this] { return mSimulate; } )
            .Executes( [this]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &data{ blackboard.Get<WaterWorldInfo>() };
                context.Bind( data.mSpectrumPipeline );

                for ( u32 index{}; index < mPatches.size(); ++index ) {
                    const auto &patch{ mPatches[index] };
                    const auto offset{ index * kWaterFftSampleCount };
                    const auto initial{ index * kWaterFftSpectraPerPatch };
                    const auto &pair{ mSpectrumPairs[index] };

                    context.SetParameters( WaterFftSpectrumParameters{
                        .mInitialSpectrum = context.GetAddress( data.Get( eInitialSpectrum ) ),
                        .mOutput = context.GetAddress( data.Get( eSpectrum ) ),
                        .mInitialOffset = ( initial + pair.mFrom ) * kWaterFftSampleCount,
                        .mOutputOffset = offset,
                        .mPatchLength = patch.mBand.mPatchLength,
                        .mTime = as<f32>( std::fmod( patch.mTime, kWaterFftLoopSeconds ) ),
                        .mChoppiness = patch.mSettings.mChoppiness,
                        .mDepth = patch.mSettings.mSpectrum == scene::WaterSpectrumType::eTma ? patch.mSettings.mWaterDepth : 0.0f,
                        .mTargetOffset = ( initial + pair.mTo ) * kWaterFftSampleCount,
                        .mBlend = patch.mBlend,
                    } );
                    context.Dispatch( kWaterFftResolution / kWaterFftTileSize, kWaterFftResolution / kWaterFftTileSize, 1 );
                }
            } ) );

        // 4. The inverse FFT: one group per row, then per column; the passes order the two axes.
        for ( const bool columns: { false, true } ) {
            const auto name{ columns ? "WaterWorld_Columns" : "WaterWorld_Rows" };
            const auto input{ columns ? eRows : eSpectrum };
            const auto output{ columns ? eDisplacement : eRows };

            graph.AddTask( FGTask::Compute( name, kPassGroup )
                .Reads( info.Get( input ) )
                .Writes( info.Get( output ) )
                .RunsWhen( [this] { return mSimulate; } )
                .Executes( [this, input, output, columns]( ComputeContext &context, Blackboard &blackboard ) {
                    const auto &data{ blackboard.Get<WaterWorldInfo>() };
                    context.Bind( data.mTransformPipeline );

                    for ( u32 index{}; index < mPatches.size(); ++index ) {
                        context.SetParameters( WaterFftTransformParameters{
                            .mInput = context.GetAddress( data.Get( input ) ),
                            .mOutput = context.GetAddress( data.Get( output ) ),
                            .mSampleOffset = index * kWaterFftSampleCount,
                            .mColumns = columns ? 1u : 0u,
                        } );
                        context.Dispatch( kWaterFftResolution, 1, 1 );
                    }
                } ) );
        }

        // 5. Gradients, then their mip chain ( the displacement's filtered levels with it ).
        graph.AddTask( FGTask::Compute( "WaterWorld_Gradients", kPassGroup )
            .Reads( info.Get( eDisplacement ) )
            .Reads( info.Get( ePrevious ) )
            .Writes( info.Get( eGradients ) )
            .RunsWhen( [this] { return mSimulate; } )
            .Executes( [this]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &data{ blackboard.Get<WaterWorldInfo>() };
                context.Bind( data.mGradientsPipeline );

                for ( u32 index{}; index < mPatches.size(); ++index ) {
                    context.SetParameters( WaterFftGradientParameters{
                        .mDisplacement = context.GetAddress( data.Get( eDisplacement ) ),
                        .mGradients = context.GetAddress( data.Get( eGradients ) ),
                        .mPrevious = context.GetAddress( data.Get( ePrevious ) ),
                        .mSampleOffset = index * kWaterFftSampleCount,
                        .mInverseDoubleSpacing = kWaterFftResolution / ( 2.0f * mPatches[index].mBand.mPatchLength ),
                        .mInverseDelta = GetInverseDelta( index ),
                        .mFoamThreshold = mPatches[index].mSettings.mFoamThreshold,
                        .mFoamGrowth = mPatches[index].mBand.mPatchLength >= kSmallestFoamPatch ? mPatches[index].mSettings.mFoamGrowth : 0.0f,
                        .mFoamDecay = mPatches[index].mSettings.mFoamDecay,
                    } );
                    context.Dispatch( kWaterFftResolution / kWaterFftTileSize, kWaterFftResolution / kWaterFftTileSize, 1 );
                }
            } ) );

        for ( u32 level{ 1 }; level < kWaterFftGradientMipCount; ++level ) {
            const auto target{ kWaterFftResolution >> level };
            const auto name{ string::Format( "WaterWorld_GradientMip_{}", level ) };

            // A storage write includes read-modify-write: each level is its own pass, so the
            // graph exposes the previous level before this one reads it.
            graph.AddTask( FGTask::Compute( name, kPassGroup )
                .Writes( info.Get( eGradients ) )
                .Writes( info.Get( eDisplacement ) )
                .RunsWhen( [this] { return mSimulate; } )
                .Executes( [this, level, target]( ComputeContext &context, Blackboard &blackboard ) {
                    const auto &data{ blackboard.Get<WaterWorldInfo>() };
                    context.Bind( data.mGradientMipPipeline );

                    for ( u32 patch{}; patch < mPatches.size(); ++patch ) {
                        const auto chain{ patch * kWaterFftGradientSampleCount };
                        const auto source{ chain + GetMipOffset( level - 1 ) };
                        const auto destination{ chain + GetMipOffset( level ) };

                        context.SetParameters( WaterFftGradientMipParameters{
                            .mGradients = context.GetAddress( data.Get( eGradients ) ),
                            .mDisplacement = context.GetAddress( data.Get( eDisplacement ) ),
                            .mDisplacementSourceOffset = source,
                            .mDisplacementTargetOffset = destination,
                            .mSourceOffset = source * kWaterFftGradientComponents,
                            .mTargetOffset = destination * kWaterFftGradientComponents,
                            .mSourceResolution = target * 2,
                            .mTargetResolution = target,
                        } );
                        context.Dispatch( GetGroupCount( target ), GetGroupCount( target ), 1 );
                    }
                } ) );
        }

        // 6. One filtered displacement level per patch, packed behind a header and read back
        // for buoyancy. The evaluation counts as complete once this is recorded.
        graph.AddTask( FGTask::Compute( "WaterWorld_Snapshot", kPassGroup )
            .Reads( info.Get( eDisplacement ) )
            .Reads( info.Get( eGradients ) )
            .Writes( info.mSnapshot )
            .RunsWhen( [this] { return mSimulate; } )
            .Executes( [this]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &data{ blackboard.Get<WaterWorldInfo>() };
                context.Bind( data.mSnapshotPipeline );
                context.SetParameters( WaterFftSnapshotParameters{
                    .mDisplacement = context.GetAddress( data.Get( eDisplacement ) ),
                    .mGradients = context.GetAddress( data.Get( eGradients ) ),
                    .mSnapshot = context.GetAddress( data.mSnapshot ),
                    .mLevelOffset = GetMipOffset( kWaterFftSnapshotLevel ),
                    .mResolution = kWaterFftSnapshotResolution,
                    .mPatchCount = GetSnapshotPatchCount(),
                    .mSequence = mSnapshotSequence,
                } );
                context.Dispatch( GetGroupCount( kWaterFftSnapshotResolution ), GetGroupCount( kWaterFftSnapshotResolution ), GetSnapshotPatchCount() );

                mCompletedPatches = mPatches;
                mHasCompleted = true;
            } ) );

        graph.AddTask( FGTask::Transfer( "WaterWorld_SnapshotCopy", kPassGroup )
            .CopySource( info.mSnapshot )
            .CopyDestination( info.mSnapshotReadback )
            .RunsWhen( [this] { return mSimulate; } )
            .Executes( []( TransferContext &context, Blackboard &blackboard ) {
                const auto &data{ blackboard.Get<WaterWorldInfo>() };
                context.CopyBuffer( data.mSnapshot, data.mSnapshotReadback );
            } ) );

        graph.RegisterReadback( [this]( Blackboard &blackboard, const FGResourceManager &manager ) {
            const auto handle{ blackboard.Get<WaterWorldInfo>().mSnapshotReadback };
            const auto *address{ static_cast<const float4 *>( manager.GetBufferMappedAddress( handle ) ) };

            if ( address ) {
                PublishSnapshot( address, kSnapshotRecords );
            }
        }, true );
    }
}// namespace mikoto::renderer
